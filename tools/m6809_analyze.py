"""Bank-aware recursive-descent CFG analyzer for Motorola MC6809 ROMs."""

from __future__ import annotations

import re
from collections import deque
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, Iterable, List, Optional, Set, Tuple

from .m6809_dec import M6809Instr, decode_m6809

_ADDR24_RE = re.compile(r"^\s*(?:0x|\$)?([0-9A-Fa-f]{1,6})\b(?:\s*#(.*))?$")


def make_key(pc: int, bank: int, bank_start: int, bank_end: int) -> int:
    pc &= 0xFFFF
    if bank_start <= pc < bank_end:
        return ((bank & 0xFF) << 16) | pc
    return pc


def split_key(key: int) -> Tuple[int, int]:
    return (key >> 16) & 0xFF, key & 0xFFFF


def fmt_key(key: int) -> str:
    if key > 0xFFFF:
        return f"0x{key:06X}"
    return f"0x{key:04X}"


def load_addr_file_24(path: str | Path) -> List[Tuple[int, str]]:
    p = Path(path)
    if not p.exists():
        return []
    out: List[Tuple[int, str]] = []
    for raw_line in p.read_text(encoding="utf-8", errors="replace").splitlines():
        line = raw_line.strip()
        if not line or line.startswith("#") or line.startswith(";"):
            continue
        m = _ADDR24_RE.match(line)
        if not m:
            continue
        out.append((int(m.group(1), 16), (m.group(2) or "").strip()))
    return out


def save_extra_entries_24(path: str | Path, entries: Dict[int, str]) -> None:
    p = Path(path)
    p.parent.mkdir(parents=True, exist_ok=True)
    lines = [
        "# Extra MC6809 entry addresses discovered at runtime (24-bit bank:pc when banked).",
        "# Format: 0xXXXX or 0xBBXXXX  # optional comment",
        "# Updated automatically from the missing-jumps log during rebuilds.",
        "",
    ]
    for key in sorted(entries):
        comment = entries[key].strip()
        ks = fmt_key(key)
        lines.append(f"{ks}  # {comment}" if comment else ks)
    p.write_text("\n".join(lines) + "\n", encoding="utf-8")


def merge_missing_into_extra_24(
    missing_path: str | Path,
    extra_path: str | Path,
    rom_img: "M6809RomImage",
    clear_missing: bool = True,
) -> Tuple[int, List[int]]:
    existing: Dict[int, str] = {}
    for key, comment in load_addr_file_24(extra_path):
        if rom_img.is_rom_key(key):
            existing[key] = comment

    missing = load_addr_file_24(missing_path)
    if not missing:
        if not Path(extra_path).exists():
            save_extra_entries_24(extra_path, existing)
        return 0, []

    added: List[int] = []
    skipped: List[int] = []
    for key, comment in missing:
        if not rom_img.is_rom_key(key):
            skipped.append(key)
            continue
        if key not in existing:
            existing[key] = comment
            added.append(key)

    if added or not Path(extra_path).exists():
        save_extra_entries_24(extra_path, existing)
    if clear_missing and Path(missing_path).exists():
        Path(missing_path).write_text("", encoding="utf-8")
    if skipped:
        print("[WARN] Out-of-ROM 6809 addresses ignored: " + ", ".join(fmt_key(k) for k in skipped))
    return len(added), added


