"""Recursive-descent CFG analyzer for MOS 6502 / Ricoh RP2A03 ROMs."""

from __future__ import annotations

from collections import deque
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, Iterable, List, Set, Tuple

from .analyze import load_addr_file, save_extra_entries
from .m6502_dec import M6502Instr, decode_m6502

_BLOCK_SPLIT_AFTER = {"CLI", "SEI", "PLP", "RTI", "JSR", "BRK"}


@dataclass
class M6502AnalysisResult:
    rom_base: int
    rom_end: int
    seeds: List[int] = field(default_factory=list)
    instructions: Dict[int, M6502Instr] = field(default_factory=dict)
    block_starts: Set[int] = field(default_factory=set)
    blocks: Dict[int, List[M6502Instr]] = field(default_factory=dict)
    indirect_sites: List[Tuple[int, str]] = field(default_factory=list)
    external_targets: Set[int] = field(default_factory=set)
    illegal_sites: List[Tuple[int, int]] = field(default_factory=list)
    covered_bytes: int = 0
    total_rom_bytes: int = 0


def merge_missing_into_extra_range(
    missing_path: str | Path,
    extra_path: str | Path,
    rom_base: int,
    rom_end: int,
    clear_missing: bool = True,
) -> Tuple[int, List[int]]:
    existing: Dict[int, str] = {}
    for addr, comment in load_addr_file(extra_path):
        if rom_base <= addr < rom_end:
            existing[addr] = comment

    missing = load_addr_file(missing_path)
    if not missing:
        if not Path(extra_path).exists():
            save_extra_entries(extra_path, existing)
        return 0, []

    added: List[int] = []
    skipped: List[int] = []
    for addr, comment in missing:
        if not (rom_base <= addr < rom_end):
            skipped.append(addr)
            continue
        if addr not in existing:
            existing[addr] = comment
            added.append(addr)

    if added or not Path(extra_path).exists():
        save_extra_entries(extra_path, existing)
    if clear_missing and Path(missing_path).exists():
        Path(missing_path).write_text("", encoding="utf-8")
    if skipped:
        print("[WARN] Out-of-ROM 6502 addresses ignored: " + ", ".join(f"0x{a:04X}" for a in skipped))
    return len(added), added


def analyze_m6502(
    rom_bytes: bytes,
    *,
    rom_base: int = 0x8000,
    extra_entries: Iterable[int] = (),
    noreturn_calls: Iterable[int] = (),
    include_vectors: bool = True,
) -> M6502AnalysisResult:
    rom_base &= 0xFFFF
    rom_end = min(0x10000, rom_base + len(rom_bytes))
    mem = bytearray(0x10000)
    mem[rom_base:rom_end] = rom_bytes[: rom_end - rom_base]
    mem_b = bytes(mem)

    def in_rom(addr: int) -> bool:
        return rom_base <= addr < rom_end

    noreturn = {a & 0xFFFF for a in noreturn_calls}

    seed_set: Set[int] = set()
    # Hardware vectors: NMI ($FFFA), RESET ($FFFC), IRQ/BRK ($FFFE)
    if include_vectors:
        for vec in (0xFFFA, 0xFFFC, 0xFFFE):
            if vec + 1 < rom_end and vec >= rom_base:
                addr = mem_b[vec] | (mem_b[vec + 1] << 8)
                if in_rom(addr):
                    seed_set.add(addr)

    for e in extra_entries:
        ea = e & 0xFFFF
        if in_rom(ea):
            seed_set.add(ea)

    seeds = sorted(seed_set)
    res = M6502AnalysisResult(
        rom_base=rom_base,
        rom_end=rom_end,
        seeds=seeds,
        total_rom_bytes=(rom_end - rom_base),
    )

    block_starts: Set[int] = set(seeds)
    visited: Set[int] = set()
    work: deque[int] = deque(seeds)

    while work:
        pc = work.popleft()
        prev_ins: M6502Instr | None = None
        while in_rom(pc) and pc not in visited:
            visited.add(pc)
            ins = decode_m6502(mem_b, pc)
            res.instructions[pc] = ins

            if ins.flow == "illegal":
                res.illegal_sites.append((pc, ins.opcode))
                break

            if ins.flow == "ind_jump":
                res.indirect_sites.append((pc, f"JMP (${ins.operand:04X})"))
                break

            if ins.flow == "ret" or ins.flow == "brk":
                break

            if ins.flow == "jump":
                assert ins.target is not None
                if in_rom(ins.target):
                    block_starts.add(ins.target)
                    if ins.target not in visited:
                        work.append(ins.target)
                else:
                    res.external_targets.add(ins.target)
                break

            next_pc = (pc + ins.size) & 0xFFFF

            if ins.flow == "cond_jump":
                assert ins.target is not None
                if in_rom(ins.target):
                    block_starts.add(ins.target)
                    if ins.target not in visited:
                        work.append(ins.target)
                else:
                    res.external_targets.add(ins.target)
                always_taken = False
                if prev_ins is not None:
                    if (
                        ins.mnemonic == "BNE"
                        and prev_ins.mnemonic in ("LDA", "LDX", "LDY")
                        and prev_ins.mode == "imm"
                        and prev_ins.operand not in (None, 0)
                    ):
                        always_taken = True
                    elif (
                        ins.mnemonic == "BEQ"
                        and prev_ins.mnemonic in ("LDA", "LDX", "LDY")
                        and prev_ins.mode == "imm"
                        and prev_ins.operand == 0
                    ):
                        always_taken = True
                    elif ins.mnemonic == "BCC" and prev_ins.mnemonic == "CLC":
                        always_taken = True
                    elif ins.mnemonic == "BCS" and prev_ins.mnemonic == "SEC":
                        always_taken = True
                    elif ins.mnemonic == "BVC" and prev_ins.mnemonic == "CLV":
                        always_taken = True
                if always_taken:
                    break
                if in_rom(next_pc):
                    block_starts.add(next_pc)
                pc = next_pc
                prev_ins = ins
                continue

            if ins.flow == "call":
                assert ins.target is not None
                if in_rom(ins.target):
                    block_starts.add(ins.target)
                    if ins.target not in visited:
                        work.append(ins.target)
                else:
                    res.external_targets.add(ins.target)
                if ins.target in noreturn:
                    # Inline pointer table follows (e.g. SMB JumpEngine)
                    break
                if in_rom(next_pc):
                    block_starts.add(next_pc)
                pc = next_pc
                prev_ins = ins
                continue

            if ins.mnemonic in _BLOCK_SPLIT_AFTER:
                if in_rom(next_pc):
                    block_starts.add(next_pc)

            pc = next_pc
            prev_ins = ins

    res.block_starts = {a for a in block_starts if a in res.instructions}

    covered = bytearray(rom_end - rom_base)
    for start in sorted(res.block_starts):
        blk: List[M6502Instr] = []
        pc = start
        while pc in res.instructions:
            ins = res.instructions[pc]
            blk.append(ins)
            for i in range(ins.size):
                idx = pc + i - rom_base
                if 0 <= idx < len(covered):
                    covered[idx] = 1
            if ins.flow in ("jump", "cond_jump", "call", "ret", "ind_jump", "brk", "illegal"):
                break
            if ins.mnemonic in _BLOCK_SPLIT_AFTER:
                break
            next_pc = (pc + ins.size) & 0xFFFF
            if next_pc in res.block_starts:
                break
            pc = next_pc
        res.blocks[start] = blk

    res.covered_bytes = sum(covered)
    return res
