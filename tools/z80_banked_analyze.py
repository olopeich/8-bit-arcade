"""Bank-aware recursive-descent CFG analyzer for Zilog Z80 ROMs.

Supports flat fixed ROM regions plus an optional switchable ROM bank window
(using 24-bit `(bank << 16) | pc` keys inside `[bank_start, bank_end)`),
matching the design of `tools/m6809_analyze.py`.
"""

from __future__ import annotations

import re
from collections import deque
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, Iterable, List, Optional, Set, Tuple

from .analyze import DISPATCH_AFTER_OPS, DISPATCH_SPLIT_OPS
from .z80_dec import Instr, decode

_ADDR24_RE = re.compile(r"^\s*(?:0x|\$)?([0-9A-Fa-f]{1,6})\b(?:\s*#(.*))?$")

_ALU_A_OPS = {"ADD", "ADC", "SUB", "SBC", "AND", "XOR", "OR", "CP"}
_MOD_A_ZERO_ARG_OPS = {
    "DAA", "CPL", "NEG", "RLCA", "RRCA", "RLA", "RRA", "RLD", "RRD",
    "LD_A_I", "LD_A_R", "EX_AF_AF",
}
_RMW_A_OPS = {
    "INC8", "DEC8",
    "RLC", "RRC", "RL", "RR", "SLA", "SRA", "SLL", "SRL",
    "RES", "SET",
}
_COPY_A_OPS = {
    "RLC_COPY", "RRC_COPY", "RL_COPY", "RR_COPY",
    "SLA_COPY", "SRA_COPY", "SLL_COPY", "SRL_COPY",
    "RES_COPY", "SET_COPY",
}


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


def load_addr_file_24_z80(path: str | Path) -> List[Tuple[int, str]]:
    """Read (24-bit key, comment) entries from a text file, ignoring blanks/comments."""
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


def save_extra_entries_24_z80(path: str | Path, entries: Dict[int, str]) -> None:
    """Write sorted extra_entries.txt (24-bit bank:pc format when banked)."""
    p = Path(path)
    p.parent.mkdir(parents=True, exist_ok=True)
    lines = [
        "# Extra Z80 entry addresses discovered at runtime (24-bit bank:pc when banked).",
        "# Format: 0xXXXX or 0xBBXXXX  # optional comment",
        "# Updated automatically from the missing-jumps log during rebuilds.",
        "",
    ]
    for key in sorted(entries):
        comment = entries[key].strip()
        ks = fmt_key(key)
        lines.append(f"{ks}  # {comment}" if comment else ks)
    p.write_text("\n".join(lines) + "\n", encoding="utf-8")


def merge_missing_into_extra_24_z80(
    missing_path: str | Path,
    extra_path: str | Path,
    rom_img: "Z80RomImage",
    clear_missing: bool = True,
) -> Tuple[int, List[int]]:
    """Merge new ROM-range 24-bit keys from `missing_path` into `extra_path`."""
    existing: Dict[int, str] = {}
    for key, comment in load_addr_file_24_z80(extra_path):
        if rom_img.is_rom_key(key):
            existing[key] = comment

    missing = load_addr_file_24_z80(missing_path)
    if not missing:
        if not Path(extra_path).exists():
            save_extra_entries_24_z80(extra_path, existing)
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
        elif not existing[key] and comment:
            existing[key] = comment

    if added or not Path(extra_path).exists():
        save_extra_entries_24_z80(extra_path, existing)
    if clear_missing and Path(missing_path).exists():
        Path(missing_path).write_text("", encoding="utf-8")
    if skipped:
        print("[WARN] Out-of-ROM Z80 addresses ignored: " + ", ".join(fmt_key(k) for k in skipped))
    return len(added), added


