"""Static 1-to-1 Motorola MC6809 -> C transpiler (bank-aware)."""

from __future__ import annotations

from pathlib import Path
from typing import Any, Dict, List, Optional, Set, Tuple

from .m6809_analyze import M6809AnalysisResult, fmt_key, make_key, split_key
from .m6809_dec import M6809Instr

_CC_FN = {
    "HI": "m6809_cc_hi(c)",
    "LS": "m6809_cc_ls(c)",
    "CC": "m6809_cc_cc(c)",
    "CS": "m6809_cc_cs(c)",
    "NE": "m6809_cc_ne(c)",
    "EQ": "m6809_cc_eq(c)",
    "VC": "m6809_cc_vc(c)",
    "VS": "m6809_cc_vs(c)",
    "PL": "m6809_cc_pl(c)",
    "MI": "m6809_cc_mi(c)",
    "GE": "m6809_cc_ge(c)",
    "LT": "m6809_cc_lt(c)",
    "GT": "m6809_cc_gt(c)",
    "LE": "m6809_cc_le(c)",
}

_REG8_C = {
    "A": "c->d.a",
    "B": "c->d.b",
}

_REG16_C = {
    "D": "c->d.d",
    "X": "c->x",
    "Y": "c->y",
    "U": "c->u",
    "S": "c->s",
}


def _lbl(key: int) -> str:
    return f"L_{key:06X}"


def _emit_indexed_ea(idx: Dict[str, Any]) -> List[str]:
    """Emit statements computing uint16_t _ea (including any pre/post-inc side effects once)."""
    kind = idx["kind"]
    reg = idx["reg"]
    off = idx["offset"]
    ind = idx["indirect"]
    rc = _REG16_C[reg] if reg in _REG16_C else None

    if kind == "ext_ind":
        return [f"uint16_t _ea = m6809_r16(c, 0x{off & 0xFFFF:04X}u);"]
    if kind == "dir_ind":
        return [f"uint16_t _ea = m6809_r16(c, (uint16_t)(((uint16_t)c->dp << 8) | 0x{off & 0xFF:02X}u));"]

    if kind == "const_off":
        base = f"(uint16_t)({rc} + ({off}))"
    elif kind == "zero":
        base = f"0x{idx['pc_rel_ea']:04X}u" if reg == "PC" else rc
    elif kind == "acc_a":
        pc_base = f"0x{idx['pc_rel_ea']:04X}u" if reg == "PC" else rc
        base = f"(uint16_t)({pc_base} + (int16_t)(int8_t)c->d.a)"
    elif kind == "acc_b":
        pc_base = f"0x{idx['pc_rel_ea']:04X}u" if reg == "PC" else rc
        base = f"(uint16_t)({pc_base} + (int16_t)(int8_t)c->d.b)"
    elif kind == "acc_d":
        pc_base = f"0x{idx['pc_rel_ea']:04X}u" if reg == "PC" else rc
        base = f"(uint16_t)({pc_base} + c->d.d)"
    elif kind == "off8" or kind == "off16":
        base = f"(uint16_t)({rc} + ({off}))"
    elif kind == "pc8" or kind == "pc16":
        base = f"0x{idx['pc_rel_ea']:04X}u"
    elif kind == "postinc1":
        lines = [f"uint16_t _ea = {rc};", f"{rc} = (uint16_t)({rc} + 1u);"]
        if ind:
            lines.append("_ea = m6809_r16(c, _ea);")
        return lines
    elif kind == "postinc2":
        lines = [f"uint16_t _ea = {rc};", f"{rc} = (uint16_t)({rc} + 2u);"]
        if ind:
            lines.append("_ea = m6809_r16(c, _ea);")
        return lines
    elif kind == "predec1":
        lines = [f"{rc} = (uint16_t)({rc} - 1u);", f"uint16_t _ea = {rc};"]
        if ind:
            lines.append("_ea = m6809_r16(c, _ea);")
        return lines
    elif kind == "predec2":
        lines = [f"{rc} = (uint16_t)({rc} - 2u);", f"uint16_t _ea = {rc};"]
        if ind:
            lines.append("_ea = m6809_r16(c, _ea);")
        return lines
    else:
        raise ValueError(f"Unsupported indexed mode: {idx}")

    lines = [f"uint16_t _ea = {base};"]
    if ind:
        lines.append("_ea = m6809_r16(c, _ea);")
    return lines


def _emit_ea_setup(ins: M6809Instr) -> Tuple[List[str], str]:
    """Return (setup_lines, ea_expr)."""
    if ins.mode == "dir":
        return [], f"(uint16_t)(((uint16_t)c->dp << 8) | 0x{ins.imm:02X}u)"
    if ins.mode == "ext":
        return [], f"0x{ins.imm:04X}u"
    if ins.mode == "idx":
        assert ins.idx is not None
        return _emit_indexed_ea(ins.idx), "_ea"
    raise ValueError(f"Not a memory mode: {ins.mode}")


