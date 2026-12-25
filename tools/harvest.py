"""Automatic iterative static jump-table harvester for Z80 and MC6809 ROMs.

Discovers pointer-table targets behind indirect jumps/calls using strict
zero-illegal-instruction verification, without hardcoding any game addresses.
"""

from __future__ import annotations

from typing import Dict, Iterable, List, Optional, Set, Tuple

from .analyze import analyze
from .m6809_analyze import M6809RomImage, analyze_m6809, fmt_key, make_key, split_key
from .m6809_dec import decode_m6809
from .z80_banked_analyze import (
    Z80RomImage,
    analyze_z80_banked,
    fmt_key as fmt_z80_key,
    make_key as make_z80_key,
    split_key as split_z80_key,
)
from .z80_dec import Instr as Z80Instr, decode as decode_z80


# ---------------------------------------------------------------------------
# Z80 automatic jump-table harvester
# ---------------------------------------------------------------------------

def _z80_ld16_imm(ins: Z80Instr, rr: str) -> Optional[int]:
    if ins.op == "LD16" and len(ins.args) == 2 and ins.args[0] == ("rr", rr) and ins.args[1][0] == "imm16":
        return int(ins.args[1][1])
    return None


def _z80_bound_imm(ins: Z80Instr) -> Optional[int]:
    """Extract immediate bound from `AND n` or `CP n` in Z80 instruction args."""
    if ins.op == "AND" and ins.args:
        for kind, val in ins.args:
            if kind == "imm8" and isinstance(val, int) and val < 64:
                return val + 1
    elif ins.op == "CP" and ins.args:
        for kind, val in ins.args:
            if kind == "imm8" and isinstance(val, int) and 1 <= val < 64:
                return val
    return None