class Z80RomImage:
    """64 KB Z80 address space with optional switchable ROM bank window."""

    def __init__(
        self,
        fixed_regions: List[Tuple[int, bytes]],
        bank_start: int = 0,
        bank_end: int = 0,
        banks: Optional[Dict[int, bytes]] = None,
        op_fixed_regions: Optional[List[Tuple[int, bytes]]] = None,
        op_banks: Optional[Dict[int, bytes]] = None,
    ) -> None:
        self.fixed_regions = list(fixed_regions)
        self.bank_start = bank_start & 0xFFFF
        self.bank_end = bank_end & 0xFFFF
        self.banks: Dict[int, bytes] = dict(banks) if banks else {}

        self._fixed_buf = bytearray(0x10000)
        self._fixed_mask = bytearray(0x10000)
        for base, data in self.fixed_regions:
            end = min(0x10000, base + len(data))
            if base < end:
                n = end - base
                self._fixed_buf[base:end] = data[:n]
                self._fixed_mask[base:end] = b"\x01" * n

        self._fixed_view = bytes(self._fixed_buf)
        self._bank_views: Dict[int, bytes] = {}
        if self.bank_start < self.bank_end:
            win_len = self.bank_end - self.bank_start
            for bidx, bdata in self.banks.items():
                buf = bytearray(self._fixed_buf)
                n = min(win_len, len(bdata))
                if n > 0:
                    buf[self.bank_start : self.bank_start + n] = bdata[:n]
                self._bank_views[bidx] = bytes(buf)

        self._has_op_views = (op_fixed_regions is not None) or (op_banks is not None)
        self._op_fixed_view: Optional[bytes] = None
        self._op_bank_views: Dict[int, bytes] = {}
        if self._has_op_views:
            op_fixed_buf = bytearray(self._fixed_buf)
            if op_fixed_regions:
                for base, data in op_fixed_regions:
                    end = min(0x10000, base + len(data))
                    if base < end:
                        n = end - base
                        op_fixed_buf[base:end] = data[:n]
            self._op_fixed_view = bytes(op_fixed_buf)
            if self.bank_start < self.bank_end:
                win_len = self.bank_end - self.bank_start
                op_banks_map = op_banks if op_banks else {}
                for bidx, bdata in self.banks.items():
                    buf = bytearray(op_fixed_buf)
                    src = op_banks_map.get(bidx, bdata)
                    n = min(win_len, len(src))
                    if n > 0:
                        buf[self.bank_start : self.bank_start + n] = src[:n]
                    self._op_bank_views[bidx] = bytes(buf)

    def view_for_bank(self, bank: int) -> bytes:
        return self._bank_views.get(bank, self._fixed_view)

    def op_view_for_bank(self, bank: int) -> Optional[bytes]:
        if not self._has_op_views:
            return None
        return self._op_bank_views.get(bank, self._op_fixed_view)

    def is_banked_addr(self, pc: int) -> bool:
        pc &= 0xFFFF
        return self.bank_start <= pc < self.bank_end

    def is_rom_addr(self, pc: int, bank: int = 0) -> bool:
        pc &= 0xFFFF
        if self.is_banked_addr(pc):
            bdata = self.banks.get(bank)
            return bdata is not None and (pc - self.bank_start) < len(bdata)
        return self._fixed_mask[pc] != 0

    def is_rom_key(self, key: int) -> bool:
        bank, pc = split_key(key)
        if self.is_banked_addr(pc):
            return self.is_rom_addr(pc, bank)
        return bank == 0 and self._fixed_mask[pc] != 0

    def read8(self, pc: int, bank: int = 0) -> int:
        pc &= 0xFFFF
        if self.is_banked_addr(pc):
            bdata = self.banks.get(bank)
            if bdata is not None:
                off = pc - self.bank_start
                if off < len(bdata):
                    return bdata[off]
            return 0xFF
        return self._fixed_buf[pc]

    def read16_le(self, pc: int, bank: int = 0) -> int:
        lo = self.read8(pc, bank)
        hi = self.read8((pc + 1) & 0xFFFF, bank)
        return lo | (hi << 8)

    @property
    def total_rom_bytes(self) -> int:
        fixed_bytes = sum(self._fixed_mask)
        bank_bytes = sum(len(b) for b in self.banks.values())
        return fixed_bytes + bank_bytes


