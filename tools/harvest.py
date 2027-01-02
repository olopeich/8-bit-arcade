"""Automatic iterative static jump-table harvester for Z80 and MC6809 ROMs.

Discovers pointer-table targets behind indirect jumps/calls using strict
zero-illegal-instruction verification, without hardcoding any game addresses.
"""

from __future__ import annotations

from collections import deque
from typing import Dict, Iterable, List, Optional, Set, Tuple

from .analyze import analyze
from .m6502_analyze import analyze_m6502
from .m6502_dec import M6502Instr, decode_m6502
from .m6809_analyze import M6809RomImage, analyze_m6809, fmt_key, make_key, split_key
from .m6809_dec import decode_m6809
from .s2650_analyze import analyze_s2650
from .s2650_dec import AMSK as S2650_AMSK, PAGE as S2650_PAGE, PMSK as S2650_PMSK, decode_s2650
from .z80_banked_analyze import (
    Z80RomImage,
    _detect_bank_helpers,
    _is_bank_write_instr,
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
    rst_skip_bytes: Dict[int, int] | None = None,
    max_rounds: int = 24,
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
    rst_skip = dict(rst_skip_bytes) if rst_skip_bytes else {}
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
                rst_skip_bytes=rst_skip,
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
            rst_skip_bytes=rst_skip,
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
            has_ret = any(i.flow in ("ret", "cond_ret") for i in blk)
            if any(m in ("POP HL", "EX (SP),HL") for m in mnems) and not has_ret:
                jt_helpers[sk] = "INLINE"
            else:
                add_idx = next((idx for idx, m in enumerate(mnems) if m == "ADD HL,DE"), -1)
                if add_idx >= 0 and any(m in ("LD L,A", "LD H,0x00") for m in mnems[:add_idx]):
                    jt_helpers[sk] = "DE"
                else:
                    jt_helpers[sk] = "HL"

        # Auto-detect non-returning inline CALL dispatchers and re-analyze without fallthrough.
        auto_nr = [
            sk for sk, mode in jt_helpers.items()
            if mode == "INLINE"
            and sk not in nr_calls
            and sk not in nr_rst
            and any(ins.flow == "call" and ins.target == sk for ins in res.instructions.values())
        ]
        if auto_nr:
            nr_calls.update(auto_nr)
            clean_cache.clear()
            continue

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
                if val in code_bytes and val not in res.instructions:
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
                tbl_de: Optional[int] = None
                tbl_bc: Optional[int] = None
                has_add = False
                has_add_de = False
                has_add_bc = False
                max_ent = 128
                # Walk backwards across the block; if the window is short (e.g. after an
                # RST block split such as `LD HL, tbl; RST 0x08; RST 0x18; ...; JP (HL)`),
                # prepend contiguous preceding instructions in linear PC order.
                window = list(blk[max(0, idx - 16):idx])
                if len(window) < 10 and src_pc in pc_pos:
                    first_pc = window[0].pc if window else src_pc
                    pidx = pc_pos.get(first_pc)
                    if pidx is not None:
                        prefix: List[Z80Instr] = []
                        cur_end = first_pc
                        for j in range(pidx - 1, max(-1, pidx - (10 - len(window)) - 1), -1):
                            pi = res.instructions[sorted_pcs[j]]
                            if cur_end - (pi.pc + pi.size) != 0:
                                break
                            if pi.flow in ("ret", "jump"):
                                break
                            prefix.append(pi)
                            cur_end = pi.pc
                        prefix.reverse()
                        window = prefix + window
                for pi in window:
                    v = _z80_ld16_imm(pi, "HL")
                    v_de = _z80_ld16_imm(pi, "DE")
                    v_bc = _z80_ld16_imm(pi, "BC")
                    if v is not None:
                        tbl = v
                    elif v_de is not None:
                        tbl_de = v_de
                    elif v_bc is not None:
                        tbl_bc = v_bc
                    elif pi.op == "ADD16" or (pi.flow == "rst" and pi.target in rst_add_helpers):
                        has_add = True
                        if pi.op == "ADD16" and pi.args == (("rr", "HL"), ("rr", "DE")):
                            has_add_de = True
                        elif pi.op == "ADD16" and pi.args == (("rr", "HL"), ("rr", "BC")):
                            has_add_bc = True
                    else:
                        bnd = _z80_bound_imm(pi)
                        if bnd is not None:
                            max_ent = min(max_ent, bnd)
                if tbl is None and has_add_de and tbl_de is not None:
                    tbl = tbl_de
                elif tbl is None and has_add_bc and tbl_bc is not None:
                    tbl = tbl_bc
                if tbl is not None and has_add:
                    last_add_idx = max(
                        (k for k, pi in enumerate(window) if pi.op == "ADD16" or (pi.flow == "rst" and pi.target in rst_add_helpers)),
                        default=-1,
                    )
                    after_add = window[last_add_idx + 1:] if last_add_idx >= 0 else window
                    has_hl_deref = any(
                        pi.op == "LD8" and ("ind_rr", "HL") in pi.args
                        for pi in after_add
                    )
                    if not has_hl_deref and in_rom(src_pc + 1) and rom[src_pc + 1] == 0x18:
                        cur = src_pc + 1
                        tag = f"auto inline JR table at 0x{cur:04X} via 0x{src_pc:04X}"
                        for _ in range(max_ent):
                            if not in_rom(cur) or rom[cur] != 0x18:
                                break
                            if cur not in all_entries and quick_clean(cur) and full_clean(cur, disallow_ext=True):
                                all_entries[cur] = tag
                                discovered[cur] = tag
                                added_round.append(cur)
                            cur += 2
                        if in_rom(cur) and cur not in all_entries and quick_clean(cur) and full_clean(cur, disallow_ext=True):
                            all_entries[cur] = tag
                            discovered[cur] = tag
                            added_round.append(cur)
                    elif has_hl_deref:
                        scan_table(tbl, f"auto JP (HL) table 0x{tbl:04X} via 0x{src_pc:04X}", max_ent=max_ent, disallow_ext=True)
                    elif not (in_rom(src_pc + 1) and rom[src_pc + 1] in (0x18, 0xC3)):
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

        # 4b) Indexed `PUSH rr; RET` jump tables (`LD HL/DE, tbl; ... ADD16 ...; PUSH rr; RET`)
        for _, blk in res.blocks:
            if (
                len(blk) >= 2
                and blk[-1].op == "RET"
                and blk[-1].flow == "ret"
                and blk[-2].op == "PUSH"
                and blk[-2].args in ((("rr", "BC"),), (("rr", "DE"),), (("rr", "HL"),))
            ):
                rr_name = blk[-2].args[0][1]
                tbl_pr: Optional[int] = None
                has_add = False
                max_ent = 48
                for pi in blk[max(0, len(blk) - 18) : len(blk) - 2]:
                    v_hl = _z80_ld16_imm(pi, "HL")
                    v_de = _z80_ld16_imm(pi, "DE")
                    if v_hl is not None:
                        tbl_pr = v_hl
                    elif v_de is not None and tbl_pr is None:
                        tbl_pr = v_de
                    elif pi.op == "ADD16":
                        has_add = True
                    else:
                        bnd = _z80_bound_imm(pi)
                        if bnd is not None:
                            max_ent = min(max_ent, bnd)
                if tbl_pr is not None and has_add:
                    scan_table(
                        tbl_pr,
                        f"auto PUSH {rr_name}; RET table 0x{tbl_pr:04X} via 0x{blk[-1].pc:04X}",
                        max_ent=max_ent,
                        disallow_ext=True,
                    )

        # 4c) RAM state-machine dataflow (`LD rr,(ram); JP (rr)` <- `LD (ram),rr`)
        ram_jp_slots: Dict[int, int] = {}
        for src_pc, _ in res.indirect_sites:
            ins = res.instructions.get(src_pc)
            if ins is None or src_pc not in pc_to_blk or ins.op != "JP_IND" or not ins.args:
                continue
            reg = ins.args[0][1]
            if reg not in ("HL", "IX", "IY"):
                continue
            blk, idx = pc_to_blk[src_pc]
            for pi in reversed(blk[max(0, idx - 6) : idx]):
                if pi.op == "LD16_R_M" and pi.args[0] == ("rr", reg) and pi.args[1][0] == "mem16":
                    ram_addr = int(pi.args[1][1])
                    if not in_rom(ram_addr):
                        ram_jp_slots[ram_addr] = src_pc
                    break
                if pi.op in ("LD16", "POP", "EX_DE_HL", "ADD16") and pi.args and pi.args[0] == ("rr", reg):
                    break

        if ram_jp_slots:
            word_lookup_helpers: Set[int] = set()
            for sk, blk in res.blocks:
                if not blk or blk[-1].flow != "ret":
                    continue
                has_add = any(i.op == "ADD16" for i in blk)
                hl_loads = sum(
                    1 for i in blk if i.op == "LD8" and len(i.args) >= 2 and i.args[1] == ("ind_rr", "HL")
                )
                if has_add and hl_loads >= 2:
                    word_lookup_helpers.add(sk)

            for _, blk in res.blocks:
                for idx, pi in enumerate(blk):
                    if pi.op != "LD16_M_R" or len(pi.args) < 2 or pi.args[0][0] != "mem16":
                        continue
                    ram_addr = int(pi.args[0][1])
                    if ram_addr not in ram_jp_slots:
                        continue
                    src_rr = pi.args[1][1]
                    window = list(blk[max(0, idx - 10) : idx])
                    if len(window) < 4 and pi.pc in pc_pos:
                        pidx = pc_pos[pi.pc]
                        cand = [res.instructions[sorted_pcs[j]] for j in range(max(0, pidx - 10), pidx)]
                        lin = []
                        cur_end = pi.pc
                        for prev in reversed(cand):
                            if cur_end - (prev.pc + prev.size) != 0:
                                break
                            lin.append(prev)
                            cur_end = prev.pc
                        lin.reverse()
                        window = lin
                    via_table = False
                    imm: Optional[int] = None
                    for prev in reversed(window):
                        if prev.flow == "call" and prev.target in word_lookup_helpers:
                            via_table = True
                        elif prev.op == "ADD16":
                            via_table = True
                        v = _z80_ld16_imm(prev, src_rr)
                        if v is None and via_table:
                            v = _z80_ld16_imm(prev, "HL")
                        if v is not None:
                            imm = v
                            break
                    if imm is not None and in_rom(imm):
                        if via_table:
                            scan_table(
                                imm,
                                f"auto RAM[0x{ram_addr:04X}] table 0x{imm:04X} via 0x{pi.pc:04X}",
                                max_ent=64,
                                disallow_ext=True,
                                allow_null_slots=True,
                            )
                        elif 0x0040 <= imm and imm not in all_entries:
                            if quick_clean(imm) and full_clean(imm, disallow_ext=True):
                                all_entries[imm] = f"auto RAM[0x{ram_addr:04X}] ptr via 0x{pi.pc:04X}"
                                discovered[imm] = all_entries[imm]
                                added_round.append(imm)

        # 5) Additional generic Z80 indirect-dispatch patterns
        #    (all strictly verified with quick_clean + full_clean(disallow_ext=True)):
        #    5a) `CALL (ind)` emulated return address (`LD rr, imm16; PUSH rr; ...; JP (ind)`)
        #    5b) Split 8-bit `ADD A, lo; LD L, A; LD A, hi; ADC A, 0; LD H, A` before `JP (HL)`
        #        (both 16-bit pointer tables and inline JR/JP branch tables)
        #    5c) 2-level pointer tables via word-lookup helper
        #    5d) `CALL fn; JP (HL)` returned-pointer harvesting
        #    5e) `(IX+d)/(IX+d+1)` dispatch pointer harvesting
        blk_map_z: Dict[int, List[Z80Instr]] = dict(res.blocks)

        def lin_prev_z(pc: int, n: int = 12) -> List[Z80Instr]:
            pidx = pc_pos.get(pc)
            if pidx is None:
                return []
            out: List[Z80Instr] = []
            cur_end = pc
            for j in range(pidx - 1, max(-1, pidx - n - 1), -1):
                pi = res.instructions[sorted_pcs[j]]
                if ((pi.pc + pi.size) & 0xFFFF) != cur_end:
                    break
                out.append(pi)
                cur_end = pi.pc
            out.reverse()
            return out

        def add_verified_z(tgt: int, tag: str) -> bool:
            if (
                0x0040 <= tgt < rom_size
                and tgt not in all_entries
                and not (tgt in code_bytes and tgt not in res.instructions)
                and quick_clean(tgt)
                and full_clean(tgt, disallow_ext=True)
            ):
                all_entries[tgt] = tag
                discovered[tgt] = tag
                added_round.append(tgt)
                return True
            return False

        wl_helpers_z: Set[int] = set()
        for sk, blk in res.blocks:
            if not blk or blk[-1].flow != "ret":
                continue
            if any(i.op == "ADD16" for i in blk) and sum(
                1 for i in blk if i.op == "LD8" and len(i.args) >= 2 and i.args[1] == ("ind_rr", "HL")
            ) >= 2:
                wl_helpers_z.add(sk)

        ix_jp_offsets: Set[int] = set()

        for src_pc, _ in res.indirect_sites:
            ins = res.instructions.get(src_pc)
            if ins is None or src_pc not in pc_to_blk or ins.op != "JP_IND" or not ins.args:
                continue
            blk, idx = pc_to_blk[src_pc]
            win = list(blk[max(0, idx - 12) : idx])
            if len(win) < 4:
                lin_w = lin_prev_z(src_pc, 12)
                if len(lin_w) > len(win):
                    win = lin_w

            # 5a) `LD rr, imm16; PUSH rr` emulated return address before `JP (ind)`
            for wi in range(len(win) - 1, 0, -1):
                if win[wi].op == "PUSH" and win[wi].args and win[wi].args[0][0] == "rr":
                    rr_p = win[wi].args[0][1]
                    if rr_p in ("BC", "DE", "HL"):
                        for wj in range(wi - 1, max(-1, wi - 3), -1):
                            ret_imm = _z80_ld16_imm(win[wj], rr_p)
                            if ret_imm is not None:
                                add_verified_z(ret_imm, f"auto CALL(ind) ret via 0x{src_pc:04X}")
                                break

            if ins.args != (("rr", "HL"),):
                continue

            # 5b) Split 8-bit `ADD A, lo; LD L, A; LD A, hi; ADC A, 0; LD H, A`
            lo_val: Optional[int] = None
            hi_val: Optional[int] = None
            ld_h_pos = -1
            for wi, pi in enumerate(win):
                if pi.op == "ADD" and len(pi.args) == 1 and pi.args[0][0] == "imm8":
                    if wi + 1 < len(win) and win[wi + 1].op == "LD8" and win[wi + 1].args == (("r", "L"), ("r", "A")):
                        lo_val = int(pi.args[0][1])
                elif (
                    lo_val is not None
                    and pi.op == "LD8"
                    and len(pi.args) == 2
                    and pi.args[0] == ("r", "A")
                    and pi.args[1][0] == "imm8"
                ):
                    if (
                        wi + 2 < len(win)
                        and win[wi + 1].op == "ADC"
                        and win[wi + 1].args == (("imm8", 0),)
                        and win[wi + 2].op == "LD8"
                        and win[wi + 2].args == (("r", "H"), ("r", "A"))
                    ):
                        hi_val = int(pi.args[1][1])
                        ld_h_pos = wi + 2
                        break

            if lo_val is not None and hi_val is not None and ld_h_pos >= 0:
                base = ((hi_val << 8) | lo_val) & 0xFFFF
                tail = win[ld_h_pos + 1 :]
                has_deref = any(
                    i.op == "LD8" and len(i.args) >= 2 and i.args[1] == ("ind_rr", "HL")
                    for i in tail
                )
                if has_deref:
                    if base in code_bytes or (base + 1) in code_bytes:
                        scan_table(
                            (base + 2) & 0xFFFF,
                            f"auto 8-bit ptr table 0x{(base + 2) & 0xFFFF:04X} via 0x{src_pc:04X}",
                            max_ent=48,
                            disallow_ext=True,
                        )
                    else:
                        scan_table(
                            base,
                            f"auto 8-bit ptr table 0x{base:04X} via 0x{src_pc:04X}",
                            max_ent=48,
                            disallow_ext=True,
                        )
                else:
                    max_slots = 16
                    for pi in win:
                        bnd = _z80_bound_imm(pi)
                        if bnd is not None:
                            max_slots = min(max_slots, bnd)
                    slot_pc = base
                    for _ in range(max_slots):
                        if not in_rom(slot_pc) or (slot_pc in code_bytes and slot_pc not in res.instructions):
                            break
                        opb = rom[slot_pc]
                        if opb == 0x18:
                            stride = 2
                        elif opb == 0xC3:
                            stride = 3
                        else:
                            break
                        if not in_rom(slot_pc + stride - 1):
                            break
                        slot_ins = decode_z80(rom, slot_pc)
                        if slot_ins.flow != "jump" or slot_ins.target is None or not in_rom(slot_ins.target):
                            break
                        if not quick_clean(slot_ins.target) or not full_clean(slot_ins.target, disallow_ext=True):
                            break
                        add_verified_z(slot_pc, f"auto 8-bit branch table 0x{base:04X} via 0x{src_pc:04X}")
                        slot_pc = (slot_pc + stride) & 0xFFFF

            # 5c) 2-level pointer tables via word-lookup helper
            has_add_w = any(i.op == "ADD16" for i in win)
            has_deref_w = any(
                i.op == "LD8" and len(i.args) >= 2 and i.args[1] == ("ind_rr", "HL")
                for i in win
            )
            has_hl_imm = any(_z80_ld16_imm(i, "HL") is not None for i in win)
            if has_add_w and has_deref_w and not has_hl_imm and wl_helpers_z:
                ext_win = lin_prev_z(src_pc, 12)
                for wi, pi in enumerate(ext_win):
                    if pi.flow == "call" and pi.target in wl_helpers_z:
                        outer_tbl: Optional[int] = None
                        for pj in reversed(ext_win[max(0, wi - 6) : wi]):
                            v = _z80_ld16_imm(pj, "HL")
                            if v is not None:
                                outer_tbl = v
                                break
                        if outer_tbl is not None and in_rom(outer_tbl):
                            for k_out in range(16):
                                ea_o = outer_tbl + k_out * 2
                                if not in_rom(ea_o) or not in_rom(ea_o + 1):
                                    break
                                if ea_o in code_bytes or (ea_o + 1) in code_bytes:
                                    break
                                inner_tbl = rom[ea_o] | (rom[ea_o + 1] << 8)
                                if not in_rom(inner_tbl) or inner_tbl in code_bytes or (inner_tbl + 1) in code_bytes:
                                    break
                                # Probe first entry before scanning full inner table
                                first_t = rom[inner_tbl] | (rom[inner_tbl + 1] << 8)
                                if not (0x0040 <= first_t < rom_size) or not quick_clean(first_t):
                                    break
                                scan_table(
                                    inner_tbl,
                                    f"auto 2-level table 0x{outer_tbl:04X}->0x{inner_tbl:04X} via 0x{src_pc:04X}",
                                    max_ent=48,
                                    disallow_ext=True,
                                )
                        break

            # 5d) `CALL fn; JP (HL)` returned-pointer harvesting
            prev_lin = lin_prev_z(src_pc, 1)
            if prev_lin and prev_lin[0].flow == "call" and prev_lin[0].target is not None:
                fn_entry = prev_lin[0].target
                seen_fn: Set[int] = set()
                fq: deque[int] = deque([fn_entry])
                while fq and len(seen_fn) < 16:
                    cur_f = fq.popleft()
                    if cur_f in seen_fn:
                        continue
                    seen_fn.add(cur_f)
                    fblk = blk_map_z.get(cur_f)
                    if not fblk:
                        continue
                    flast = fblk[-1]
                    if flast.flow == "ret":
                        for pj in reversed(fblk[max(0, len(fblk) - 6) : len(fblk) - 1]):
                            v = _z80_ld16_imm(pj, "HL")
                            if v is not None:
                                add_verified_z(v, f"auto CALL 0x{fn_entry:04X}; JP (HL) via 0x{src_pc:04X}")
                                break
                    elif flast.flow in ("jump", "cond_jump") and flast.target is not None:
                        fq.append(flast.target)
                    if flast.flow in ("fallthrough", "cond_jump", "cond_ret", "call", "cond_call"):
                        fq.append((flast.pc + flast.size) & 0xFFFF)

            # 5e) Detect `LD L,(IX+d); LD H,(IX+d+1); JP (HL)` offsets
            if len(win) >= 2:
                a_i, b_i = win[-2], win[-1]
                if (
                    a_i.op == "LD8" and b_i.op == "LD8"
                    and len(a_i.args) == 2 and len(b_i.args) == 2
                    and a_i.args[1][0] == "ind_d" and b_i.args[1][0] == "ind_d"
                    and a_i.args[1][1] == "IX" and b_i.args[1][1] == "IX"
                ):
                    r1, d1 = a_i.args[0], a_i.args[1][2]
                    r2, d2 = b_i.args[0], b_i.args[1][2]
                    if r1 == ("r", "L") and r2 == ("r", "H") and d2 == d1 + 1:
                        ix_jp_offsets.add(d1)
                    elif r1 == ("r", "H") and r2 == ("r", "L") and d1 == d2 + 1:
                        ix_jp_offsets.add(d2)

        # Harvest `LD (IX+d), imm_lo` + `LD (IX+d+1), imm_hi` pairs for detected IX dispatch offsets
        if ix_jp_offsets:
            for _, blk in res.blocks:
                for wi, pi in enumerate(blk):
                    if (
                        pi.op != "LD8" or len(pi.args) != 2
                        or pi.args[0][0] != "ind_d" or pi.args[0][1] != "IX"
                        or pi.args[1][0] != "imm8"
                    ):
                        continue
                    d_cur = int(pi.args[0][2])
                    if d_cur not in ix_jp_offsets and (d_cur - 1) not in ix_jp_offsets:
                        continue
                    for wj in range(wi + 1, min(len(blk), wi + 5)):
                        pj = blk[wj]
                        if (
                            pj.op != "LD8" or len(pj.args) != 2
                            or pj.args[0][0] != "ind_d" or pj.args[0][1] != "IX"
                            or pj.args[1][0] != "imm8"
                        ):
                            continue
                        d_nxt = int(pj.args[0][2])
                        if d_cur in ix_jp_offsets and d_nxt == d_cur + 1:
                            val = (int(pj.args[1][1]) << 8) | int(pi.args[1][1])
                            add_verified_z(val, f"auto (IX+{d_cur}) ptr via 0x{pi.pc:04X}")
                            break
                        if d_nxt in ix_jp_offsets and d_cur == d_nxt + 1:
                            val = (int(pi.args[1][1]) << 8) | int(pj.args[1][1])
                            add_verified_z(val, f"auto (IX+{d_nxt}) ptr via 0x{pi.pc:04X}")
                            break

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
            noreturn_calls=nr_calls,
            rst_skip_bytes=rst_skip,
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
                    noreturn_calls=nr_calls,
                    rst_skip_bytes=rst_skip,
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


def _cus117_bank_to_page(bk16: int, mmu_pages: Dict[int, bytes]) -> Optional[int]:
    if 0x200 <= bk16 <= 0x3FF:
        va = bk16 * 0x2000
        pp = (((va >> 19) & 7) << 3) | ((va >> 13) & 7)
        return pp if pp in mmu_pages else None
    return None


def _harvest_m6809_mmu_entries(
    rom_img: M6809RomImage,
    existing_entries: Dict[int, str],
    *,
    initial_seeds: Iterable[int] | None = None,
    max_rounds: int = 16,
    decoder=decode_m6809,
) -> Dict[int, str]:
    """MMU-aware static jump-table harvester for CUS117 multi-window MC6809 images.

    Supports:
      M1: Direct indexed jump tables (`LDX/Y/U #tbl; ...; JMP/JSR [A/B/D, reg]`
          and `LEAX tbl,PCR; ...; LDD A/B,X; JMP D,X`).
      M2: 4-byte `[bank16, addr16]` CUS117 banked dispatch tables
          (`LDX #tbl; ...; LDD ,X++; STD $E000+win*0x200; JSR [,X]`).
      M3: 2-level pointer tables (`LDX #tbl; ...; LDX A/B/D,X; ...; JSR [A/B/D,X]` / `[,X]`).
      M4: Helper jump-table callers (direct `JSR/BSR/LBSR` callers loading `LDX/Y/U #tbl`).
    """
    mmu_pages = rom_img.mmu_pages or {}
    if not mmu_pages:
        return {}

    all_entries: Dict[int, str] = {k: c for k, c in existing_entries.items() if rom_img.is_rom_key(k)}
    discovered: Dict[int, str] = {}
    clean_cache: Dict[int, bool] = {}

    def read_u8_page(page: int, addr: int) -> Optional[int]:
        pdata = mmu_pages.get(page)
        if pdata is None:
            return None
        off = addr & 0x1FFF
        return pdata[off] if off < len(pdata) else None

    def read_u16_page(page: int, addr: int) -> Optional[int]:
        off = addr & 0x1FFF
        pdata = mmu_pages.get(page)
        if pdata is None or off + 1 >= len(pdata):
            return None
        return (pdata[off] << 8) | pdata[off + 1]

    def is_ascii_run(page: int, addr: int) -> bool:
        pdata = mmu_pages.get(page)
        if pdata is None:
            return False
        off = addr & 0x1FFF
        if off + 6 > len(pdata):
            return False
        return all(0x20 <= b < 0x7F for b in pdata[off : off + 6])

    def quick_clean(k: int) -> bool:
        b, p = split_key(k)
        if p < 0x4000 or p >= 0xFFF0 or not rom_img.is_rom_key(k):
            return False
        win = p >> 13
        cur = p
        for _ in range(32):
            if (cur >> 13) != win or not rom_img.is_rom_addr(cur, b):
                return False
            ins = decoder(lambda a, _b=b: rom_img.read8(a, _b), cur)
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
                include_vectors=False,
                decoder=decoder,
            )
            clean_cache[tk] = (len(r.illegal_sites) == 0 and len(r.instructions) > 0)
        return clean_cache[tk]

    def resolve_page(addr: int, cur_page: int, cur_pc: int, win_map: Dict[int, int]) -> Optional[int]:
        w = (addr >> 13) & 7
        if w in win_map:
            return win_map[w]
        if w == ((cur_pc >> 13) & 7):
            return cur_page
        return rom_img.mmu_default_windows.get(w)

    def add_candidate(tk: int, tag: str) -> bool:
        if tk in all_entries:
            return False
        if not quick_clean(tk) or not full_clean(tk):
            return False
        all_entries[tk] = tag
        discovered[tk] = tag
        return True

    def scan_u16_table(
        tbl_page: int,
        tbl_addr: int,
        cur_page: int,
        cur_pc: int,
        win_map: Dict[int, int],
        code_bytes: Set[int],
        tag: str,
        max_entries: int = 128,
    ) -> int:
        if is_ascii_run(tbl_page, tbl_addr):
            return 0
        added = 0
        tbl_win = (tbl_addr >> 13) & 7
        off_start = tbl_addr & 0x1FFF
        for i in range(max_entries):
            if off_start + i * 2 + 1 >= 0x2000:
                break
            cur_addr = (tbl_addr & 0xE000) | (off_start + i * 2)
            cur_key = (tbl_page << 16) | cur_addr
            if cur_key in code_bytes or ((cur_key + 1) in code_bytes):
                break
            ptr = read_u16_page(tbl_page, cur_addr)
            if ptr is None or ptr < 0x4000 or ptr >= 0xFFF0:
                break
            if is_ascii_run(tbl_page, cur_addr):
                break
            tgt_page = tbl_page if ((ptr >> 13) & 7) == tbl_win else resolve_page(ptr, cur_page, cur_pc, win_map)
            if tgt_page is None:
                break
            tk = (tgt_page << 16) | ptr
            if not quick_clean(tk) or not full_clean(tk):
                break
            if add_candidate(tk, tag):
                added += 1
        return added

    for _round in range(max_rounds):
        res = analyze_m6809(
            rom_img,
            extra_entries=sorted(all_entries.keys()),
            initial_seeds=initial_seeds,
            decoder=decoder,
        )

        # Build code_bytes set, block index, and per-block CUS117 window maps
        code_bytes: Set[int] = set()
        key_to_blk: Dict[int, Tuple[List[Tuple[int, int, object]], int]] = {}
        block_exit_wins: Dict[int, Dict[int, int]] = {}
        block_by_start: Dict[int, List[Tuple[int, int, object]]] = {}
        succ_preds: Dict[int, List[int]] = {}
        callers_of: Dict[int, List[Tuple[int, int]]] = {}  # target_sk -> [(caller_sk, idx_in_caller)]

        for sk, blk in res.blocks:
            b, p = split_key(sk)
            cur = p
            pcs: List[Tuple[int, int, object]] = []
            local_wins: Dict[int, int] = {}
            last_d_imm: Optional[int] = None
            for i, ins in enumerate(blk):
                k = (b << 16) | cur
                for off in range(ins.size):
                    code_bytes.add((b << 16) | ((cur + off) & 0xFFFF))
                pcs.append((k, cur, ins))
                key_to_blk[k] = (pcs, i)

                if ins.op == "LDD" and ins.mode == "imm16" and ins.imm is not None:
                    last_d_imm = ins.imm
                elif ins.op == "STD" and ins.mode == "ext" and ins.imm is not None and 0xE000 <= ins.imm <= 0xEE00 and (ins.imm & 0x1FF) == 0:
                    if last_d_imm is not None:
                        win = (ins.imm - 0xE000) >> 9
                        pp = _cus117_bank_to_page(last_d_imm, mmu_pages)
                        if pp is not None:
                            local_wins[win] = pp
                elif ins.op == "STD" and ins.mode == "dir":
                    pass
                elif ins.op in ("LD", "ADD", "SUB", "ADC", "SBC", "AND", "OR", "EOR", "ADDD", "SUBD", "CLR", "INC", "DEC", "NEG", "COM", "ASL", "ASR", "LSR", "ROL", "ROR", "TFR", "EXG", "PULS", "PULU"):
                    last_d_imm = None

                if ins.target is not None and ((ins.target >> 13) & 7) == (cur >> 13):
                    tgt_sk = (b << 16) | ins.target
                    if ins.flow in ("call", "cond_call"):
                        callers_of.setdefault(tgt_sk, []).append((sk, i))
                    elif ins.flow in ("jump", "branch", "cond_jump"):
                        succ_preds.setdefault(tgt_sk, []).append(sk)

                cur = (cur + ins.size) & 0xFFFF

            block_by_start[sk] = pcs
            block_exit_wins[sk] = local_wins
            if pcs:
                last_ins = pcs[-1][2]
                if last_ins.flow not in ("ret", "jump", "ind_jump", "sync", "cwai", "swi"):
                    if (cur >> 13) == (p >> 13):
                        succ_preds.setdefault((b << 16) | cur, []).append(sk)

        # 1-hop predecessor window propagation (keep window only if all defining preds agree)
        block_entry_wins: Dict[int, Dict[int, int]] = {}
        for sk in block_by_start:
            preds = succ_preds.get(sk, [])
            if not preds:
                block_entry_wins[sk] = {}
                continue
            merged: Dict[int, Optional[int]] = {}
            for pr in preds:
                for w, pp in block_exit_wins.get(pr, {}).items():
                    if w not in merged:
                        merged[w] = pp
                    elif merged[w] != pp:
                        merged[w] = None
            block_entry_wins[sk] = {w: pp for w, pp in merged.items() if pp is not None}

        added_round = 0

        def build_win_map_at(sk: int, pcs: List[Tuple[int, int, object]], idx: int) -> Dict[int, int]:
            wm = dict(block_entry_wins.get(sk, {}))
            last_d: Optional[int] = None
            for _, _, ins in pcs[: idx + 1]:
                if ins.op == "LDD" and ins.mode == "imm16" and ins.imm is not None:
                    last_d = ins.imm
                elif ins.op == "STD" and ins.mode == "ext" and ins.imm is not None and 0xE000 <= ins.imm <= 0xEE00 and (ins.imm & 0x1FF) == 0:
                    if last_d is not None:
                        win = (ins.imm - 0xE000) >> 9
                        pp = _cus117_bank_to_page(last_d, mmu_pages)
                        if pp is not None:
                            wm[win] = pp
                elif ins.op == "STD" and ins.mode == "dir":
                    pass
                elif ins.op in ("LD", "ADD", "SUB", "ADC", "SBC", "AND", "OR", "EOR", "ADDD", "SUBD", "CLR", "INC", "DEC", "NEG", "COM", "ASL", "ASR", "LSR", "ROL", "ROR", "TFR", "EXG", "PULS", "PULU"):
                    last_d = None
            return wm

        # Build start key lookup for each instruction key
        key_to_sk: Dict[int, int] = {}
        for sk, pcs in block_by_start.items():
            for pk, _, _ in pcs:
                key_to_sk[pk] = sk

        for k, _ in res.indirect_sites:
            if k not in key_to_blk:
                continue
            pcs, idx = key_to_blk[k]
            sk = key_to_sk[k]
            cur_page, cur_pc = split_key(k)
            ins = pcs[idx][2]
            if not ins.idx:
                continue
            reg = ins.idx.get("reg")
            kind = ins.idx.get("kind")
            is_ind = bool(ins.idx.get("indirect"))
            win_map = build_win_map_at(sk, pcs, idx)

            if not reg or reg not in ("X", "Y", "U"):
                continue

            # Pattern M2: CUS117 4-byte [bank16, addr16] dispatch table (`JSR/JMP [,reg]`)
            if is_ind and kind == "zero":
                tgt_win: Optional[int] = None
                tbl_addr: Optional[int] = None
                saw_postinc2 = False
                for _, _, pi in reversed(pcs[max(0, idx - 12) : idx]):
                    if tgt_win is None and pi.op == "STD" and pi.mode == "ext" and pi.imm is not None and 0xE000 <= pi.imm <= 0xEE00 and (pi.imm & 0x1FF) == 0:
                        tgt_win = (pi.imm - 0xE000) >> 9
                    elif pi.op == "LDD" and pi.mode == "idx" and pi.idx and pi.idx.get("kind") == "postinc2" and pi.idx.get("reg") == reg:
                        saw_postinc2 = True
                    elif pi.op == f"LD{reg}" and pi.mode == "imm16" and pi.imm is not None:
                        tbl_addr = pi.imm
                        break
                if tgt_win is not None and saw_postinc2 and tbl_addr is not None:
                    tbl_page = resolve_page(tbl_addr, cur_page, cur_pc, win_map)
                    if tbl_page is not None:
                        tbl_win = (tbl_addr >> 13) & 7
                        off_start = tbl_addr & 0x1FFF
                        tag = f"auto mmu bank-tbl 0x{tbl_addr:04X} via {fmt_key(k)}"
                        for i in range(256):
                            if off_start + i * 4 + 3 >= 0x2000:
                                break
                            rec_addr = (tbl_addr & 0xE000) | (off_start + i * 4)
                            bk16 = read_u16_page(tbl_page, rec_addr)
                            ad16 = read_u16_page(tbl_page, (rec_addr + 2) & 0xFFFF)
                            if bk16 is None or ad16 is None:
                                break
                            pp = _cus117_bank_to_page(bk16, mmu_pages)
                            if pp is None:
                                break
                            if ((ad16 >> 13) & 7) == tgt_win:
                                tk = (pp << 16) | ad16
                            elif ((ad16 >> 13) & 7) == tbl_win:
                                tk = (tbl_page << 16) | ad16
                            else:
                                break
                            if add_candidate(tk, tag):
                                added_round += 1
                    continue

            if not (
                (is_ind and kind in ("acc_a", "acc_b", "acc_d"))
                or (not is_ind and kind == "acc_d")
            ):
                continue

            # Look back for LD{reg} #tbl / LEA{reg} tbl,PCR and optional 2-level LD{reg} A/B/D,reg
            tbl_addr: Optional[int] = None
            two_level = False
            saw_reg_load_imm = False
            for _, _, pi in reversed(pcs[max(0, idx - 12) : idx]):
                if pi.op == f"LD{reg}":
                    if pi.mode == "imm16" and pi.imm is not None:
                        tbl_addr = pi.imm
                        saw_reg_load_imm = True
                        break
                    if (
                        pi.mode == "idx"
                        and pi.idx
                        and not pi.idx.get("indirect")
                        and pi.idx.get("reg") == reg
                        and pi.idx.get("kind") in ("acc_a", "acc_b", "acc_d")
                    ):
                        two_level = True
                elif pi.op == f"LEA{reg}" and pi.mode == "idx" and pi.idx and pi.idx.get("pc_rel_ea") is not None:
                    tbl_addr = int(pi.idx["pc_rel_ea"]) & 0xFFFF
                    saw_reg_load_imm = True
                    break

            if saw_reg_load_imm and tbl_addr is not None:
                tbl_page = resolve_page(tbl_addr, cur_page, cur_pc, win_map)
                if tbl_page is None:
                    continue
                if two_level:
                    # Pattern M3: 2-level pointer table
                    tbl_win = (tbl_addr >> 13) & 7
                    off_start = tbl_addr & 0x1FFF
                    for i in range(64):
                        if off_start + i * 2 + 1 >= 0x2000:
                            break
                        rec_addr = (tbl_addr & 0xE000) | (off_start + i * 2)
                        if ((tbl_page << 16) | rec_addr) in code_bytes:
                            break
                        sub = read_u16_page(tbl_page, rec_addr)
                        if sub is None or sub < 0x4000 or sub >= 0xFFF0:
                            break
                        sub_page = tbl_page if ((sub >> 13) & 7) == tbl_win else resolve_page(sub, cur_page, cur_pc, win_map)
                        if sub_page is None or ((sub_page << 16) | sub) in code_bytes:
                            break
                        tag = f"auto mmu 2lvl 0x{tbl_addr:04X}->0x{sub:04X} via {fmt_key(k)}"
                        added_round += scan_u16_table(
                            sub_page, sub, cur_page, cur_pc, win_map, code_bytes, tag, max_entries=24
                        )
                else:
                    # Pattern M1: direct jump table
                    tag = f"auto mmu tbl 0x{tbl_addr:04X} via {fmt_key(k)}"
                    added_round += scan_u16_table(
                        tbl_page, tbl_addr, cur_page, cur_pc, win_map, code_bytes, tag, max_entries=128
                    )
            elif not saw_reg_load_imm:
                # Pattern M4: helper jump-table callers loading `LD{reg} #tbl` before JSR/BSR/LBSR
                for c_sk, c_idx in callers_of.get(sk, []):
                    c_pcs = block_by_start.get(c_sk, [])
                    c_wm = build_win_map_at(c_sk, c_pcs, c_idx)
                    c_page, c_pc = split_key(c_pcs[c_idx][0])
                    c_tbl: Optional[int] = None
                    for _, _, cpi in reversed(c_pcs[max(0, c_idx - 6) : c_idx]):
                        if cpi.op == f"LD{reg}" and cpi.mode == "imm16" and cpi.imm is not None:
                            c_tbl = cpi.imm
                            break
                    if c_tbl is not None:
                        c_tbl_page = resolve_page(c_tbl, c_page, c_pc, c_wm)
                        if c_tbl_page is not None:
                            tag = f"auto mmu helper-tbl 0x{c_tbl:04X} via {fmt_key(c_pcs[c_idx][0])}->{fmt_key(k)}"
                            added_round += scan_u16_table(
                                c_tbl_page, c_tbl, c_page, c_pc, c_wm, code_bytes, tag, max_entries=128
                            )

        if added_round == 0:
            break

    return discovered