def harvest_z80_entries(
    rom: bytes,
    existing_entries: Dict[int, str],
    *,
    noreturn_rst: Iterable[int] | None = None,
    opcodes: bytes | None = None,
    initial_seeds: Iterable[int] | None = None,
    rom_ranges: Tuple[Tuple[int, int], ...] | None = None,
    noreturn_calls: Iterable[int] | None = None,
    max_rounds: int = 16,
) -> Dict[int, str]:
    """Iteratively discover new Z80 jump-table entries not already in `existing_entries`.

    Returns a dict of ONLY newly discovered `{addr: comment}` entries.
    """
    rom_size = len(rom)
    def in_rom(addr: int) -> bool:
        if rom_ranges is not None:
            return any(lo <= addr < hi for lo, hi in rom_ranges)
        return 0 <= addr < rom_size

    nr_rst = set(noreturn_rst) if noreturn_rst is not None else {0x0028}
    nr_calls = set(noreturn_calls) if noreturn_calls is not None else set()
    all_entries: Dict[int, str] = {a: c for a, c in existing_entries.items() if in_rom(a)}
    discovered: Dict[int, str] = {}
    clean_cache: Dict[int, bool] = {}

    def quick_clean(addr: int) -> bool:
        if addr < 0x0040 or not in_rom(addr):
            return False
        cur = addr
        for _ in range(32):
            if not in_rom(cur):
                return False
            ins = decode_z80(rom, cur, op_mem=opcodes)
            if ins.flow == "illegal" or ins.size == 0:
                return False
            if ins.flow in ("jump", "cond_jump", "call", "cond_call") and ins.target is not None:
                if rom_ranges is not None:
                    if not in_rom(ins.target):
                        return False
                elif rom_size <= ins.target < 0x6000:
                    return False
            if ins.flow in ("ret", "jump", "cond_jump", "indirect_jump", "rst"):
                return True
            cur += ins.size
        return True

    def full_clean(addr: int, *, disallow_ext: bool = False) -> bool:
        cache_key = (addr, disallow_ext)
        if cache_key not in clean_cache:
            r = analyze(
                rom,
                extra_entries=[addr],
                noreturn_rst=nr_rst,
                opcodes=opcodes,
                initial_seeds=[addr],
                noreturn_calls=nr_calls,
            )
            ok = (len(r.illegal_sites) == 0 and len(r.instructions) > 0)
            if ok and disallow_ext and r.external_targets:
                ok = False
            clean_cache[cache_key] = ok
        return clean_cache[cache_key]

    for _ in range(max_rounds):
        res = analyze(
            rom,
            extra_entries=sorted(all_entries.keys()),
            noreturn_rst=nr_rst,
            opcodes=opcodes,
            initial_seeds=initial_seeds,
            noreturn_calls=nr_calls,
        )
        code_bytes: Set[int] = set()
        pc_to_blk: Dict[int, Tuple[List[Z80Instr], int]] = {}
        for _, blk in res.blocks:
            for idx, ins in enumerate(blk):
                pc_to_blk[ins.pc] = (blk, idx)
                for off in range(ins.size):
                    code_bytes.add(ins.pc + off)

        # Identify helper jump-table dispatchers (`ADD HL, ...; ...; JP (HL)`).
        jt_helpers: Dict[int, str] = {}
        for sk, blk in res.blocks:
            has_jp_hl = any(i.op == "JP_IND" and i.args == (("rr", "HL"),) for i in blk)
            has_add_hl = any(i.op == "ADD16" for i in blk)
            if not (has_jp_hl and has_add_hl):
                continue
            mnems = [i.mnemonic for i in blk]
            if any(m == "POP HL" for m in mnems):
                jt_helpers[sk] = "INLINE"
            else:
                add_idx = next((idx for idx, m in enumerate(mnems) if m == "ADD HL,DE"), -1)
                if add_idx >= 0 and any(m in ("LD L,A", "LD H,0x00") for m in mnems[:add_idx]):
                    jt_helpers[sk] = "DE"
                else:
                    jt_helpers[sk] = "HL"

        # Identify alias dispatchers (`POP DE/BC; JR/JP helper`).
        changed_alias = True
        while changed_alias:
            changed_alias = False
            for sk, blk in res.blocks:
                if sk in jt_helpers or not blk or len(blk) > 3:
                    continue
                last = blk[-1]
                if last.flow == "jump" and last.target in jt_helpers:
                    prefix_ok = all(
                        i.op == "POP" and i.args in ((("rr", "DE"),), (("rr", "BC"),))
                        for i in blk[:-1]
                    )
                    if prefix_ok and len(blk) >= 2:
                        jt_helpers[sk] = jt_helpers[last.target]
                        changed_alias = True

        added_round: List[int] = []

        def scan_table(
            tbl: int,
            tag: str,
            max_ent: int = 48,
            *,
            disallow_ext: bool = False,
            allow_null_slots: bool = False,
        ) -> None:
            if not in_rom(tbl):
                return
            seen: Set[int] = set()
            for i in range(max_ent):
                ea = tbl + i * 2
                if not in_rom(ea) or not in_rom(ea + 1) or ea in code_bytes or (ea + 1) in code_bytes or ea in seen or (ea + 1) in seen:
                    break
                val = rom[ea] | (rom[ea + 1] << 8)
                if val == 0x0000 and allow_null_slots:
                    if in_rom(ea + 2) and in_rom(ea + 3) and (ea + 2) not in code_bytes and (ea + 3) not in code_bytes:
                        nxt = rom[ea + 2] | (rom[ea + 3] << 8)
                        if nxt >= 0x0040 and quick_clean(nxt) and full_clean(nxt, disallow_ext=disallow_ext):
                            continue
                        if (
                            nxt == 0x0000
                            and in_rom(ea + 4)
                            and in_rom(ea + 5)
                            and (ea + 4) not in code_bytes
                            and (ea + 5) not in code_bytes
                        ):
                            nxt2 = rom[ea + 4] | (rom[ea + 5] << 8)
                            if nxt2 >= 0x0040 and quick_clean(nxt2) and full_clean(nxt2, disallow_ext=disallow_ext):
                                continue
                    break
                if val < 0x0040 or not in_rom(val):
                    break
                if not quick_clean(val) or not full_clean(val, disallow_ext=disallow_ext):
                    break
                seen.add(val)
                if val not in all_entries:
                    all_entries[val] = tag
                    discovered[val] = tag
                    added_round.append(val)

        strict_ext = rom_size >= 0xC000
        has_jp_hl = any(desc == "JP (HL)" for _, desc in res.indirect_sites)
        has_jp_ix = any(desc == "JP (IX)" for _, desc in res.indirect_sites)
        has_jp_iy = any(desc == "JP (IY)" for _, desc in res.indirect_sites)

        # RST targets whose entry block performs ADD16 (indexed table helpers like Psychic 5 sound)
        rst_add_helpers: Set[int] = set()
        for sk, blk in res.blocks:
            if sk in (0x08, 0x10, 0x18, 0x20, 0x28, 0x30) and any(i.op == "ADD16" for i in blk):
                rst_add_helpers.add(sk)

        # Detect cooperative task-spawn RST 0x18 (block pushes registers + has JP (HL) scheduler)
        rst18_task_spawn = (
            has_jp_hl
            and 0x0018 not in nr_rst
            and any(sk == 0x0018 and sum(1 for i in blk if i.op == "PUSH") >= 3 for sk, blk in res.blocks)
        )

        sorted_pcs = sorted(res.instructions.keys())
        pc_pos = {pc: pos for pos, pc in enumerate(sorted_pcs)}
        # 1) Non-returning inline RST tables & 2) direct indexed JP (HL)
        for src_pc, _ in res.indirect_sites:
            ins = res.instructions.get(src_pc)
            if ins is None or src_pc not in pc_to_blk:
                continue
            blk, idx = pc_to_blk[src_pc]

            if ins.flow == "rst" and ins.target in nr_rst:
                if ins.target in jt_helpers and jt_helpers[ins.target] != "INLINE":
                    continue
                tbl = src_pc + ins.size
                max_ent = 48
                for pi in blk[max(0, idx - 8):idx]:
                    bnd = _z80_bound_imm(pi)
                    if bnd is not None:
                        max_ent = min(max_ent, bnd)
                scan_table(tbl, f"auto RST 0x{ins.target:02X} table at 0x{tbl:04X}", max_ent=max_ent, disallow_ext=strict_ext)

            elif ins.op == "JP_IND" and ins.args == (("rr", "HL"),):
                tbl: Optional[int] = None
                has_add = False
                max_ent = 48
                # Walk backwards across the block; if the block starts right after an RST
                # block split (e.g. `LD HL, tbl; RST 0x08; RST 0x18; JP (HL)`), also inspect
                # a short window of preceding instructions in linear PC order.
                window = blk[max(0, idx - 16):idx]
                if not window and src_pc in pc_pos:
                    pidx = pc_pos[src_pc]
                    cand = [res.instructions[sorted_pcs[j]] for j in range(max(0, pidx - 8), pidx)]
                    # Only cross contiguous instructions (no wide gap)
                    window = []
                    cur_end = src_pc
                    for pi in reversed(cand):
                        if cur_end - (pi.pc + pi.size) > 0:
                            break
                        window.append(pi)
                        cur_end = pi.pc
                    window.reverse()
                for pi in window:
                    v = _z80_ld16_imm(pi, "HL")
                    if v is not None:
                        tbl = v
                    elif pi.op == "ADD16" or (pi.flow == "rst" and pi.target in rst_add_helpers):
                        has_add = True
                    else:
                        bnd = _z80_bound_imm(pi)
                        if bnd is not None:
                            max_ent = min(max_ent, bnd)
                if tbl is not None and has_add:
                    scan_table(tbl, f"auto JP (HL) table 0x{tbl:04X} via 0x{src_pc:04X}", max_ent=max_ent, disallow_ext=True)

        # 3) Calls/jumps/RSTs to helper jump-table dispatchers
        if jt_helpers:
            for pc, ins in sorted(res.instructions.items()):
                if ins.flow not in ("call", "jump", "rst") or ins.target not in jt_helpers:
                    continue
                if pc not in pc_to_blk:
                    continue
                mode = jt_helpers[ins.target]
                if mode == "INLINE":
                    tbl = pc + ins.size
                    scan_table(
                        tbl,
                        f"auto inline CALL 0x{ins.target:04X} table at 0x{tbl:04X}",
                        max_ent=96,
                        disallow_ext=strict_ext,
                        allow_null_slots=True,
                    )
                else:
                    blk, idx = pc_to_blk[pc]
                    tbl = None
                    for pi in reversed(blk[max(0, idx - 10):idx]):
                        v = _z80_ld16_imm(pi, mode)
                        if v is not None:
                            tbl = v
                            break
                    if tbl is not None:
                        scan_table(
                            tbl,
                            f"auto {mode} table 0x{tbl:04X} via helper 0x{ins.target:04X} at 0x{pc:04X}",
                            disallow_ext=strict_ext,
                        )

        # 4) Synthetic return addresses (`LD HL,imm16; PUSH HL`) and stackless `LD IX/IY,imm16`
        for _, blk in res.blocks:
            for i, ins in enumerate(blk):
                if ins.op == "PUSH" and ins.args == (("rr", "HL"),) and i > 0:
                    tgt = _z80_ld16_imm(blk[i - 1], "HL")
                    if tgt is not None and 0x0040 <= tgt < rom_size and tgt not in all_entries:
                        if quick_clean(tgt) and full_clean(tgt, disallow_ext=True):
                            all_entries[tgt] = f"auto PUSH HL return addr via 0x{ins.pc:04X}"
                            discovered[tgt] = all_entries[tgt]
                            added_round.append(tgt)
                if has_jp_ix:
                    tgt = _z80_ld16_imm(ins, "IX")
                    if tgt is not None and 0x0040 <= tgt < rom_size and tgt not in all_entries:
                        if quick_clean(tgt) and full_clean(tgt, disallow_ext=True):
                            all_entries[tgt] = f"auto LD IX target via 0x{ins.pc:04X}"
                            discovered[tgt] = all_entries[tgt]
                            added_round.append(tgt)
                if rst18_task_spawn and ins.flow == "rst" and ins.target == 0x18:
                    for pi in reversed(blk[max(0, i - 4):i]):
                        tgt = _z80_ld16_imm(pi, "BC")
                        if tgt is not None:
                            if 0x0040 <= tgt < rom_size and tgt not in all_entries:
                                if quick_clean(tgt) and full_clean(tgt, disallow_ext=True):
                                    all_entries[tgt] = f"auto RST 0x18 task entry via 0x{ins.pc:04X}"
                                    discovered[tgt] = all_entries[tgt]
                                    added_round.append(tgt)
                            break
                if has_jp_iy:
                    tgt = _z80_ld16_imm(ins, "IY")
                    if tgt is not None and 0x0040 <= tgt < rom_size and tgt not in all_entries:
                        if quick_clean(tgt) and full_clean(tgt, disallow_ext=True):
                            all_entries[tgt] = f"auto LD IY target via 0x{ins.pc:04X}"
                            discovered[tgt] = all_entries[tgt]
                            added_round.append(tgt)

        if not added_round:
            break

    # Final safety verification: ensure combined graph has 0 illegal instructions
    if discovered:
        check = analyze(
            rom,
            extra_entries=sorted(all_entries.keys()),
            noreturn_rst=nr_rst,
            opcodes=opcodes,
            initial_seeds=initial_seeds,
        )
        if check.illegal_sites:
            for addr in list(discovered.keys()):
                del all_entries[addr]
                r = analyze(
                    rom,
                    extra_entries=sorted(all_entries.keys()),
                    noreturn_rst=nr_rst,
                    opcodes=opcodes,
                    initial_seeds=initial_seeds,
                )
                if not r.illegal_sites:
                    del discovered[addr]
                    break
                all_entries[addr] = discovered[addr]

    return discovered