@dataclass
class Z80BankedAnalysisResult:
    rom_img: Z80RomImage
    seeds: List[int]
    instructions: Dict[int, Instr] = field(default_factory=dict)  # keyed by 24-bit key
    block_starts: Set[int] = field(default_factory=set)
    blocks: List[Tuple[int, List[Instr]]] = field(default_factory=list)
    indirect_sites: List[Tuple[int, str]] = field(default_factory=list)
    external_targets: List[Tuple[int, int, str]] = field(default_factory=list)
    illegal_sites: List[Tuple[int, str]] = field(default_factory=list)
    covered_bytes: int = 0
    total_rom_bytes: int = 0
    bank_start: int = 0
    bank_end: int = 0
    bank_write_port: Optional[int] = None
    bank_write_addr: Optional[int] = None


def _is_bank_write_instr(
    ins: Instr,
    bank_write_port: Optional[int],
    bank_write_addr: Optional[int],
) -> bool:
    if bank_write_port is not None and ins.op == "OUT_N_A" and ins.args == (("port8", bank_write_port),):
        return True
    if (
        bank_write_addr is not None
        and ins.op == "LD8"
        and ins.args == (("mem16", bank_write_addr), ("r", "A"))
    ):
        return True
    return False


def _modifies_a(ins: Instr) -> bool:
    op = ins.op
    a = ins.args
    if op == "LD8" and a and a[0] == ("r", "A"):
        return True
    if op in _ALU_A_OPS and op != "CP":
        return True
    if op in _MOD_A_ZERO_ARG_OPS:
        return True
    if op in ("IN_A_N", "INI", "IND", "INIR", "INDR"):
        return True
    if op == "IN_R_C" and a and a[0] == ("r", "A"):
        return True
    if op == "POP" and a and a[0] == ("rr", "AF"):
        return True
    if op in _RMW_A_OPS and a and a[-1] == ("r", "A"):
        return True
    if op in _COPY_A_OPS and len(a) >= 2 and a[-1] == ("r", "A"):
        return True
    return False


def _detect_bank_helpers(
    res: Z80BankedAnalysisResult,
    bank_write_port: Optional[int],
    bank_write_addr: Optional[int],
) -> Set[int]:
    """Find short fixed-ROM helper routines that write A to the bank register and RET."""
    helpers: Set[int] = set()
    if bank_write_port is None and bank_write_addr is None:
        return helpers

    for key in sorted(res.block_starts):
        bank, start_pc = split_key(key)
        if bank != 0 or res.rom_img.is_banked_addr(start_pc):
            continue
        pc = start_pc
        saw_bank_write = False
        a_holds_arg = True
        saved_reg: Optional[str] = None
        ok = True
        for _ in range(24):
            ins = res.instructions.get(pc)
            if ins is None:
                ok = False
                break
            if ins.flow == "ret":
                break
            if ins.flow != "fallthrough":
                ok = False
                break
            if not saw_bank_write:
                if (
                    ins.op == "LD8"
                    and len(ins.args) == 2
                    and ins.args[0][0] == "r"
                    and ins.args[1] == ("r", "A")
                    and a_holds_arg
                ):
                    saved_reg = str(ins.args[0][1])
                elif (
                    ins.op == "LD8"
                    and len(ins.args) == 2
                    and ins.args[0] == ("r", "A")
                    and saved_reg is not None
                    and ins.args[1] == ("r", saved_reg)
                ):
                    a_holds_arg = True
                elif _is_bank_write_instr(ins, bank_write_port, bank_write_addr):
                    if not a_holds_arg:
                        ok = False
                        break
                    saw_bank_write = True
                elif _modifies_a(ins):
                    if saved_reg is not None:
                        a_holds_arg = False
                    else:
                        ok = False
                        break
                elif (
                    saved_reg is not None
                    and ins.op == "LD8"
                    and len(ins.args) == 2
                    and ins.args[0] == ("r", saved_reg)
                    and ins.args[1] != ("r", "A")
                ):
                    saved_reg = None
            pc = (pc + ins.size) & 0xFFFF
        else:
            ok = False

        if ok and saw_bank_write:
            helpers.add(start_pc)

    return helpers


