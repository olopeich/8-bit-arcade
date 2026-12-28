"""Recursive-descent Z80 control-flow analyzer for arcade Z80 ROMs.

Handles non-returning RST inline jump-table dispatchers (e.g. RST 0x28 in
Donkey Kong / Crazy Kong) and iterative entry discovery via faltantes -> extra_entries.txt.
"""

from __future__ import annotations

import re
from collections import deque
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, Iterable, List, Set, Tuple

from .z80_dec import Instr, decode

# Donkey Kong's RST 0x28 is a non-returning inline jump-table dispatcher:
#   ADD A,A; POP HL; LD E,A; LD D,0; JP 0x0032 -> ADD HL,DE; LD E,(HL); INC HL; LD D,(HL); EX DE,HL; JP (HL)
# Bytes immediately following opcode 0xEF (RST 0x28) are 16-bit LE pointers, NOT instructions.
DKONG_NORETURN_RST = {0x0028}

# Instructions that re-enter `dispatch:` on `ins.pc` and/or `next_pc` (so both must be block starts).
DISPATCH_SPLIT_OPS = {"LDIR", "LDDR", "CPIR", "CPDR", "INIR", "INDR", "OTIR", "OTDR"}
DISPATCH_AFTER_OPS = {"EI"}

_ADDR_LINE_RE = re.compile(r"^\s*(?:0x|\$)?([0-9A-Fa-f]{1,4})\b(?:\s*#(.*))?$")


@dataclass
class AnalysisResult:
    rom_size: int
    seeds: List[int]
    instructions: Dict[int, Instr] = field(default_factory=dict)
    block_starts: Set[int] = field(default_factory=set)
    blocks: List[Tuple[int, List[Instr]]] = field(default_factory=list)
    indirect_sites: List[Tuple[int, str]] = field(default_factory=list)
    external_targets: List[Tuple[int, int, str]] = field(default_factory=list)
    illegal_sites: List[Tuple[int, str]] = field(default_factory=list)
    covered_bytes: int = 0


def load_addr_file(path: str | Path) -> List[Tuple[int, str]]:
    """Read (address, comment) entries from a text file, ignoring blanks/comments."""
    p = Path(path)
    if not p.exists():
        return []
    out: List[Tuple[int, str]] = []
    for raw_line in p.read_text(encoding="utf-8", errors="replace").splitlines():
        line = raw_line.strip()
        if not line or line.startswith("#") or line.startswith(";"):
            continue
        m = _ADDR_LINE_RE.match(line)
        if not m:
            continue
        addr = int(m.group(1), 16)
        comment = (m.group(2) or "").strip()
        out.append((addr, comment))
    return out


def save_extra_entries(path: str | Path, entries: Dict[int, str]) -> None:
    """Write sorted extra_entries.txt preserving provenance comments."""
    p = Path(path)
    p.parent.mkdir(parents=True, exist_ok=True)
    lines = [
        "# Extra Z80 entry addresses discovered at runtime.",
        "# Format: 0xXXXX  # optional comment",
        "# Updated automatically from the missing-jumps log during rebuilds.",
        "",
    ]
    for addr in sorted(entries):
        comment = entries[addr].strip()
        if comment:
            lines.append(f"0x{addr:04X}  # {comment}")
        else:
            lines.append(f"0x{addr:04X}")
    p.write_text("\n".join(lines) + "\n", encoding="utf-8")


def merge_missing_into_extra(
    missing_path: str | Path,
    extra_path: str | Path,
    rom_size: int = 0x4000,
    clear_missing: bool = True,
) -> Tuple[int, List[int]]:
    """Merge new ROM-range addresses from `missing_path` into `extra_path`.

    Returns (added_count, list_of_added_addresses).
    """
    existing: Dict[int, str] = {}
    for addr, comment in load_addr_file(extra_path):
        if 0 <= addr < rom_size:
            existing[addr] = comment

    missing_entries = load_addr_file(missing_path)
    if not missing_entries:
        if not Path(extra_path).exists():
            save_extra_entries(extra_path, existing)
        return 0, []

    added: List[int] = []
    skipped_ext: List[int] = []
    for addr, comment in missing_entries:
        if not (0 <= addr < rom_size):
            skipped_ext.append(addr)
            continue
        if addr not in existing:
            existing[addr] = comment
            added.append(addr)
        elif not existing[addr] and comment:
            existing[addr] = comment

    save_extra_entries(extra_path, existing)

    if clear_missing:
        mp = Path(missing_path)
        if mp.exists():
            mp.unlink()

    if skipped_ext:
        ext_list = ", ".join(f"0x{a:04X}" for a in skipped_ext)
        print(f"[WARN] Out-of-ROM addresses in {missing_path} ignored: {ext_list}")

    return len(added), added


