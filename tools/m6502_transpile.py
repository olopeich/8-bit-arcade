"""Static MOS 6502 / Ricoh RP2A03 -> C transpiler."""

from __future__ import annotations

from pathlib import Path
from typing import List, Tuple

from .m6502_analyze import M6502AnalysisResult
from .m6502_dec import M6502Instr


def _emit_addr_expr(ins: M6502Instr) -> Tuple[str, str]:
    """Return (address_expr, optional_page_cross_stmt)."""
    mode = ins.mode
    op = ins.operand if ins.operand is not None else 0
    if mode == "zp":
        return f"0x{op:02X}u", ""
    if mode == "zpx":
        return f"(uint8_t)(0x{op:02X}u + c->x)", ""
    if mode == "zpy":
        return f"(uint8_t)(0x{op:02X}u + c->y)", ""
    if mode == "abs":
        return f"0x{op:04X}u", ""
    if mode == "absx":
        pen = f"if (((0x{op:04X}u + c->x) ^ 0x{op:04X}u) & 0xFF00u) c->cycles += 1u;" if ins.page_penalty else ""
        return f"(uint16_t)(0x{op:04X}u + c->x)", pen
    if mode == "absy":
        pen = f"if (((0x{op:04X}u + c->y) ^ 0x{op:04X}u) & 0xFF00u) c->cycles += 1u;" if ins.page_penalty else ""
        return f"(uint16_t)(0x{op:04X}u + c->y)", pen
    if mode == "indx":
        return f"m6502_r16_zp(c, (uint8_t)(0x{op:02X}u + c->x))", ""
    if mode == "indy":
        base_expr = f"m6502_r16_zp(c, 0x{op:02X}u)"
        if ins.page_penalty:
            return "_ea", f"uint16_t _b = {base_expr}; uint16_t _ea = (uint16_t)(_b + c->y); if ((_b ^ _ea) & 0xFF00u) c->cycles += 1u;"
        return f"(uint16_t)({base_expr} + c->y)", ""
    raise ValueError(f"Unsupported addressing mode {mode!r} for {ins.mnemonic}")


def _emit_read(ins: M6502Instr) -> Tuple[str, str]:
    if ins.mode == "imm":
        return f"0x{ins.operand:02X}u", ""
    addr, pen = _emit_addr_expr(ins)
    if ins.mode == "indy" and ins.page_penalty:
        return f"m6502_r8(c, {addr})", pen
    return f"m6502_r8(c, {addr})", pen


def _branch_cond(mnem: str) -> str:
    return {
        "BCC": "!(c->p & M6502_P_C)",
        "BCS": "(c->p & M6502_P_C)",
        "BEQ": "(c->p & M6502_P_Z)",
        "BMI": "(c->p & M6502_P_N)",
        "BNE": "!(c->p & M6502_P_Z)",
        "BPL": "!(c->p & M6502_P_N)",
        "BVC": "!(c->p & M6502_P_V)",
        "BVS": "(c->p & M6502_P_V)",
    }[mnem]


