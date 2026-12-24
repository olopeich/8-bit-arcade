"""Static 1-to-1 Z80 -> C transpiler for Donkey Kong."""

from __future__ import annotations

from pathlib import Path
from typing import Any, Dict, List, Set, Tuple

from .analyze import AnalysisResult
from .z80_banked_analyze import Z80BankedAnalysisResult, fmt_key, split_key
from .z80_dec import Instr

_REG8_C = {
    "A": "REG_A",
    "B": "REG_B",
    "C": "REG_C",
    "D": "REG_D",
    "E": "REG_E",
    "H": "REG_H",
    "L": "REG_L",
    "IXH": "REG_IXH",
    "IXL": "REG_IXL",
    "IYH": "REG_IYH",
    "IYL": "REG_IYL",
}

_REG16_C = {
    "AF": "REG_AF",
    "BC": "REG_BC",
    "DE": "REG_DE",
    "HL": "REG_HL",
    "IX": "REG_IX",
    "IY": "REG_IY",
    "SP": "REG_SP",
}

_CC_C = {
    "NZ": "z80_cc_nz(c)",
    "Z": "z80_cc_z(c)",
    "NC": "z80_cc_nc(c)",
    "C": "z80_cc_c(c)",
    "PO": "z80_cc_po(c)",
    "PE": "z80_cc_pe(c)",
    "P": "z80_cc_p(c)",
    "M": "z80_cc_m(c)",
}


def _ea_expr(op: Tuple[Any, ...]) -> str:
    k = op[0]
    if k == "mem16":
        return f"0x{op[1]:04X}u"
    if k == "ind_rr":
        return _REG16_C[op[1]]
    if k == "ind_d":
        base = _REG16_C[op[1]]
        d = op[2]
        if d >= 0:
            return f"(uint16_t)({base} + {d}u)"
        return f"(uint16_t)({base} - {-d}u)"
    raise ValueError(f"Not a memory operand: {op}")


def _read8_expr(op: Tuple[Any, ...]) -> str:
    k = op[0]
    if k == "r":
        return _REG8_C[op[1]]
    if k == "imm8":
        return f"0x{op[1]:02X}u"
    if k in ("mem16", "ind_rr", "ind_d"):
        return f"rt_r8(c, {_ea_expr(op)})"
    raise ValueError(f"Unsupported 8-bit read operand: {op}")


def _write8_stmt(op: Tuple[Any, ...], val_expr: str) -> str:
    k = op[0]
    if k == "r":
        return f"{_REG8_C[op[1]]} = (uint8_t)({val_expr});"
    if k in ("mem16", "ind_rr", "ind_d"):
        return f"rt_w8(c, {_ea_expr(op)}, (uint8_t)({val_expr}));"
    raise ValueError(f"Unsupported 8-bit write operand: {op}")


def _rmw8_stmts(op: Tuple[Any, ...], fn_expr_for_v) -> List[str]:
    """Emit read-modify-write evaluating effective address once."""
    k = op[0]
    if k == "r":
        r = _REG8_C[op[1]]
        return [f"{r} = {fn_expr_for_v(r)};"]
    if k in ("mem16", "ind_rr", "ind_d"):
        ea = _ea_expr(op)
        return [
            f"{{ uint16_t _ea = {ea}; uint8_t _v = {fn_expr_for_v('rt_r8(c, _ea)')}; rt_w8(c, _ea, _v); }}"
        ]
    raise ValueError(f"Unsupported RMW operand: {op}")


def _rmw8_copy_stmts(mem_op: Tuple[Any, ...], reg_op: Tuple[Any, ...], fn_expr_for_v) -> List[str]:
    ea = _ea_expr(mem_op)
    r = _REG8_C[reg_op[1]]
    return [
        f"{{ uint16_t _ea = {ea}; uint8_t _v = {fn_expr_for_v('rt_r8(c, _ea)')}; rt_w8(c, _ea, _v); {r} = _v; }}"
    ]


def _read16_expr(op: Tuple[Any, ...]) -> str:
    k = op[0]
    if k == "rr":
        return _REG16_C[op[1]]
    if k == "imm16":
        return f"0x{op[1]:04X}u"
    raise ValueError(f"Unsupported 16-bit read operand: {op}")


def _instr_m1_count(ins: Instr) -> int:
    raw = ins.raw
    if not raw:
        return 1
    i = 0
    n = len(raw)
    while i < n and raw[i] in (0xDD, 0xFD):
        i += 1
    if i < n and raw[i] in (0xCB, 0xED):
        return (i + 2) if i == 0 else (i + 1)
    return i + 1


