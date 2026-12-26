"""Transpile analyzed Motorola M6803 CFG into standalone C."""

from __future__ import annotations

from pathlib import Path
from typing import List, Tuple

from .m6803_analyze import M6803AnalysisResult
from .m6803_dec import M6803Instr


def _branch_cond(op: int) -> str:
    return {
        0x22: "!((c->cc & M6803_CC_C) || (c->cc & M6803_CC_Z))",                    # BHI
        0x23: "((c->cc & M6803_CC_C) || (c->cc & M6803_CC_Z))",                      # BLS
        0x24: "!(c->cc & M6803_CC_C)",                                               # BCC
        0x25: "(c->cc & M6803_CC_C)",                                                # BCS
        0x26: "!(c->cc & M6803_CC_Z)",                                               # BNE
        0x27: "(c->cc & M6803_CC_Z)",                                                # BEQ
        0x28: "!(c->cc & M6803_CC_V)",                                               # BVC
        0x29: "(c->cc & M6803_CC_V)",                                                # BVS
        0x2A: "!(c->cc & M6803_CC_N)",                                               # BPL
        0x2B: "(c->cc & M6803_CC_N)",                                                # BMI
        0x2C: "!(((c->cc >> 3) ^ (c->cc >> 1)) & 1u)",                               # BGE
        0x2D: "(((c->cc >> 3) ^ (c->cc >> 1)) & 1u)",                                # BLT
        0x2E: "!((c->cc & M6803_CC_Z) || (((c->cc >> 3) ^ (c->cc >> 1)) & 1u))",     # BGT
        0x2F: "((c->cc & M6803_CC_Z) || (((c->cc >> 3) ^ (c->cc >> 1)) & 1u))",      # BLE
    }[op]


def _ea_expr(ins: M6803Instr) -> str:
    if ins.mode == "dir":
        return f"0x{ins.arg:04X}u"
    if ins.mode == "ext":
        return f"0x{ins.arg:04X}u"
    if ins.mode == "idx":
        return f"(uint16_t)(c->x + 0x{ins.arg:02X}u)"
    raise ValueError(f"Unsupported EA mode: {ins.mode}")