def _emit_transfer(
    cur_bank: int,
    cur_pc: int,
    target_pc: int,
    block_start_set: Set[int],
    bank_start: int,
    bank_end: int,
    is_backedge: bool,
    is_mmu: bool = False,
) -> List[str]:
    if is_mmu:
        if (target_pc >> 13) != (cur_pc >> 13):
            return [f"c->pc = 0x{target_pc:04X}u;", "goto dispatch;"]
        tkey = ((cur_bank & 0xFF) << 16) | (target_pc & 0xFFFF)
        if tkey in block_start_set:
            if is_backedge:
                return [
                    f"c->pc = 0x{target_pc:04X}u;",
                    "if (c->cycles >= target_cycles || c->stop) return 0;",
                    "if (m6809_check_irq(c)) goto dispatch;",
                    f"goto {_lbl(tkey)};",
                ]
            return [f"goto {_lbl(tkey)};"]
        return [f"c->pc = 0x{target_pc:04X}u;", "goto dispatch;"]
    in_bank_src = bank_start <= cur_pc < bank_end
    in_bank_tgt = bank_start <= target_pc < bank_end
    # Crossing into the bank window from fixed ROM MUST dispatch dynamically via c->rom_bank!
    if in_bank_tgt and not in_bank_src:
        return [f"c->pc = 0x{target_pc:04X}u;", "goto dispatch;"]
    tkey = make_key(target_pc, cur_bank if in_bank_tgt else 0, bank_start, bank_end)
    if tkey in block_start_set:
        if is_backedge:
            return [
                f"c->pc = 0x{target_pc:04X}u;",
                "if (c->cycles >= target_cycles || c->stop) return 0;",
                "if (m6809_check_irq(c)) goto dispatch;",
                f"goto {_lbl(tkey)};",
            ]
        return [f"goto {_lbl(tkey)};"]
    return [f"c->pc = 0x{target_pc:04X}u;", "goto dispatch;"]