def _emit_instr_body(
    ins: Instr,
    block_cyc: int,
    block_r: int,
    *,
    banked: bool = False,
    cur_key: int = 0,
) -> Tuple[List[str], int, int, bool]:
    """Translate a single instruction.

    Returns (c_lines, updated_block_cyc, updated_block_r, terminated_block).
    When terminated_block is True, the instruction has already flushed c->cycles
    and c->r and transferred control (or returned/dispatched).
    """
    op = ins.op
    a = ins.args
    lines: List[str] = []
    next_pc = (ins.pc + ins.size) & 0xFFFF
    set_prev = f"c->last_key = 0x{cur_key:06X}u;" if banked else f"prev_pc = 0x{ins.pc:04X}u;"
    next_r = block_r + _instr_m1_count(ins)
    r_inc = next_r & 0x7F
    r_stmt = f"z80_inc_r(c, {r_inc}u);" if r_inc else ""
    r_prefix = f"{r_stmt} " if r_stmt else ""

    def flush_and_goto_dispatch(extra_cyc: int, tgt_expr: str) -> None:
        if r_stmt:
            lines.append(r_stmt)
        total = block_cyc + extra_cyc
        if total:
            lines.append(f"c->cycles += {total}u;")
        lines.append(set_prev)
        lines.append(f"c->pc = {tgt_expr};")
        lines.append("goto dispatch;")

    if op == "NOP":
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "ILL":
        if r_stmt:
            lines.append(r_stmt)
        lines.append(f"c->cycles += {block_cyc + ins.cycles}u;")
        if banked:
            lines.append(f"rt_missing_key(c, 0x{cur_key:06X}u, c->last_key);")
            lines.append("return 0;")
        else:
            lines.append(f"rt_missing(c, 0x{ins.pc:04X}u, prev_pc);")
            lines.append("return;")
        return lines, 0, 0, True

    if op == "HALT":
        lines.append("c->halted = 1u;")
        flush_and_goto_dispatch(ins.cycles, f"0x{next_pc:04X}u")
        return lines, 0, 0, True

    if op == "DI":
        lines.append("c->iff1 = 0u; c->iff2 = 0u;")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "EI":
        lines.append("c->iff1 = 1u; c->iff2 = 1u; c->ei_delay = 1u;")
        flush_and_goto_dispatch(ins.cycles, f"0x{next_pc:04X}u")
        return lines, 0, 0, True

    if op == "IM":
        lines.append(f"c->im = {a[0][1]}u;")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "LD8":
        dst, src = a
        if src[0] == "r" and dst[0] == "r" and src[1] == dst[1]:
            return lines, block_cyc + ins.cycles, next_r, False
        # Evaluate source before storing in case of anything side-effecting
        lines.append(_write8_stmt(dst, _read8_expr(src)))
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "LD16":
        dst, src = a
        lines.append(f"{_REG16_C[dst[1]]} = {_read16_expr(src)};")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "LD16_M_R":
        mem_op, rr = a
        lines.append(f"rt_w16(c, 0x{mem_op[1]:04X}u, {_REG16_C[rr[1]]});")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "LD16_R_M":
        rr, mem_op = a
        lines.append(f"{_REG16_C[rr[1]]} = rt_r16(c, 0x{mem_op[1]:04X}u);")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "PUSH":
        rr = a[0][1]
        lines.append(f"rt_push16(c, {_REG16_C[rr]});")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "POP":
        rr = a[0][1]
        lines.append(f"{_REG16_C[rr]} = rt_pop16(c);")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "EX_AF_AF":
        lines.append("z80_ex_af(c);")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "EXX":
        lines.append("z80_exx(c);")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "EX_DE_HL":
        lines.append("z80_ex_de_hl(c);")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "EX_SP":
        rr = a[0][1]
        lines.append(f"z80_ex_sp(c, &{_REG16_C[rr]});")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "LD_I_A":
        lines.append("c->i = REG_A;")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "LD_R_A":
        lines.append("c->r = REG_A;")
        return lines, block_cyc + ins.cycles, 0, False

    if op == "LD_A_I":
        lines.append("z80_ld_a_ir(c, c->i);")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "LD_A_R":
        if r_stmt:
            lines.append(r_stmt)
        lines.append("z80_ld_a_ir(c, c->r);")
        return lines, block_cyc + ins.cycles, 0, False

    if op in ("ADD", "ADC", "SUB", "SBC", "AND", "XOR", "OR", "CP"):
        fn = f"z80_{op.lower()}8"
        lines.append(f"{fn}(c, {_read8_expr(a[0])});")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "INC8":
        lines.extend(_rmw8_stmts(a[0], lambda v: f"z80_inc8(c, {v})"))
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "DEC8":
        lines.extend(_rmw8_stmts(a[0], lambda v: f"z80_dec8(c, {v})"))
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "INC16":
        r = _REG16_C[a[0][1]]
        lines.append(f"{r} = (uint16_t)({r} + 1u);")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "DEC16":
        r = _REG16_C[a[0][1]]
        lines.append(f"{r} = (uint16_t)({r} - 1u);")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "ADD16":
        dst, src = a
        d = _REG16_C[dst[1]]
        s = _REG16_C[src[1]]
        lines.append(f"{d} = z80_add16(c, {d}, {s});")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "ADC16":
        lines.append(f"z80_adc16(c, {_REG16_C[a[1][1]]});")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "SBC16":
        lines.append(f"z80_sbc16(c, {_REG16_C[a[1][1]]});")
        return lines, block_cyc + ins.cycles, next_r, False

    if op in ("DAA", "CPL", "NEG", "SCF", "CCF", "RLCA", "RRCA", "RLA", "RRA", "RLD", "RRD"):
        lines.append(f"z80_{op.lower()}(c);")
        return lines, block_cyc + ins.cycles, next_r, False

    if op in ("RLC", "RRC", "RL", "RR", "SLA", "SRA", "SLL", "SRL"):
        fn = f"z80_{op.lower()}"
        lines.extend(_rmw8_stmts(a[0], lambda v: f"{fn}(c, {v})"))
        return lines, block_cyc + ins.cycles, next_r, False

    if op.endswith("_COPY") and op[:-5] in ("RLC", "RRC", "RL", "RR", "SLA", "SRA", "SLL", "SRL"):
        fn = f"z80_{op[:-5].lower()}"
        lines.extend(_rmw8_copy_stmts(a[0], a[1], lambda v: f"{fn}(c, {v})"))
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "BIT":
        b = a[0][1]
        tgt = a[1]
        if tgt[0] == "r":
            lines.append(f"z80_bit(c, {b}, {_REG8_C[tgt[1]]});")
        else:
            ea = _ea_expr(tgt)
            lines.append(f"{{ uint16_t _ea = {ea}; z80_bit_mem(c, {b}, rt_r8(c, _ea), (uint8_t)(_ea >> 8)); }}")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "RES":
        b = a[0][1]
        mask = (~(1 << b)) & 0xFF
        lines.extend(_rmw8_stmts(a[1], lambda v: f"(uint8_t)({v} & 0x{mask:02X}u)"))
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "SET":
        b = a[0][1]
        mask = (1 << b) & 0xFF
        lines.extend(_rmw8_stmts(a[1], lambda v: f"(uint8_t)({v} | 0x{mask:02X}u)"))
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "RES_COPY":
        b = a[0][1]
        mask = (~(1 << b)) & 0xFF
        lines.extend(_rmw8_copy_stmts(a[1], a[2], lambda v: f"(uint8_t)({v} & 0x{mask:02X}u)"))
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "SET_COPY":
        b = a[0][1]
        mask = (1 << b) & 0xFF
        lines.extend(_rmw8_copy_stmts(a[1], a[2], lambda v: f"(uint8_t)({v} | 0x{mask:02X}u)"))
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "IN_A_N":
        port = a[0][1]
        lines.append(f"REG_A = rt_port_r(c, (uint16_t)(((uint16_t)REG_A << 8) | 0x{port:02X}u));")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "OUT_N_A":
        port = a[0][1]
        lines.append(f"rt_port_w(c, (uint16_t)(((uint16_t)REG_A << 8) | 0x{port:02X}u), REG_A);")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "IN_R_C":
        r = _REG8_C[a[0][1]]
        lines.append(
            f"{{ uint8_t _v = rt_port_r(c, REG_BC); {r} = _v; "
            f"REG_F = (uint8_t)((REG_F & FLAG_C) | (_v & (FLAG_S | FLAG_Y | FLAG_X)) | (_v == 0 ? FLAG_Z : 0) | z80_parity[_v]); }}"
        )
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "IN_F_C":
        lines.append(
            "{ uint8_t _v = rt_port_r(c, REG_BC); "
            "REG_F = (uint8_t)((REG_F & FLAG_C) | (_v & (FLAG_S | FLAG_Y | FLAG_X)) | (_v == 0 ? FLAG_Z : 0) | z80_parity[_v]); }"
        )
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "OUT_C_R":
        lines.append(f"rt_port_w(c, REG_BC, {_REG8_C[a[0][1]]});")
        return lines, block_cyc + ins.cycles, next_r, False

    if op == "OUT_C_0":
        lines.append("rt_port_w(c, REG_BC, 0u);")
        return lines, block_cyc + ins.cycles, next_r, False

    if op in ("LDI", "LDD", "CPI", "CPD", "INI", "IND", "OUTI", "OUTD"):
        lines.append(f"z80_{op.lower()}(c);")
        return lines, block_cyc + ins.cycles, next_r, False

    if op in ("LDIR", "LDDR"):
        step_fn = "z80_ldi" if op == "LDIR" else "z80_ldd"
        lines.append(f"{step_fn}(c);")
        lines.append(f"if (REG_BC != 0u) {{ {r_prefix}c->cycles += {block_cyc + 21}u; {set_prev} c->pc = 0x{ins.pc:04X}u; goto dispatch; }}")
        flush_and_goto_dispatch(16, f"0x{next_pc:04X}u")
        return lines, 0, 0, True

    if op in ("CPIR", "CPDR"):
        step_fn = "z80_cpi" if op == "CPIR" else "z80_cpd"
        lines.append(f"{step_fn}(c);")
        lines.append(
            f"if (REG_BC != 0u && !(REG_F & FLAG_Z)) {{ {r_prefix}c->cycles += {block_cyc + 21}u; {set_prev} c->pc = 0x{ins.pc:04X}u; goto dispatch; }}"
        )
        flush_and_goto_dispatch(16, f"0x{next_pc:04X}u")
        return lines, 0, 0, True

    if op in ("INIR", "INDR", "OTIR", "OTDR"):
        base_fn = f"z80_{op.lower()[:3]}" if op.startswith("IN") else f"z80_out{op[2].lower()}"
        lines.append(f"{base_fn}(c);")
        lines.append(
            f"if (REG_B != 0u) {{ {r_prefix}c->cycles += {block_cyc + 21}u; {set_prev} c->pc = 0x{ins.pc:04X}u; goto dispatch; }}"
        )
        flush_and_goto_dispatch(16, f"0x{next_pc:04X}u")
        return lines, 0, 0, True

    if op == "JP":
        tgt = a[0][1]
        flush_and_goto_dispatch(ins.cycles, f"0x{tgt:04X}u")
        return lines, 0, 0, True

    if op == "JP_IND":
        rr = _REG16_C[a[0][1]]
        flush_and_goto_dispatch(ins.cycles, rr)
        return lines, 0, 0, True

    if op == "JP_CC":
        cc = _CC_C[a[0][1]]
        tgt = a[1][1]
        lines.append(
            f"if ({cc}) {{ {r_prefix}c->cycles += {block_cyc + ins.cycles_taken}u; {set_prev} c->pc = 0x{tgt:04X}u; goto dispatch; }}"
        )
        flush_and_goto_dispatch(ins.cycles, f"0x{next_pc:04X}u")
        return lines, 0, 0, True

    if op == "DJNZ":
        tgt = a[0][1]
        lines.append("REG_B = (uint8_t)(REG_B - 1u);")
        lines.append(
            f"if (REG_B != 0u) {{ {r_prefix}c->cycles += {block_cyc + ins.cycles_taken}u; {set_prev} c->pc = 0x{tgt:04X}u; goto dispatch; }}"
        )
        flush_and_goto_dispatch(ins.cycles, f"0x{next_pc:04X}u")
        return lines, 0, 0, True

    if op == "CALL":
        tgt = a[0][1]
        lines.append(f"rt_push16(c, 0x{next_pc:04X}u);")
        flush_and_goto_dispatch(ins.cycles, f"0x{tgt:04X}u")
        return lines, 0, 0, True

    if op == "CALL_CC":
        cc = _CC_C[a[0][1]]
        tgt = a[1][1]
        lines.append(
            f"if ({cc}) {{ rt_push16(c, 0x{next_pc:04X}u); {r_prefix}c->cycles += {block_cyc + ins.cycles_taken}u; {set_prev} c->pc = 0x{tgt:04X}u; goto dispatch; }}"
        )
        flush_and_goto_dispatch(ins.cycles, f"0x{next_pc:04X}u")
        return lines, 0, 0, True

    if op == "RST":
        tgt = a[0][1]
        lines.append(f"rt_push16(c, 0x{next_pc:04X}u);")
        flush_and_goto_dispatch(ins.cycles, f"0x{tgt:04X}u")
        return lines, 0, 0, True

    if op == "RET":
        lines.append("{ uint16_t _ret = rt_pop16(c);")
        flush_and_goto_dispatch(ins.cycles, "_ret")
        lines.append("}")
        return lines, 0, 0, True

    if op == "RETN":
        lines.append("c->iff1 = c->iff2;")
        lines.append("{ uint16_t _ret = rt_pop16(c);")
        flush_and_goto_dispatch(ins.cycles, "_ret")
        lines.append("}")
        return lines, 0, 0, True

    if op == "RETI":
        lines.append("{ uint16_t _ret = rt_pop16(c);")
        flush_and_goto_dispatch(ins.cycles, "_ret")
        lines.append("}")
        return lines, 0, 0, True

    if op == "RET_CC":
        cc = _CC_C[a[0][1]]
        lines.append(
            f"if ({cc}) {{ uint16_t _ret = rt_pop16(c); {r_prefix}c->cycles += {block_cyc + ins.cycles_taken}u; {set_prev} c->pc = _ret; goto dispatch; }}"
        )
        flush_and_goto_dispatch(ins.cycles, f"0x{next_pc:04X}u")
        return lines, 0, 0, True

    raise NotImplementedError(f"Unhandled Z80 opcode at 0x{ins.pc:04X}: {ins.op} ({ins.mnemonic})")