def harvest_m6809_entries(
    rom_img: M6809RomImage,
    existing_entries: Dict[int, str],
    *,
    initial_seeds: Iterable[int] | None = None,
    bank_write_addr: Optional[int] = None,
    bank_shift: int = 0,
    bank_mask: int = 0xFF,
    max_rounds: int = 16,
    decoder=decode_m6809,
) -> Dict[int, str]:
    """Iteratively discover new MC6809 jump-table entries not already in `existing_entries`.

    Returns a dict of ONLY newly discovered `{key24: comment}` entries.
    """
    if rom_img.is_mmu:
        return _harvest_m6809_mmu_entries(
            rom_img,
            existing_entries,
            initial_seeds=initial_seeds,
            max_rounds=max_rounds,
            decoder=decoder,
        )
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
            ins = decoder(lambda a, _b=b: rom_img.read8(a, _b), cur)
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
                decoder=decoder,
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
            if not require_fixed_only:
                eb_t = tgt_bank if rom_img.is_banked_addr(val) else 0
                if eb_t is not None and (eb_t, val) in code_bytes and tk not in res.instructions:
                    break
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
            decoder=decoder,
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
                    and pi.idx["kind"] in ("acc_a", "acc_b", "acc_d")
                    and not pi.idx["indirect"]
                ):
                    ind_loads += 1
                elif (
                    pi.op == "SETLN"
                    and pi.mode == "imm8"
                    and pi.imm is not None
                ):
                    v = (pi.imm >> bank_shift) & bank_mask
                    tgt_bank = v if v in rom_img.banks else None
                    tbl_bank = tgt_bank if tgt_bank is not None else tbl_bank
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

            # Pattern 1: 1-level JMP/JSR [A/B/D, reg]
            if kind in ("acc_a", "acc_b", "acc_d") and indirect and ind_loads == 0:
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

            # Pattern 2: 1-level LD reg #tbl; LD reg A/B/D,reg; [bank switch]; JMP/JSR ,reg
            elif kind == "zero" and not indirect and ind_loads == 1:
                tag = f"auto table 0x{tbl_addr:04X} via {fmt_key(k)}"
                for tk in scan_table(tbl_addr, effective_tbl_bank, tgt_bank, code_bytes):
                    if tk not in all_entries:
                        all_entries[tk] = tag
                        discovered[tk] = tag
                        added_round += 1

            # Pattern 3: 2-level nested tables LD reg #outer; LD reg A/B/D,reg; JMP/JSR [A/B/D, reg]
            elif kind in ("acc_a", "acc_b", "acc_d") and indirect and ind_loads == 1:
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

        # Pattern 4: RAM state-machine dataflow (`JMP [ram]` / `LDX/Y/U ram; JMP/JSR ,X/Y/U` <- `STX/Y/U/D ram`)
        ram_jp_slots_68: Dict[int, int] = {}
        for k, _ in res.indirect_sites:
            if k not in key_to_blk:
                continue
            pcs, idx = key_to_blk[k]
            ins = pcs[idx][2]
            if not ins.idx:
                continue
            kind = ins.idx["kind"]
            if kind == "ext_ind" and ins.idx.get("offset") is not None:
                ram_addr = int(ins.idx["offset"]) & 0xFFFF
                if not rom_img.is_rom_addr(ram_addr, 0):
                    ram_jp_slots_68[ram_addr] = k
            elif kind == "zero" and not ins.idx["indirect"] and ins.idx["reg"] in ("X", "Y", "U"):
                rname = ins.idx["reg"]
                for _, _, pi in reversed(pcs[max(0, idx - 6) : idx]):
                    if pi.op == f"LD{rname}":
                        if pi.mode == "ext" and pi.imm is not None and not rom_img.is_rom_addr(pi.imm, 0):
                            ram_jp_slots_68[pi.imm & 0xFFFF] = k
                        break

        if ram_jp_slots_68:
            for sk, blk in res.blocks:
                cur_bank, _ = split_key(sk)
                pcs, _ = key_to_blk.get(sk, ([], 0))
                for idx, (pk, cur_pc, pi) in enumerate(pcs):
                    if pi.op not in ("STX", "STY", "STU", "STD") or pi.mode != "ext" or pi.imm is None:
                        continue
                    ram_addr = pi.imm & 0xFFFF
                    if ram_addr not in ram_jp_slots_68:
                        continue
                    reg = pi.op[2:]
                    reg_vals_68: Dict[str, int] = {}
                    tgt_bank_68: Optional[int] = cur_bank if rom_img.is_banked_addr(cur_pc) else None
                    tbl_imm: Optional[int] = None
                    via_tbl = False
                    ptr_imm: Optional[int] = None
                    for _, _, prev in pcs[max(0, idx - 10) : idx]:
                        if prev.op in ("LDA", "LDB", "LDD", "LDX", "LDY", "LDU") and prev.mode in ("imm8", "imm16") and prev.imm is not None:
                            reg_vals_68[prev.op[2:]] = prev.imm
                            if prev.op == f"LD{reg}":
                                ptr_imm = prev.imm
                                tbl_imm = None
                                via_tbl = False
                        elif (
                            prev.op == f"LD{reg}"
                            and prev.mode == "idx"
                            and prev.idx
                            and prev.idx["reg"] == reg
                            and prev.idx["kind"] in ("acc_a", "acc_b", "acc_d")
                            and not prev.idx["indirect"]
                            and ptr_imm is not None
                        ):
                            tbl_imm = ptr_imm
                            via_tbl = True
                            ptr_imm = None
                        elif (
                            bank_write_addr is not None
                            and prev.op in ("STA", "STB")
                            and prev.mode == "ext"
                            and prev.imm == bank_write_addr
                        ):
                            rn = prev.op[2:]
                            if rn in reg_vals_68:
                                bv = (reg_vals_68[rn] >> bank_shift) & bank_mask
                                tgt_bank_68 = bv if bv in rom_img.banks else None
                        elif (
                            bank_write_addr is not None
                            and prev.op == "CLR"
                            and prev.mode == "ext"
                            and prev.imm == bank_write_addr
                        ):
                            tgt_bank_68 = 0
                        elif prev.op == f"LD{reg}":
                            ptr_imm = None
                            tbl_imm = None
                            via_tbl = False

                    if via_tbl and tbl_imm is not None:
                        tbl_bank_68 = cur_bank if rom_img.is_banked_addr(tbl_imm) else 0
                        if rom_img.is_banked_addr(tbl_imm) and tgt_bank_68 is None:
                            continue
                        if rom_img.is_banked_addr(tbl_imm) and tgt_bank_68 is not None:
                            tbl_bank_68 = tgt_bank_68
                        tag = f"auto RAM[0x{ram_addr:04X}] table 0x{tbl_imm:04X} via {fmt_key(pk)}"
                        for tk in scan_table(tbl_imm, tbl_bank_68, tgt_bank_68, code_bytes, max_entries=64):
                            if tk not in all_entries:
                                all_entries[tk] = tag
                                discovered[tk] = tag
                                added_round += 1
                    elif ptr_imm is not None and 0x4000 <= ptr_imm < 0xFFF0:
                        if rom_img.is_banked_addr(ptr_imm):
                            if tgt_bank_68 is None:
                                continue
                            tk = make_key(ptr_imm, tgt_bank_68, rom_img.bank_start, rom_img.bank_end)
                        else:
                            if not rom_img.is_rom_addr(ptr_imm, 0):
                                continue
                            tk = ptr_imm
                        if tk not in all_entries and quick_clean(tk) and full_clean(tk):
                            tag = f"auto RAM[0x{ram_addr:04X}] ptr via {fmt_key(pk)}"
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
            decoder=decoder,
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
    noreturn_calls: Iterable[int] | None = None,
    rst_skip_bytes: Dict[int, int] | None = None,
    max_rounds: int = 24,
) -> Dict[int, str]:
    """Iteratively discover new banked Z80 jump-table entries (24-bit keys).

    Returns a dict of ONLY newly discovered `{key: comment}` entries.
    """
    nr_rst = set(noreturn_rst) if noreturn_rst is not None else set()
    nr_calls = set(noreturn_calls) if noreturn_calls is not None else set()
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
        op_view = rom_img.op_view_for_bank(bank)
        cur_in_bank = rom_img.is_banked_addr(cur)
        for _ in range(32):
            if not rom_img.is_rom_addr(cur, bank):
                return False
            if rom_img.is_banked_addr(cur) != cur_in_bank:
                return True
            ins = decode_z80(view, cur, op_mem=op_view)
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
                noreturn_calls=nr_calls,
            )
            ok = (len(r.illegal_sites) == 0 and len(r.instructions) > 0)
            if ok and disallow_ext and r.external_targets:
                # Cross-bank tail calls/jumps from fixed ROM into the switchable ROM
                # bank window are valid even when the active bank isn't statically known.
                if any(not rom_img.is_banked_addr(tgt) for _, tgt, _ in r.external_targets):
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
            noreturn_calls=nr_calls,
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
            has_ret = any(i.flow in ("ret", "cond_ret") for i in blk)
            if any(m in ("POP HL", "EX (SP),HL") for m in mnems) and not has_ret:
                jt_helpers[sk] = "INLINE"
            else:
                add_idx = next((idx for idx, m in enumerate(mnems) if m == "ADD HL,DE"), -1)
                if add_idx >= 0 and any(m in ("LD L,A", "LD H,0x00") for m in mnems[:add_idx]):
                    jt_helpers[sk] = "DE"
                else:
                    jt_helpers[sk] = "HL"

        # Auto-detect non-returning inline CALL dispatchers in fixed ROM and re-analyze.
        auto_nr_b = [
            sk & 0xFFFF for sk, mode in jt_helpers.items()
            if mode == "INLINE"
            and (sk >> 16) == 0
            and (sk & 0xFFFF) not in nr_calls
            and (sk & 0xFFFF) not in nr_rst
            and any(ins.flow == "call" and ins.target == (sk & 0xFFFF) for ins in res.instructions.values())
        ]
        if auto_nr_b:
            nr_calls.update(auto_nr_b)
            clean_cache.clear()
            continue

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
            allow_null_slots: bool = False,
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
                if k0 in code_keys or k1 in code_keys or k0 in seen_tbl or k1 in seen_tbl:
                    break
                val = rom_img.read16_le(ea, tbl_bank)
                if val == 0x0000 and allow_null_slots:
                    ea2 = (ea + 2) & 0xFFFF
                    ea3 = (ea + 3) & 0xFFFF
                    if (
                        rom_img.is_banked_addr(ea2) == tbl_in_bank
                        and rom_img.is_banked_addr(ea3) == tbl_in_bank
                        and rom_img.is_rom_addr(ea2, tbl_bank)
                        and rom_img.is_rom_addr(ea3, tbl_bank)
                        and make_z80_key(ea2, tbl_bank, rom_img.bank_start, rom_img.bank_end) not in code_keys
                        and make_z80_key(ea3, tbl_bank, rom_img.bank_start, rom_img.bank_end) not in code_keys
                    ):
                        nt = resolve_ptr(rom_img.read16_le(ea2, tbl_bank), tgt_bank)
                        if nt is not None and quick_clean(nt) and full_clean(nt, disallow_ext=disallow_ext):
                            continue
                    break
                tkey = resolve_ptr(val, tgt_bank)
                if tkey is None:
                    break
                if tkey in seen_tbl:
                    continue
                if tkey in code_keys and tkey not in res.instructions:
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
                    allow_null_slots=True,
                )

            elif ins.flow == "call" and ins.target in nr_calls:
                tbl = (ins.pc + ins.size) & 0xFFFF
                max_ent = 96
                for pi in blk[max(0, idx - 8):idx]:
                    bnd = _z80_bound_imm(pi)
                    if bnd is not None:
                        max_ent = min(max_ent, bnd)
                scan_table(
                    tbl,
                    cur_bank,
                    cur_bank,
                    f"auto CALL 0x{ins.target:04X} table at {fmt_z80_key(make_z80_key(tbl, cur_bank, rom_img.bank_start, rom_img.bank_end))}",
                    max_ent=max_ent,
                    disallow_ext=True,
                )

            elif ins.op == "JP_IND" and ins.args == (("rr", "HL"),):
                tbl_opt: Optional[int] = None
                tbl_de_opt: Optional[int] = None
                has_add = False
                has_add_de = False
                max_ent = 128
                window = list(blk[max(0, idx - 16):idx])
                if len(window) < 10 and src_key in key_pos:
                    first_pc = window[0].pc if window else ins.pc
                    first_key = make_z80_key(first_pc, cur_bank, rom_img.bank_start, rom_img.bank_end)
                    pidx = key_pos.get(first_key)
                    if pidx is not None:
                        prefix_b: List[Z80Instr] = []
                        cur_end = first_pc
                        for j in range(pidx - 1, max(-1, pidx - (10 - len(window)) - 1), -1):
                            ck = sorted_keys[j]
                            cb, _ = split_z80_key(ck)
                            if cb != cur_bank:
                                break
                            pi = res.instructions[ck]
                            if cur_end - (pi.pc + pi.size) != 0:
                                break
                            if pi.flow in ("ret", "jump"):
                                break
                            prefix_b.append(pi)
                            cur_end = pi.pc
                        prefix_b.reverse()
                        window = prefix_b + window
                for pi in window:
                    v = _z80_ld16_imm(pi, "HL")
                    v_de = _z80_ld16_imm(pi, "DE")
                    if v is not None:
                        tbl_opt = v
                    elif v_de is not None:
                        tbl_de_opt = v_de
                    elif pi.op == "ADD16" or (pi.flow == "rst" and pi.target in rst_add_helpers):
                        has_add = True
                        if pi.op == "ADD16" and pi.args == (("rr", "HL"), ("rr", "DE")):
                            has_add_de = True
                    else:
                        bnd = _z80_bound_imm(pi)
                        if bnd is not None:
                            max_ent = min(max_ent, bnd)
                if tbl_opt is None and has_add_de and tbl_de_opt is not None:
                    tbl_opt = tbl_de_opt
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
                        max_ent=96,
                        disallow_ext=True,
                        allow_null_slots=True,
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
                            max_ent=64,
                            disallow_ext=True,
                        )

        # 4) Indexed `PUSH rr; RET` jump tables
        for sk, blk in res.blocks:
            cur_bank, _ = split_z80_key(sk)
            if (
                len(blk) >= 2
                and blk[-1].op == "RET"
                and blk[-1].flow == "ret"
                and blk[-2].op == "PUSH"
                and blk[-2].args in ((("rr", "BC"),), (("rr", "DE"),), (("rr", "HL"),))
            ):
                rr_name = blk[-2].args[0][1]
                tbl_pr: Optional[int] = None
                has_add = False
                max_ent = 48
                for pi in blk[max(0, len(blk) - 18) : len(blk) - 2]:
                    v_hl = _z80_ld16_imm(pi, "HL")
                    v_de = _z80_ld16_imm(pi, "DE")
                    if v_hl is not None:
                        tbl_pr = v_hl
                    elif v_de is not None and tbl_pr is None:
                        tbl_pr = v_de
                    elif pi.op == "ADD16":
                        has_add = True
                    else:
                        bnd = _z80_bound_imm(pi)
                        if bnd is not None:
                            max_ent = min(max_ent, bnd)
                if tbl_pr is not None and has_add:
                    ret_k = make_z80_key(blk[-1].pc, cur_bank, rom_img.bank_start, rom_img.bank_end)
                    scan_table(
                        tbl_pr,
                        cur_bank,
                        cur_bank,
                        f"auto PUSH {rr_name}; RET table 0x{tbl_pr:04X} via {fmt_z80_key(ret_k)}",
                        max_ent=max_ent,
                        disallow_ext=True,
                    )

        # 4b) Synthetic return addresses (`LD HL, imm16; PUSH HL`) matching flat Z80 harvester
        for sk, blk in res.blocks:
            cur_bank, _ = split_z80_key(sk)
            for i, ins in enumerate(blk):
                if ins.op == "PUSH" and ins.args == (("rr", "HL"),) and i > 0:
                    tgt = _z80_ld16_imm(blk[i - 1], "HL")
                    if tgt is None or tgt < 0x0040:
                        continue
                    tkey = make_z80_key(tgt, cur_bank, rom_img.bank_start, rom_img.bank_end)
                    if (
                        rom_img.is_rom_key(tkey)
                        and tkey not in all_entries
                        and not (tkey in code_keys and tkey not in res.instructions)
                        and quick_clean(tkey)
                        and full_clean(tkey, disallow_ext=True)
                    ):
                        all_entries[tkey] = f"auto PUSH HL return addr via {fmt_z80_key(make_z80_key(ins.pc, cur_bank, rom_img.bank_start, rom_img.bank_end))}"
                        discovered[tkey] = all_entries[tkey]
                        added_round += 1

        # 5) RAM state-machine dataflow (`LD rr,(ram); JP (rr)` <- `LD (ram),rr`)
        ram_jp_slots_b: Dict[int, int] = {}
        for src_key, _ in res.indirect_sites:
            ins = res.instructions.get(src_key)
            if ins is None or src_key not in key_to_blk or ins.op != "JP_IND" or not ins.args:
                continue
            cur_bank, _ = split_z80_key(src_key)
            reg = ins.args[0][1]
            if reg not in ("HL", "IX", "IY"):
                continue
            blk, idx = key_to_blk[src_key]
            for pi in reversed(blk[max(0, idx - 6) : idx]):
                if pi.op == "LD16_R_M" and pi.args[0] == ("rr", reg) and pi.args[1][0] == "mem16":
                    ram_addr = int(pi.args[1][1])
                    if not rom_img.is_rom_addr(ram_addr, cur_bank):
                        ram_jp_slots_b[ram_addr] = src_key
                    break
                if pi.op in ("LD16", "POP", "EX_DE_HL", "ADD16") and pi.args and pi.args[0] == ("rr", reg):
                    break

        if ram_jp_slots_b:
            wl_helpers_b: Set[int] = set()
            for sk, blk in res.blocks:
                if not blk or blk[-1].flow != "ret":
                    continue
                if any(i.op == "ADD16" for i in blk) and sum(
                    1 for i in blk if i.op == "LD8" and len(i.args) >= 2 and i.args[1] == ("ind_rr", "HL")
                ) >= 2:
                    wl_helpers_b.add(sk & 0xFFFF)

            for sk, blk in res.blocks:
                cur_bank, _ = split_z80_key(sk)
                for idx, pi in enumerate(blk):
                    if pi.op != "LD16_M_R" or len(pi.args) < 2 or pi.args[0][0] != "mem16":
                        continue
                    ram_addr = int(pi.args[0][1])
                    if ram_addr not in ram_jp_slots_b:
                        continue
                    src_rr = pi.args[1][1]
                    pk = make_z80_key(pi.pc, cur_bank, rom_img.bank_start, rom_img.bank_end)
                    window_b = list(blk[max(0, idx - 10) : idx])
                    if len(window_b) < 4 and pk in key_pos:
                        pidx = key_pos[pk]
                        cand_k = [sorted_keys[j] for j in range(max(0, pidx - 10), pidx)]
                        lin_b = []
                        cur_end = pi.pc
                        for ck in reversed(cand_k):
                            cb, _ = split_z80_key(ck)
                            if cb != cur_bank:
                                break
                            prev = res.instructions[ck]
                            if cur_end - (prev.pc + prev.size) != 0:
                                break
                            lin_b.append(prev)
                            cur_end = prev.pc
                        lin_b.reverse()
                        window_b = lin_b
                    via_table = False
                    imm: Optional[int] = None
                    for prev in reversed(window_b):
                        if prev.flow == "call" and prev.target in wl_helpers_b:
                            via_table = True
                        elif prev.op == "ADD16":
                            via_table = True
                        v = _z80_ld16_imm(prev, src_rr)
                        if v is None and via_table:
                            v = _z80_ld16_imm(prev, "HL")
                        if v is not None:
                            imm = v
                            break
                    if imm is not None:
                        pk = make_z80_key(pi.pc, cur_bank, rom_img.bank_start, rom_img.bank_end)
                        if via_table:
                            scan_table(
                                imm,
                                cur_bank,
                                cur_bank,
                                f"auto RAM[0x{ram_addr:04X}] table 0x{imm:04X} via {fmt_z80_key(pk)}",
                                max_ent=64,
                                disallow_ext=True,
                                allow_null_slots=True,
                            )
                        else:
                            tkey = resolve_ptr(imm, cur_bank)
                            if tkey is not None and tkey not in all_entries and quick_clean(tkey) and full_clean(tkey, disallow_ext=True):
                                all_entries[tkey] = f"auto RAM[0x{ram_addr:04X}] ptr via {fmt_z80_key(pk)}"
                                discovered[tkey] = all_entries[tkey]
                                added_round += 1

        # Build intra-procedural block map and linear instruction helpers for Patterns 6-8
        blk_map: Dict[int, List[Z80Instr]] = dict(res.blocks)

        def lin_prev(k: int, n: int = 8) -> List[Z80Instr]:
            pidx = key_pos.get(k)
            if pidx is None:
                return []
            cb, cur_end = split_z80_key(k)
            out: List[Z80Instr] = []
            for j in range(pidx - 1, max(-1, pidx - n - 1), -1):
                ck = sorted_keys[j]
                b2, _ = split_z80_key(ck)
                if b2 != cb:
                    break
                pi = res.instructions[ck]
                if ((pi.pc + pi.size) & 0xFFFF) != cur_end:
                    break
                out.append(pi)
                cur_end = pi.pc
            out.reverse()
            return out

        def lin_next(k: int, n: int = 8) -> List[Z80Instr]:
            pidx = key_pos.get(k)
            if pidx is None:
                return []
            cb, p0 = split_z80_key(k)
            cur = (p0 + res.instructions[k].size) & 0xFFFF
            out: List[Z80Instr] = []
            for j in range(pidx + 1, min(len(sorted_keys), pidx + n + 1)):
                ck = sorted_keys[j]
                b2, p2 = split_z80_key(ck)
                if b2 != cb or p2 != cur:
                    break
                pi = res.instructions[ck]
                out.append(pi)
                cur = (pi.pc + pi.size) & 0xFFFF
            return out

        # 6) Skip-return helpers (`POP HL; (INC HL)*k; JP (HL)`)
        preds: Dict[int, Set[int]] = {}
        for sk, blk in res.blocks:
            b, _ = split_z80_key(sk)
            if not blk:
                continue
            last = blk[-1]
            nxt = (last.pc + last.size) & 0xFFFF
            if last.flow in ("jump", "cond_jump") and last.target is not None:
                tk = resolve_ptr(last.target, b)
                if tk is not None:
                    preds.setdefault(tk, set()).add(sk)
            if last.flow in ("fallthrough", "cond_jump", "cond_ret", "call", "cond_call", "rst", "halt"):
                nk = make_z80_key(nxt, b, rom_img.bank_start, rom_img.bank_end)
                if nk in blk_map:
                    preds.setdefault(nk, set()).add(sk)

        skip_blocks: Dict[int, int] = {}
        for sk, blk in res.blocks:
            if (
                len(blk) >= 3
                and len(blk) - 2 <= 6
                and blk[0].mnemonic == "POP HL"
                and blk[-1].mnemonic == "JP (HL)"
                and all(i.mnemonic == "INC HL" for i in blk[1:-1])
            ):
                skip_blocks[sk] = len(blk) - 2

        if skip_blocks:
            skip_reach: Dict[int, int] = dict(skip_blocks)
            sq_skip: deque[int] = deque(skip_blocks.keys())
            while sq_skip:
                cur_sk = sq_skip.popleft()
                koff = skip_reach[cur_sk]
                for pr in preds.get(cur_sk, ()):
                    if pr not in skip_reach:
                        skip_reach[pr] = koff
                        sq_skip.append(pr)

            for k, ins in res.instructions.items():
                if ins.flow in ("call", "cond_call") and ins.target is not None:
                    cb, _ = split_z80_key(k)
                    tk = resolve_ptr(ins.target, cb)
                    if tk in skip_reach:
                        koff = skip_reach[tk]
                        ret_pc = (ins.pc + ins.size + koff) & 0xFFFF
                        rk = make_z80_key(ret_pc, cb, rom_img.bank_start, rom_img.bank_end)
                        if (
                            rom_img.is_rom_key(rk)
                            and rk not in all_entries
                            and quick_clean(rk)
                            and full_clean(rk, disallow_ext=True)
                        ):
                            all_entries[rk] = f"auto skip-ret +{koff} after {fmt_z80_key(k)}"
                            discovered[rk] = all_entries[rk]
                            added_round += 1

        # 7) Cooperative task-spawn `BC` entry-pointer helper
        #    (`PUSH BC; ...; POP BC; LD (HL),C; INC HL; LD (HL),B`)
        bc_spawners: Set[int] = set()
        for sk, blk in res.blocks:
            b, p = split_z80_key(sk)
            if b != 0 or rom_img.is_banked_addr(p):
                continue
            cur_p = p
            seq: List[str] = []
            for _ in range(16):
                ins_s = res.instructions.get(cur_p)
                if ins_s is None:
                    break
                seq.append(ins_s.mnemonic)
                if ins_s.flow in ("ret", "jump", "indirect_jump"):
                    break
                cur_p = (cur_p + ins_s.size) & 0xFFFF
            if "PUSH BC" in seq and "POP BC" in seq and "LD (HL),C" in seq and "LD (HL),B" in seq:
                bc_spawners.add(sk)

        if bc_spawners:
            for sk, blk in res.blocks:
                cb, _ = split_z80_key(sk)
                for idx, ins in enumerate(blk):
                    if ins.flow in ("call", "cond_call") and ins.target in bc_spawners:
                        k_call = make_z80_key(ins.pc, cb, rom_img.bank_start, rom_img.bank_end)
                        win_bc = list(blk[max(0, idx - 8) : idx])
                        if len(win_bc) < 8:
                            win_bc = lin_prev(k_call, 8)
                        for pi in reversed(win_bc):
                            v = _z80_ld16_imm(pi, "BC")
                            if v is not None:
                                tk = resolve_ptr(v, cb)
                                if (
                                    tk is not None
                                    and tk not in all_entries
                                    and quick_clean(tk)
                                    and full_clean(tk, disallow_ext=True)
                                ):
                                    all_entries[tk] = f"auto task BC ptr via {fmt_z80_key(k_call)}"
                                    discovered[tk] = all_entries[tk]
                                    added_round += 1
                                break

        # 8) 5-byte Animation/AI Script Engine walker
        #    (Capcom `(IX+30..31)` / 0x00=call, 0xFF=goto, 0xFE=end)
        script_disps: Set[int] = set()
        resume_plus3: Set[int] = set()
        resume_plus5: Set[int] = set()
        for sk, blk in res.blocks:
            cb, _ = split_z80_key(sk)
            for idx in range(len(blk) - 2):
                if (
                    blk[idx].mnemonic == "LD (IX+30),L"
                    and blk[idx + 1].mnemonic == "LD (IX+31),H"
                    and blk[idx + 2].mnemonic == "LD A,(HL)"
                ):
                    script_disps.add(make_z80_key(blk[idx].pc, cb, rom_img.bank_start, rom_img.bank_end))
                    if idx == 0:
                        script_disps.add(sk)
            mnems = [i.mnemonic for i in blk]
            if "LD L,(IX+30)" in mnems and "LD H,(IX+31)" in mnems:
                if mnems.count("INC HL") == 3:
                    resume_plus3.add(sk)
                if "LD DE,0x0005" in mnems and "ADD HL,DE" in mnems:
                    resume_plus5.add(sk)

        if script_disps:
            script_seeds: Set[Tuple[int, int]] = set()
            for k, ins in res.instructions.items():
                cb, _ = split_z80_key(k)
                if ins.flow in ("jump", "cond_jump", "call", "cond_call") and ins.target is not None:
                    tk = resolve_ptr(ins.target, cb)
                    if tk in script_disps:
                        for pi in reversed(lin_prev(k, 6)):
                            v = _z80_ld16_imm(pi, "HL")
                            if v is not None:
                                if rom_img.is_rom_addr(v, cb):
                                    script_seeds.add((cb, v))
                                break
                elif ins.mnemonic == "LDIR":
                    prevs = lin_prev(k, 6)
                    nexts = lin_next(k, 10)
                    hl_val = next(
                        (_z80_ld16_imm(p, "HL") for p in reversed(prevs) if _z80_ld16_imm(p, "HL") is not None),
                        None,
                    )
                    bc_val = next(
                        (_z80_ld16_imm(p, "BC") for p in reversed(prevs) if _z80_ld16_imm(p, "BC") is not None),
                        None,
                    )
                    touches_ix = any("IX" in p.mnemonic for p in (prevs + nexts))
                    if (
                        touches_ix
                        and hl_val is not None
                        and bc_val in (32, 48)
                        and rom_img.is_rom_addr(hl_val, cb)
                    ):
                        # Entity templates store `script_start - 5` (first tick adds 5).
                        for off in (28, 30):
                            sp = (rom_img.read16_le((hl_val + off) & 0xFFFF, cb) + 5) & 0xFFFF
                            if (
                                rom_img.is_rom_addr(sp, cb)
                                and rom_img.is_banked_addr(sp) == rom_img.is_banked_addr(hl_val)
                            ):
                                script_seeds.add((cb, sp))
                elif ins.mnemonic in ("LD (IX+31),H", "LD (IX+29),H", "LD (IY+31),H", "LD (IY+29),H"):
                    for pi in reversed(lin_prev(k, 6)):
                        v = _z80_ld16_imm(pi, "HL")
                        if v is not None:
                            sp = (v + 5) & 0xFFFF
                            if (
                                rom_img.is_rom_addr(sp, cb)
                                and rom_img.is_banked_addr(sp) == rom_img.is_banked_addr(v)
                            ):
                                script_seeds.add((cb, sp))
                            break

            def reaches_resume(tk: int) -> Tuple[bool, bool]:
                seen_r: Set[int] = set()
                rq: deque[int] = deque([tk])
                r3 = False
                r5 = False
                while rq and len(seen_r) < 40:
                    cur_r = rq.popleft()
                    if cur_r in seen_r:
                        continue
                    seen_r.add(cur_r)
                    if cur_r in resume_plus3:
                        r3 = True
                    if cur_r in resume_plus5:
                        r5 = True
                    blk_r = blk_map.get(cur_r)
                    if not blk_r:
                        continue
                    b_r, _ = split_z80_key(cur_r)
                    last_r = blk_r[-1]
                    nxt_r = (last_r.pc + last_r.size) & 0xFFFF
                    if last_r.flow in ("jump", "cond_jump") and last_r.target is not None:
                        nt = resolve_ptr(last_r.target, b_r)
                        if nt is not None:
                            rq.append(nt)
                    if last_r.flow in ("fallthrough", "cond_jump", "cond_ret", "call", "cond_call"):
                        nk = make_z80_key(nxt_r, b_r, rom_img.bank_start, rom_img.bank_end)
                        if nk in blk_map:
                            rq.append(nk)
                return r3, r5

            vis_sc: Set[Tuple[int, int]] = set()
            sq: deque[Tuple[int, int]] = deque(script_seeds)
            while sq:
                sb, sp = sq.popleft()
                if (sb, sp) in vis_sc or not rom_img.is_rom_addr(sp, sb):
                    continue
                if make_z80_key(sp, sb, rom_img.bank_start, rom_img.bank_end) in code_keys:
                    continue
                vis_sc.add((sb, sp))
                op = rom_img.read8(sp, sb)
                if op == 0xFE:
                    continue
                elif op == 0xFF:
                    nxt = rom_img.read16_le((sp + 1) & 0xFFFF, sb)
                    if rom_img.is_rom_addr(nxt, sb):
                        sq.append((sb, nxt))
                elif op == 0x00:
                    tgt = rom_img.read16_le((sp + 1) & 0xFFFF, sb)
                    ck = resolve_ptr(tgt, sb)
                    if ck is not None:
                        if ck not in all_entries and quick_clean(ck) and full_clean(ck, disallow_ext=True):
                            sp_key = make_z80_key(sp, sb, rom_img.bank_start, rom_img.bank_end)
                            all_entries[ck] = f"auto script 0x00 from {fmt_z80_key(sp_key)}"
                            discovered[ck] = all_entries[ck]
                            added_round += 1
                        if ck in blk_map:
                            r3, r5 = reaches_resume(ck)
                            if r3:
                                n3 = (sp + 3) & 0xFFFF
                                if (
                                    rom_img.is_banked_addr(sp) == rom_img.is_banked_addr(n3)
                                    and rom_img.is_rom_addr(n3, sb)
                                ):
                                    sq.append((sb, n3))
                            if r5:
                                n5 = (sp + 5) & 0xFFFF
                                if (
                                    rom_img.is_banked_addr(sp) == rom_img.is_banked_addr(n5)
                                    and rom_img.is_rom_addr(n5, sb)
                                ):
                                    sq.append((sb, n5))
                else:
                    nxt = (sp + 5) & 0xFFFF
                    if (
                        rom_img.is_banked_addr(sp) == rom_img.is_banked_addr(nxt)
                        and rom_img.is_rom_addr(nxt, sb)
                    ):
                        sq.append((sb, nxt))

        # 9) 3-byte `[bank, lo, hi]` cross-bank `JP (HL)` dispatch tables
        for src_key, _ in res.indirect_sites:
            ins = res.instructions.get(src_key)
            if ins is None or ins.op != "JP_IND" or ins.args != (("rr", "HL"),):
                continue
            cur_bank, _ = split_z80_key(src_key)
            win30 = lin_prev(src_key, 30)
            if len(win30) < 6:
                continue
            bank_wr_idx = -1
            for wi, pi in enumerate(win30):
                if _is_bank_write_instr(pi, bank_write_port, bank_write_addr):
                    bank_wr_idx = wi
            if bank_wr_idx < 0:
                continue
            tbl3: Optional[int] = None
            has_x3 = False
            for wi, pi in enumerate(win30[:bank_wr_idx]):
                v = _z80_ld16_imm(pi, "HL")
                if v is not None and rom_img.is_rom_addr(v, cur_bank):
                    tbl3 = v
                if pi.mnemonic == "ADD A,A" and wi + 1 < bank_wr_idx:
                    nxt_m = win30[wi + 1].mnemonic
                    if nxt_m.startswith("ADD A,"):
                        has_x3 = True
            post_mnems = [p.mnemonic for p in win30[bank_wr_idx + 1:]]
            has_ptr_fetch = (
                "INC HL" in post_mnems
                and "LD A,(HL)" in post_mnems
                and "LD H,(HL)" in post_mnems
                and "LD L,A" in post_mnems
            )
            if tbl3 is None or not (has_x3 or has_ptr_fetch):
                continue
            if not rom_img.is_rom_addr(tbl3, cur_bank):
                continue
            tbl_in_bank = rom_img.is_banked_addr(tbl3)
            for i in range(64):
                ea = (tbl3 + i * 3) & 0xFFFF
                ea1 = (ea + 1) & 0xFFFF
                ea2 = (ea + 2) & 0xFFFF
                if (
                    rom_img.is_banked_addr(ea) != tbl_in_bank
                    or rom_img.is_banked_addr(ea1) != tbl_in_bank
                    or rom_img.is_banked_addr(ea2) != tbl_in_bank
                ):
                    break
                if (
                    not rom_img.is_rom_addr(ea, cur_bank)
                    or not rom_img.is_rom_addr(ea1, cur_bank)
                    or not rom_img.is_rom_addr(ea2, cur_bank)
                ):
                    break
                if (
                    make_z80_key(ea, cur_bank, rom_img.bank_start, rom_img.bank_end) in code_keys
                    or make_z80_key(ea1, cur_bank, rom_img.bank_start, rom_img.bank_end) in code_keys
                    or make_z80_key(ea2, cur_bank, rom_img.bank_start, rom_img.bank_end) in code_keys
                ):
                    break
                raw_bank = rom_img.read8(ea, cur_bank)
                tgt_pc = rom_img.read16_le(ea1, cur_bank)
                tgt_bank = (raw_bank >> bank_shift) & bank_mask
                if tgt_pc < 0x0040:
                    break
                if rom_img.is_banked_addr(tgt_pc):
                    if tgt_bank not in rom_img.banks:
                        break
                    tkey = make_z80_key(tgt_pc, tgt_bank, rom_img.bank_start, rom_img.bank_end)
                else:
                    tkey = tgt_pc
                if not rom_img.is_rom_key(tkey):
                    break
                if tkey in code_keys and tkey not in res.instructions:
                    break
                if not quick_clean(tkey) or not full_clean(tkey, disallow_ext=True):
                    break
                if tkey not in all_entries:
                    all_entries[tkey] = f"auto 3B bank:ptr table 0x{tbl3:04X} via {fmt_z80_key(src_key)}"
                    discovered[tkey] = all_entries[tkey]
                    added_round += 1

        # 10) Dynamic-bank `RST` inline tables (e.g. `LD A,(IX+d); CALL bank_helper; LD A,(IX+e); RST 0x18`)
        bank_helpers_h = _detect_bank_helpers(res, bank_write_port, bank_write_addr)
        if rom_img.banks and (bank_write_port is not None or bank_write_addr is not None or bank_helpers_h):
            def _is_dyn_rst_entry(b_cand: int, addr_cand: int) -> int:
                vb = rom_img.view_for_bank(b_cand)
                ovb = rom_img.op_view_for_bank(b_cand)
                i0 = decode_z80(vb, addr_cand, op_mem=ovb)
                if i0.size == 0 or i0.flow == "illegal":
                    return 0
                i1 = decode_z80(vb, (addr_cand + i0.size) & 0xFFFF, op_mem=ovb)
                if i1.size == 0 or i1.flow == "illegal":
                    return 0
                def _is_ix_ld_a(ins_x: Z80Instr) -> bool:
                    return (
                        ins_x.op == "LD8"
                        and len(ins_x.args) == 2
                        and ins_x.args[0] == ("r", "A")
                        and ins_x.args[1][0] == "ind_d"
                        and ins_x.args[1][1] in ("IX", "IY")
                    )
                if _is_ix_ld_a(i0) and i1.flow == "rst" and i1.target in nr_rst:
                    return 2
                if i0.flow in ("call", "jump") and i0.target is not None and rom_img.is_banked_addr(i0.target):
                    if rom_img.is_rom_addr(i0.target, b_cand):
                        t0 = decode_z80(vb, i0.target, op_mem=ovb)
                        if t0.size > 0 and t0.flow != "illegal":
                            t1 = decode_z80(vb, (i0.target + t0.size) & 0xFFFF, op_mem=ovb)
                            if _is_ix_ld_a(t0) and t1.flow == "rst" and t1.target in nr_rst:
                                return 2
                if _is_ix_ld_a(i0) and i1.op in ("OR", "CP"):
                    return 1
                return 0

            for src_key, _ in res.indirect_sites:
                ins = res.instructions.get(src_key)
                if ins is None or ins.flow != "rst" or ins.target not in nr_rst:
                    continue
                cur_bank, cur_pc = split_z80_key(src_key)
                if cur_bank != 0 or rom_img.is_banked_addr(cur_pc):
                    continue
                win8 = lin_prev(src_key, 8)
                has_dyn_switch = False
                for wi, pi in enumerate(win8):
                    is_sw = _is_bank_write_instr(pi, bank_write_port, bank_write_addr) or (
                        pi.flow == "call" and pi.target is not None and pi.target in bank_helpers_h
                    )
                    if is_sw and wi > 0:
                        prev_i = win8[wi - 1]
                        if (
                            prev_i.op == "LD8"
                            and len(prev_i.args) == 2
                            and prev_i.args[0] == ("r", "A")
                            and prev_i.args[1][0] in ("ind_d", "ind_rr")
                        ):
                            has_dyn_switch = True
                            break
                if not has_dyn_switch:
                    continue
                tbl = (ins.pc + ins.size) & 0xFFFF
                for i in range(48):
                    ea = (tbl + i * 2) & 0xFFFF
                    ea1 = (ea + 1) & 0xFFFF
                    if rom_img.is_banked_addr(ea) or rom_img.is_banked_addr(ea1):
                        break
                    if not rom_img.is_rom_addr(ea, 0) or not rom_img.is_rom_addr(ea1, 0):
                        break
                    if ea in code_keys or ea1 in code_keys:
                        break
                    val = rom_img.read16_le(ea, 0)
                    if val < 0x0040 or val >= 0xC000:
                        break
                    chosen: Optional[int] = None
                    if not rom_img.is_banked_addr(val):
                        if (
                            rom_img.is_rom_key(val)
                            and not (val in code_keys and val not in res.instructions)
                            and quick_clean(val)
                            and full_clean(val, disallow_ext=True)
                        ):
                            chosen = val
                    else:
                        tier2: List[int] = []
                        tier1: List[int] = []
                        clean_b: List[int] = []
                        for b_cand in sorted(rom_img.banks):
                            tk = make_z80_key(val, b_cand, rom_img.bank_start, rom_img.bank_end)
                            if (
                                not rom_img.is_rom_key(tk)
                                or (tk in code_keys and tk not in res.instructions)
                                or not quick_clean(tk)
                                or not full_clean(tk, disallow_ext=True)
                            ):
                                continue
                            clean_b.append(tk)
                            sc = _is_dyn_rst_entry(b_cand, val)
                            if sc == 2:
                                tier2.append(tk)
                            elif sc == 1:
                                tier1.append(tk)
                        if len(tier2) == 1:
                            chosen = tier2[0]
                        elif not tier2 and len(tier1) == 1:
                            chosen = tier1[0]
                        elif not tier2 and not tier1 and len(clean_b) == 1:
                            chosen = clean_b[0]
                    if chosen is not None and chosen not in all_entries:
                        all_entries[chosen] = f"auto dyn-bank RST 0x{ins.target:02X} table at 0x{tbl:04X}"
                        discovered[chosen] = all_entries[chosen]
                        added_round += 1

        # 11) Double-indirect `(IX+d..d+1)+1` 5-byte animation descriptor walker
        anim_ix_offsets: Set[int] = set()
        for src_key, _ in res.indirect_sites:
            ins = res.instructions.get(src_key)
            if ins is None or ins.op != "JP_IND" or ins.args != (("rr", "HL"),):
                continue
            win14 = lin_prev(src_key, 14)
            mnems14 = [p.mnemonic for p in win14]
            # Check ordered subsequence: INC HL, LD E,(HL), INC HL, LD D,(HL), EX DE,HL
            seq_need = ("INC HL", "LD E,(HL)", "INC HL", "LD D,(HL)", "EX DE,HL")
            pos_m = 0
            for target_m in seq_need:
                try:
                    pos_m = mnems14.index(target_m, pos_m) + 1
                except ValueError:
                    pos_m = -1
                    break
            if pos_m < 0:
                continue
            for wi in range(len(win14) - 1):
                a_i, b_i = win14[wi], win14[wi + 1]
                if (
                    a_i.op == "LD8" and b_i.op == "LD8"
                    and len(a_i.args) == 2 and len(b_i.args) == 2
                    and a_i.args[0] == ("r", "L") and b_i.args[0] == ("r", "H")
                    and a_i.args[1][0] == "ind_d" and b_i.args[1][0] == "ind_d"
                    and a_i.args[1][1] == "IX" and b_i.args[1][1] == "IX"
                    and int(b_i.args[1][2]) == int(a_i.args[1][2]) + 1
                ):
                    anim_ix_offsets.add(int(a_i.args[1][2]))

        if anim_ix_offsets:
            for d_off in sorted(anim_ix_offsets):
                # Identify blocks storing `(IX+d_off),L ; (IX+d_off+1),H`
                store_blocks: Set[int] = set()
                for sk, blk in res.blocks:
                    for wi in range(len(blk) - 1):
                        if (
                            blk[wi].mnemonic == f"LD (IX+{d_off}),L"
                            and blk[wi + 1].mnemonic == f"LD (IX+{d_off + 1}),H"
                        ):
                            store_blocks.add(sk)
                            break
                # Identify word-table loader helpers (RST 0x30 / ADD16+deref -> EX DE,HL -> store_blocks)
                anim_helpers: Set[int] = set()
                for sk, blk in res.blocks:
                    cb, spc = split_z80_key(sk)
                    if cb != 0 or rom_img.is_banked_addr(spc) or not blk:
                        continue
                    # Follow up to 4 contiguous blocks / fallthrough after RST 0x30 or ADD16
                    seq_ins: List[Z80Instr] = list(blk)
                    cur_k = sk
                    cur_blk = blk
                    for _ in range(3):
                        last_i = cur_blk[-1]
                        if last_i.flow in ("rst", "fallthrough", "cond_jump", "cond_ret", "call", "cond_call"):
                            nxt_k = make_z80_key((last_i.pc + last_i.size) & 0xFFFF, cb, rom_img.bank_start, rom_img.bank_end)
                            nxt_b = blk_map.get(nxt_k)
                            if nxt_b:
                                seq_ins.extend(nxt_b)
                                cur_k = nxt_k
                                cur_blk = nxt_b
                                continue
                        elif last_i.flow == "jump" and last_i.target is not None:
                            tk = resolve_ptr(last_i.target, cb)
                            if tk is not None and tk in blk_map and tk != cur_k:
                                nxt_b = blk_map[tk]
                                seq_ins.extend(nxt_b)
                                cur_k = tk
                                cur_blk = nxt_b
                                continue
                        break
                    if len(seq_ins) > 12:
                        seq_ins = seq_ins[:12]
                    has_lookup = any(
                        (i.flow == "rst" and i.target == 0x30) or i.op == "ADD16"
                        for i in seq_ins
                    )
                    has_ex = any(i.mnemonic == "EX DE,HL" for i in seq_ins)
                    if not (has_lookup and has_ex):
                        continue
                    seq_mnems = [i.mnemonic for i in seq_ins]
                    has_store = any(
                        seq_mnems[wi] == f"LD (IX+{d_off}),L"
                        and seq_mnems[wi + 1] == f"LD (IX+{d_off + 1}),H"
                        for wi in range(len(seq_mnems) - 1)
                    )
                    if has_store:
                        anim_helpers.add(spc)

                anim_seeds: Set[Tuple[int, int]] = set()
                for sk, blk in res.blocks:
                    cb, _ = split_z80_key(sk)
                    for wi, pi in enumerate(blk):
                        # (1) Direct `LD HL, imm16` before `LD (IX+d),L; LD (IX+d+1),H`
                        if (
                            wi + 1 < len(blk)
                            and pi.mnemonic == f"LD (IX+{d_off}),L"
                            and blk[wi + 1].mnemonic == f"LD (IX+{d_off + 1}),H"
                        ):
                            pk = make_z80_key(pi.pc, cb, rom_img.bank_start, rom_img.bank_end)
                            for prev in reversed(lin_prev(pk, 6)):
                                v = _z80_ld16_imm(prev, "HL")
                                if v is not None and rom_img.is_rom_addr(v, cb):
                                    anim_seeds.add((cb, v))
                                    break
                        # (2) `LD HL, tbl` before `CALL/JP anim_helper`
                        if (
                            anim_helpers
                            and pi.flow in ("call", "cond_call", "jump", "cond_jump")
                            and pi.target in anim_helpers
                        ):
                            pk = make_z80_key(pi.pc, cb, rom_img.bank_start, rom_img.bank_end)
                            tbl_hl: Optional[int] = None
                            for prev in reversed(lin_prev(pk, 6)):
                                v = _z80_ld16_imm(prev, "HL")
                                if v is not None:
                                    tbl_hl = v
                                    break
                            if tbl_hl is not None and rom_img.is_rom_addr(tbl_hl, cb):
                                t_in_b = rom_img.is_banked_addr(tbl_hl)
                                for ti in range(64):
                                    ea = (tbl_hl + ti * 2) & 0xFFFF
                                    ea1 = (ea + 1) & 0xFFFF
                                    if rom_img.is_banked_addr(ea) != t_in_b or rom_img.is_banked_addr(ea1) != t_in_b:
                                        break
                                    if not rom_img.is_rom_addr(ea, cb) or not rom_img.is_rom_addr(ea1, cb):
                                        break
                                    if (
                                        make_z80_key(ea, cb, rom_img.bank_start, rom_img.bank_end) in code_keys
                                        or make_z80_key(ea1, cb, rom_img.bank_start, rom_img.bank_end) in code_keys
                                    ):
                                        break
                                    ap = rom_img.read16_le(ea, cb)
                                    if not rom_img.is_rom_addr(ap, cb):
                                        break
                                    anim_seeds.add((cb, ap))
                        # (3) `LD HL, tbl` before `EX DE,HL; LD E,(HL); INC HL; LD D,(HL); LD (IX+d),E; LD (IX+d+1),D`
                        if (
                            wi + 5 < len(blk)
                            and pi.mnemonic == "EX DE,HL"
                            and blk[wi + 1].mnemonic == "LD E,(HL)"
                            and blk[wi + 2].mnemonic == "INC HL"
                            and blk[wi + 3].mnemonic == "LD D,(HL)"
                            and blk[wi + 4].mnemonic == f"LD (IX+{d_off}),E"
                            and blk[wi + 5].mnemonic == f"LD (IX+{d_off + 1}),D"
                        ):
                            pk = make_z80_key(pi.pc, cb, rom_img.bank_start, rom_img.bank_end)
                            for prev in reversed(lin_prev(pk, 8)):
                                v = _z80_ld16_imm(prev, "HL")
                                if v is not None and rom_img.is_rom_addr(v, cb):
                                    t_in_b = rom_img.is_banked_addr(v)
                                    for ti in range(64):
                                        ea = (v + ti * 2) & 0xFFFF
                                        ea1 = (ea + 1) & 0xFFFF
                                        if rom_img.is_banked_addr(ea) != t_in_b or rom_img.is_banked_addr(ea1) != t_in_b:
                                            break
                                        if not rom_img.is_rom_addr(ea, cb) or not rom_img.is_rom_addr(ea1, cb):
                                            break
                                        if (
                                            make_z80_key(ea, cb, rom_img.bank_start, rom_img.bank_end) in code_keys
                                            or make_z80_key(ea1, cb, rom_img.bank_start, rom_img.bank_end) in code_keys
                                        ):
                                            break
                                        ap = rom_img.read16_le(ea, cb)
                                        if not rom_img.is_rom_addr(ap, cb):
                                            break
                                        anim_seeds.add((cb, ap))
                                    break

                vis_anim: Set[Tuple[int, int]] = set()
                aq: deque[Tuple[int, int]] = deque(anim_seeds)
                while aq:
                    ab, ap = aq.popleft()
                    if (ab, ap) in vis_anim:
                        continue
                    ap_in_b = rom_img.is_banked_addr(ap)
                    ok_span = True
                    for off in range(5):
                        addr_o = (ap + off) & 0xFFFF
                        if (
                            rom_img.is_banked_addr(addr_o) != ap_in_b
                            or not rom_img.is_rom_addr(addr_o, ab)
                            or make_z80_key(addr_o, ab, rom_img.bank_start, rom_img.bank_end) in code_keys
                        ):
                            ok_span = False
                            break
                    if not ok_span:
                        continue
                    vis_anim.add((ab, ap))
                    dur_flags = rom_img.read8(ap, ab)
                    fn = rom_img.read16_le((ap + 1) & 0xFFFF, ab)
                    tkey = resolve_ptr(fn, ab)
                    if (
                        tkey is None
                        or (tkey in code_keys and tkey not in res.instructions)
                        or not quick_clean(tkey)
                        or not full_clean(tkey, disallow_ext=True)
                    ):
                        continue
                    if tkey not in all_entries:
                        all_entries[tkey] = f"auto IX+{d_off} anim draw ptr via 0x{ap:04X}"
                        discovered[tkey] = all_entries[tkey]
                        added_round += 1
                    if dur_flags & 0x80:
                        np_ea = (ap + 5) & 0xFFFF
                        np_ea1 = (ap + 6) & 0xFFFF
                        if (
                            rom_img.is_banked_addr(np_ea) == ap_in_b
                            and rom_img.is_banked_addr(np_ea1) == ap_in_b
                            and rom_img.is_rom_addr(np_ea, ab)
                            and rom_img.is_rom_addr(np_ea1, ab)
                        ):
                            nxt_p = rom_img.read16_le(np_ea, ab)
                            if rom_img.is_rom_addr(nxt_p, ab) and (ab, nxt_p) not in vis_anim:
                                aq.append((ab, nxt_p))
                    else:
                        nxt_p = (ap + 5) & 0xFFFF
                        if rom_img.is_banked_addr(nxt_p) == ap_in_b and rom_img.is_rom_addr(nxt_p, ab):
                            if (ab, nxt_p) not in vis_anim:
                                aq.append((ab, nxt_p))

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
            noreturn_calls=nr_calls,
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
                    noreturn_calls=nr_calls,
                )
                if not r.illegal_sites:
                    del discovered[tk]
                    break
                all_entries[tk] = discovered[tk]

    return discovered