def analyze(
    rom: bytes,
    extra_entries: Iterable[int] | None = None,
    noreturn_rst: Iterable[int] | None = None,
    opcodes: bytes | None = None,
    initial_seeds: Iterable[int] | None = None,
    noreturn_calls: Iterable[int] | None = None,
    rst_skip_bytes: Dict[int, int] | None = None,
) -> AnalysisResult:
    """Perform recursive-descent disassembly starting from initial vectors and extra entries."""
    nr_rst = set(DKONG_NORETURN_RST if noreturn_rst is None else noreturn_rst)
    nr_calls = set(noreturn_calls) if noreturn_calls is not None else set()
    rst_skip = dict(rst_skip_bytes) if rst_skip_bytes else {}
    rom_size = len(rom)
    seeds_set: Set[int] = set(initial_seeds) if initial_seeds is not None else {0x0000, 0x0066}
    if extra_entries is not None:
        for addr in extra_entries:
            if 0 <= addr < rom_size:
                seeds_set.add(addr)

    seeds = sorted(seeds_set)
    res = AnalysisResult(rom_size=rom_size, seeds=seeds)

    work: deque[int] = deque(seeds)
    visited_starts: Set[int] = set()
    res.block_starts.update(seeds)

    seen_indirect: Set[Tuple[int, str]] = set()
    seen_external: Set[Tuple[int, int, str]] = set()

    def enqueue(addr: int, is_block_start: bool = True) -> None:
        if 0 <= addr < rom_size:
            if is_block_start:
                res.block_starts.add(addr)
            if addr not in visited_starts:
                work.append(addr)

    def add_external(src: int, tgt: int, mnem: str) -> None:
        key = (src, tgt, mnem)
        if key not in seen_external:
            seen_external.add(key)
            res.external_targets.append(key)

    def add_indirect(src: int, reason: str) -> None:
        key = (src, reason)
        if key not in seen_indirect:
            seen_indirect.add(key)
            res.indirect_sites.append(key)

    while work:
        pc = work.popleft()
        if pc in visited_starts:
            continue
        if not (0 <= pc < rom_size):
            continue
        visited_starts.add(pc)

        while 0 <= pc < rom_size:
            if pc in res.instructions:
                # Reached an already-decoded instruction boundary.
                # Ensure it is a valid block start so dispatch/labels match.
                res.block_starts.add(pc)
                break

            ins = decode(rom, pc, op_mem=opcodes)
            if ins.flow == "illegal" or ins.size == 0:
                res.illegal_sites.append((pc, ins.mnemonic))
                res.instructions[pc] = ins
                break

            res.instructions[pc] = ins
            next_pc = pc + ins.size

            if ins.flow == "fallthrough":
                if ins.op in DISPATCH_SPLIT_OPS:
                    res.block_starts.add(pc)
                    res.block_starts.add(next_pc)
                elif ins.op in DISPATCH_AFTER_OPS:
                    res.block_starts.add(next_pc)
                pc = next_pc
                continue

            if ins.flow == "jump":
                assert ins.target is not None
                if 0 <= ins.target < rom_size:
                    enqueue(ins.target, is_block_start=True)
                else:
                    add_external(pc, ins.target, ins.mnemonic)
                break

            if ins.flow == "cond_jump":
                assert ins.target is not None
                if 0 <= ins.target < rom_size:
                    enqueue(ins.target, is_block_start=True)
                else:
                    add_external(pc, ins.target, ins.mnemonic)
                enqueue(next_pc, is_block_start=True)
                break

            if ins.flow == "call" or ins.flow == "cond_call":
                assert ins.target is not None
                if 0 <= ins.target < rom_size:
                    enqueue(ins.target, is_block_start=True)
                else:
                    add_external(pc, ins.target, ins.mnemonic)
                if ins.flow == "call" and ins.target in nr_calls:
                    add_indirect(pc, f"CALL 0x{ins.target:04X} (inline jump table)")
                    # CRITICAL: Do NOT fall through! Inline 16-bit LE pointer table follows.
                    break
                enqueue(next_pc, is_block_start=True)
                break

            if ins.flow == "rst":
                assert ins.target is not None
                if 0 <= ins.target < rom_size:
                    enqueue(ins.target, is_block_start=True)
                else:
                    add_external(pc, ins.target, ins.mnemonic)

                if ins.target in nr_rst:
                    add_indirect(pc, f"RST 0x{ins.target:02X} (inline jump table)")
                    # CRITICAL: Do NOT fall through! Inline 16-bit LE pointer table follows.
                    break
                enqueue(next_pc + rst_skip.get(ins.target, 0), is_block_start=True)
                break

            if ins.flow == "cond_ret":
                enqueue(next_pc, is_block_start=True)
                break

            if ins.flow == "ret":
                break

            if ins.flow == "indirect_jump":
                add_indirect(pc, ins.mnemonic)
                break

            if ins.flow == "halt":
                # Keep HALT as block terminator; NMI wakes up at 0x0066 or returns to next_pc.
                enqueue(next_pc, is_block_start=True)
                break

            break

    # Ensure a block boundary also exists right after the 1-instruction Z80 EI delay slot,
    # regardless of CFG traversal order, so tight `EI; NOP; ...; DI` polling windows service IRQs.
    for pc, ins in res.instructions.items():
        if ins.op in DISPATCH_AFTER_OPS:
            slot_pc = pc + ins.size
            slot_ins = res.instructions.get(slot_pc)
            if slot_ins is not None and slot_ins.flow == "fallthrough":
                res.block_starts.add(slot_pc + slot_ins.size)

    # Build ordered basic blocks split on every decoded block_start
    valid_starts = sorted(a for a in res.block_starts if a in res.instructions)
    res.block_starts = set(valid_starts)
    covered: Set[int] = set()

    for start in valid_starts:
        block_instrs: List[Instr] = []
        pc = start
        while pc in res.instructions:
            if pc != start and pc in res.block_starts:
                break
            ins = res.instructions[pc]
            block_instrs.append(ins)
            for b in range(pc, min(rom_size, pc + ins.size)):
                covered.add(b)
            if ins.flow != "fallthrough":
                break
            pc += ins.size
        res.blocks.append((start, block_instrs))

    res.covered_bytes = len(covered)
    res.indirect_sites.sort()
    res.external_targets.sort()
    res.illegal_sites.sort()
    return res