def _transpile_flat_sharded(
    res: AnalysisResult,
    out: Path,
    prefix: str,
    func_name: str,
    h_path: Path,
    c_path: Path,
    h_content: str,
) -> Tuple[Path, Path]:
    """Generate `<prefix>.h`, 2 KB page-sharded `<prefix>_s_<sid>.c`, and dispatcher `<prefix>.c`."""
    _write_if_changed(h_path, h_content)

    shards: Dict[str, Tuple[int, str, List[Tuple[int, List[Instr]]]]] = {}
    for start, blk in res.blocks:
        pg = start >> 11
        lo = pg << 11
        hi = (pg + 1) << 11
        sid = f"f{pg:02x}"
        if sid not in shards:
            if lo == 0:
                range_cond = f"(_p < 0x{hi:04X}u)"
            else:
                range_cond = f"(_p >= 0x{lo:04X}u && _p < 0x{hi:04X}u)"
            shards[sid] = (pg, range_cond, [])
        shards[sid][2].append((start, blk))

    active_shard_paths: Set[Path] = set()
    sorted_sids = sorted(shards.keys())
    fixed_shards: List[Tuple[str, int]] = []

    for sid in sorted_sids:
        pg, range_cond, shard_blocks = shards[sid]
        fixed_shards.append((sid, pg))

        shard_path = out / f"{prefix}_s_{sid}.c"
        active_shard_paths.add(shard_path)

        lines: List[str] = [
            "/* AUTO-GENERATED - DO NOT EDIT OR REDISTRIBUTE */",
            f"/* Sharded flat Z80 -> C unit '{sid}'. */",
            f'#include "{prefix}.h"',
            "",
            f"int {prefix}_shard_{sid}(Z80CPU *c, uint64_t target_cycles) {{",
            "dispatch:",
            "    for (;;) {",
            "        if (c->stop || c->cycles >= target_cycles) {",
            "            return 0;",
            "        }",
            "        if (c->nmi_pending) {",
            "            c->nmi_pending = 0u;",
            "            c->halted = 0u;",
            "            c->iff2 = c->iff1;",
            "            c->iff1 = 0u;",
            "            c->last_key = (uint32_t)c->pc;",
            "            rt_push16(c, c->pc);",
            "            z80_inc_r(c, 1u);",
            "            c->cycles += 11u;",
            "            c->pc = 0x0066u;",
            "        } else if (c->irq_pending && c->iff1 && !c->ei_delay) {",
            "            c->irq_pending = 0u;",
            "            c->halted = 0u;",
            "            c->iff1 = 0u;",
            "            c->iff2 = 0u;",
            "            c->last_key = (uint32_t)c->pc;",
            "            rt_push16(c, c->pc);",
            "            z80_inc_r(c, 1u);",
            "            c->cycles += 13u;",
            "            c->pc = c->irq_vec;",
            "        }",
            "        if (c->halted) {",
            "            c->ei_delay = 0u;",
            "            z80_inc_r(c, 1u);",
            "            c->cycles += 4u;",
            "            continue;",
            "        }",
            "        uint16_t _p = c->pc;",
            "        switch (_p) {",
        ]

        # Clear ei_delay ONLY when a block actually matches in this shard (or ram_exec succeeds),
        # so an EI right before a cross-shard boundary still delays IRQ for the target instruction.
        for start, _ in shard_blocks:
            lines.append(f"            case 0x{start:04X}u: c->ei_delay = 0u; goto L_{start:04X};")

        lines.extend([
            "            default:",
            f"                if ({range_cond}) {{",
            "                    if (c->ram_exec && c->ram_exec(c, c->pc)) {",
            "                        c->ei_delay = 0u;",
            "                        break;",
            "                    }",
            "                    rt_missing(c, _p, (uint16_t)c->last_key);",
            "                    return 0;",
            "                }",
            "                return 1;",
            "        }",
            "    }",
            "",
        ])

        for start, block_instrs in shard_blocks:
            lines.append(f"L_{start:04X}:")
            block_cyc = 0
            block_r = 0
            terminated = False
            last_ins: Instr | None = None

            for ins in block_instrs:
                last_ins = ins
                lines.append(f"    /* {ins.pc:04X}: {ins.mnemonic} */")
                stmts, block_cyc, block_r, terminated = _emit_instr_body(
                    ins, block_cyc, block_r, banked=True, cur_key=ins.pc
                )
                for s in stmts:
                    lines.append(f"    {s}")
                if terminated:
                    break

            if not terminated and last_ins is not None:
                next_pc = (last_ins.pc + last_ins.size) & 0xFFFF
                if block_r & 0x7F:
                    lines.append(f"    z80_inc_r(c, {block_r & 0x7F}u);")
                if block_cyc:
                    lines.append(f"    c->cycles += {block_cyc}u;")
                lines.append(f"    c->last_key = 0x{last_ins.pc:06X}u;")
                lines.append(f"    c->pc = 0x{next_pc:04X}u;")
                lines.append("    goto dispatch;")
            lines.append("")

        lines.append("}")
        lines.append("")
        _write_if_changed(shard_path, "\n".join(lines))

    for old_shard in out.glob(f"{prefix}_s_*.c"):
        if old_shard not in active_shard_paths:
            old_shard.unlink()

    disp: List[str] = [
        "/* AUTO-GENERATED - DO NOT EDIT OR REDISTRIBUTE */",
        f"/* Instructions: {len(res.instructions)}, Basic blocks: {len(res.blocks)}, Covered ROM bytes: {res.covered_bytes}/{res.rom_size} */",
        f'#include "{prefix}.h"',
        "",
    ]
    for sid in sorted_sids:
        disp.append(f"extern int {prefix}_shard_{sid}(Z80CPU *c, uint64_t target_cycles);")

    disp.extend([
        "",
        f"void {func_name}(Z80CPU *c, uint64_t target_cycles) {{",
        "    for (;;) {",
        "        if (c->stop || c->cycles >= target_cycles) {",
        "            return;",
        "        }",
        "        if (c->nmi_pending) {",
        "            c->nmi_pending = 0u;",
        "            c->halted = 0u;",
        "            c->iff2 = c->iff1;",
        "            c->iff1 = 0u;",
        "            c->last_key = (uint32_t)c->pc;",
        "            rt_push16(c, c->pc);",
        "            z80_inc_r(c, 1u);",
        "            c->cycles += 11u;",
        "            c->pc = 0x0066u;",
        "        } else if (c->irq_pending && c->iff1 && !c->ei_delay) {",
        "            c->irq_pending = 0u;",
        "            c->halted = 0u;",
        "            c->iff1 = 0u;",
        "            c->iff2 = 0u;",
        "            c->last_key = (uint32_t)c->pc;",
        "            rt_push16(c, c->pc);",
        "            z80_inc_r(c, 1u);",
        "            c->cycles += 13u;",
        "            c->pc = c->irq_vec;",
        "        }",
        "        if (c->halted) {",
        "            c->ei_delay = 0u;",
        "            z80_inc_r(c, 1u);",
        "            c->cycles += 4u;",
        "            continue;",
        "        }",
        "        uint16_t _p = c->pc;",
        "        int _cont;",
        "        switch (_p >> 11) {",
    ])
    for sid, pg in fixed_shards:
        disp.append(f"            case 0x{pg:X}u: _cont = {prefix}_shard_{sid}(c, target_cycles); break;")
    disp.extend([
        "            default:",
        "                if (c->ram_exec && c->ram_exec(c, c->pc)) { c->ei_delay = 0u; continue; }",
        "                rt_missing(c, _p, (uint16_t)c->last_key);",
        "                return;",
        "        }",
        "        if (!_cont) {",
        "            return;",
        "        }",
        "    }",
        "}",
        "",
    ])

    _write_if_changed(c_path, "\n".join(disp))
    return h_path, c_path