def _emit_instr(ins: M6803Instr, cyc_acc: int, valid_blocks: set[int]) -> Tuple[List[str], bool]:
    """Emit C statements for one M6803 instruction. Returns (lines, terminated)."""
    out: List[str] = [f"    /* {ins.pc:04X}: {ins.mnemonic} */"]
    op = ins.op
    name = ins.op_name
    nxt = (ins.pc + ins.size) & 0xFFFF

    if name == "NOP" or name == "BRN":
        return out, False
    if name == "LSRD":
        out.append("    m6803_lsrd(c);")
        return out, False
    if name == "ASLD":
        out.append("    m6803_asld(c);")
        return out, False
    if name == "TAP":
        out.append("    c->cc = (uint8_t)(c->a | 0xC0u);")
        return out, False
    if name == "TPA":
        out.append("    c->a = (uint8_t)(c->cc | 0xC0u);")
        return out, False
    if name == "INX":
        out.append("    c->x = (uint16_t)(c->x + 1u); if (c->x == 0u) c->cc |= M6803_CC_Z; else c->cc &= (uint8_t)~M6803_CC_Z;")
        return out, False
    if name == "DEX":
        out.append("    c->x = (uint16_t)(c->x - 1u); if (c->x == 0u) c->cc |= M6803_CC_Z; else c->cc &= (uint8_t)~M6803_CC_Z;")
        return out, False
    if name == "CLV":
        out.append("    c->cc &= (uint8_t)~M6803_CC_V;")
        return out, False
    if name == "SEV":
        out.append("    c->cc |= M6803_CC_V;")
        return out, False
    if name == "CLC":
        out.append("    c->cc &= (uint8_t)~M6803_CC_C;")
        return out, False
    if name == "SEC":
        out.append("    c->cc |= M6803_CC_C;")
        return out, False
    if name == "CLI":
        out.append("    c->cc &= (uint8_t)~M6803_CC_I; c->cli_delay = 1u;")
        out.append(f"    c->cycles += {cyc_acc}u; prev_pc = 0x{ins.pc:04X}u; c->pc = 0x{nxt:04X}u; goto dispatch;")
        return out, True
    if name == "SEI":
        out.append("    c->cc |= M6803_CC_I;")
        return out, False
    if name == "SBA":
        out.append("    c->a = m6803_sub8(c, c->a, c->b, 0u);")
        return out, False
    if name == "CBA":
        out.append("    (void)m6803_sub8(c, c->a, c->b, 0u);")
        return out, False
    if name == "TAB":
        out.append("    c->b = m6803_nzv0_8(c, c->a);")
        return out, False
    if name == "TBA":
        out.append("    c->a = m6803_nzv0_8(c, c->b);")
        return out, False
    if name == "DAA":
        out.append("    m6803_daa(c);")
        return out, False
    if name == "ABA":
        out.append("    c->a = m6803_add8(c, c->a, c->b, 0u);")
        return out, False
    if name == "XGDX":
        out.append("    { uint16_t _d = m6803_get_d(c); m6803_set_d(c, c->x); c->x = _d; }")
        return out, False
    if name == "SLP":
        out.append("    c->slp = 1u; c->cli_delay = 0u;")
        out.append(f"    c->cycles += {cyc_acc}u; prev_pc = 0x{ins.pc:04X}u; c->pc = 0x{nxt:04X}u; goto dispatch;")
        return out, True
    if name in ("AIM", "OIM", "EIM", "TIM"):
        imm8 = (ins.arg >> 8) & 0xFF
        addr8 = ins.arg & 0xFF
        ea = f"0x{addr8:04X}u" if ins.mode == "imm_dir" else f"(uint16_t)(c->x + 0x{addr8:02X}u)"
        if name == "AIM":
            out.append(f"    {{ uint16_t _ea = {ea}; uint8_t _r = m6803_nzv0_8(c, (uint8_t)(m6803_r8(c, _ea) & 0x{imm8:02X}u)); m6803_w8(c, _ea, _r); }}")
        elif name == "OIM":
            out.append(f"    {{ uint16_t _ea = {ea}; uint8_t _r = m6803_nzv0_8(c, (uint8_t)(m6803_r8(c, _ea) | 0x{imm8:02X}u)); m6803_w8(c, _ea, _r); }}")
        elif name == "EIM":
            out.append(f"    {{ uint16_t _ea = {ea}; uint8_t _r = m6803_nzv0_8(c, (uint8_t)(m6803_r8(c, _ea) ^ 0x{imm8:02X}u)); m6803_w8(c, _ea, _r); }}")
        else:  # TIM
            out.append(f"    {{ uint16_t _ea = {ea}; (void)m6803_nzv0_8(c, (uint8_t)(m6803_r8(c, _ea) & 0x{imm8:02X}u)); }}")
        return out, False
    if name == "TSX":
        out.append("    c->x = (uint16_t)(c->s + 1u);")
        return out, False
    if name == "INS":
        out.append("    c->s = (uint16_t)(c->s + 1u);")
        return out, False
    if name == "PULA":
        out.append("    c->a = m6803_pull8(c);")
        return out, False
    if name == "PULB":
        out.append("    c->b = m6803_pull8(c);")
        return out, False
    if name == "DES":
        out.append("    c->s = (uint16_t)(c->s - 1u);")
        return out, False
    if name == "TXS":
        out.append("    c->s = (uint16_t)(c->x - 1u);")
        return out, False
    if name == "PSHA":
        out.append("    m6803_push8(c, c->a);")
        return out, False
    if name == "PSHB":
        out.append("    m6803_push8(c, c->b);")
        return out, False
    if name == "PULX":
        out.append("    c->x = m6803_pull16(c);")
        return out, False
    if name == "ABX":
        out.append("    c->x = (uint16_t)(c->x + c->b);")
        return out, False
    if name == "PSHX":
        out.append("    m6803_push16(c, c->x);")
        return out, False
    if name == "MUL":
        out.append("    m6803_mul(c);")
        return out, False
    if name == "WAI":
        out.append("    m6803_push16(c, 0x" + f"{nxt:04X}u);")
        out.append("    m6803_push16(c, c->x);")
        out.append("    m6803_push8(c, c->a);")
        out.append("    m6803_push8(c, c->b);")
        out.append("    m6803_push8(c, c->cc);")
        out.append("    c->wai = 1u; c->cli_delay = 0u;")
        out.append(f"    c->cycles += {cyc_acc}u; prev_pc = 0x{ins.pc:04X}u; c->pc = 0x{nxt:04X}u; goto dispatch;")
        return out, True
    if name == "SWI":
        out.append(f"    c->pc = 0x{nxt:04X}u; m6803_swi(c);")
        out.append(f"    c->cycles += {cyc_acc}u; prev_pc = 0x{ins.pc:04X}u; goto dispatch;")
        return out, True
    if name == "RTS":
        out.append(f"    c->pc = m6803_pull16(c); c->cycles += {cyc_acc}u; prev_pc = 0x{ins.pc:04X}u; goto dispatch;")
        return out, True
    if name == "RTI":
        out.append(f"    m6803_rti(c); c->cycles += {cyc_acc}u; prev_pc = 0x{ins.pc:04X}u; goto dispatch;")
        return out, True

    if name == "BRA":
        assert ins.target is not None
        out.append(f"    c->cycles += {cyc_acc}u; prev_pc = 0x{ins.pc:04X}u; c->pc = 0x{ins.target:04X}u; goto dispatch;")
        return out, True
    if ins.flow == "branch":
        assert ins.target is not None
        cond = _branch_cond(op)
        out.append(f"    c->cycles += {cyc_acc}u; prev_pc = 0x{ins.pc:04X}u;")
        out.append(f"    c->pc = ({cond}) ? 0x{ins.target:04X}u : 0x{nxt:04X}u; goto dispatch;")
        return out, True
    if name == "BSR":
        assert ins.target is not None
        out.append(f"    m6803_push16(c, 0x{nxt:04X}u); c->cycles += {cyc_acc}u; prev_pc = 0x{ins.pc:04X}u; c->pc = 0x{ins.target:04X}u; goto dispatch;")
        return out, True
    if name == "JMP":
        if ins.mode == "ext":
            out.append(f"    c->cycles += {cyc_acc}u; prev_pc = 0x{ins.pc:04X}u; c->pc = 0x{ins.arg:04X}u; goto dispatch;")
        else:
            out.append(f"    c->cycles += {cyc_acc}u; prev_pc = 0x{ins.pc:04X}u; c->pc = {_ea_expr(ins)}; goto dispatch;")
        return out, True
    if name == "JSR":
        if ins.mode == "ext" or ins.mode == "dir":
            out.append(f"    m6803_push16(c, 0x{nxt:04X}u); c->cycles += {cyc_acc}u; prev_pc = 0x{ins.pc:04X}u; c->pc = 0x{ins.arg:04X}u; goto dispatch;")
        else:
            out.append(f"    {{ uint16_t _t = {_ea_expr(ins)}; m6803_push16(c, 0x{nxt:04X}u); c->cycles += {cyc_acc}u; prev_pc = 0x{ins.pc:04X}u; c->pc = _t; goto dispatch; }}")
        return out, True

    # Inherent unary A / B
    if name.endswith("A") and ins.mode == "inh":
        base = name[:-1]
        if base == "TST":
            out.append("    m6803_tst8(c, c->a);")
        elif base == "CLR":
            out.append("    c->a = m6803_clr8(c);")
        else:
            out.append(f"    c->a = m6803_{base.lower()}8(c, c->a);")
        return out, False
    if name.endswith("B") and ins.mode == "inh":
        base = name[:-1]
        if base == "TST":
            out.append("    m6803_tst8(c, c->b);")
        elif base == "CLR":
            out.append("    c->b = m6803_clr8(c);")
        else:
            out.append(f"    c->b = m6803_{base.lower()}8(c, c->b);")
        return out, False

    # Memory RMW (idx / ext)
    if name in ("NEG", "COM", "LSR", "ROR", "ASR", "ASL", "ROL", "DEC", "INC", "TST", "CLR"):
        ea = _ea_expr(ins)
        if name == "TST":
            out.append(f"    m6803_tst8(c, m6803_r8(c, {ea}));")
        elif name == "CLR":
            out.append(f"    m6803_w8(c, {ea}, m6803_clr8(c));")
        else:
            out.append(f"    {{ uint16_t _ea = {ea}; m6803_w8(c, _ea, m6803_{name.lower()}8(c, m6803_r8(c, _ea))); }}")
        return out, False

    # 16-bit ALU / LD / ST
    if name in ("SUBD", "ADDD", "CPX", "LDD", "LDS", "LDX"):
        v16 = f"0x{ins.arg:04X}u" if ins.mode == "imm16" else f"m6803_r16(c, {_ea_expr(ins)})"
        if name == "SUBD":
            out.append(f"    m6803_set_d(c, m6803_sub16(c, m6803_get_d(c), {v16}));")
        elif name == "ADDD":
            out.append(f"    m6803_set_d(c, m6803_add16(c, m6803_get_d(c), {v16}));")
        elif name == "CPX":
            out.append(f"    (void)m6803_sub16(c, c->x, {v16});")
        elif name == "LDD":
            out.append(f"    m6803_set_d(c, m6803_nzv0_16(c, {v16}));")
        elif name == "LDS":
            out.append(f"    c->s = m6803_nzv0_16(c, {v16});")
        elif name == "LDX":
            out.append(f"    c->x = m6803_nzv0_16(c, {v16});")
        return out, False
    if name == "STD":
        out.append(f"    {{ uint16_t _v = m6803_nzv0_16(c, m6803_get_d(c)); m6803_w16(c, {_ea_expr(ins)}, _v); }}")
        return out, False
    if name == "STS":
        out.append(f"    {{ uint16_t _v = m6803_nzv0_16(c, c->s); m6803_w16(c, {_ea_expr(ins)}, _v); }}")
        return out, False
    if name == "STX":
        out.append(f"    {{ uint16_t _v = m6803_nzv0_16(c, c->x); m6803_w16(c, {_ea_expr(ins)}, _v); }}")
        return out, False

    # 8-bit ALU / LD / ST
    reg = "a" if name.endswith("A") else "b"
    if ins.mode == "imm8":
        val_expr = f"0x{ins.arg:02X}u"
    else:
        val_expr = f"m6803_r8(c, {_ea_expr(ins)})"

    if name in ("SUBA", "SUBB"):
        out.append(f"    c->{reg} = m6803_sub8(c, c->{reg}, {val_expr}, 0u);")
    elif name in ("CMPA", "CMPB"):
        out.append(f"    (void)m6803_sub8(c, c->{reg}, {val_expr}, 0u);")
    elif name in ("SBCA", "SBCB"):
        out.append(f"    c->{reg} = m6803_sub8(c, c->{reg}, {val_expr}, (uint8_t)(c->cc & M6803_CC_C));")
    elif name in ("ANDA", "ANDB"):
        out.append(f"    c->{reg} = m6803_nzv0_8(c, (uint8_t)(c->{reg} & {val_expr}));")
    elif name in ("BITA", "BITB"):
        out.append(f"    (void)m6803_nzv0_8(c, (uint8_t)(c->{reg} & {val_expr}));")
    elif name in ("LDAA", "LDAB"):
        out.append(f"    c->{reg} = m6803_nzv0_8(c, {val_expr});")
    elif name in ("STAA", "STAB"):
        out.append(f"    m6803_w8(c, {_ea_expr(ins)}, m6803_nzv0_8(c, c->{reg}));")
    elif name in ("EORA", "EORB"):
        out.append(f"    c->{reg} = m6803_nzv0_8(c, (uint8_t)(c->{reg} ^ {val_expr}));")
    elif name in ("ADCA", "ADCB"):
        out.append(f"    c->{reg} = m6803_add8(c, c->{reg}, {val_expr}, (uint8_t)(c->cc & M6803_CC_C));")
    elif name in ("ORAA", "ORAB"):
        out.append(f"    c->{reg} = m6803_nzv0_8(c, (uint8_t)(c->{reg} | {val_expr}));")
    elif name in ("ADDA", "ADDB"):
        out.append(f"    c->{reg} = m6803_add8(c, c->{reg}, {val_expr}, 0u);")
    else:
        out.append(f"    m6803_missing(c, 0x{ins.pc:04X}u, prev_pc); return;")
        return out, True

    return out, False