def _emit_instr(
    key: int,
    ins: M6809Instr,
    block_cyc: int,
    block_start_set: Set[int],
    bank_start: int,
    bank_end: int,
    is_mmu: bool = False,
) -> Tuple[List[str], int, bool]:
    cur_bank, cur_pc = split_key(key)
    next_pc = (cur_pc + ins.size) & 0xFFFF
    op = ins.op
    mode = ins.mode
    reg = ins.reg
    lines: List[str] = []

    def flush(extra: int = 0) -> None:
        nonlocal block_cyc
        tot = block_cyc + extra
        if tot > 0:
            lines.append(f"c->cycles += {tot}u;")
        block_cyc = 0

    # ---- Control flow ----
    if op in ("NOP", "BRN", "LBRN"):
        return [], block_cyc + ins.cycles, False

    if op in ("BRA", "LBRA"):
        assert ins.target is not None
        flush(ins.cycles)
        lines.append(f"c->last_key = 0x{key:06X}u;")
        lines.extend(_emit_transfer(cur_bank, cur_pc, ins.target, block_start_set, bank_start, bank_end, ins.target <= cur_pc, is_mmu))
        return lines, 0, True

    if op in ("DBJNZ", "DXJNZ"):
        assert ins.target is not None
        flush(ins.cycles)
        if op == "DBJNZ":
            lines.append("c->d.b = m6809_dec8_nzv(c, c->d.b);")
        else:
            lines.append("c->x = m6809_dec16_nzv(c, c->x);")
        lines.append("if (m6809_cc_ne(c)) {")
        lines.append(f"    c->last_key = 0x{key:06X}u;")
        for tl in _emit_transfer(cur_bank, cur_pc, ins.target, block_start_set, bank_start, bank_end, ins.target <= cur_pc, is_mmu):
            lines.append(f"    {tl}")
        lines.append("}")
        lines.append(f"c->pc = 0x{next_pc:04X}u;")
        lines.append("goto dispatch;")
        return lines, 0, True

    if ins.flow == "cond_jump":
        assert ins.target is not None and ins.cond is not None
        cc_expr = _CC_FN[ins.cond]
        flush(0)
        taken_extra = ins.cycles_taken
        untaken_extra = ins.cycles
        lines.append(f"if ({cc_expr}) {{")
        if taken_extra:
            lines.append(f"    c->cycles += {taken_extra}u;")
        lines.append(f"    c->last_key = 0x{key:06X}u;")
        for tl in _emit_transfer(cur_bank, cur_pc, ins.target, block_start_set, bank_start, bank_end, ins.target <= cur_pc, is_mmu):
            lines.append(f"    {tl}")
        lines.append("}")
        if untaken_extra:
            lines.append(f"c->cycles += {untaken_extra}u;")
        lines.append(f"c->pc = 0x{next_pc:04X}u;")
        lines.append("goto dispatch;")
        return lines, 0, True

    if op in ("BSR", "LBSR"):
        assert ins.target is not None
        flush(ins.cycles)
        lines.append(f"c->last_key = 0x{key:06X}u;")
        lines.append("c->s = (uint16_t)(c->s - 2u);")
        lines.append(f"m6809_w16(c, c->s, 0x{next_pc:04X}u);")
        lines.extend(_emit_transfer(cur_bank, cur_pc, ins.target, block_start_set, bank_start, bank_end, ins.target <= cur_pc, is_mmu))
        return lines, 0, True

    if op == "JSR":
        flush(ins.cycles)
        lines.append(f"c->last_key = 0x{key:06X}u;")
        if ins.flow == "call" and ins.target is not None:
            lines.append("c->s = (uint16_t)(c->s - 2u);")
            lines.append(f"m6809_w16(c, c->s, 0x{next_pc:04X}u);")
            lines.extend(_emit_transfer(cur_bank, cur_pc, ins.target, block_start_set, bank_start, bank_end, ins.target <= cur_pc, is_mmu))
        else:
            setup, ea = _emit_ea_setup(ins)
            lines.append("{")
            for sl in setup:
                lines.append(f"    {sl}")
            lines.append(f"    uint16_t _tgt = {ea};")
            lines.append("    c->s = (uint16_t)(c->s - 2u);")
            lines.append(f"    m6809_w16(c, c->s, 0x{next_pc:04X}u);")
            lines.append("    c->pc = _tgt;")
            lines.append("}")
            lines.append("goto dispatch;")
        return lines, 0, True

    if op == "JMP":
        flush(ins.cycles)
        lines.append(f"c->last_key = 0x{key:06X}u;")
        if ins.flow == "jump" and ins.target is not None:
            lines.extend(_emit_transfer(cur_bank, cur_pc, ins.target, block_start_set, bank_start, bank_end, ins.target <= cur_pc, is_mmu))
        else:
            setup, ea = _emit_ea_setup(ins)
            lines.append("{")
            for sl in setup:
                lines.append(f"    {sl}")
            lines.append(f"    c->pc = {ea};")
            lines.append("}")
            lines.append("goto dispatch;")
        return lines, 0, True

    if op == "RTS":
        flush(ins.cycles)
        lines.append(f"c->last_key = 0x{key:06X}u;")
        lines.append("c->pc = m6809_r16(c, c->s);")
        lines.append("c->s = (uint16_t)(c->s + 2u);")
        lines.append("goto dispatch;")
        return lines, 0, True

    if op == "RTI":
        flush(0)
        lines.append(f"c->last_key = 0x{key:06X}u;")
        lines.append("c->cycles += m6809_rti(c);")
        lines.append("goto dispatch;")
        return lines, 0, True

    if op in ("SWI", "SWI2", "SWI3"):
        flush(0)
        lines.append(f"c->last_key = 0x{key:06X}u;")
        lines.append(f"c->pc = 0x{next_pc:04X}u;")
        lines.append(f"c->cycles += m6809_{op.lower()}(c);")
        lines.append("goto dispatch;")
        return lines, 0, True

    if op == "SYNC":
        flush(ins.cycles)
        lines.append("c->sync_wait = 1u;")
        lines.append(f"c->pc = 0x{next_pc:04X}u;")
        lines.append("goto dispatch;")
        return lines, 0, True

    if op == "CWAI":
        flush(0)
        lines.append(f"c->pc = 0x{next_pc:04X}u;")
        lines.append(f"c->cycles += m6809_cwai(c, 0x{ins.imm:02X}u);")
        lines.append("goto dispatch;")
        return lines, 0, True

    # ---- Stack push / pull ----
    if op in ("PSHS", "PULS", "PSHU", "PULU"):
        is_s = op.endswith("S")
        is_pull = op.startswith("PUL")
        sp_expr = "&c->s" if is_s else "&c->u"
        fn = "m6809_pull_regs" if is_pull else "m6809_push_regs"
        block_cyc += ins.cycles
        if not is_pull and (ins.imm & 0x80):
            lines.append(f"c->pc = 0x{next_pc:04X}u;")
        lines.append(f"c->cycles += {fn}(c, {sp_expr}, 0x{ins.imm:02X}u, {1 if is_s else 0});")
        if is_pull and (ins.imm & 0x80):
            flush(0)
            lines.append(f"c->last_key = 0x{key:06X}u;")
            lines.append("goto dispatch;")
            return lines, 0, True
        return lines, block_cyc, False

    # ---- Misc inherent / CC / TFR / EXG ----
    if op == "DAA":
        return ["m6809_daa(c);"], block_cyc + ins.cycles, False
    if op == "MUL":
        return ["m6809_mul(c);"], block_cyc + ins.cycles, False
    if op == "SEX":
        return ["m6809_sex(c);"], block_cyc + ins.cycles, False
    if op == "ABX":
        return ["m6809_abx(c);"], block_cyc + ins.cycles, False
    if op == "SETLN":
        flush(ins.cycles)
        if mode == "imm8":
            lines.append(f"if (c->set_lines) c->set_lines(c, 0x{ins.imm:02X}u);")
        else:
            setup, ea = _emit_ea_setup(ins)
            lines.append("{")
            for sl in setup:
                lines.append(f"    {sl}")
            lines.append(f"    uint8_t _sl = m6809_r8(c, {ea});")
            lines.append("    if (c->set_lines) c->set_lines(c, _sl);")
            lines.append("}")
        if bank_start <= cur_pc < bank_end:
            lines.append(f"c->pc = 0x{next_pc:04X}u;")
            lines.append("goto dispatch;")
            return lines, 0, True
        return lines, 0, False
    if op == "KEXGTFR":
        param = ins.imm & 0xFF
        is_tfr = bool(param & 0x80)
        src_r = param & 7
        dst_r = (param >> 4) & 7
        reads_pc = (src_r == 7) or (not is_tfr and dst_r == 7)
        writes_pc = (dst_r == 7) or (not is_tfr and src_r == 7)
        block_cyc += ins.cycles
        if reads_pc:
            lines.append(f"c->pc = 0x{next_pc:04X}u;")
        lines.append(f"m6809_konami_exgtfr(c, 0x{param:02X}u);")
        if writes_pc:
            flush(0)
            lines.append(f"c->last_key = 0x{key:06X}u;")
            lines.append("goto dispatch;")
            return lines, 0, True
        return lines, block_cyc, False
    if op == "LMUL":
        return ["m6809_konami_lmul(c);"], block_cyc + ins.cycles, False
    if op == "DIVX":
        return ["m6809_konami_divx(c);"], block_cyc + ins.cycles, False
    if op == "MOVE":
        return ["m6809_konami_move(c);"], block_cyc + ins.cycles, False
    if op == "BMOVE":
        flush(ins.cycles)
        lines.append("m6809_konami_bmove(c);")
        return lines, 0, False
    if op == "BSET":
        flush(ins.cycles)
        lines.append("m6809_konami_bset(c);")
        return lines, 0, False
    if op == "BSETW":
        flush(ins.cycles)
        lines.append("m6809_konami_bsetw(c);")
        return lines, 0, False
    if op == "ABS8":
        rc = _REG8_C[reg]
        return [f"{rc} = m6809_abs8(c, {rc});"], block_cyc + ins.cycles, False
    if op == "ABS16":
        return ["c->d.d = m6809_abs16(c, c->d.d);"], block_cyc + ins.cycles, False
    if op in ("CLR16", "NEG16", "INC16", "DEC16", "TST16", "LSR16", "ROR16", "ASR16", "ASL16", "ROL16"):
        fn = f"m6809_{op.lower()}"
        if mode == "inh":
            if op == "TST16":
                return ["m6809_tst16(c, c->d.d);"], block_cyc + ins.cycles, False
            if op == "CLR16":
                return ["c->d.d = m6809_clr16(c);"], block_cyc + ins.cycles, False
            return [f"c->d.d = {fn}(c, c->d.d);"], block_cyc + ins.cycles, False
        setup, ea = _emit_ea_setup(ins)
        lines.append("{")
        for sl in setup:
            lines.append(f"    {sl}")
        if op == "TST16":
            lines.append(f"    m6809_tst16(c, m6809_r16(c, {ea}));")
        elif op == "CLR16":
            lines.append(f"    m6809_w16(c, {ea}, m6809_clr16(c));")
        else:
            lines.append(f"    uint16_t _a = {ea}; m6809_w16(c, _a, {fn}(c, m6809_r16(c, _a)));")
        lines.append("}")
        return lines, block_cyc + ins.cycles, False
    if op in ("LSRDI", "RORDI", "ASRDI", "ASLDI", "ROLDI"):
        fn = f"m6809_{op.lower()}"
        flush(ins.cycles)
        if mode == "imm8":
            lines.append(f"c->d.d = {fn}(c, c->d.d, 0x{ins.imm:02X}u);")
        else:
            setup, ea = _emit_ea_setup(ins)
            lines.append("{")
            for sl in setup:
                lines.append(f"    {sl}")
            lines.append(f"    uint16_t _a = {ea}; m6809_w16(c, _a, {fn}(c, m6809_r16(c, _a), c->d.a));")
            lines.append("}")
        return lines, 0, False
    if op == "ORCC":
        return [f"c->cc |= 0x{ins.imm:02X}u;"], block_cyc + ins.cycles, False
    if op == "ANDCC":
        flush(ins.cycles)
        lines.append(f"c->cc &= 0x{ins.imm:02X}u;")
        lines.append(f"c->pc = 0x{next_pc:04X}u;")
        lines.append("goto dispatch;")
        return lines, 0, True
    if op == "TFR":
        block_cyc += ins.cycles
        if (ins.imm >> 4) == 5 or (ins.imm & 0x0F) == 5:
            lines.append(f"c->pc = 0x{next_pc:04X}u;")
        lines.append(f"m6809_tfr(c, 0x{ins.imm:02X}u);")
        if (ins.imm & 0x0F) == 5:
            flush(0)
            lines.append(f"c->last_key = 0x{key:06X}u;")
            lines.append("goto dispatch;")
            return lines, 0, True
        return lines, block_cyc, False
    if op == "EXG":
        block_cyc += ins.cycles
        if (ins.imm >> 4) == 5 or (ins.imm & 0x0F) == 5:
            lines.append(f"c->pc = 0x{next_pc:04X}u;")
        lines.append(f"m6809_exg(c, 0x{ins.imm:02X}u);")
        if (ins.imm & 0x0F) == 5 or (ins.imm >> 4) == 5:
            flush(0)
            lines.append(f"c->last_key = 0x{key:06X}u;")
            lines.append("goto dispatch;")
            return lines, 0, True
        return lines, block_cyc, False

    # ---- LEA ----
    if op in ("LEAX", "LEAY", "LEAS", "LEAU"):
        setup, ea = _emit_ea_setup(ins)
        dst = _REG16_C[reg]
        lines.append("{")
        for sl in setup:
            lines.append(f"    {sl}")
        if op in ("LEAX", "LEAY"):
            lines.append(f"    {dst} = m6809_lea_xy(c, {ea});")
        else:
            lines.append(f"    {dst} = m6809_lea_us(c, {ea}, {1 if op == 'LEAS' else 0});")
        lines.append("}")
        return lines, block_cyc + ins.cycles, False

    # ---- 8-bit single-operand (inh / dir / idx / ext) ----
    if op in ("NEG", "COM", "LSR", "ROR", "ASR", "ASL", "ROL", "DEC", "INC", "TST", "CLR"):
        fn = f"m6809_{op.lower()}8"
        if mode == "inh":
            rc = _REG8_C[reg]
            if op == "TST":
                return [f"m6809_tst8(c, {rc});"], block_cyc + ins.cycles, False
            if op == "CLR":
                return [f"{rc} = m6809_clr8(c);"], block_cyc + ins.cycles, False
            return [f"{rc} = {fn}(c, {rc});"], block_cyc + ins.cycles, False
        setup, ea = _emit_ea_setup(ins)
        lines.append("{")
        for sl in setup:
            lines.append(f"    {sl}")
        if op == "TST":
            lines.append(f"    m6809_tst8(c, m6809_r8(c, {ea}));")
        elif op == "CLR":
            lines.append(f"    uint16_t _a = {ea}; (void)m6809_r8(c, _a); m6809_w8(c, _a, m6809_clr8(c));")
        else:
            lines.append(f"    uint16_t _a = {ea}; m6809_w8(c, _a, {fn}(c, m6809_r8(c, _a)));")
        lines.append("}")
        return lines, block_cyc + ins.cycles, False

    # ---- 8-bit ALU / LD / ST ----
    if op in ("SUB", "CMP", "SBC", "AND", "BIT", "LD", "ST", "EOR", "ADC", "OR", "ADD"):
        rc = _REG8_C[reg]
        if op == "ST":
            setup, ea = _emit_ea_setup(ins)
            lines.append("{")
            for sl in setup:
                lines.append(f"    {sl}")
            lines.append(f"    m6809_w8(c, {ea}, m6809_st8(c, {rc}));")
            lines.append("}")
            return lines, block_cyc + ins.cycles, False
        if mode == "imm8":
            val_expr = f"0x{ins.imm:02X}u"
            if op == "LD":
                return [f"{rc} = m6809_ld8(c, {val_expr});"], block_cyc + ins.cycles, False
            if op in ("CMP", "BIT"):
                return [f"m6809_{op.lower()}8(c, {rc}, {val_expr});"], block_cyc + ins.cycles, False
            return [f"{rc} = m6809_{op.lower()}8(c, {rc}, {val_expr});"], block_cyc + ins.cycles, False
        setup, ea = _emit_ea_setup(ins)
        lines.append("{")
        for sl in setup:
            lines.append(f"    {sl}")
        val_expr = f"m6809_r8(c, {ea})"
        if op == "LD":
            lines.append(f"    {rc} = m6809_ld8(c, {val_expr});")
        elif op in ("CMP", "BIT"):
            lines.append(f"    m6809_{op.lower()}8(c, {rc}, {val_expr});")
        else:
            lines.append(f"    {rc} = m6809_{op.lower()}8(c, {rc}, {val_expr});")
        lines.append("}")
        return lines, block_cyc + ins.cycles, False

    # ---- 16-bit ALU / LD / ST ----
    if op in ("SUBD", "ADDD", "CMPD", "CMPX", "CMPY", "CMPU", "CMPS",
              "LDD", "LDX", "LDY", "LDU", "LDS",
              "STD", "STX", "STY", "STU", "STS"):
        rc = _REG16_C[reg]
        if op.startswith("ST"):
            setup, ea = _emit_ea_setup(ins)
            lines.append("{")
            for sl in setup:
                lines.append(f"    {sl}")
            lines.append(f"    m6809_w16(c, {ea}, m6809_st16(c, {rc}));")
            lines.append("}")
            return lines, block_cyc + ins.cycles, False

        if mode == "imm16":
            val_expr = f"0x{ins.imm:04X}u"
            if op.startswith("LD"):
                lines.append(f"{rc} = m6809_ld16(c, {val_expr});")
                if op == "LDS":
                    lines.append("c->lds_encountered = 1u;")
                return lines, block_cyc + ins.cycles, False
            if op.startswith("CMP"):
                return [f"m6809_cmp16(c, {rc}, {val_expr});"], block_cyc + ins.cycles, False
            fn = "m6809_add16" if op == "ADDD" else "m6809_sub16"
            return [f"{rc} = {fn}(c, {rc}, {val_expr});"], block_cyc + ins.cycles, False

        setup, ea = _emit_ea_setup(ins)
        lines.append("{")
        for sl in setup:
            lines.append(f"    {sl}")
        val_expr = f"m6809_r16(c, {ea})"
        if op.startswith("LD"):
            lines.append(f"    {rc} = m6809_ld16(c, {val_expr});")
            if op == "LDS":
                lines.append("    c->lds_encountered = 1u;")
        elif op.startswith("CMP"):
            lines.append(f"    m6809_cmp16(c, {rc}, {val_expr});")
        else:
            fn = "m6809_add16" if op == "ADDD" else "m6809_sub16"
            lines.append(f"    {rc} = {fn}(c, {rc}, {val_expr});")
        lines.append("}")
        return lines, block_cyc + ins.cycles, False

    # Illegal / unsupported opcode
    flush(0)
    lines.append(f"c->last_key = 0x{key:06X}u;")
    lines.append(f"m6809_log_missing(c, 0x{key:06X}u, c->last_key);")
    lines.append("return 0;")
    return lines, 0, True