def transpile(
    res: AnalysisResult,
    out_dir: str | Path = "gen",
    prefix: str = "z80_gen",
    func_name: str = "game_z80_run",
    sharded: bool = False,
) -> Tuple[Path, Path]:
    """Generate <prefix>.h and <prefix>.c (optionally 2 KB page-sharded) inside `out_dir`."""
    out = Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)
    h_path = out / f"{prefix}.h"
    c_path = out / f"{prefix}.c"
    guard = f"{prefix.upper()}_H"

    h_content = f"""/* AUTO-GENERATED - DO NOT EDIT OR REDISTRIBUTE */
#ifndef {guard}
#define {guard}

#include "cpurt.h"

#ifdef __cplusplus
extern "C" {{
#endif

void {func_name}(Z80CPU *c, uint64_t target_cycles);

#ifdef __cplusplus
}}
#endif

#endif /* {guard} */
"""
    if sharded:
        return _transpile_flat_sharded(res, out, prefix, func_name, h_path, c_path, h_content)
    h_path.write_text(h_content, encoding="utf-8")

    lines: List[str] = [
        "/* AUTO-GENERATED - DO NOT EDIT OR REDISTRIBUTE */",
        f"/* Instructions: {len(res.instructions)}, Basic blocks: {len(res.blocks)}, Covered ROM bytes: {res.covered_bytes}/{res.rom_size} */",
        f'#include "{prefix}.h"',
        "",
        f"void {func_name}(Z80CPU *c, uint64_t target_cycles) {{",
        "    uint16_t prev_pc = c->pc;",
        "",
        "dispatch:",
        "    if (c->stop || c->cycles >= target_cycles) {",
        "        return;",
        "    }",
        "    if (c->nmi_pending) {",
        "        c->nmi_pending = 0u;",
        "        c->halted = 0u;",
        "        c->iff2 = c->iff1;",
        "        c->iff1 = 0u;",
        "        rt_push16(c, c->pc);",
        "        z80_inc_r(c, 1u);",
        "        c->cycles += 11u;",
        "        prev_pc = c->pc;",
        "        c->pc = 0x0066u;",
        "    } else if (c->irq_pending && c->iff1 && !c->ei_delay) {",
        "        c->irq_pending = 0u;",
        "        c->halted = 0u;",
        "        c->iff1 = 0u;",
        "        c->iff2 = 0u;",
        "        rt_push16(c, c->pc);",
        "        z80_inc_r(c, 1u);",
        "        c->cycles += 13u;",
        "        prev_pc = c->pc;",
        "        c->pc = c->irq_vec;",
        "    }",
        "    if (c->ei_delay) {",
        "        c->ei_delay = 0u;",
        "    }",
        "    if (c->halted) {",
        "        z80_inc_r(c, 1u);",
        "        c->cycles += 4u;",
        "        goto dispatch;",
        "    }",
        "    switch (c->pc) {",
    ]

    for start, _ in res.blocks:
        lines.append(f"        case 0x{start:04X}u: goto L_{start:04X};")

    lines.extend([
        "        default:",
        "            if (c->ram_exec && c->ram_exec(c, c->pc)) {",
        "                goto dispatch;",
        "            }",
        "            rt_missing(c, c->pc, prev_pc);",
        "            return;",
        "    }",
        "",
    ])

    for start, block_instrs in res.blocks:
        lines.append(f"L_{start:04X}:")
        block_cyc = 0
        block_r = 0
        terminated = False
        last_ins: Instr | None = None

        for ins in block_instrs:
            last_ins = ins
            lines.append(f"    /* {ins.pc:04X}: {ins.mnemonic} */")
            stmts, block_cyc, block_r, terminated = _emit_instr_body(ins, block_cyc, block_r)
            for s in stmts:
                lines.append(f"    {s}")

        if not terminated and last_ins is not None:
            next_pc = (last_ins.pc + last_ins.size) & 0xFFFF
            if block_r & 0x7F:
                lines.append(f"    z80_inc_r(c, {block_r & 0x7F}u);")
            if block_cyc:
                lines.append(f"    c->cycles += {block_cyc}u;")
            lines.append(f"    prev_pc = 0x{last_ins.pc:04X}u;")
            lines.append(f"    c->pc = 0x{next_pc:04X}u;")
            lines.append("    goto dispatch;")
        lines.append("")

    lines.append("}")
    lines.append("")
    c_path.write_text("\n".join(lines), encoding="utf-8")
    return h_path, c_path