def _emit_instr(ins: M6502Instr, block_cycles: int) -> Tuple[List[str], bool]:
    """Emit C statements for one instruction. Returns (lines, terminated_block)."""
    m = ins.mnemonic
    lines: List[str] = []

    if m == "NOP":
        return lines, False

    if m in ("CLC", "SEC", "CLI", "SEI", "CLV", "CLD", "SED"):
        op_map = {
            "CLC": "c->p &= (uint8_t)~M6502_P_C;",
            "SEC": "c->p |= M6502_P_C;",
            "CLI": "c->p &= (uint8_t)~M6502_P_I;",
            "SEI": "c->p |= M6502_P_I;",
            "CLV": "c->p &= (uint8_t)~M6502_P_V;",
            "CLD": "c->p &= (uint8_t)~M6502_P_D;",
            "SED": "c->p |= M6502_P_D;",
        }
        lines.append(op_map[m])
        return lines, False

    if m in ("TAX", "TAY", "TXA", "TYA", "TSX", "TXS"):
        tmap = {
            "TAX": "c->x = m6502_set_nz(c, c->a);",
            "TAY": "c->y = m6502_set_nz(c, c->a);",
            "TXA": "c->a = m6502_set_nz(c, c->x);",
            "TYA": "c->a = m6502_set_nz(c, c->y);",
            "TSX": "c->x = m6502_set_nz(c, c->sp);",
            "TXS": "c->sp = c->x;",
        }
        lines.append(tmap[m])
        return lines, False

    if m in ("INX", "DEX", "INY", "DEY"):
        imap = {
            "INX": "c->x = m6502_set_nz(c, (uint8_t)(c->x + 1u));",
            "DEX": "c->x = m6502_set_nz(c, (uint8_t)(c->x - 1u));",
            "INY": "c->y = m6502_set_nz(c, (uint8_t)(c->y + 1u));",
            "DEY": "c->y = m6502_set_nz(c, (uint8_t)(c->y - 1u));",
        }
        lines.append(imap[m])
        return lines, False

    if m == "PHA":
        lines.append("m6502_push(c, c->a);")
        return lines, False
    if m == "PHP":
        lines.append("m6502_push(c, (uint8_t)(c->p | M6502_P_B | M6502_P_U));")
        return lines, False
    if m == "PLA":
        lines.append("c->a = m6502_set_nz(c, m6502_pop(c));")
        return lines, False
    if m == "PLP":
        lines.append("c->p = (uint8_t)((m6502_pop(c) & ~M6502_P_B) | M6502_P_U);")
        return lines, False

    if m in ("LDA", "LDX", "LDY"):
        reg = {"LDA": "a", "LDX": "x", "LDY": "y"}[m]
        val, pen = _emit_read(ins)
        if pen:
            lines.append(f"{{ {pen} c->{reg} = m6502_set_nz(c, {val}); }}")
        else:
            lines.append(f"c->{reg} = m6502_set_nz(c, {val});")
        return lines, False

    if m in ("STA", "STX", "STY"):
        reg = {"STA": "a", "STX": "x", "STY": "y"}[m]
        addr, _ = _emit_addr_expr(ins)
        lines.append(f"m6502_w8(c, {addr}, c->{reg});")
        return lines, False

    if m in ("AND", "EOR", "ORA"):
        op_c = {"AND": "&", "EOR": "^", "ORA": "|"}[m]
        val, pen = _emit_read(ins)
        if pen:
            lines.append(f"{{ {pen} c->a = m6502_set_nz(c, (uint8_t)(c->a {op_c} {val})); }}")
        else:
            lines.append(f"c->a = m6502_set_nz(c, (uint8_t)(c->a {op_c} {val}));")
        return lines, False

    if m == "BIT":
        val, _ = _emit_read(ins)
        lines.append(f"m6502_bit(c, {val});")
        return lines, False

    if m == "ADC":
        val, pen = _emit_read(ins)
        if pen:
            lines.append(f"{{ {pen} m6502_adc(c, {val}); }}")
        else:
            lines.append(f"m6502_adc(c, {val});")
        return lines, False

    if m == "SBC":
        val, pen = _emit_read(ins)
        if pen:
            lines.append(f"{{ {pen} m6502_sbc(c, {val}); }}")
        else:
            lines.append(f"m6502_sbc(c, {val});")
        return lines, False

    if m in ("CMP", "CPX", "CPY"):
        reg = {"CMP": "a", "CPX": "x", "CPY": "y"}[m]
        val, pen = _emit_read(ins)
        if pen:
            lines.append(f"{{ {pen} m6502_cmp(c, c->{reg}, {val}); }}")
        else:
            lines.append(f"m6502_cmp(c, c->{reg}, {val});")
        return lines, False

    if m in ("ASL", "LSR", "ROL", "ROR"):
        fn = {"ASL": "m6502_asl", "LSR": "m6502_lsr", "ROL": "m6502_rol", "ROR": "m6502_ror"}[m]
        if ins.mode == "acc":
            lines.append(f"c->a = {fn}(c, c->a);")
        else:
            addr, _ = _emit_addr_expr(ins)
            lines.append(f"{{ uint16_t _ea = {addr}; m6502_w8(c, _ea, {fn}(c, m6502_r8(c, _ea))); }}")
        return lines, False

    if m in ("INC", "DEC"):
        op_s = "+ 1u" if m == "INC" else "- 1u"
        addr, _ = _emit_addr_expr(ins)
        lines.append(f"{{ uint16_t _ea = {addr}; m6502_w8(c, _ea, m6502_set_nz(c, (uint8_t)(m6502_r8(c, _ea) {op_s}))); }}")
        return lines, False

    if m in ("BCC", "BCS", "BEQ", "BMI", "BNE", "BPL", "BVC", "BVS"):
        assert ins.target is not None
        next_pc = (ins.pc + 2) & 0xFFFF
        page_cross = 1 if ((next_pc ^ ins.target) & 0xFF00) != 0 else 0
        taken_bonus = 1 + page_cross
        cond = _branch_cond(m)
        lines.append(f"c->cycles += {block_cycles}u;")
        lines.append(f"if ({cond}) {{ c->cycles += {taken_bonus}u; c->pc = 0x{ins.target:04X}u; }} else {{ c->pc = 0x{next_pc:04X}u; }}")
        lines.append("break;")
        return lines, True

    if m == "JMP":
        lines.append(f"c->cycles += {block_cycles}u;")
        if ins.mode == "abs":
            assert ins.target is not None
            lines.append(f"c->pc = 0x{ins.target:04X}u;")
        else:
            assert ins.operand is not None
            lines.append(f"c->pc = m6502_r16_bug(c, 0x{ins.operand:04X}u);")
        lines.append("break;")
        return lines, True

    if m == "JSR":
        assert ins.target is not None
        ret_minus_1 = (ins.pc + 2) & 0xFFFF
        lines.append(f"m6502_push(c, 0x{(ret_minus_1 >> 8) & 0xFF:02X}u);")
        lines.append(f"m6502_push(c, 0x{ret_minus_1 & 0xFF:02X}u);")
        lines.append(f"c->cycles += {block_cycles}u;")
        lines.append(f"c->pc = 0x{ins.target:04X}u;")
        lines.append("break;")
        return lines, True

    if m == "RTS":
        lines.append("{ uint8_t _lo = m6502_pop(c); uint8_t _hi = m6502_pop(c); c->pc = (uint16_t)((((uint16_t)_hi << 8) | _lo) + 1u); }")
        lines.append(f"c->cycles += {block_cycles}u;")
        lines.append("break;")
        return lines, True

    if m == "RTI":
        lines.append("c->p = (uint8_t)((m6502_pop(c) & ~M6502_P_B) | M6502_P_U);")
        lines.append("{ uint8_t _lo = m6502_pop(c); uint8_t _hi = m6502_pop(c); c->pc = (uint16_t)(((uint16_t)_hi << 8) | _lo); }")
        lines.append(f"c->cycles += {block_cycles}u;")
        lines.append("break;")
        return lines, True

    if m == "BRK":
        next_pc = (ins.pc + 2) & 0xFFFF
        lines.append(f"m6502_take_brk(c, 0x{next_pc:04X}u);")
        lines.append("break;")
        return lines, True

    # Illegal opcode trap
    lines.append(f"c->cycles += {block_cycles}u;")
    lines.append(f"m6502_log_missing(c, 0x{ins.pc:04X}u, c->last_pc);")
    lines.append("return;")
    return lines, True