class M6809RomImage:
    """64 KB MC6809 address space with optional switchable ROM bank window."""

    def __init__(
        self,
        fixed_regions: List[Tuple[int, bytes]],
        bank_start: int = 0,
        bank_end: int = 0,
        banks: Optional[Dict[int, bytes]] = None,
        mmu_pages: Optional[Dict[int, bytes]] = None,
        mmu_default_windows: Optional[Dict[int, int]] = None,
    ) -> None:
        self.fixed_regions = list(fixed_regions)
        self.bank_start = bank_start & 0xFFFF
        self.bank_end = bank_end & 0xFFFF
        self.banks: Dict[int, bytes] = dict(banks) if banks else {}
        self.mmu_pages: Optional[Dict[int, bytes]] = dict(mmu_pages) if mmu_pages is not None else None
        self.mmu_default_windows: Dict[int, int] = dict(mmu_default_windows) if mmu_default_windows else {}
        self._fixed_buf = bytearray(0x10000)
        self._fixed_mask = bytearray(0x10000)
        for base, data in self.fixed_regions:
            end = min(0x10000, base + len(data))
            if base < end:
                n = end - base
                self._fixed_buf[base:end] = data[:n]
                self._fixed_mask[base:end] = b"\x01" * n

    @property
    def is_mmu(self) -> bool:
        return self.mmu_pages is not None

    def is_banked_addr(self, pc: int) -> bool:
        pc &= 0xFFFF
        if self.is_mmu:
            return True
        return self.bank_start <= pc < self.bank_end

    def is_rom_addr(self, pc: int, bank: int = 0) -> bool:
        pc &= 0xFFFF
        if self.is_mmu:
            assert self.mmu_pages is not None
            pdata = self.mmu_pages.get(bank)
            return pdata is not None and (pc & 0x1FFF) < len(pdata)
        if self.is_banked_addr(pc):
            bdata = self.banks.get(bank)
            return bdata is not None and (pc - self.bank_start) < len(bdata)
        return self._fixed_mask[pc] != 0

    def is_rom_key(self, key: int) -> bool:
        bank, pc = split_key(key)
        if self.is_mmu:
            return self.is_rom_addr(pc, bank)
        if self.is_banked_addr(pc):
            return self.is_rom_addr(pc, bank)
        return bank == 0 and self._fixed_mask[pc] != 0

    def read8(self, pc: int, bank: int = 0) -> int:
        pc &= 0xFFFF
        if self.is_mmu:
            assert self.mmu_pages is not None
            pdata = self.mmu_pages.get(bank)
            if pdata is not None:
                off = pc & 0x1FFF
                if off < len(pdata):
                    return pdata[off]
            return 0xFF
        if self.is_banked_addr(pc):
            bdata = self.banks.get(bank)
            if bdata is not None:
                off = pc - self.bank_start
                if off < len(bdata):
                    return bdata[off]
            return 0xFF
        return self._fixed_buf[pc]

    def read16(self, pc: int, bank: int = 0) -> int:
        return (self.read8(pc, bank) << 8) | self.read8((pc + 1) & 0xFFFF, bank)

    @property
    def total_rom_bytes(self) -> int:
        if self.is_mmu:
            assert self.mmu_pages is not None
            return sum(len(p) for p in self.mmu_pages.values())
        fixed_bytes = sum(self._fixed_mask)
        bank_bytes = sum(len(b) for b in self.banks.values())
        return fixed_bytes + bank_bytes


@dataclass
class M6809AnalysisResult:
    rom_img: M6809RomImage
    seeds: List[int]
    instructions: Dict[int, M6809Instr] = field(default_factory=dict)  # keyed by 24-bit key
    block_starts: Set[int] = field(default_factory=set)
    blocks: List[Tuple[int, List[M6809Instr]]] = field(default_factory=list)
    indirect_sites: List[Tuple[int, str]] = field(default_factory=list)
    external_targets: List[Tuple[int, int, str]] = field(default_factory=list)
    illegal_sites: List[Tuple[int, str]] = field(default_factory=list)
    covered_bytes: int = 0
    total_rom_bytes: int = 0
    bank_start: int = 0
    bank_end: int = 0
    bank_write_addr: Optional[int] = None