def write_report(res: AnalysisResult, path: str | Path, title: str = "Z80") -> Path:
    """Write human-readable control-flow & coverage report."""
    p = Path(path)
    p.parent.mkdir(parents=True, exist_ok=True)
    pct = (100.0 * res.covered_bytes / res.rom_size) if res.rom_size else 0.0
    lines: List[str] = [
        f"=== {title} Z80 Static Analysis Report ===",
        f"ROM size           : {res.rom_size} bytes (0x0000-0x{res.rom_size - 1:04X})",
        f"Covered ROM bytes  : {res.covered_bytes} bytes ({pct:.2f}%)",
        f"Decoded instrs     : {len(res.instructions)}",
        f"Basic blocks       : {len(res.blocks)}",
        f"Seed addresses     : {len(res.seeds)}",
        f"Indirect sites     : {len(res.indirect_sites)}",
        f"External targets   : {len(res.external_targets)}",
        f"Illegal sites      : {len(res.illegal_sites)}",
        "",
        "--- Indirect Jump / Table Dispatch Sites ---",
    ]
    for src, reason in res.indirect_sites:
        lines.append(f"  0x{src:04X}: {reason}")
    if not res.indirect_sites:
        lines.append("  (none)")

    lines.extend(["", f"--- External Targets (outside 0x0000-0x{res.rom_size - 1:04X}) ---"])
    for src, tgt, mnem in res.external_targets:
        lines.append(f"  0x{src:04X} -> 0x{tgt:04X} ({mnem})")
    if not res.external_targets:
        lines.append("  (none)")

    if res.illegal_sites:
        lines.extend(["", "--- Illegal / Truncated Sites ---"])
        for src, mnem in res.illegal_sites:
            lines.append(f"  0x{src:04X}: {mnem}")

    p.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return p