def _write_if_changed(path: Path, text: str) -> bool:
    """Write UTF-8 text only when contents changed so incremental builds preserve timestamps/hashes."""
    if path.exists():
        try:
            if path.read_text(encoding="utf-8") == text:
                return False
        except OSError:
            pass
    path.write_text(text, encoding="utf-8")
    return True


def _shard_spec(key: int, bank_start: int, bank_end: int, is_mmu: bool = False) -> Tuple[str, bool, int, str]:
    """Return (shard_id, is_banked, switch_case_val, range_cond_c) for a 24-bit MC6809 block key."""
    bank, pc = split_key(key)
    if is_mmu:
        sid = f"p{bank:02x}"
        range_cond = f"((_k >> 16) == 0x{bank:02X}u)"
        return sid, True, bank, range_cond
    if bank_start <= pc < bank_end:
        half = (pc - bank_start) >> 12
        lo = bank_start + (half << 12)
        hi = min(bank_end, lo + 0x1000)
        sid = f"b{bank}_{half}"
        case_val = (bank << 4) | half
        range_cond = (
            f"((_k >> 16) == {bank}u && (_k & 0xFFFFu) >= 0x{lo:04X}u && (_k & 0xFFFFu) < 0x{hi:04X}u)"
        )
        return sid, True, case_val, range_cond
    pg = pc >> 11
    lo = pg << 11
    hi = (pg + 1) << 11
    sid = f"f{pg:02x}"
    range_cond = f"((_k & 0xFFFFu) >= 0x{lo:04X}u && (_k & 0xFFFFu) < 0x{hi:04X}u)"
    return sid, False, pg, range_cond