def transpile_m6502(
    res: M6502AnalysisResult,
    out_dir: str | Path,
    prefix: str = "m6502_gen",
    func_name: str = "game_m6502_run",
) -> Tuple[Path, Path]:
    out = Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)
    gen_h = out / f"{prefix}.h"
    gen_c = out / f"{prefix}.c"

    guard = f"ARCADE_{prefix.upper()}_H"
    gen_h.write_text(
        "\n".join([
            f"#ifndef {guard}",
            f"#define {guard}",
            "",
            "#include <stdint.h>",
            '#include "m6502rt.h"',
            "",
            "#ifdef __cplusplus",
            'extern "C" {',
            "#endif",
            "",
            f"void {func_name}(M6502CPU *c, uint64_t target_cycles);",
            "",
            "#ifdef __cplusplus",
            "}",
            "#endif",
            "",
            f"#endif /* {guard} */",
            "",
        ]),
        encoding="utf-8",
    )

    lines: List[str] = [
        f'#include "{prefix}.h"',
        "",
        f"void {func_name}(M6502CPU *c, uint64_t target_cycles) {{",
        "    while (!c->stop && c->cycles < target_cycles) {",
        "        if (c->nmi_pending) {",
        "            m6502_take_nmi(c);",
        "            continue;",
        "        }",
        "        if (c->irq_line && !(c->p & M6502_P_I)) {",
        "            m6502_take_irq(c);",
        "            continue;",
        "        }",
        "        switch (c->pc) {",
    ]

    for start in sorted(res.blocks):
        blk = res.blocks[start]
        if not blk:
            continue
        lines.append(f"            case 0x{start:04X}u: {{")
        lines.append(f"                c->last_pc = 0x{start:04X}u;")
        total_cyc = sum(i.cycles for i in blk)
        terminated = False
        for ins in blk:
            stmts, term = _emit_instr(ins, total_cyc)
            for s in stmts:
                lines.append(f"                {s}")
            if term:
                terminated = True
                break
        if not terminated:
            last = blk[-1]
            next_pc = (last.pc + last.size) & 0xFFFF
            lines.append(f"                c->cycles += {total_cyc}u;")
            lines.append(f"                c->pc = 0x{next_pc:04X}u;")
            lines.append("                break;")
        lines.append("            }")

    lines.extend([
        "            default:",
        "                m6502_log_missing(c, c->pc, c->last_pc);",
        "                return;",
        "        }",
        "    }",
        "}",
        "",
    ])

    gen_c.write_text("\n".join(lines), encoding="utf-8")
    return gen_h, gen_c