# ---------------------------------------------------------------------------
# MOS 6502 / Ricoh RP2A03 automatic jump-table harvester
# ---------------------------------------------------------------------------

def _m6502_bound_imm(ins: M6502Instr) -> Optional[int]:
    if ins.mode == "imm" and isinstance(ins.operand, int):
        if ins.mnemonic == "AND" and ins.operand < 64:
            return ins.operand + 1
        if ins.mnemonic == "CMP" and 1 <= ins.operand < 64:
            return ins.operand
    return None


def harvest_m6502_entries(
    rom_bytes: bytes,
    existing_entries: Dict[int, str],
    *,
    rom_base: int = 0x8000,
    noreturn_calls: Iterable[int] | None = None,
    max_rounds: int = 24,
    opcodes: bytes | None = None,
) -> Dict[int, str]:
    """Iteratively discover new MOS 6502 jump-table entries not already in `existing_entries`.

    Patterns covered (all strictly verified with zero new illegal sites):
      1) Auto-detected inline `JSR` jump-table dispatchers (e.g. SMB JumpEngine)
      2) Split lo/hi and interleaved stride-2 tables feeding `JMP ($zp)`
      3) `PHA; ...; PHA; RTS` trick (both split lo/hi tables and immediate targets)
      4) RAM state-machine dataflow (`JMP ($ram)` <- `STA ram` / `STA ram+1`)
    """
    rom_base &= 0xFFFF
    rom_end = min(0x10000, rom_base + len(rom_bytes))
    code_end = min(rom_end, 0xFFFA)  # exclude 6502 hardware vectors $FFFA-$FFFF
    mem = bytearray(0x10000)
    mem[rom_base:rom_end] = rom_bytes[: rom_end - rom_base]
    mem_b = bytes(mem)
    op_mem_b: bytes | None = None
    if opcodes is not None:
        op_mem = bytearray(mem_b)
        op_mem[rom_base:rom_end] = opcodes[: rom_end - rom_base]
        op_mem_b = bytes(op_mem)

    def in_rom(addr: int) -> bool:
        return rom_base <= addr < rom_end

    def in_code_rom(addr: int) -> bool:
        return rom_base <= addr < code_end

    nr_calls: Set[int] = {a & 0xFFFF for a in noreturn_calls} if noreturn_calls is not None else set()
    all_entries: Dict[int, str] = {
        a & 0xFFFF: c for a, c in existing_entries.items() if in_code_rom(a & 0xFFFF)
    }
    discovered: Dict[int, str] = {}
    clean_cache: Dict[Tuple[int, bool], bool] = {}

    def quick_clean(addr: int) -> bool:
        if not in_code_rom(addr):
            return False
        cur = addr
        for _ in range(32):
            if not in_code_rom(cur):
                return False
            ins = decode_m6502(mem_b, cur, opcodes=op_mem_b)
            if ins.flow == "illegal" or ins.size == 0:
                return False
            if ins.flow in ("ret", "jump", "cond_jump", "ind_jump", "brk"):
                return True
            if ins.flow == "call" and ins.target in nr_calls:
                return True
            cur = (cur + ins.size) & 0xFFFF
        return True

    def full_clean(addr: int, *, disallow_ext: bool = True) -> bool:
        ck = (addr, disallow_ext)
        if ck not in clean_cache:
            r = analyze_m6502(
                rom_bytes,
                rom_base=rom_base,
                extra_entries=[addr],
                noreturn_calls=nr_calls,
                include_vectors=False,
                opcodes=opcodes,
            )
            ok = (len(r.illegal_sites) == 0 and len(r.instructions) > 0)
            if ok and disallow_ext and r.external_targets:
                # Cross-bank tail calls/jumps from fixed ROM into the switchable ROM
                # bank window are valid even when the active bank isn't statically known.
                if any(not rom_img.is_banked_addr(tgt) for _, tgt, _ in r.external_targets):
                    ok = False
            clean_cache[ck] = ok
        return clean_cache[ck]

    base_check = analyze_m6502(
        rom_bytes,
        rom_base=rom_base,
        extra_entries=sorted(all_entries.keys()),
        noreturn_calls=nr_calls,
        opcodes=opcodes,
    )
    base_illeg = set(base_check.illegal_sites)

    def _scan_split_table(
        tbl_lo: int,
        tbl_hi: int,
        code_bytes: Set[int],
        instr_starts: Dict[int, M6502Instr],
        tag: str,
        *,
        rts_plus_one: bool = False,
        max_ent: int = 64,
    ) -> int:
        added = 0
        seen: Set[int] = set()
        stride = 2 if tbl_hi == ((tbl_lo + 1) & 0xFFFF) else 1
        for i in range(max_ent):
            ea_lo = (tbl_lo + i * stride) & 0xFFFF
            ea_hi = (tbl_hi + i * stride) & 0xFFFF
            if not in_rom(ea_lo) or not in_rom(ea_hi):
                break
            if ea_lo in code_bytes or ea_hi in code_bytes:
                break
            val = mem_b[ea_lo] | (mem_b[ea_hi] << 8)
            if rts_plus_one:
                val = (val + 1) & 0xFFFF
            if not in_code_rom(val):
                break
            if val in seen:
                continue
            if val in code_bytes and val not in instr_starts:
                break
            if not quick_clean(val) or not full_clean(val):
                break
            seen.add(val)
            if val not in all_entries:
                all_entries[val] = tag
                discovered[val] = tag
                added += 1
        return added

    for _ in range(max_rounds):
        res = analyze_m6502(
            rom_bytes,
            rom_base=rom_base,
            extra_entries=sorted(all_entries.keys()),
            noreturn_calls=nr_calls,
            opcodes=opcodes,
        )
        code_bytes: Set[int] = set()
        pc_to_blk: Dict[int, Tuple[List[M6502Instr], int]] = {}
        for _, blk in res.blocks.items():
            for idx, ins in enumerate(blk):
                pc_to_blk[ins.pc] = (blk, idx)
                for off in range(ins.size):
                    code_bytes.add((ins.pc + off) & 0xFFFF)

        # Pattern 1: Auto-detect inline `JSR` jump-table dispatchers
        inline_helpers: Set[int] = set()
        inline_blk_pcs: Set[int] = set()
        for sk, blk in res.blocks.items():
            if not blk:
                continue
            pla_cnt = sum(1 for i in blk if i.mnemonic == "PLA")
            pha_cnt = sum(1 for i in blk if i.mnemonic == "PHA")
            has_indy = any(i.mnemonic == "LDA" and i.mode == "indy" for i in blk)
            ends_dispatch = (blk[-1].flow == "ind_jump") or (blk[-1].mnemonic == "RTS" and pha_cnt >= 2)
            if pla_cnt >= 2 and has_indy and ends_dispatch:
                inline_helpers.add(sk)
                for i in blk:
                    inline_blk_pcs.add(i.pc)

        auto_nr = [
            sk for sk in inline_helpers
            if sk not in nr_calls
            and any(ins.flow == "call" and ins.target == sk for ins in res.instructions.values())
        ]
        if auto_nr:
            nr_calls.update(auto_nr)
            clean_cache.clear()
            continue

        added_round = 0
        all_inline = inline_helpers | nr_calls

        # Harvest inline 16-bit LE pointer tables immediately after `JSR helper`
        for pc, ins in sorted(res.instructions.items()):
            if ins.flow != "call" or ins.target not in all_inline:
                continue
            if pc not in pc_to_blk:
                continue
            blk, idx = pc_to_blk[pc]
            tbl = (pc + ins.size) & 0xFFFF
            max_ent = 64
            for pi in blk[max(0, idx - 8) : idx]:
                bnd = _m6502_bound_imm(pi)
                if bnd is not None:
                    max_ent = min(max_ent, bnd)
            seen_tgts: Set[int] = set()
            tag = f"auto inline JSR 0x{ins.target:04X} table at 0x{tbl:04X}"
            for i in range(max_ent):
                ea = (tbl + i * 2) & 0xFFFF
                ea1 = (ea + 1) & 0xFFFF
                if not in_rom(ea) or not in_rom(ea1):
                    break
                if ea in code_bytes or ea1 in code_bytes:
                    break
                val = mem_b[ea] | (mem_b[ea1] << 8)
                if not in_code_rom(val):
                    break
                if val in seen_tgts:
                    continue
                if val in code_bytes and val not in res.instructions:
                    break
                if not quick_clean(val) or not full_clean(val):
                    break
                seen_tgts.add(val)
                if val not in all_entries:
                    all_entries[val] = tag
                    discovered[val] = tag
                    added_round += 1

        # Pattern 2A: Split lo/hi tables feeding `JMP ($zp)`
        ram_jp_slots: Dict[int, int] = {}
        for src_pc, _ in res.indirect_sites:
            if src_pc in inline_blk_pcs or src_pc not in pc_to_blk:
                continue
            ins = res.instructions.get(src_pc)
            if ins is None or ins.mode != "ind" or not isinstance(ins.operand, int):
                continue
            ptr_addr = ins.operand & 0xFFFF
            if not in_rom(ptr_addr):
                ram_jp_slots[ptr_addr] = src_pc

            blk, idx = pc_to_blk[src_pc]
            tbl_lo: Optional[Tuple[int, str]] = None
            tbl_hi: Optional[Tuple[int, str]] = None
            last_lda_tbl: Optional[Tuple[int, str]] = None
            for pi in blk[max(0, idx - 16) : idx]:
                if pi.mnemonic == "LDA" and pi.mode in ("absx", "absy") and isinstance(pi.operand, int) and in_rom(pi.operand):
                    last_lda_tbl = (pi.operand, pi.mode)
                elif pi.mnemonic == "STA" and pi.mode in ("zp", "abs") and isinstance(pi.operand, int):
                    if pi.operand == ptr_addr and last_lda_tbl is not None:
                        tbl_lo = last_lda_tbl
                    elif pi.operand == ((ptr_addr + 1) & 0xFFFF) and last_lda_tbl is not None:
                        tbl_hi = last_lda_tbl
                    last_lda_tbl = None
                elif pi.mnemonic == "LDA":
                    last_lda_tbl = None
            if tbl_lo is not None and tbl_hi is not None and tbl_lo[1] == tbl_hi[1]:
                tag = f"auto split JMP (${ptr_addr:04X}) table 0x{tbl_lo[0]:04X}/0x{tbl_hi[0]:04X} via 0x{src_pc:04X}"
                added_round += _scan_split_table(tbl_lo[0], tbl_hi[0], code_bytes, res.instructions, tag)

        # Pattern 2B: RTS-trick dispatch (`PHA; ...; PHA; RTS`), including fallthrough into shared RTS
        fall_to_rts: Dict[int, List[M6502Instr]] = {}
        for _, pblk in res.blocks.items():
            if not pblk or pblk[-1].flow in ("jump", "ret", "ind_jump", "brk", "illegal"):
                continue
            nxt = (pblk[-1].pc + pblk[-1].size) & 0xFFFF
            if nxt in res.instructions and res.instructions[nxt].mnemonic == "RTS":
                fall_to_rts.setdefault(nxt, []).append(pblk)

        rts_windows: List[Tuple[int, List[M6502Instr]]] = []
        for sk, blk in res.blocks.items():
            if sk in inline_helpers or not blk or blk[-1].mnemonic != "RTS":
                continue
            if len(blk) >= 4:
                rts_windows.append((blk[-1].pc, blk[max(0, len(blk) - 15) : len(blk) - 1]))
            elif sk in fall_to_rts:
                for pblk in fall_to_rts[sk]:
                    if len(pblk) >= 3:
                        rts_windows.append((sk, pblk[max(0, len(pblk) - 15) :]))

        for rts_pc, window in rts_windows:
            pushes: List[Tuple[str, object]] = []
            last_lda: Optional[Tuple[str, object]] = None
            for pi in window:
                if pi.mnemonic == "LDA" and pi.mode in ("imm", "absx", "absy") and isinstance(pi.operand, int):
                    last_lda = (pi.mode, pi.operand)
                elif pi.mnemonic == "PHA" and last_lda is not None:
                    pushes.append(last_lda)
                    last_lda = None
                elif pi.mnemonic in ("LDA", "PLA", "TXA", "TYA"):
                    last_lda = None
            if len(pushes) >= 2:
                hi_src, lo_src = pushes[-2], pushes[-1]
                if hi_src[0] == lo_src[0] == "imm":
                    val = (((int(hi_src[1]) << 8) | int(lo_src[1])) + 1) & 0xFFFF
                    if in_code_rom(val) and not (val in code_bytes and val not in res.instructions):
                        if val not in all_entries and quick_clean(val) and full_clean(val):
                            all_entries[val] = f"auto RTS imm ptr via 0x{rts_pc:04X}"
                            discovered[val] = all_entries[val]
                            added_round += 1
                elif hi_src[0] in ("absx", "absy") and hi_src[0] == lo_src[0]:
                    t_hi, t_lo = int(hi_src[1]), int(lo_src[1])
                    if in_rom(t_lo) and in_rom(t_hi):
                        tag = f"auto RTS split table 0x{t_lo:04X}/0x{t_hi:04X} via 0x{rts_pc:04X}"
                        added_round += _scan_split_table(
                            t_lo, t_hi, code_bytes, res.instructions, tag, rts_plus_one=True
                        )

        # Pattern 3: RAM state-machine dataflow (`JMP ($ram)` <- `STA ram` / `STA ram+1`)
        if ram_jp_slots:
            for _, blk in res.blocks.items():
                lo_write: Dict[int, Tuple[int, str, int]] = {}
                hi_write: Dict[int, Tuple[int, str, int]] = {}
                last_lda: Optional[Tuple[str, int]] = None
                for idx, pi in enumerate(blk):
                    if pi.mnemonic == "LDA" and pi.mode in ("imm", "absx", "absy") and isinstance(pi.operand, int):
                        last_lda = (pi.mode, pi.operand)
                    elif pi.mnemonic == "STA" and pi.mode in ("zp", "abs") and isinstance(pi.operand, int) and last_lda is not None:
                        dst = pi.operand & 0xFFFF
                        if dst in ram_jp_slots:
                            lo_write[dst] = (idx, last_lda[0], last_lda[1])
                        elif ((dst - 1) & 0xFFFF) in ram_jp_slots:
                            hi_write[(dst - 1) & 0xFFFF] = (idx, last_lda[0], last_lda[1])
                        last_lda = None
                    elif pi.mnemonic in ("LDA", "PLA", "TXA", "TYA"):
                        last_lda = None

                for ram_addr in set(lo_write.keys()) & set(hi_write.keys()):
                    i_lo, m_lo, v_lo = lo_write[ram_addr]
                    i_hi, m_hi, v_hi = hi_write[ram_addr]
                    if abs(i_lo - i_hi) > 10:
                        continue
                    if m_lo == m_hi == "imm":
                        val = ((v_hi << 8) | v_lo) & 0xFFFF
                        if in_code_rom(val) and not (val in code_bytes and val not in res.instructions):
                            if val not in all_entries and quick_clean(val) and full_clean(val):
                                all_entries[val] = f"auto RAM[${ram_addr:04X}] ptr via 0x{blk[max(i_lo, i_hi)].pc:04X}"
                                discovered[val] = all_entries[val]
                                added_round += 1
                    elif m_lo in ("absx", "absy") and m_lo == m_hi and in_rom(v_lo) and in_rom(v_hi):
                        tag = f"auto RAM[${ram_addr:04X}] split table 0x{v_lo:04X}/0x{v_hi:04X}"
                        added_round += _scan_split_table(v_lo, v_hi, code_bytes, res.instructions, tag)

        if added_round == 0:
            break

    # Final safety verification: ensure no NEW illegal sites were introduced
    if discovered:
        check = analyze_m6502(
            rom_bytes,
            rom_base=rom_base,
            extra_entries=sorted(all_entries.keys()),
            noreturn_calls=nr_calls,
            opcodes=opcodes,
        )
        new_illeg = set(check.illegal_sites) - base_illeg
        if new_illeg:
            for addr in list(discovered.keys()):
                del all_entries[addr]
                r = analyze_m6502(
                    rom_bytes,
                    rom_base=rom_base,
                    extra_entries=sorted(all_entries.keys()),
                    noreturn_calls=nr_calls,
                    opcodes=opcodes,
                )
                if not (set(r.illegal_sites) - base_illeg):
                    del discovered[addr]
                    break
                all_entries[addr] = discovered[addr]

    return discovered