def transpile_m6803(
    res: M6803AnalysisResult,
    out_dir: Path,
    prefix: str = "m6803_sound_gen",
    func_name: str = "m6803_run",
) -> None:
    out_dir.mkdir(parents=True, exist_ok=True)
    guard = prefix.upper() + "_H"

    h_lines = [
        f"#ifndef {guard}",
        f"#define {guard}",
        "",
        '#include "m6803rt.h"',
        "",
        f"void {func_name}(M6803CPU *c, uint64_t target_cycles);",
        "",
        f"#endif /* {guard} */",
        "",
    ]
    (out_dir / f"{prefix}.h").write_text("\n".join(h_lines), encoding="utf-8")

    valid_blocks = {start for start, _ in res.blocks}
    c_lines: List[str] = [
        f'#include "{prefix}.h"',
        "",
        f"void {func_name}(M6803CPU *c, uint64_t target_cycles) {{",
        "    uint16_t prev_pc = c->pc;",
        "    int did_step = 0;",
        "    goto dispatch_no_tick;",
        "",
        "dispatch:",
        "    did_step = 1;",
        "dispatch_no_tick:",
        "    if (c->stop || c->cycles >= target_cycles) {",
        "        return;",
        "    }",
        "    if (c->wai || c->slp) {",
        "        if (!m6803_check_irq(c)) {",
        "            if (c->timer_enabled) {",
        "                uint64_t _ev = m6803_next_timer_cycle(c);",
        "                if (_ev > c->cycles && _ev <= target_cycles) {",
        "                    c->cycles = _ev;",
        "                    if (!m6803_check_irq(c)) {",
        "                        c->cycles = target_cycles;",
        "                        return;",
        "                    }",
        "                } else {",
        "                    c->cycles = target_cycles;",
        "                    return;",
        "                }",
        "            } else {",
        "                c->cycles = target_cycles;",
        "                return;",
        "            }",
        "        }",
        "    } else if (did_step && c->cli_delay) {",
        "        c->cli_delay = 0u;",
        "    } else {",
        "        (void)m6803_check_irq(c);",
        "    }",
        "    switch (c->pc) {",
    ]
    for start, _ in res.blocks:
        c_lines.append(f"        case 0x{start:04X}u: goto L_{start:04X};")
    c_lines.extend([
        "        default:",
        "            m6803_missing(c, c->pc, prev_pc);",
        "            return;",
        "    }",
        "",
    ])

    for start, blk in res.blocks:
        c_lines.append(f"L_{start:04X}:")
        cyc_acc = sum(i.cycles for i in blk)
        terminated = False
        last = blk[-1]
        for ins in blk:
            lines, term = _emit_instr(ins, cyc_acc, valid_blocks)
            c_lines.extend(lines)
            if term:
                terminated = True
                break
        if not terminated:
            nxt = (last.pc + last.size) & 0xFFFF
            c_lines.append(f"    c->cycles += {cyc_acc}u; prev_pc = 0x{last.pc:04X}u; c->pc = 0x{nxt:04X}u; goto dispatch;")
        c_lines.append("")

    c_lines.append("}")
    c_lines.append("")
    (out_dir / f"{prefix}.c").write_text("\n".join(c_lines), encoding="utf-8")