# ---------------------------------------------------------------------------
# Sharded bank-aware Z80 -> C transpiler (24-bit bank:pc keys)
# ---------------------------------------------------------------------------

def _write_if_changed(path: Path, text: str) -> bool:
    """Write UTF-8 text only when changed so incremental builds stay fast."""
    if path.exists():
        try:
            if path.read_text(encoding="utf-8") == text:
                return False
        except OSError:
            pass
    path.write_text(text, encoding="utf-8")
    return True


def _z80_shard_spec(key: int, bank_start: int, bank_end: int) -> Tuple[str, bool, int, str]:
    """Return (shard_id, is_banked, switch_case_val, range_cond_c) for a 24-bit Z80 block key."""
    bank, pc = split_key(key)
    if bank_start <= pc < bank_end:
        part = (pc - bank_start) >> 12
        lo = bank_start + (part << 12)
        hi = min(bank_end, lo + 0x1000)
        sid = f"b{bank}_{part}"
        case_val = (bank << 4) | part
        range_cond = (
            f"((_k >> 16) == {bank}u && (_k & 0xFFFFu) >= 0x{lo:04X}u && (_k & 0xFFFFu) < 0x{hi:04X}u)"
        )
        return sid, True, case_val, range_cond
    pg = pc >> 11
    lo = pg << 11
    hi = (pg + 1) << 11
    sid = f"f{pg:02x}"
    if lo == 0:
        range_cond = f"((_k & 0xFFFFu) < 0x{hi:04X}u)"
    else:
        range_cond = f"((_k & 0xFFFFu) >= 0x{lo:04X}u && (_k & 0xFFFFu) < 0x{hi:04X}u)"
    return sid, False, pg, range_cond