def _detect_static_bank_z80(
    recent_instrs: List[Instr],
    bank_write_port: Optional[int],
    bank_write_addr: Optional[int],
    bank_helpers: Set[int],
    bank_start: int = 0,
    bank_end: int = 0,
) -> Optional[int]:
    """Scan backwards in `recent_instrs` for a constant bank write before a banked target."""
    if bank_write_port is None and bank_write_addr is None and not bank_helpers:
        return None

    found_switch = False
    for ins in reversed(recent_instrs[-24:]):
        if not found_switch:
            if _is_bank_write_instr(ins, bank_write_port, bank_write_addr):
                found_switch = True
                continue
            if ins.flow == "call" and ins.target is not None and ins.target in bank_helpers:
                found_switch = True
                continue
            if (
                ins.flow in ("call", "cond_call")
                and ins.target is not None
                and bank_start <= ins.target < bank_end
            ):
                continue
            if ins.flow in ("cond_jump", "cond_ret"):
                continue
            if ins.flow in ("call", "cond_call", "jump", "rst", "ret", "indirect_jump"):
                return None
            continue

        # Already found bank switch; walk back to locate constant loaded into A.
        if ins.op == "LD8" and len(ins.args) == 2 and ins.args[0] == ("r", "A"):
            src = ins.args[1]
            if src[0] == "imm8":
                return int(src[1])
            return None
        if ins.op in ("XOR", "SUB") and ins.args == (("r", "A"),):
            return 0
        if ins.flow in ("cond_jump", "cond_ret"):
            continue
        if ins.flow in ("call", "cond_call", "jump", "rst", "ret", "indirect_jump"):
            return None
        if _modifies_a(ins):
            return None

    return None