# ---------------------------------------------------------------------------
# Motorola MC6809 automatic jump-table harvester
# ---------------------------------------------------------------------------

def _looks_ascii_word(hi: int, lo: int) -> bool:
    return (0x41 <= hi <= 0x7A) and (0x41 <= lo <= 0x7A)


def harvest_m6809_entries(
    rom_img: M6809RomImage,
    existing_entries: Dict[int, str],
    *,
    initial_seeds: Iterable[int] | None = None,
    bank_write_addr: Optional[int] = None,
    bank_shift: int = 0,
    bank_mask: int = 0xFF,
    max_rounds: int = 16,
) -> Dict[int, str]:
    """Iteratively discover new MC6809 jump-table entries not already in `existing_entries`.

    Returns a dict of ONLY newly discovered `{key24: comment}` entries.
    """
    all_entries: Dict[int, str] = {k: c for k, c in existing_entries.items() if rom_img.is_rom_key(k)}
    discovered: Dict[int, str] = {}
    clean_cache: Dict[int, bool] = {}

    def quick_clean(k: int) -> bool:
        b, p = split_key(k)
        if p < 0x4000 or p >= 0xFFF0 or not rom_img.is_rom_key(k):
            return False
        cur = p
        for _ in range(32):
            if not rom_img.is_rom_addr(cur, b):
                return False
            ins = decode_m6809(lambda a, _b=b: rom_img.read8(a, _b), cur)
            if ins.flow == "illegal" or ins.size == 0:
                return False
            if ins.flow in ("ret", "jump", "ind_jump", "cond_jump", "sync", "cwai", "swi"):
                return True
            cur = (cur + ins.size) & 0xFFFF
        return True

    def full_clean(tk: int) -> bool:
        if tk not in clean_cache:
            r = analyze_m6809(
                rom_img,
                extra_entries=[tk],
                initial_seeds=[tk],
                bank_write_addr=bank_write_addr,
                bank_shift=bank_shift,
                bank_mask=bank_mask,
                include_vectors=False,
            )
            clean_cache[tk] = (len(r.illegal_sites) == 0 and len(r.instructions) > 0)
        return clean_cache[tk]

    def _is_ascii_run_at(ea: int, eb: int) -> bool:
        for step in (0, 2, 4):
            a = (ea + step) & 0xFFFF
            a1 = (a + 1) & 0xFFFF
            if not (rom_img.is_rom_addr(a, eb) and rom_img.is_rom_addr(a1, eb)):
                return False
            if not _looks_ascii_word(rom_img.read8(a, eb), rom_img.read8(a1, eb)):
                return False
        return True

    def scan_table(
        tbl_addr: int,
        tbl_bank: int,
        tgt_bank: Optional[int],
        code_bytes: Set[Tuple[int, int]],
        max_entries: int = 64,
        require_fixed_only: bool = False,
    ) -> List[int]:
        found: List[int] = []
        seen_tgts: Set[int] = set()
        for i in range(max_entries):
            ea = (tbl_addr + i * 2) & 0xFFFF
            ea1 = (ea + 1) & 0xFFFF
            eb = tbl_bank if rom_img.is_banked_addr(ea) else 0
            if (eb, ea) in code_bytes or (eb, ea1) in code_bytes:
                break
            if ea in seen_tgts or ea1 in seen_tgts:
                break
            if not rom_img.is_rom_addr(ea, eb) or not rom_img.is_rom_addr(ea1, eb):
                break
            if _is_ascii_run_at(ea, eb):
                break
            val = (rom_img.read8(ea, eb) << 8) | rom_img.read8(ea1, eb)
            if val < 0x4000 or val >= 0xFFF0:
                break
            if rom_img.is_banked_addr(val):
                if require_fixed_only or tgt_bank is None:
                    break
                tk = make_key(val, tgt_bank, rom_img.bank_start, rom_img.bank_end)
            else:
                if not rom_img.is_rom_addr(val, 0):
                    break
                tk = val
            if not quick_clean(tk) or not full_clean(tk):
                break
            seen_tgts.add(val)
            found.append(tk)
        return found

    for _ in range(max_rounds):
        res = analyze_m6809(
            rom_img,
            extra_entries=sorted(all_entries.keys()),
            initial_seeds=initial_seeds,
            bank_write_addr=bank_write_addr,
            bank_shift=bank_shift,
            bank_mask=bank_mask,
        )
        if not res.illegal_sites:
            for k_known in res.instructions:
                clean_cache[k_known] = True
        key_to_blk: Dict[int, Tuple[List[Tuple[int, int, object]], int]] = {}
        code_bytes: Set[Tuple[int, int]] = set()
        for sk, blk in res.blocks:
            b, p = split_key(sk)
            pcs = []
            cur = p
            for ins in blk:
                k = make_key(cur, b, rom_img.bank_start, rom_img.bank_end)
                pcs.append((k, cur, ins))
                for off in range(ins.size):
                    bp = (cur + off) & 0xFFFF
                    code_bytes.add((b if rom_img.is_banked_addr(bp) else 0, bp))
                cur = (cur + ins.size) & 0xFFFF
            for idx, (k, _, _) in enumerate(pcs):
                key_to_blk[k] = (pcs, idx)

        added_round = 0
        for k, _ in sorted(res.indirect_sites):
            if k not in key_to_blk:
                continue
            cur_bank, cur_pc = split_key(k)
            pcs, idx = key_to_blk[k]
            ins = pcs[idx][2]
            if not ins.idx:
                continue
            idx_reg = ins.idx["reg"]
            kind = ins.idx["kind"]
            indirect = ins.idx["indirect"]

            tbl_addr: Optional[int] = None
            tbl_bank = cur_bank if rom_img.is_banked_addr(cur_pc) else 0
            tgt_bank: Optional[int] = cur_bank if rom_img.is_banked_addr(cur_pc) else None
            reg_vals: Dict[str, int] = {}
            ind_loads = 0
            for _, _, pi in pcs[max(0, idx - 12):idx]:
                if pi.op in ("LDA", "LDB", "LDD", "LDX", "LDY", "LDU") and pi.mode in ("imm8", "imm16"):
                    reg_vals[pi.op[2:]] = pi.imm
                    if pi.op == f"LD{idx_reg}":
                        tbl_addr = pi.imm
                        ind_loads = 0
                elif (
                    pi.op == f"LD{idx_reg}"
                    and pi.mode == "idx"
                    and pi.idx
                    and pi.idx["reg"] == idx_reg
                    and pi.idx["kind"] in ("acc_a", "acc_b")
                    and not pi.idx["indirect"]
                ):
                    ind_loads += 1
                elif (
                    bank_write_addr is not None
                    and pi.op in ("STA", "STB")
                    and pi.mode == "ext"
                    and pi.imm == bank_write_addr
                ):
                    rn = pi.op[2:]
                    if rn in reg_vals:
                        v = (reg_vals[rn] >> bank_shift) & bank_mask
                        tgt_bank = v if v in rom_img.banks else None
                        tbl_bank = tgt_bank if tgt_bank is not None else tbl_bank
                elif (
                    bank_write_addr is not None
                    and pi.op == "CLR"
                    and pi.mode == "ext"
                    and pi.imm == bank_write_addr
                ):
                    tgt_bank = 0
                    tbl_bank = 0

            if tbl_addr is None:
                continue

            # Resolve banked tables whose bank was set earlier via unique-bank probe
            # (only accept if UNIQUELY 1 bank yields >= 2 clean fixed-ROM pointers).
            effective_tbl_bank = tbl_bank
            fixed_only_probe = False
            if rom_img.is_banked_addr(tbl_addr) and tgt_bank is None:
                matching_banks: List[int] = []
                for b in sorted(rom_img.banks.keys()):
                    cand = scan_table(
                        tbl_addr, b, None, code_bytes, max_entries=64, require_fixed_only=True
                    )
                    if len(cand) >= 2:
                        matching_banks.append(b)
                if len(matching_banks) == 1:
                    effective_tbl_bank = matching_banks[0]
                    fixed_only_probe = True
                else:
                    continue

            # Pattern 1: 1-level JMP/JSR [A/B, reg]
            if kind in ("acc_a", "acc_b") and indirect and ind_loads == 0:
                tag = (
                    f"auto bank{effective_tbl_bank} table 0x{tbl_addr:04X} via {fmt_key(k)}"
                    if fixed_only_probe
                    else f"auto table 0x{tbl_addr:04X} via {fmt_key(k)}"
                )
                for tk in scan_table(
                    tbl_addr,
                    effective_tbl_bank,
                    None if fixed_only_probe else tgt_bank,
                    code_bytes,
                    require_fixed_only=fixed_only_probe,
                ):
                    if tk not in all_entries:
                        all_entries[tk] = tag
                        discovered[tk] = tag
                        added_round += 1

            # Pattern 2: 1-level LD reg #tbl; LD reg A/B,reg; [bank switch]; JMP/JSR ,reg
            elif kind == "zero" and not indirect and ind_loads == 1:
                tag = f"auto table 0x{tbl_addr:04X} via {fmt_key(k)}"
                for tk in scan_table(tbl_addr, effective_tbl_bank, tgt_bank, code_bytes):
                    if tk not in all_entries:
                        all_entries[tk] = tag
                        discovered[tk] = tag
                        added_round += 1

            # Pattern 3: 2-level nested tables LD reg #outer; LD reg A/B,reg; JMP/JSR [A/B, reg]
            elif kind in ("acc_a", "acc_b") and indirect and ind_loads == 1:
                if rom_img.is_banked_addr(tbl_addr):
                    continue
                subs: List[int] = []
                seen_subs: Set[int] = set()
                for i in range(32):
                    ea = (tbl_addr + i * 2) & 0xFFFF
                    if (0, ea) in code_bytes or ea in seen_subs or not rom_img.is_rom_addr(ea, 0):
                        break
                    sub = rom_img.read16(ea, 0)
                    if sub <= tbl_addr or sub >= 0xFFF0 or not rom_img.is_rom_addr(sub, 0):
                        break
                    seen_subs.add(sub)
                    subs.append(sub)
                for sub in subs:
                    tag = f"auto 2-level table 0x{tbl_addr:04X}->0x{sub:04X} via {fmt_key(k)}"
                    for tk in scan_table(sub, 0, tgt_bank, code_bytes, max_entries=16):
                        if tk not in all_entries:
                            all_entries[tk] = tag
                            discovered[tk] = tag
                            added_round += 1

        if added_round == 0:
            break

    # Final safety verification: ensure combined graph has 0 illegal instructions
    if discovered:
        check = analyze_m6809(
            rom_img,
            extra_entries=sorted(all_entries.keys()),
            initial_seeds=initial_seeds,
            bank_write_addr=bank_write_addr,
            bank_shift=bank_shift,
            bank_mask=bank_mask,
        )
        if check.illegal_sites:
            for tk in list(discovered.keys()):
                del all_entries[tk]
                r = analyze_m6809(
                    rom_img,
                    extra_entries=sorted(all_entries.keys()),
                    initial_seeds=initial_seeds,
                    bank_write_addr=bank_write_addr,
                    bank_shift=bank_shift,
                    bank_mask=bank_mask,
                )
                if not r.illegal_sites:
                    del discovered[tk]
                    break
                all_entries[tk] = discovered[tk]

    return discovered