def list_z80_gen_units(out_dir: str | Path, prefix: str = "z80_gen") -> List[Path]:
    """Return the dispatcher source followed by all active shard sources."""
    out = Path(out_dir)
    return [out / f"{prefix}.c", *sorted(out.glob(f"{prefix}_s_*.c"))]


def transpile_z80_banked(
    res: Z80BankedAnalysisResult,
    out_dir: str | Path,
    prefix: str = "z80_gen",
    func_name: str = "game_z80_run",
) -> Tuple[Path, Path]:
    """Generate `<prefix>.h`, sharded `<prefix>_s_<sid>.c`, and dispatcher `<prefix>.c`."""
    out = Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)
    h_path = out / f"{prefix}.h"
    c_path = out / f"{prefix}.c"
    guard = f"{prefix.upper()}_H"

    h_text = (
        f"/* AUTO-GENERATED - DO NOT EDIT OR REDISTRIBUTE */\n"
        f"#ifndef {guard}\n"
        f"#define {guard}\n\n"
        f'#include "cpurt.h"\n\n'
        f"#ifdef __cplusplus\n"
        f'extern "C" {{\n'
        f"#endif\n\n"
        f"void {func_name}(Z80CPU *c, uint64_t target_cycles);\n\n"
        f"#ifdef __cplusplus\n"
        f"}}\n"
        f"#endif\n\n"
        f"#endif /* {guard} */\n"
    )
    _write_if_changed(h_path, h_text)

    # Group basic blocks by deterministic page / 4 KB bank-slice shard.
    shards: Dict[str, Tuple[bool, int, str, List[Tuple[int, List[Instr]]]]] = {}
    for sk, blk in res.blocks:
        sid, is_banked, case_val, range_cond = _z80_shard_spec(sk, res.bank_start, res.bank_end)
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

        lines: List[str] = [
            "/* AUTO-GENERATED - DO NOT EDIT OR REDISTRIBUTE */",
            f"/* Sharded Z80 -> C unit '{sid}'. */",
            f'#include "{prefix}.h"',
            "",
            f"int {prefix}_shard_{sid}(Z80CPU *c, uint64_t target_cycles) {{",
            "dispatch:",
            "    for (;;) {",
            "        if (c->stop || c->cycles >= target_cycles) {",
            "            return 0;",
            "        }",
            "        if (c->nmi_pending) {",
            "            c->nmi_pending = 0u;",
            "            c->halted = 0u;",
            "            c->iff2 = c->iff1;",
            "            c->iff1 = 0u;",
            "            c->last_key = Z80_DISPATCH_KEY(c);",
            "            rt_push16(c, c->pc);",
            "            z80_inc_r(c, 1u);",
            "            c->cycles += 11u;",
            "            c->pc = 0x0066u;",
            "        } else if (c->irq_pending && c->iff1 && !c->ei_delay) {",
            "            c->irq_pending = 0u;",
            "            c->halted = 0u;",
            "            c->iff1 = 0u;",
            "            c->iff2 = 0u;",
            "            c->last_key = Z80_DISPATCH_KEY(c);",
            "            rt_push16(c, c->pc);",
            "            z80_inc_r(c, 1u);",
            "            c->cycles += 13u;",
            "            c->pc = c->irq_vec;",
            "        }",
            "        if (c->halted) {",
            "            c->ei_delay = 0u;",
            "            z80_inc_r(c, 1u);",
            "            c->cycles += 4u;",
            "            continue;",
            "        }",
            "        uint32_t _k = Z80_DISPATCH_KEY(c);",
            "        switch (_k) {",
        ]

        # Clear ei_delay ONLY when a block actually matches in this shard (or ram_exec succeeds),
        # so an EI right before a cross-shard boundary still delays IRQ for the target instruction.
        for sk, _ in shard_blocks:
            lines.append(f"            case 0x{sk:06X}u: c->ei_delay = 0u; goto L_{sk:06X};")

        lines.extend([
            "            default:",
            f"                if ({range_cond}) {{",
            "                    if (c->ram_exec && c->ram_exec(c, c->pc)) {",
            "                        c->ei_delay = 0u;",
            "                        break;",
            "                    }",
            "                    rt_missing_key(c, _k, c->last_key);",
            "                    return 0;",
            "                }",
            "                return 1;",
            "        }",
            "    }",
            "",
        ])

        for sk, block_instrs in shard_blocks:
            cur_bank, _ = split_key(sk)
            lines.append(f"L_{sk:06X}:")
            block_cyc = 0
            block_r = 0
            terminated = False
            last_ins: Instr | None = None
            last_key = sk

            for ins in block_instrs:
                last_ins = ins
                ik = (
                    ((cur_bank & 0xFF) << 16) | ins.pc
                    if res.bank_start <= ins.pc < res.bank_end
                    else ins.pc
                )
                last_key = ik
                lines.append(f"    /* {fmt_key(ik)}: {ins.mnemonic} */")
                stmts, block_cyc, block_r, terminated = _emit_instr_body(
                    ins, block_cyc, block_r, banked=True, cur_key=ik
                )
                for s in stmts:
                    lines.append(f"    {s}")
                if terminated:
                    break

            if not terminated and last_ins is not None:
                next_pc = (last_ins.pc + last_ins.size) & 0xFFFF
                if block_r & 0x7F:
                    lines.append(f"    z80_inc_r(c, {block_r & 0x7F}u);")
                if block_cyc:
                    lines.append(f"    c->cycles += {block_cyc}u;")
                lines.append(f"    c->last_key = 0x{last_key:06X}u;")
                lines.append(f"    c->pc = 0x{next_pc:04X}u;")
                lines.append("    goto dispatch;")
            lines.append("")

        lines.append("}")
        lines.append("")
        _write_if_changed(shard_path, "\n".join(lines))

    for old_shard in out.glob(f"{prefix}_s_*.c"):
        if old_shard not in active_shard_paths:
            old_shard.unlink()

    disp: List[str] = [
        "/* AUTO-GENERATED - DO NOT EDIT OR REDISTRIBUTE */",
        f"/* Instructions: {len(res.instructions)}, Basic blocks: {len(res.blocks)}, Covered ROM bytes: {res.covered_bytes}/{res.total_rom_bytes} */",
        f'#include "{prefix}.h"',
        "",
    ]
    for sid in sorted_sids:
        disp.append(f"extern int {prefix}_shard_{sid}(Z80CPU *c, uint64_t target_cycles);")

    disp.extend([
        "",
        f"void {func_name}(Z80CPU *c, uint64_t target_cycles) {{",
        "    for (;;) {",
        "        if (c->stop || c->cycles >= target_cycles) {",
        "            return;",
        "        }",
        "        if (c->nmi_pending) {",
        "            c->nmi_pending = 0u;",
        "            c->halted = 0u;",
        "            c->iff2 = c->iff1;",
        "            c->iff1 = 0u;",
        "            c->last_key = Z80_DISPATCH_KEY(c);",
        "            rt_push16(c, c->pc);",
        "            z80_inc_r(c, 1u);",
        "            c->cycles += 11u;",
        "            c->pc = 0x0066u;",
        "        } else if (c->irq_pending && c->iff1 && !c->ei_delay) {",
        "            c->irq_pending = 0u;",
        "            c->halted = 0u;",
        "            c->iff1 = 0u;",
        "            c->iff2 = 0u;",
        "            c->last_key = Z80_DISPATCH_KEY(c);",
        "            rt_push16(c, c->pc);",
        "            z80_inc_r(c, 1u);",
        "            c->cycles += 13u;",
        "            c->pc = c->irq_vec;",
        "        }",
        "        if (c->halted) {",
        "            c->ei_delay = 0u;",
        "            z80_inc_r(c, 1u);",
        "            c->cycles += 4u;",
        "            continue;",
        "        }",
        "        uint32_t _k = Z80_DISPATCH_KEY(c);",
        "        uint32_t _p = _k & 0xFFFFu;",
        "        int _cont;",
    ])

    if banked_shards:
        disp.extend([
            f"        if (_p >= 0x{res.bank_start:04X}u && _p < 0x{res.bank_end:04X}u) {{",
            f"            switch (((_k >> 16) << 4) | ((_p - 0x{res.bank_start:04X}u) >> 12)) {{",
        ])
        for sid, cval in banked_shards:
            disp.append(f"                case 0x{cval:X}u: _cont = {prefix}_shard_{sid}(c, target_cycles); break;")
        disp.extend([
            "                default:",
            "                    if (c->ram_exec && c->ram_exec(c, c->pc)) { c->ei_delay = 0u; continue; }",
            "                    rt_missing_key(c, _k, c->last_key);",
            "                    return;",
            "            }",
            "        } else {",
        ])
    else:
        disp.append("        {")

    disp.append("            switch (_p >> 11) {")
    for sid, cval in fixed_shards:
        disp.append(f"                case 0x{cval:X}u: _cont = {prefix}_shard_{sid}(c, target_cycles); break;")
    disp.extend([
        "                default:",
        "                    if (c->ram_exec && c->ram_exec(c, c->pc)) { c->ei_delay = 0u; continue; }",
        "                    rt_missing_key(c, _k, c->last_key);",
        "                    return;",
        "            }",
        "        }",
        "        if (!_cont) {",
        "            return;",
        "        }",
        "    }",
        "}",
        "",
    ])

    _write_if_changed(c_path, "\n".join(disp))
    return h_path, c_path