def analyze_z80_banked(
    rom_img: Z80RomImage,
    extra_entries: Optional[Iterable[int]] = None,
    noreturn_rst: Optional[Iterable[int]] = None,
    initial_seeds: Optional[Iterable[int]] = None,
    bank_write_port: Optional[int] = None,
    bank_write_addr: Optional[int] = None,
    bank_shift: int = 0,
    bank_mask: int = 0xFF,
    noreturn_calls: Optional[Iterable[int]] = None,
) -> Z80BankedAnalysisResult:
    """Perform bank-aware recursive-descent Z80 CFG discovery."""
    nr_rst = set(noreturn_rst) if noreturn_rst is not None else set()
    nr_calls = set(noreturn_calls) if noreturn_calls is not None else set()
    seeds_set: Set[int] = set()

    base_seeds = initial_seeds if initial_seeds is not None else (0x0000, 0x0038)
    for k in base_seeds:
        if rom_img.is_rom_key(k):
            seeds_set.add(k)
    if extra_entries is not None:
        for k in extra_entries:
            if rom_img.is_rom_key(k):
                seeds_set.add(k)

    seeds = sorted(seeds_set)
    res = Z80BankedAnalysisResult(
        rom_img=rom_img,
        seeds=seeds,
        total_rom_bytes=rom_img.total_rom_bytes,
        bank_start=rom_img.bank_start,
        bank_end=rom_img.bank_end,
        bank_write_port=bank_write_port,
        bank_write_addr=bank_write_addr,
    )

    work: deque[int] = deque(seeds)
    visited_starts: Set[int] = set()
    res.block_starts.update(seeds)

    seen_indirect: Set[Tuple[int, str]] = set()
    seen_external: Set[Tuple[int, int, str]] = set()
    # Record recent instruction history at each unresolved call/jump to the bank window
    # so subsequent helper-discovery rounds can resolve them.
    pending_banked_sites: Dict[int, Tuple[int, int, int, List[Instr], str]] = {}
    # Carry short linear history across unconditional CALL -> next_pc (e.g.
    # `LD A, bank; CALL bank_helper; CALL 0x8000`) unless multiple sites merge there.
    cont_recent: Dict[int, Optional[List[Instr]]] = {}
    bank_helpers: Set[int] = set()

    def record_cont_recent(next_key: int, hist: List[Instr]) -> None:
        if next_key not in cont_recent:
            cont_recent[next_key] = list(hist[-24:])
        else:
            cont_recent[next_key] = None

    def enqueue(key: int, is_block_start: bool = True) -> None:
        if rom_img.is_rom_key(key):
            if is_block_start:
                res.block_starts.add(key)
            if key not in visited_starts:
                work.append(key)

    def add_external(src_key: int, tgt: int, mnem: str) -> None:
        ekey = (src_key, tgt, mnem)
        if ekey not in seen_external:
            seen_external.add(ekey)
            res.external_targets.append(ekey)

    def add_indirect(src_key: int, reason: str) -> None:
        ikey = (src_key, reason)
        if ikey not in seen_indirect:
            seen_indirect.add(ikey)
            res.indirect_sites.append(ikey)

    def resolve_target_key(cur_bank: int, cur_pc: int, tgt_pc: int, recent: List[Instr]) -> Optional[int]:
        if rom_img.is_banked_addr(tgt_pc):
            sb = _detect_static_bank_z80(
                recent[:-1], bank_write_port, bank_write_addr, bank_helpers,
                rom_img.bank_start, rom_img.bank_end,
            )
            if sb is not None:
                sb = (sb >> bank_shift) & bank_mask
                k = make_key(tgt_pc, sb, rom_img.bank_start, rom_img.bank_end)
                return k if rom_img.is_rom_key(k) else None
            if rom_img.is_banked_addr(cur_pc):
                k = make_key(tgt_pc, cur_bank, rom_img.bank_start, rom_img.bank_end)
                return k if rom_img.is_rom_key(k) else None
            return None
        return tgt_pc if rom_img.is_rom_addr(tgt_pc, 0) else None

    for _round in range(4):
        while work:
            start_key = work.popleft()
            if start_key in visited_starts or not rom_img.is_rom_key(start_key):
                continue
            visited_starts.add(start_key)

            cur_bank, pc = split_key(start_key)
            view = rom_img.view_for_bank(cur_bank)
            op_view = rom_img.op_view_for_bank(cur_bank)
            inherited = cont_recent.get(start_key)
            recent: List[Instr] = list(inherited) if inherited is not None else []

            while rom_img.is_rom_addr(pc, cur_bank):
                cur_key = make_key(pc, cur_bank, rom_img.bank_start, rom_img.bank_end)
                if cur_key in res.instructions:
                    res.block_starts.add(cur_key)
                    break

                ins = decode(view, pc, op_mem=op_view)
                if ins.size == 0 or ins.flow == "illegal":
                    res.illegal_sites.append((cur_key, ins.mnemonic))
                    res.instructions[cur_key] = ins
                    break

                # Guard against crossing bank_start/bank_end boundary or leaving ROM.
                pc_in_bank = rom_img.is_banked_addr(pc)
                if any(
                    (pc_in_bank != rom_img.is_banked_addr((pc + off) & 0xFFFF))
                    or not rom_img.is_rom_addr((pc + off) & 0xFFFF, cur_bank)
                    for off in range(ins.size)
                ):
                    break

                res.instructions[cur_key] = ins
                recent.append(ins)
                next_pc = (pc + ins.size) & 0xFFFF
                next_key = make_key(next_pc, cur_bank, rom_img.bank_start, rom_img.bank_end)

                fl = ins.flow
                if fl == "fallthrough":
                    if ins.op in DISPATCH_SPLIT_OPS:
                        res.block_starts.add(cur_key)
                        if rom_img.is_rom_key(next_key):
                            res.block_starts.add(next_key)
                    elif ins.op in DISPATCH_AFTER_OPS:
                        if rom_img.is_rom_key(next_key):
                            res.block_starts.add(next_key)
                    pc = next_pc
                    continue

                if fl == "jump":
                    assert ins.target is not None
                    tkey = resolve_target_key(cur_bank, pc, ins.target, recent)
                    if tkey is not None:
                        enqueue(tkey, is_block_start=True)
                    elif rom_img.is_banked_addr(ins.target):
                        pending_banked_sites[cur_key] = (cur_bank, pc, ins.target, recent[-24:], ins.mnemonic)
                    else:
                        add_external(cur_key, ins.target, ins.mnemonic)
                    break

                if fl == "cond_jump":
                    assert ins.target is not None
                    tkey = resolve_target_key(cur_bank, pc, ins.target, recent)
                    if tkey is not None:
                        enqueue(tkey, is_block_start=True)
                    elif rom_img.is_banked_addr(ins.target):
                        pending_banked_sites[cur_key] = (cur_bank, pc, ins.target, recent[-24:], ins.mnemonic)
                    else:
                        add_external(cur_key, ins.target, ins.mnemonic)
                    if rom_img.is_rom_key(next_key):
                        record_cont_recent(next_key, recent)
                        enqueue(next_key, is_block_start=True)
                    break

                if fl in ("call", "cond_call"):
                    assert ins.target is not None
                    tkey = resolve_target_key(cur_bank, pc, ins.target, recent)
                    if tkey is not None:
                        enqueue(tkey, is_block_start=True)
                    elif rom_img.is_banked_addr(ins.target):
                        pending_banked_sites[cur_key] = (cur_bank, pc, ins.target, recent[-24:], ins.mnemonic)
                    else:
                        add_external(cur_key, ins.target, ins.mnemonic)
                    if fl == "call" and ins.target in nr_calls:
                        add_indirect(cur_key, f"CALL 0x{ins.target:04X} (inline jump table)")
                        break
                    if rom_img.is_rom_key(next_key):
                        if fl in ("call", "cond_call"):
                            record_cont_recent(next_key, recent)
                        enqueue(next_key, is_block_start=True)
                    break

                if fl == "rst":
                    assert ins.target is not None
                    if rom_img.is_rom_addr(ins.target, 0):
                        enqueue(ins.target, is_block_start=True)
                    else:
                        add_external(cur_key, ins.target, ins.mnemonic)

                    if ins.target in nr_rst:
                        add_indirect(cur_key, f"RST 0x{ins.target:02X} (inline jump table)")
                        break
                    if rom_img.is_rom_key(next_key):
                        enqueue(next_key, is_block_start=True)
                    break

                if fl == "cond_ret":
                    if rom_img.is_rom_key(next_key):
                        record_cont_recent(next_key, recent)
                        enqueue(next_key, is_block_start=True)
                    break

                if fl == "ret":
                    break

                if fl == "indirect_jump":
                    add_indirect(cur_key, ins.mnemonic)
                    break

                if fl == "halt":
                    if rom_img.is_rom_key(next_key):
                        enqueue(next_key, is_block_start=True)
                    break

                break

        # Detect newly discovered bank-switch helpers and re-scan unresolved banked sites.
        new_helpers = _detect_bank_helpers(res, bank_write_port, bank_write_addr) - bank_helpers
        if not new_helpers:
            break
        bank_helpers.update(new_helpers)

        resolved_now: List[int] = []
        for site_key, (cur_bank, cur_pc, tgt_pc, hist, _mnem) in list(pending_banked_sites.items()):
            tkey = resolve_target_key(cur_bank, cur_pc, tgt_pc, hist)
            if tkey is not None:
                enqueue(tkey, is_block_start=True)
                resolved_now.append(site_key)
        for sk in resolved_now:
            pending_banked_sites.pop(sk, None)

        if not work:
            break

    # Emit any still-unresolved banked targets as external references.
    for site_key, (_cur_bank, _cur_pc, tgt_pc, _hist, mnem) in pending_banked_sites.items():
        add_external(site_key, tgt_pc, mnem)

    # Build ordered basic blocks split on every decoded block start.
    valid_starts = sorted(k for k in res.block_starts if k in res.instructions)
    res.block_starts = set(valid_starts)
    covered: Set[Tuple[int, int]] = set()

    for start_key in valid_starts:
        cur_bank, pc = split_key(start_key)
        block_instrs: List[Instr] = []
        while True:
            cur_key = make_key(pc, cur_bank, rom_img.bank_start, rom_img.bank_end)
            if cur_key not in res.instructions:
                break
            if cur_key != start_key and cur_key in res.block_starts:
                break
            ins = res.instructions[cur_key]
            block_instrs.append(ins)
            for off in range(ins.size):
                bpc = (pc + off) & 0xFFFF
                btag = cur_bank if rom_img.is_banked_addr(bpc) else -1
                covered.add((btag, bpc))
            if ins.flow != "fallthrough":
                break
            next_pc = (pc + ins.size) & 0xFFFF
            if rom_img.is_banked_addr(pc) != rom_img.is_banked_addr(next_pc):
                break
            pc = next_pc
        res.blocks.append((start_key, block_instrs))

    res.covered_bytes = len(covered)
    res.indirect_sites.sort()
    res.external_targets.sort()
    res.illegal_sites.sort()
    return res