# ---------------------------------------------------------------------------
# Bank-aware Z80 automatic jump-table harvester (24-bit bank:pc keys)
# ---------------------------------------------------------------------------

def harvest_z80_banked_entries(
    rom_img: Z80RomImage,
    existing_entries: Dict[int, str],
    *,
    noreturn_rst: Iterable[int] | None = None,
    initial_seeds: Iterable[int] | None = None,
    bank_write_port: Optional[int] = None,
    bank_write_addr: Optional[int] = None,
    bank_shift: int = 0,
    bank_mask: int = 0xFF,
    max_rounds: int = 16,
) -> Dict[int, str]:
    """Iteratively discover new banked Z80 jump-table entries (24-bit keys).

    Returns a dict of ONLY newly discovered `{key: comment}` entries.
    """
    nr_rst = set(noreturn_rst) if noreturn_rst is not None else set()
    all_entries: Dict[int, str] = {k: c for k, c in existing_entries.items() if rom_img.is_rom_key(k)}
    discovered: Dict[int, str] = {}
    clean_cache: Dict[Tuple[int, bool], bool] = {}

    def resolve_ptr(val: int, cur_bank: int) -> Optional[int]:
        if val < 0x0040:
            return None
        if rom_img.is_banked_addr(val):
            k = make_z80_key(val, cur_bank, rom_img.bank_start, rom_img.bank_end)
            return k if rom_img.is_rom_key(k) else None
        return val if rom_img.is_rom_addr(val, 0) else None

    def quick_clean(key: int) -> bool:
        bank, cur = split_z80_key(key)
        if cur < 0x0040 or not rom_img.is_rom_key(key):
            return False
        view = rom_img.view_for_bank(bank)
        cur_in_bank = rom_img.is_banked_addr(cur)
        for _ in range(32):
            if not rom_img.is_rom_addr(cur, bank):
                return False
            if rom_img.is_banked_addr(cur) != cur_in_bank:
                return True
            ins = decode_z80(view, cur)
            if ins.flow == "illegal" or ins.size == 0:
                return False
            if any(
                (cur_in_bank != rom_img.is_banked_addr((cur + off) & 0xFFFF))
                or not rom_img.is_rom_addr((cur + off) & 0xFFFF, bank)
                for off in range(ins.size)
            ):
                return False
            if ins.flow in ("ret", "jump", "cond_jump", "indirect_jump", "rst"):
                return True
            cur = (cur + ins.size) & 0xFFFF
        return True

    def full_clean(key: int, *, disallow_ext: bool = False) -> bool:
        ck = (key, disallow_ext)
        if ck not in clean_cache:
            r = analyze_z80_banked(
                rom_img,
                extra_entries=[key],
                noreturn_rst=nr_rst,
                initial_seeds=[key],
                bank_write_port=bank_write_port,
                bank_write_addr=bank_write_addr,
                bank_shift=bank_shift,
                bank_mask=bank_mask,
            )
            ok = (len(r.illegal_sites) == 0 and len(r.instructions) > 0)
            if ok and disallow_ext and r.external_targets:
                ok = False
            clean_cache[ck] = ok
        return clean_cache[ck]

    for _ in range(max_rounds):
        res = analyze_z80_banked(
            rom_img,
            extra_entries=sorted(all_entries.keys()),
            noreturn_rst=nr_rst,
            initial_seeds=initial_seeds,
            bank_write_port=bank_write_port,
            bank_write_addr=bank_write_addr,
            bank_shift=bank_shift,
            bank_mask=bank_mask,
        )
        code_keys: Set[int] = set()
        key_to_blk: Dict[int, Tuple[List[Z80Instr], int]] = {}
        for sk, blk in res.blocks:
            cur_bank, _ = split_z80_key(sk)
            for idx, ins in enumerate(blk):
                ik = make_z80_key(ins.pc, cur_bank, rom_img.bank_start, rom_img.bank_end)
                key_to_blk[ik] = (blk, idx)
                for off in range(ins.size):
                    bpc = (ins.pc + off) & 0xFFFF
                    code_keys.add(make_z80_key(bpc, cur_bank, rom_img.bank_start, rom_img.bank_end))

        # Identify helper jump-table dispatchers (`ADD HL, ...; ...; JP (HL)`).
        jt_helpers: Dict[int, str] = {}
        for sk, blk in res.blocks:
            has_jp_hl = any(i.op == "JP_IND" and i.args == (("rr", "HL"),) for i in blk)
            has_add_hl = any(i.op == "ADD16" for i in blk)
            if not (has_jp_hl and has_add_hl):
                continue
            mnems = [i.mnemonic for i in blk]
            if any(m == "POP HL" for m in mnems):
                jt_helpers[sk] = "INLINE"
            else:
                add_idx = next((idx for idx, m in enumerate(mnems) if m == "ADD HL,DE"), -1)
                if add_idx >= 0 and any(m in ("LD L,A", "LD H,0x00") for m in mnems[:add_idx]):
                    jt_helpers[sk] = "DE"
                else:
                    jt_helpers[sk] = "HL"

        # Identify alias dispatchers (`POP DE/BC; JR/JP helper`).
        changed_alias = True
        while changed_alias:
            changed_alias = False
            for sk, blk in res.blocks:
                if sk in jt_helpers or not blk or len(blk) > 3:
                    continue
                cur_bank, _ = split_z80_key(sk)
                last = blk[-1]
                if last.flow == "jump" and last.target is not None:
                    tkey = make_z80_key(last.target, cur_bank, rom_img.bank_start, rom_img.bank_end)
                    if tkey in jt_helpers:
                        prefix_ok = all(
                            i.op == "POP" and i.args in ((("rr", "DE"),), (("rr", "BC"),))
                            for i in blk[:-1]
                        )
                        if prefix_ok and len(blk) >= 2:
                            jt_helpers[sk] = jt_helpers[tkey]
                            changed_alias = True

        added_round = 0

        def scan_table(
            tbl_pc: int,
            tbl_bank: int,
            tgt_bank: int,
            tag: str,
            max_ent: int = 48,
            *,
            disallow_ext: bool = False,
        ) -> None:
            nonlocal added_round
            tbl_in_bank = rom_img.is_banked_addr(tbl_pc)
            if not rom_img.is_rom_addr(tbl_pc, tbl_bank):
                return
            seen_tbl: Set[int] = set()
            for i in range(max_ent):
                ea = (tbl_pc + i * 2) & 0xFFFF
                ea1 = (ea + 1) & 0xFFFF
                if rom_img.is_banked_addr(ea) != tbl_in_bank or rom_img.is_banked_addr(ea1) != tbl_in_bank:
                    break
                if not rom_img.is_rom_addr(ea, tbl_bank) or not rom_img.is_rom_addr(ea1, tbl_bank):
                    break
                k0 = make_z80_key(ea, tbl_bank, rom_img.bank_start, rom_img.bank_end)
                k1 = make_z80_key(ea1, tbl_bank, rom_img.bank_start, rom_img.bank_end)
                if k0 in code_keys or k1 in code_keys:
                    break
                val = rom_img.read16_le(ea, tbl_bank)
                tkey = resolve_ptr(val, tgt_bank)
                if tkey is None or tkey in seen_tbl:
                    break
                if not quick_clean(tkey) or not full_clean(tkey, disallow_ext=disallow_ext):
                    break
                seen_tbl.add(tkey)
                if tkey not in all_entries:
                    all_entries[tkey] = tag
                    discovered[tkey] = tag
                    added_round += 1

        rst_add_helpers: Set[int] = set()
        for sk, blk in res.blocks:
            b, spc = split_z80_key(sk)
            if b == 0 and spc in (0x08, 0x10, 0x18, 0x20, 0x28, 0x30) and any(i.op == "ADD16" for i in blk):
                rst_add_helpers.add(spc)

        sorted_keys = sorted(res.instructions.keys())
        key_pos = {k: pos for pos, k in enumerate(sorted_keys)}

        # 1) Non-returning inline RST tables & 2) direct indexed JP (HL)
        for src_key, _ in res.indirect_sites:
            ins = res.instructions.get(src_key)
            if ins is None or src_key not in key_to_blk:
                continue
            cur_bank, _ = split_z80_key(src_key)
            blk, idx = key_to_blk[src_key]

            if ins.flow == "rst" and ins.target in nr_rst:
                if ins.target in jt_helpers and jt_helpers[ins.target] != "INLINE":
                    continue
                tbl = (ins.pc + ins.size) & 0xFFFF
                max_ent = 48
                for pi in blk[max(0, idx - 8):idx]:
                    bnd = _z80_bound_imm(pi)
                    if bnd is not None:
                        max_ent = min(max_ent, bnd)
                scan_table(
                    tbl,
                    cur_bank,
                    cur_bank,
                    f"auto RST 0x{ins.target:02X} table at {fmt_z80_key(make_z80_key(tbl, cur_bank, rom_img.bank_start, rom_img.bank_end))}",
                    max_ent=max_ent,
                    disallow_ext=True,
                )

            elif ins.op == "JP_IND" and ins.args == (("rr", "HL"),):
                tbl_opt: Optional[int] = None
                has_add = False
                max_ent = 48
                window = blk[max(0, idx - 16):idx]
                if not window and src_key in key_pos:
                    pidx = key_pos[src_key]
                    cand_keys = [sorted_keys[j] for j in range(max(0, pidx - 8), pidx)]
                    window = []
                    cur_end = ins.pc
                    for ck in reversed(cand_keys):
                        cb, _ = split_z80_key(ck)
                        if cb != cur_bank:
                            break
                        pi = res.instructions[ck]
                        if cur_end - (pi.pc + pi.size) != 0:
                            break
                        window.append(pi)
                        cur_end = pi.pc
                    window.reverse()
                for pi in window:
                    v = _z80_ld16_imm(pi, "HL")
                    if v is not None:
                        tbl_opt = v
                    elif pi.op == "ADD16" or (pi.flow == "rst" and pi.target in rst_add_helpers):
                        has_add = True
                    else:
                        bnd = _z80_bound_imm(pi)
                        if bnd is not None:
                            max_ent = min(max_ent, bnd)
                if tbl_opt is not None and has_add:
                    scan_table(
                        tbl_opt,
                        cur_bank,
                        cur_bank,
                        f"auto JP (HL) table 0x{tbl_opt:04X} via {fmt_z80_key(src_key)}",
                        max_ent=max_ent,
                        disallow_ext=True,
                    )

        # 3) Calls/jumps/RSTs to helper jump-table dispatchers
        if jt_helpers:
            for k, ins in sorted(res.instructions.items()):
                if ins.flow not in ("call", "jump", "rst") or ins.target is None:
                    continue
                if k not in key_to_blk:
                    continue
                cur_bank, _ = split_z80_key(k)
                tkey = make_z80_key(ins.target, cur_bank, rom_img.bank_start, rom_img.bank_end)
                if tkey not in jt_helpers:
                    # Fallback to fixed-ROM helper when called from a bank
                    if ins.target in jt_helpers:
                        tkey = ins.target
                    else:
                        continue
                mode = jt_helpers[tkey]
                if mode == "INLINE":
                    tbl = (ins.pc + ins.size) & 0xFFFF
                    scan_table(
                        tbl,
                        cur_bank,
                        cur_bank,
                        f"auto inline CALL 0x{ins.target:04X} table at {fmt_z80_key(make_z80_key(tbl, cur_bank, rom_img.bank_start, rom_img.bank_end))}",
                        disallow_ext=True,
                    )
                else:
                    blk, idx = key_to_blk[k]
                    tbl_opt = None
                    for pi in reversed(blk[max(0, idx - 10):idx]):
                        v = _z80_ld16_imm(pi, mode)
                        if v is not None:
                            tbl_opt = v
                            break
                    if tbl_opt is not None:
                        scan_table(
                            tbl_opt,
                            cur_bank,
                            cur_bank,
                            f"auto {mode} table 0x{tbl_opt:04X} via helper 0x{ins.target:04X} at {fmt_z80_key(k)}",
                            disallow_ext=True,
                        )

        if added_round == 0:
            break

    # Final safety verification: ensure combined graph has 0 illegal instructions
    if discovered:
        check = analyze_z80_banked(
            rom_img,
            extra_entries=sorted(all_entries.keys()),
            noreturn_rst=nr_rst,
            initial_seeds=initial_seeds,
            bank_write_port=bank_write_port,
            bank_write_addr=bank_write_addr,
            bank_shift=bank_shift,
            bank_mask=bank_mask,
        )
        if check.illegal_sites:
            for tk in list(discovered.keys()):
                del all_entries[tk]
                r = analyze_z80_banked(
                    rom_img,
                    extra_entries=sorted(all_entries.keys()),
                    noreturn_rst=nr_rst,
                    initial_seeds=initial_seeds,
                    bank_write_port=bank_write_port,
                    bank_write_addr=bank_write_addr,
                    bank_shift=bank_shift,
                    bank_mask=bank_mask,
                )
                if not r.illegal_sites:
                    del discovered[tk]
                    break
                all_entries[tk] = discovered[tk]

    return discovered