def write_m6803_report(res: M6803AnalysisResult, path: Path, title: str = "M6803") -> None:
    pct = (100.0 * res.covered_bytes / res.total_rom_bytes) if res.total_rom_bytes else 0.0
    lines = [
        f"=== {title} M6803 Static Analysis Report ===",
        f"Code window        : 0x{res.code_start:04X}-0x{res.code_end - 1:04X} ({res.total_rom_bytes} bytes)",
        f"Covered ROM bytes  : {res.covered_bytes} bytes ({pct:.2f}%)",
        f"Decoded instrs     : {len(res.instructions)}",
        f"Basic blocks       : {len(res.blocks)}",
        f"Seed addresses     : {len(res.seeds)}",
        f"Indirect sites     : {len(res.indirect_sites)}",
        f"External targets   : {len(res.external_targets)}",
        f"Illegal sites      : {len(res.illegal_sites)}",
        "",
        "--- Indirect Jump / Call Sites ---",
    ]
    if res.indirect_sites:
        for pc, desc in res.indirect_sites:
            lines.append(f"  0x{pc:04X}: {desc}")
    else:
        lines.append("  (none)")
    lines.append("")
    lines.append("--- External Targets ---")
    if res.external_targets:
        for pc in sorted(res.external_targets):
            lines.append(f"  0x{pc:04X}")
    else:
        lines.append("  (none)")
    lines.append("")
    path.write_text("\n".join(lines), encoding="utf-8")
