"""Control-flow analyzer for Signetics 2650 arcade ROMs."""

from __future__ import annotations

from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, Iterable, List, Set, Tuple

from .analyze import load_addr_file, save_extra_entries
from .s2650_dec import AMSK, S2650Instr, decode_s2650


@dataclass
class S2650AnalysisResult:
    rom_size: int
    rom_ranges: Tuple[Tuple[int, int], ...]
    instructions: Dict[int, S2650Instr] = field(default_factory=dict)
    blocks: Dict[int, List[S2650Instr]] = field(default_factory=dict)
    entry_points: Set[int] = field(default_factory=set)
    indirect_sites: List[S2650Instr] = field(default_factory=list)
    illegal_sites: List[S2650Instr] = field(default_factory=list)
    external_targets: Set[int] = field(default_factory=set)
    covered_bytes: int = 0
    total_rom_bytes: int = 0


def _in_ranges(addr: int, ranges: Tuple[Tuple[int, int], ...]) -> bool:
    return any(lo <= addr < hi for lo, hi in ranges)


def analyze_s2650(
    rom: bytes,
    *,
    rom_ranges: Tuple[Tuple[int, int], ...] | None = None,
    extra_entries: Iterable[int] | None = None,
    initial_seeds: Iterable[int] = (0x0000,),
) -> S2650AnalysisResult:
    if rom_ranges is None:
        ranges: Tuple[Tuple[int, int], ...] = ((0x0000, min(len(rom), 0x8000)),)
    else:
        ranges = rom_ranges

    total_rom_bytes = sum(hi - lo for lo, hi in ranges)
    res = S2650AnalysisResult(
        rom_size=len(rom),
        rom_ranges=ranges,
        total_rom_bytes=total_rom_bytes,
    )

    worklist: List[int] = []
    block_starts: Set[int] = set()

    def add_entry(addr: int) -> None:
        a = addr & AMSK
        if _in_ranges(a, ranges):
            block_starts.add(a)
            res.entry_points.add(a)
            if a not in res.instructions:
                worklist.append(a)
        else:
            res.external_targets.add(a)

    for s in initial_seeds:
        add_entry(s)
    if extra_entries:
        for e in extra_entries:
            add_entry(e)

    visited_starts: Set[int] = set()
    while worklist:
        pc = worklist.pop() & AMSK
        if pc in visited_starts or not _in_ranges(pc, ranges):
            continue
        visited_starts.add(pc)

        while _in_ranges(pc, ranges) and pc not in res.instructions:
            ins = decode_s2650(rom, pc)
            res.instructions[pc] = ins

            if ins.flow == "illegal":
                res.illegal_sites.append(ins)
                break

            if ins.flow == "halt":
                # IRQ resumes at halt_pc + 1 (wrapped in 8 KB page)
                add_entry(ins.next_pc)
                break

            if ins.flow == "ret":
                break

            if ins.flow == "cond_ret":
                block_starts.add(ins.next_pc)
                pc = ins.next_pc
                continue

            if ins.mnemonic in ("CPSU", "LPSU"):
                block_starts.add(ins.next_pc)
                pc = ins.next_pc
                continue

            if ins.flow == "jump":
                assert ins.target is not None
                add_entry(ins.target)
                break

            if ins.flow == "cond_jump":
                assert ins.target is not None
                add_entry(ins.target)
                block_starts.add(ins.next_pc)
                pc = ins.next_pc
                continue

            if ins.flow == "call":
                assert ins.target is not None
                add_entry(ins.target)
                block_starts.add(ins.next_pc)
                pc = ins.next_pc
                continue

            if ins.flow == "cond_call":
                assert ins.target is not None
                add_entry(ins.target)
                block_starts.add(ins.next_pc)
                pc = ins.next_pc
                continue

            if ins.flow == "ind_jump":
                res.indirect_sites.append(ins)
                is_uncond = ins.opcode in (0x1B, 0x1F, 0x9B, 0x9F)
                if is_uncond:
                    break
                block_starts.add(ins.next_pc)
                pc = ins.next_pc
                continue

            if ins.flow == "ind_call":
                res.indirect_sites.append(ins)
                block_starts.add(ins.next_pc)
                pc = ins.next_pc
                continue

            # seq
            pc = ins.next_pc

    # Build basic blocks cleanly splitting at any block start
    covered_bytes = 0
    for addr in sorted(res.instructions.keys()):
        ins = res.instructions[addr]
        covered_bytes += ins.size
    res.covered_bytes = covered_bytes

    all_starts = sorted(a for a in block_starts if a in res.instructions)
    for start in all_starts:
        blk: List[S2650Instr] = []
        cur = start
        while cur in res.instructions:
            if blk and cur in block_starts:
                break
            ins = res.instructions[cur]
            blk.append(ins)
            if ins.flow in ("jump", "ret", "halt", "illegal"):
                break
            if ins.flow == "ind_jump" and ins.opcode in (0x1B, 0x1F, 0x9B, 0x9F):
                break
            if ins.flow in ("cond_jump", "cond_call", "call", "ind_call", "ind_jump", "cond_ret"):
                break
            if ins.mnemonic in ("CPSU", "LPSU"):
                break
            cur = ins.next_pc
        if blk:
            res.blocks[start] = blk

    return res


def merge_missing_into_extra_s2650(
    missing_path: Path,
    extra_path: Path,
    rom_ranges: Tuple[Tuple[int, int], ...],
    *,
    clear_missing: bool = True,
) -> Tuple[int, List[int]]:
    """Merge logged missing S2650 targets from `missing_path` into `extra_path`."""
    if not missing_path.exists():
        return 0, []
    existing = dict(load_addr_file(extra_path)) if extra_path.exists() else {}
    added: List[int] = []
    for addr, comment in load_addr_file(missing_path):
        a = addr & AMSK
        if _in_ranges(a, rom_ranges) and a not in existing:
            existing[a] = comment or "discovered"
            added.append(a)
    if added:
        save_extra_entries(extra_path, existing)
    if clear_missing and missing_path.exists():
        missing_path.unlink()
    return len(added), sorted(added)