# ---------------------------------------------------------------------------
# Signetics 2650 automatic jump-table harvester
# ---------------------------------------------------------------------------

def harvest_s2650_entries(
    rom: bytes,
    existing_entries: Dict[int, str],
    *,
    rom_ranges: Tuple[Tuple[int, int], ...] | None = None,
    initial_seeds: Iterable[int] = (0x0000,),
    max_rounds: int = 12,
) -> Dict[int, str]:
    """Iteratively discover new S2650 jump-table entries (BXA/BSXA & indirect tables)."""
    if rom_ranges is None:
        ranges: Tuple[Tuple[int, int], ...] = ((0x0000, min(len(rom), 0x8000)),)
    else:
        ranges = rom_ranges

    def in_rom(addr: int) -> bool:
        a = addr & S2650_AMSK
        return any(lo <= a < hi for lo, hi in ranges)

    all_entries: Dict[int, str] = {a & S2650_AMSK: c for a, c in existing_entries.items() if in_rom(a)}
    discovered: Dict[int, str] = {}
    base_res = analyze_s2650(
        rom,
        rom_ranges=ranges,
        extra_entries=sorted(all_entries.keys()),
        initial_seeds=initial_seeds,
    )
    base_illeg = {ins.addr for ins in base_res.illegal_sites}

    def full_clean(addr: int) -> bool:
        a = addr & S2650_AMSK
        if not in_rom(a):
            return False
        r = analyze_s2650(rom, rom_ranges=ranges, extra_entries=[a], initial_seeds=[a])
        return len(r.illegal_sites) == 0 and len(r.instructions) > 0

    for _ in range(max_rounds):
        res = analyze_s2650(
            rom,
            rom_ranges=ranges,
            extra_entries=sorted(all_entries.keys()),
            initial_seeds=initial_seeds,
        )
        added_round = 0

        for ins in res.indirect_sites:
            if ins.target is None:
                continue
            base = ins.target & S2650_AMSK
            if not in_rom(base):
                continue

            # Direct BXA/BSXA instruction table (e.g., BCTA/BSTA 3-byte slots or BCTR/BSTR 2-byte slots)
            if ins.mnemonic in ("BXA", "BSXA") and not ins.indirect:
                # Try 3-byte branch-table slots first
                pos = base
                count = 0
                while count < 64 and in_rom(pos) and in_rom(pos + 2):
                    slot = decode_s2650(rom, pos)
                    if slot.opcode in (0x1F, 0x3F) and slot.target is not None and not slot.indirect and in_rom(slot.target):
                        if pos not in all_entries and full_clean(pos):
                            all_entries[pos] = f"auto {ins.mnemonic} slot via 0x{ins.addr:04X}"
                            discovered[pos] = all_entries[pos]
                            added_round += 1
                        pos = (pos & S2650_PAGE) | ((pos + 3) & S2650_PMSK)
                        count += 1
                    else:
                        break
                if count == 0:
                    # Try 2-byte relative branch-table slots
                    pos = base
                    while count < 64 and in_rom(pos) and in_rom(pos + 1):
                        slot = decode_s2650(rom, pos)
                        if slot.opcode in (0x1B, 0x3B) and slot.target is not None and not slot.indirect and in_rom(slot.target):
                            if pos not in all_entries and full_clean(pos):
                                all_entries[pos] = f"auto {ins.mnemonic} rel-slot via 0x{ins.addr:04X}"
                                discovered[pos] = all_entries[pos]
                                added_round += 1
                            pos = (pos & S2650_PAGE) | ((pos + 2) & S2650_PMSK)
                            count += 1
                        else:
                            break
            elif ins.indirect:
                # Single indirect pointer in ROM (e.g. BCTA @ptr / BSTA @ptr)
                if in_rom(base) and in_rom((base & S2650_PAGE) | ((base + 1) & S2650_PMSK)):
                    hi = rom[base]
                    lo = rom[(base & S2650_PAGE) | ((base + 1) & S2650_PMSK)]
                    tgt = ((hi << 8) | lo) & S2650_AMSK
                    if (hi & 0x80) == 0 and in_rom(tgt) and tgt not in all_entries and full_clean(tgt):
                        all_entries[tgt] = f"auto ind ptr @0x{base:04X} via 0x{ins.addr:04X}"
                        discovered[tgt] = all_entries[tgt]
                        added_round += 1

        if added_round == 0:
            break

    if discovered:
        check = analyze_s2650(
            rom,
            rom_ranges=ranges,
            extra_entries=sorted(all_entries.keys()),
            initial_seeds=initial_seeds,
        )
        new_illeg = {ins.addr for ins in check.illegal_sites} - base_illeg
        if new_illeg:
            for addr in list(discovered.keys()):
                del all_entries[addr]
                r = analyze_s2650(
                    rom,
                    rom_ranges=ranges,
                    extra_entries=sorted(all_entries.keys()),
                    initial_seeds=initial_seeds,
                )
                if not ({ins.addr for ins in r.illegal_sites} - base_illeg):
                    del discovered[addr]
                    break
                all_entries[addr] = discovered[addr]

    return discovered