def list_m6809_gen_units(out_dir: str | Path, prefix: str = "m6809_gen") -> List[Path]:
    """Return the dispatcher source followed by all active shard sources."""
    out = Path(out_dir)
    return [out / f"{prefix}.c", *sorted(out.glob(f"{prefix}_s_*.c"))]


def transpile_m6809(
    res: M6809AnalysisResult,
    out_dir: str | Path,
    prefix: str = "m6809_gen",
    func_name: str = "game_m6809_run",
) -> Tuple[Path, Path]:
    """Generate `<prefix>.h`, sharded `<prefix>_s_<sid>.c`, and dispatcher `<prefix>.c`."""
    out = Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)
    h_path = out / f"{prefix}.h"
    c_path = out / f"{prefix}.c"

    guard = f"ARCADE_{prefix.upper()}_H"
    h_text = (
        f"#ifndef {guard}\n"
        f"#define {guard}\n\n"
        f"#include <stdint.h>\n"
        f'#include "m6809rt.h"\n\n'
        f"void {func_name}(M6809CPU *c, uint64_t target_cycles);\n\n"
        f"#endif /* {guard} */\n"
    )
    _write_if_changed(h_path, h_text)

    # Group basic blocks by deterministic page/half-bank shard
    is_mmu = res.rom_img.is_mmu
    shards: Dict[str, Tuple[bool, int, str, List[Tuple[int, List[M6809Instr]]]]] = {}
    for sk, blk in res.blocks:
        sid, is_banked, case_val, range_cond = _shard_spec(sk, res.bank_start, res.bank_end, is_mmu=is_mmu)
        if sid not in shards:
            shards[sid] = (is_banked, case_val, range_cond, [])
        shards[sid][3].append((sk, blk))

    active_shard_paths: Set[Path] = set()
    sorted_sids = sorted(shards.keys())
    banked_shards: List[Tuple[str, int]] = []
    fixed_shards: List[Tuple[str, int]] = []

    for sid in sorted_sids:
        is_banked, case_val, range_cond, shard_blocks = shards[sid]
        if is_banked:
            banked_shards.append((sid, case_val))
        else:
            fixed_shards.append((sid, case_val))

        shard_path = out / f"{prefix}_s_{sid}.c"
        active_shard_paths.add(shard_path)
        shard_block_set = {sk for sk, _ in shard_blocks}

        lines: List[str] = [
            f'#include "{prefix}.h"',
            "",
            f"/* Auto-generated MC6809 -> C shard '{sid}'. Do not edit manually. */",
            "",
            f"int {prefix}_shard_{sid}(M6809CPU *c, uint64_t target_cycles) {{",
            "dispatch:",
            "    for (;;) {",
            "        if (c->cycles >= target_cycles || c->stop) {",
            "            return 0;",
            "        }",
            "        if (c->sync_wait || c->cwai_wait) {",
            "            if (!m6809_check_irq(c)) {",
            "                c->cycles = target_cycles;",
            "                return 0;",
            "            }",
            "        } else {",
            "            (void)m6809_check_irq(c);",
            "        }",
            "        uint32_t _k = M6809_DISPATCH_KEY(c);",
            "        switch (_k) {",
        ]

        for sk, _ in shard_blocks:
            lines.append(f"            case 0x{sk:06X}u: goto {_lbl(sk)};")

        lines.extend([
            "            default:",
            f"                if ({range_cond}) {{",
            "                    if (c->ram_exec && c->ram_exec(c, _k)) {",
            "                        break;",
            "                    }",
            "                    m6809_log_missing(c, _k, c->last_key);",
            "                    return 0;",
            "                }",
            "                return 1;",
            "        }",
            "    }",
            "",
        ])

        for sk, blk in shard_blocks:
            lines.append(f"{_lbl(sk)}:")
            cur_bank, _ = split_key(sk)
            block_cyc = 0
            terminated = False
            for ins in blk:
                ik = (((cur_bank & 0xFF) << 16) | (ins.pc & 0xFFFF)) if is_mmu else make_key(ins.pc, cur_bank, res.bank_start, res.bank_end)
                stmts, block_cyc, terminated = _emit_instr(
                    ik, ins, block_cyc, shard_block_set, res.bank_start, res.bank_end, is_mmu=is_mmu
                )
                lines.append(f"    /* {fmt_key(ik)}: {ins.mnemonic} */")
                for st in stmts:
                    lines.append(f"    {st}")
                if terminated:
                    break
            if not terminated:
                last = blk[-1]
                next_pc = (last.pc + last.size) & 0xFFFF
                if block_cyc > 0:
                    lines.append(f"    c->cycles += {block_cyc}u;")
                lines.append(f"    c->pc = 0x{next_pc:04X}u;")
                if is_mmu:
                    tkey = ((cur_bank & 0xFF) << 16) | next_pc
                    same_win = (next_pc >> 13) == (last.pc >> 13)
                else:
                    tkey = make_key(next_pc, cur_bank, res.bank_start, res.bank_end)
                    same_win = True
                if same_win and tkey in shard_block_set:
                    lines.append("    if (c->cycles >= target_cycles || c->stop) return 0;")
                    lines.append("    if (m6809_check_irq(c)) goto dispatch;")
                    lines.append(f"    goto {_lbl(tkey)};")
                else:
                    lines.append("    goto dispatch;")
            lines.append("")

        lines.append("}")
        lines.append("")
        _write_if_changed(shard_path, "\n".join(lines))

    # Remove any obsolete shard source files
    for old_shard in out.glob(f"{prefix}_s_*.c"):
        if old_shard not in active_shard_paths:
            old_shard.unlink()

    # Emit lightweight outer dispatcher
    disp: List[str] = [
        f'#include "{prefix}.h"',
        "",
        "/* Auto-generated MC6809 sharded dispatcher. Do not edit manually. */",
        "",
    ]
    for sid in sorted_sids:
        disp.append(f"extern int {prefix}_shard_{sid}(M6809CPU *c, uint64_t target_cycles);")

    disp.extend([
        "",
        f"void {func_name}(M6809CPU *c, uint64_t target_cycles) {{",
        "    for (;;) {",
        "        if (c->cycles >= target_cycles || c->stop) {",
        "            return;",
        "        }",
        "        if (c->sync_wait || c->cwai_wait) {",
        "            if (!m6809_check_irq(c)) {",
        "                c->cycles = target_cycles;",
        "                return;",
        "            }",
        "        } else {",
        "            (void)m6809_check_irq(c);",
        "        }",
        "        uint32_t _k = M6809_DISPATCH_KEY(c);",
        "        uint32_t _p = _k & 0xFFFFu;",
        "        int _cont;",
    ])

    if is_mmu:
        disp.append("        switch (_k >> 16) {")
        for sid, cval in banked_shards:
            disp.append(f"            case 0x{cval:02X}u: _cont = {prefix}_shard_{sid}(c, target_cycles); break;")
        disp.extend([
            "            default: goto missing_or_ram;",
            "        }",
        ])
    elif banked_shards:
        disp.extend([
            f"        if (_p >= 0x{res.bank_start:04X}u && _p < 0x{res.bank_end:04X}u) {{",
            f"            switch (((_k >> 16) << 4) | ((_p - 0x{res.bank_start:04X}u) >> 12)) {{",
        ])
        for sid, cval in banked_shards:
            disp.append(f"                case 0x{cval:02X}u: _cont = {prefix}_shard_{sid}(c, target_cycles); break;")
        disp.extend([
            "                default: goto missing_or_ram;",
            "            }",
            "        } else {",
            "            switch (_p >> 11) {",
        ])
        for sid, cval in fixed_shards:
            disp.append(f"                case 0x{cval:02X}u: _cont = {prefix}_shard_{sid}(c, target_cycles); break;")
        disp.extend([
            "                default: goto missing_or_ram;",
            "            }",
            "        }",
        ])
    else:
        disp.append("        switch (_p >> 11) {")
        for sid, cval in fixed_shards:
            disp.append(f"            case 0x{cval:02X}u: _cont = {prefix}_shard_{sid}(c, target_cycles); break;")
        disp.extend([
            "            default: goto missing_or_ram;",
            "        }",
        ])

    disp.extend([
        "        if (!_cont) {",
        "            return;",
        "        }",
        "        continue;",
        "    missing_or_ram:",
        "        if (c->ram_exec && c->ram_exec(c, _k)) {",
        "            continue;",
        "        }",
        "        m6809_log_missing(c, _k, c->last_key);",
        "        return;",
        "    }",
        "}",
        "",
    ])

    _write_if_changed(c_path, "\n".join(disp))
    return h_path, c_path