def write_z80_banked_report(
    res: Z80BankedAnalysisResult,
    path: str | Path,
    title: str = "Z80",
) -> Path:
    """Write human-readable banked Z80 control-flow & coverage report."""
    p = Path(path)
    p.parent.mkdir(parents=True, exist_ok=True)
    pct = (100.0 * res.covered_bytes / res.total_rom_bytes) if res.total_rom_bytes else 0.0
    lines: List[str] = [
        f"=== {title} Banked Z80 Static Analysis Report ===",
        f"Total ROM bytes    : {res.total_rom_bytes} bytes",
        f"Bank window        : 0x{res.bank_start:04X}-0x{res.bank_end - 1:04X}" if res.bank_end > res.bank_start else "Bank window        : (none)",
        f"Covered ROM bytes  : {res.covered_bytes} bytes ({pct:.2f}%)",
        f"Decoded instrs     : {len(res.instructions)}",
        f"Basic blocks       : {len(res.blocks)}",
        f"Seed keys          : {len(res.seeds)}",
        f"Indirect sites     : {len(res.indirect_sites)}",
        f"External targets   : {len(res.external_targets)}",
        f"Illegal sites      : {len(res.illegal_sites)}",
        "",
        "--- Indirect Jump / Table Dispatch Sites ---",
    ]
    for src, reason in res.indirect_sites:
        lines.append(f"  {fmt_key(src)}: {reason}")
    if not res.indirect_sites:
        lines.append("  (none)")

    lines.extend(["", "--- External / Unresolved Targets ---"])
    for src, tgt, mnem in res.external_targets:
        lines.append(f"  {fmt_key(src)} -> 0x{tgt:04X} ({mnem})")
    if not res.external_targets:
        lines.append("  (none)")

    if res.illegal_sites:
        lines.extend(["", "--- Illegal / Truncated Sites ---"])
        for src, mnem in res.illegal_sites:
            lines.append(f"  {fmt_key(src)}: {mnem}")

    p.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return p