def _detect_static_bank(recent_instrs: List[M6809Instr], bank_write_addr: Optional[int]) -> Optional[int]:
    """Scan recent instructions for `LDA/LDB #n; STA/STB bank_write_addr`, `CLR bank_write_addr`, or Konami `SETLN #n`."""
    store_reg: Optional[str] = None
    for ins in reversed(recent_instrs[-12:]):
        if store_reg is None:
            if ins.op == "SETLN":
                if ins.mode == "imm8" and ins.imm is not None:
                    return ins.imm
                return None
            if bank_write_addr is not None and ins.mode == "ext" and ins.imm == bank_write_addr:
                if ins.op == "CLR":
                    return 0
                if ins.op in ("STA", "STB", "ST"):
                    store_reg = ins.reg or (ins.op[2:] if len(ins.op) > 2 else None)
                    continue
            if ins.op in ("BSR", "LBSR", "JSR"):
                return None
        else:
            if ins.op in ("LDA", "LDB", "LD") and (ins.reg == store_reg or (len(ins.op) > 2 and ins.op[2:] == store_reg)):
                if ins.mode == "imm8" and ins.imm is not None:
                    return ins.imm
                return None
            if ins.op in ("CLR", "INC", "DEC", "ADD", "SUB", "AND", "OR", "EOR", "TFR", "EXG") and (
                ins.reg == store_reg or ins.op in ("TFR", "EXG")
            ):
                return None
    return None


def _detect_c117_static_bank(recent_instrs: List[M6809Instr], win: int) -> Optional[int]:
    """Scan recent instructions for `LDD #val; STD $E000 + win*0x200` on Namco CUS117 MMU."""
    reg_addr = 0xE000 + (win & 7) * 0x200
    found_store = False
    for ins in reversed(recent_instrs[-12:]):
        if not found_store:
            if ins.mode == "ext" and ins.imm == reg_addr and ins.op in ("STD", "ST") and ins.reg == "D":
                found_store = True
                continue
            if ins.op in ("BSR", "LBSR", "JSR"):
                return None
        else:
            if ins.op in ("LDD", "LD") and ins.reg == "D":
                if ins.mode == "imm16" and ins.imm is not None and ins.imm >= 0x200:
                    val = ins.imm
                    return (((val - 0x200) >> 6) & 7) * 8 + (val & 7)
                return None
            if ins.op in ("CLR", "INC", "DEC", "ADD", "ADDD", "SUB", "SUBD", "AND", "OR", "EOR", "TFR", "EXG") and (
                ins.reg in ("D", "A", "B") or ins.op in ("TFR", "EXG")
            ):
                return None
    return None