def write_m6502_report(res: M6502AnalysisResult, path: str | Path, title: str = "MOS 6502") -> None:
    p = Path(path)
    p.parent.mkdir(parents=True, exist_ok=True)
    pct = (100.0 * res.covered_bytes / res.total_rom_bytes) if res.total_rom_bytes else 0.0
    lines = [
        f"MOS 6502 Static Analysis Report — {title}",
        f"ROM range:        0x{res.rom_base:04X}..0x{res.rom_end - 1:04X} ({res.total_rom_bytes} bytes)",
        f"Seeds:            {len(res.seeds)} ({', '.join(f'0x{s:04X}' for s in res.seeds[:20])})",
        f"Instructions:     {len(res.instructions)}",
        f"Basic blocks:     {len(res.blocks)}",
        f"Covered bytes:    {res.covered_bytes} / {res.total_rom_bytes} ({pct:.2f}%)",
        f"Indirect jumps:   {len(res.indirect_sites)}",
        f"Illegal opcodes:  {len(res.illegal_sites)}",
        "",
    ]
    if res.indirect_sites:
        lines.append("Indirect JMP sites:")
        for pc, desc in sorted(res.indirect_sites):
            lines.append(f"  0x{pc:04X}: {desc}")
        lines.append("")
    if res.illegal_sites:
        lines.append("Illegal opcode sites:")
        for pc, op in sorted(res.illegal_sites):
            lines.append(f"  0x{pc:04X}: 0x{op:02X}")
    p.write_text("\n".join(lines) + "\n", encoding="utf-8")
