"""Recursive-descent CFG analyzer for Motorola M6803 ROM images."""

from __future__ import annotations

from collections import deque
from dataclasses import dataclass, field
from typing import Dict, Iterable, List, Set, Tuple

from .m6803_dec import M6803Instr, decode_m6803


@dataclass
class M6803AnalysisResult:
    rom: bytes
    code_start: int
    code_end: int
    seeds: List[int]
    instructions: Dict[int, M6803Instr]
    blocks: List[Tuple[int, List[M6803Instr]]]
    covered_bytes: int
    total_rom_bytes: int
    indirect_sites: List[Tuple[int, str]] = field(default_factory=list)
    external_targets: Set[int] = field(default_factory=set)
    illegal_sites: List[Tuple[int, str]] = field(default_factory=list)


def analyze_m6803(
    rom64k: bytes,
    code_start: int = 0xE000,
    code_end: int = 0x10000,
    extra_entries: Iterable[int] = (),
    hd63701: bool = False,
) -> M6803AnalysisResult:
    if len(rom64k) != 0x10000:
        raise ValueError(f"Expected 64 KB flat ROM image for M6803, got {len(rom64k)} bytes")

    vec_end = code_end - 16
    def _in_code(addr: int) -> bool:
        return code_start <= addr < vec_end

    seed_set: Set[int] = set()
    vec_addrs = (0xFFF0, 0xFFF2, 0xFFF4, 0xFFF6, 0xFFF8, 0xFFFA, 0xFFFC, 0xFFFE) if hd63701 else (0xFFF8, 0xFFFA, 0xFFFC, 0xFFFE)
    for vaddr in vec_addrs:
        vec = (rom64k[vaddr] << 8) | rom64k[vaddr + 1]
        if _in_code(vec):
            seed_set.add(vec)
    for addr in extra_entries:
        if _in_code(addr):
            seed_set.add(addr)

    seeds = sorted(seed_set)
    q: deque[int] = deque(seeds)
    visited: Set[int] = set()
    leaders: Set[int] = set(seeds)
    instrs: Dict[int, M6803Instr] = {}
    indirect_sites: List[Tuple[int, str]] = []
    external_targets: Set[int] = set()
    illegal_sites: List[Tuple[int, str]] = []

    while q:
        pc = q.popleft()
        if pc in visited:
            continue
        if not _in_code(pc):
            external_targets.add(pc)
            continue

        cur = pc
        while cur not in visited and _in_code(cur):
            ins = decode_m6803(rom64k, cur, hd63701=hd63701)
            visited.add(cur)
            instrs[cur] = ins

            if ins.flow == "illegal":
                illegal_sites.append((cur, ins.mnemonic))
                break

            nxt = (cur + ins.size) & 0xFFFF

            if ins.flow == "next":
                # Split after CLI / WAI / SLP so interrupts are checked cleanly at block boundary.
                if ins.op in (0x0E, 0x3E) or (hd63701 and ins.op == 0x1A):
                    leaders.add(nxt)
                    q.append(nxt)
                    break
                cur = nxt
            elif ins.flow == "branch":
                assert ins.target is not None
                if _in_code(ins.target):
                    leaders.add(ins.target)
                    q.append(ins.target)
                else:
                    external_targets.add(ins.target)
                leaders.add(nxt)
                q.append(nxt)
                break
            elif ins.flow == "jump":
                assert ins.target is not None
                if _in_code(ins.target):
                    leaders.add(ins.target)
                    q.append(ins.target)
                else:
                    external_targets.add(ins.target)
                break
            elif ins.flow == "call":
                assert ins.target is not None
                if _in_code(ins.target):
                    leaders.add(ins.target)
                    q.append(ins.target)
                else:
                    external_targets.add(ins.target)
                leaders.add(nxt)
                q.append(nxt)
                break
            elif ins.flow == "call_ind":
                if ins.op != 0x3F:  # SWI uses vector 0xFFFA already seeded
                    indirect_sites.append((cur, ins.mnemonic))
                leaders.add(nxt)
                q.append(nxt)
                break
            elif ins.flow == "jump_ind":
                indirect_sites.append((cur, ins.mnemonic))
                break
            elif ins.flow == "ret":
                break
            else:
                break

    # Partition instructions into sorted basic blocks
    valid_leaders = sorted(a for a in leaders if a in instrs)
    leader_set = set(valid_leaders)
    blocks: List[Tuple[int, List[M6803Instr]]] = []
    for start in valid_leaders:
        blk: List[M6803Instr] = []
        cur = start
        while cur in instrs:
            ins = instrs[cur]
            blk.append(ins)
            if ins.flow != "next" or ins.op in (0x0E, 0x3E) or (hd63701 and ins.op == 0x1A):
                break
            nxt = (cur + ins.size) & 0xFFFF
            if nxt in leader_set or nxt not in instrs:
                break
            cur = nxt
        blocks.append((start, blk))

    covered_mask: Set[int] = set()
    for ins in instrs.values():
        for i in range(ins.size):
            covered_mask.add(ins.pc + i)

    return M6803AnalysisResult(
        rom=rom64k,
        code_start=code_start,
        code_end=code_end,
        seeds=seeds,
        instructions=instrs,
        blocks=blocks,
        covered_bytes=len(covered_mask),
        total_rom_bytes=code_end - code_start,
        indirect_sites=sorted(indirect_sites),
        external_targets=external_targets,
        illegal_sites=sorted(illegal_sites),
    )