def analyze_m6809(
    rom_img: M6809RomImage,
    extra_entries: Optional[Iterable[int]] = None,
    initial_seeds: Optional[Iterable[int]] = None,
    bank_write_addr: Optional[int] = None,
    bank_shift: int = 0,
    bank_mask: int = 0xFF,
    include_vectors: bool = True,
    decoder=decode_m6809,
) -> M6809AnalysisResult:
    """Recursive-descent CFG discovery for MC6809 with optional bank switching."""
    seeds_set: Set[int] = set()

    # Standard MC6809 hardware & software vectors
    if include_vectors:
        if rom_img.is_mmu:
            page7 = rom_img.mmu_default_windows.get(7)
            if page7 is not None:
                for vec_addr in (0xFFFE, 0xFFF8, 0xFFF6, 0xFFFC, 0xFFFA, 0xFFF4, 0xFFF2):
                    if rom_img.is_rom_addr(vec_addr, page7) and rom_img.is_rom_addr((vec_addr + 1) & 0xFFFF, page7):
                        tgt = rom_img.read16(vec_addr, page7)
                        if tgt != 0xFFFF and tgt != 0x0000 and (tgt >> 13) == 7:
                            seeds_set.add(((page7 & 0xFF) << 16) | tgt)
        else:
            for vec_addr in (0xFFFE, 0xFFF8, 0xFFF6, 0xFFFC, 0xFFFA, 0xFFF4, 0xFFF2):
                if rom_img.is_rom_addr(vec_addr) and rom_img.is_rom_addr((vec_addr + 1) & 0xFFFF):
                    tgt = rom_img.read16(vec_addr)
                    if tgt != 0xFFFF and tgt != 0x0000 and rom_img.is_rom_addr(tgt, 0) and not rom_img.is_banked_addr(tgt):
                        seeds_set.add(tgt)

    if initial_seeds is not None:
        for k in initial_seeds:
            if rom_img.is_rom_key(k):
                seeds_set.add(k)
    if extra_entries is not None:
        for k in extra_entries:
            if rom_img.is_rom_key(k):
                seeds_set.add(k)

    seeds = sorted(seeds_set)
    res = M6809AnalysisResult(
        rom_img=rom_img,
        seeds=seeds,
        total_rom_bytes=rom_img.total_rom_bytes,
        bank_start=rom_img.bank_start,
        bank_end=rom_img.bank_end,
        bank_write_addr=bank_write_addr,
    )

    work: deque[int] = deque(seeds)
    visited: Set[int] = set()
    res.block_starts.update(seeds)
    seen_ind: Set[Tuple[int, str]] = set()
    seen_ext: Set[Tuple[int, int, str]] = set()

    def enqueue(key: int) -> None:
        if rom_img.is_rom_key(key):
            res.block_starts.add(key)
            if key not in visited:
                work.append(key)

    def resolve_target_key(cur_bank: int, cur_pc: int, tgt_pc: int, recent: List[M6809Instr]) -> Optional[int]:
        if rom_img.is_mmu:
            tgt_win = (tgt_pc >> 13) & 7
            cur_win = (cur_pc >> 13) & 7
            if tgt_win == cur_win:
                k = ((cur_bank & 0xFF) << 16) | (tgt_pc & 0xFFFF)
                return k if rom_img.is_rom_key(k) else None
            sb = _detect_c117_static_bank(recent[:-1], tgt_win)
            if sb is not None:
                k = ((sb & 0xFF) << 16) | (tgt_pc & 0xFFFF)
                return k if rom_img.is_rom_key(k) else None
            dw = rom_img.mmu_default_windows.get(tgt_win)
            if dw is not None:
                k = ((dw & 0xFF) << 16) | (tgt_pc & 0xFFFF)
                return k if rom_img.is_rom_key(k) else None
            return None
        if rom_img.is_banked_addr(tgt_pc):
            if rom_img.is_banked_addr(cur_pc):
                k = make_key(tgt_pc, cur_bank, rom_img.bank_start, rom_img.bank_end)
                return k if rom_img.is_rom_key(k) else None
            if bank_write_addr is not None or any(pi.op == "SETLN" for pi in recent[:-1]):
                sb = _detect_static_bank(recent[:-1], bank_write_addr)
                if sb is not None:
                    sb = (sb >> bank_shift) & bank_mask
                    k = make_key(tgt_pc, sb, rom_img.bank_start, rom_img.bank_end)
                    return k if rom_img.is_rom_key(k) else None
            return None
        return tgt_pc if rom_img.is_rom_addr(tgt_pc, 0) else None

    while work:
        key = work.popleft()
        if key in visited or not rom_img.is_rom_key(key):
            continue
        cur_bank, cur_pc = split_key(key)
        recent: List[M6809Instr] = []

        while key not in visited and rom_img.is_rom_key(key):
            visited.add(key)
            cur_bank, cur_pc = split_key(key)

            def _r8(addr: int, _b: int = cur_bank) -> int:
                return rom_img.read8(addr, _b)

            ins = decoder(_r8, cur_pc)
            # Ensure instruction does not cross out of ROM or bank/window boundary
            if rom_img.is_mmu:
                if any(
                    ((cur_pc >> 13) != (((cur_pc + off) & 0xFFFF) >> 13))
                    or not rom_img.is_rom_addr((cur_pc + off) & 0xFFFF, cur_bank)
                    for off in range(ins.size)
                ):
                    break
            elif any(
                (rom_img.is_banked_addr(cur_pc) != rom_img.is_banked_addr((cur_pc + off) & 0xFFFF))
                or not rom_img.is_rom_addr((cur_pc + off) & 0xFFFF, cur_bank)
                for off in range(ins.size)
            ):
                break

            res.instructions[key] = ins
            recent.append(ins)
            next_pc = (cur_pc + ins.size) & 0xFFFF
            if rom_img.is_mmu:
                next_key = ((cur_bank & 0xFF) << 16) | next_pc
                if (next_pc >> 13) != (cur_pc >> 13):
                    break
            else:
                next_key = make_key(next_pc, cur_bank, rom_img.bank_start, rom_img.bank_end)

            fl = ins.flow
            if fl == "illegal":
                res.illegal_sites.append((key, ins.mnemonic))
                break

            if fl == "jump":
                assert ins.target is not None
                tk = resolve_target_key(cur_bank, cur_pc, ins.target, recent)
                if tk is not None:
                    enqueue(tk)
                elif not rom_img.is_banked_addr(ins.target):
                    ek = (key, ins.target, ins.op)
                    if ek not in seen_ext:
                        seen_ext.add(ek)
                        res.external_targets.append(ek)
                break

            if fl == "cond_jump":
                assert ins.target is not None
                tk = resolve_target_key(cur_bank, cur_pc, ins.target, recent)
                if tk is not None:
                    enqueue(tk)
                elif not rom_img.is_banked_addr(ins.target):
                    ek = (key, ins.target, ins.op)
                    if ek not in seen_ext:
                        seen_ext.add(ek)
                        res.external_targets.append(ek)
                enqueue(next_key)
                break

            if fl == "call":
                assert ins.target is not None
                tk = resolve_target_key(cur_bank, cur_pc, ins.target, recent)
                if tk is not None:
                    enqueue(tk)
                elif not rom_img.is_banked_addr(ins.target):
                    ek = (key, ins.target, ins.op)
                    if ek not in seen_ext:
                        seen_ext.add(ek)
                        res.external_targets.append(ek)
                enqueue(next_key)
                break

            if fl in ("ind_jump", "ind_call"):
                ik = (key, ins.mnemonic)
                if ik not in seen_ind:
                    seen_ind.add(ik)
                    res.indirect_sites.append(ik)
                if fl == "ind_call":
                    enqueue(next_key)
                break

            if fl in ("ret", "sync", "cwai", "swi"):
                if fl in ("sync", "cwai", "swi"):
                    enqueue(next_key)
                break

            # Fallthrough: split block after ANDCC (may unmask IRQ/FIRQ) or banked SETLN
            if ins.op == "ANDCC" or (ins.op == "SETLN" and rom_img.is_banked_addr(cur_pc)):
                enqueue(next_key)
                break

            if (
                bank_write_addr is not None
                and ins.op == "ST"
                and ins.mode == "ext"
                and ins.imm == bank_write_addr
            ):
                # Keep decoding fixed ROM; bank switches only affect bank window
                pass

            key = next_key

    # Build ordered basic blocks
    covered_set: Set[Tuple[int, int]] = set()
    for key, ins in res.instructions.items():
        b, p = split_key(key)
        for off in range(ins.size):
            bp = (p + off) & 0xFFFF
            rb = b if rom_img.is_banked_addr(bp) else 0
            covered_set.add((rb, bp))
    res.covered_bytes = len(covered_set)

    sorted_starts = sorted(k for k in res.block_starts if k in res.instructions)
    start_set = set(sorted_starts)
    for sk in sorted_starts:
        blk: List[M6809Instr] = []
        ck = sk
        while ck in res.instructions:
            ins = res.instructions[ck]
            blk.append(ins)
            if ins.flow != "fallthrough" or ins.op == "ANDCC" or (ins.op == "SETLN" and rom_img.is_banked_addr(split_key(ck)[1])):
                break
            cb, cp = split_key(ck)
            np = (cp + ins.size) & 0xFFFF
            if rom_img.is_mmu:
                if (np >> 13) != (cp >> 13):
                    break
                nk = ((cb & 0xFF) << 16) | np
            else:
                nk = make_key(np, cb, rom_img.bank_start, rom_img.bank_end)
            if nk in start_set:
                break
            ck = nk
        if blk:
            res.blocks.append((sk, blk))

    return res