def write_m6809_report(
    res: M6809AnalysisResult,
    path: str | Path,
    title: str = "MC6809 ROM Analysis",
) -> None:
    p = Path(path)
    p.parent.mkdir(parents=True, exist_ok=True)
    pct = (100.0 * res.covered_bytes / res.total_rom_bytes) if res.total_rom_bytes else 0.0
    lines = [
        f"=== {title} ===",
        f"Seeds           : {len(res.seeds)}",
        f"Instructions    : {len(res.instructions)}",
        f"Basic blocks    : {len(res.blocks)}",
        f"Covered bytes   : {res.covered_bytes} / {res.total_rom_bytes} ({pct:.2f}%)",
        f"Indirect sites  : {len(res.indirect_sites)}",
        f"External targets: {len(res.external_targets)}",
        f"Illegal sites   : {len(res.illegal_sites)}",
        "",
        "--- Indirect Jump/Call Sites ---",
    ]
    for key, mn in res.indirect_sites:
        lines.append(f"  {fmt_key(key)}: {mn}")
    if res.illegal_sites:
        lines.append("")
        lines.append("--- Illegal Sites ---")
        for key, mn in res.illegal_sites:
            lines.append(f"  {fmt_key(key)}: {mn}")
    p.write_text("\n".join(lines) + "\n", encoding="utf-8")
