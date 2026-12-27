"""Static Signetics 2650 -> C transpiler."""

from __future__ import annotations

from pathlib import Path
from typing import List, Set, Tuple

from .s2650_analyze import S2650AnalysisResult
from .s2650_dec import PAGE, S2650Instr


def _cond_expr(cond: int) -> str:
    if cond == 3:
        return "1"
    return f"((c->psl >> 6) == {cond}u)"


def _emit_rel_ea(ins: S2650Instr) -> Tuple[str, str]:
    assert ins.target is not None
    if ins.indirect:
        return "_ea", f"uint16_t _ea = s2650_r15_ind(c, 0x{ins.target:04X}u);"
    return f"0x{ins.target:04X}u", ""


def _emit_abs_data_ea(ins: S2650Instr) -> Tuple[str, str, int]:
    """Return (ea_expr, setup_stmt, data_reg_idx)."""
    assert ins.raw13 is not None
    page = ins.addr & PAGE
    ind = 1 if ins.indirect else 0
    if ins.index_mode == 0 and not ind:
        return f"0x{(page | ins.raw13):04X}u", "", ins.reg
    data_reg = 0 if ins.index_mode != 0 else ins.reg
    setup = (
        f"uint16_t _ea = s2650_abs_ea(c, 0x{page:04X}u, 0x{ins.raw13:04X}u, "
        f"{ind}, {ins.index_mode}, {ins.reg});"
    )
    return "_ea", setup, data_reg


def _emit_branch_ea(ins: S2650Instr) -> str:
    assert ins.target is not None
    if ins.indirect:
        return f"s2650_r15_ind(c, 0x{ins.target:04X}u)"
    return f"0x{ins.target:04X}u"


def _emit_instr(ins: S2650Instr, block_starts: Set[int]) -> Tuple[List[str], bool]:
    """Emit C statements for one S2650 instruction. Returns (lines, terminated)."""
    m = ins.mnemonic
    r = ins.reg
    lines: List[str] = [f"c->cycles += {ins.cycles}u;"]

    # --- Register-to-register / zero ---
    if m == "NOP":
        return lines, False
    if m == "LODZ":
        lines.append(f"c->r[0] = c->r[{r}]; s2650_set_cc(c, c->r[0]);")
        return lines, False
    if m == "STRZ":
        lines.append(f"c->r[{r}] = c->r[0]; s2650_set_cc(c, c->r[{r}]);")
        return lines, False
    if m == "EORZ":
        lines.append(f"c->r[0] ^= c->r[{r}]; s2650_set_cc(c, c->r[0]);")
        return lines, False
    if m == "ANDZ":
        lines.append(f"c->r[0] &= c->r[{r}]; s2650_set_cc(c, c->r[0]);")
        return lines, False
    if m == "IORZ":
        lines.append(f"c->r[0] |= c->r[{r}]; s2650_set_cc(c, c->r[0]);")
        return lines, False
    if m == "ADDZ":
        lines.append(f"s2650_add(c, &c->r[0], c->r[{r}]);")
        return lines, False
    if m == "SUBZ":
        lines.append(f"s2650_sub(c, &c->r[0], c->r[{r}]);")
        return lines, False
    if m == "COMZ":
        lines.append(f"s2650_com(c, c->r[0], c->r[{r}]);")
        return lines, False
    if m == "DAR":
        lines.append(f"s2650_dar(c, &c->r[{r}]);")
        return lines, False
    if m == "RRL":
        lines.append(f"s2650_rrl(c, &c->r[{r}]);")
        return lines, False
    if m == "RRR":
        lines.append(f"s2650_rrr(c, &c->r[{r}]);")
        return lines, False

    # --- Status ops ---
    if m == "SPSU":
        lines.append("c->r[0] = (uint8_t)(s2650_get_psu(c) & ~S2650_PSU_PSU34); s2650_set_cc(c, c->r[0]);")
        return lines, False
    if m == "SPSL":
        lines.append("c->r[0] = c->psl; s2650_set_cc(c, c->r[0]);")
        return lines, False
    if m == "LPSU":
        lines.append("s2650_lpsu(c, c->r[0]);")
        lines.append(f"c->pc = 0x{ins.next_pc:04X}u; continue;")
        return lines, True
    if m == "LPSL":
        lines.append("s2650_lpsl(c, c->r[0]);")
        return lines, False
    if m == "CPSU":
        lines.append(f"s2650_cpsu(c, 0x{ins.imm:02X}u);")
        lines.append(f"c->pc = 0x{ins.next_pc:04X}u; continue;")
        return lines, True
    if m == "PPSU":
        lines.append(f"s2650_ppsu(c, 0x{ins.imm:02X}u);")
        return lines, False
    if m == "CPSL":
        lines.append(f"s2650_cpsl(c, 0x{ins.imm:02X}u);")
        return lines, False
    if m == "PPSL":
        lines.append(f"s2650_ppsl(c, 0x{ins.imm:02X}u);")
        return lines, False
    if m == "TPSU":
        lines.append(f"s2650_tpsu(c, 0x{ins.imm:02X}u);")
        return lines, False
    if m == "TPSL":
        lines.append(f"s2650_tpsl(c, 0x{ins.imm:02X}u);")
        return lines, False
    if m == "TMI":
        lines.append(f"s2650_tmi(c, c->r[{r}], 0x{ins.imm:02X}u);")
        return lines, False

    # --- I/O ops ---
    if m == "REDC":
        lines.append(f"c->r[{r}] = s2650_data_r(c, S2650_CTRL_PORT); s2650_set_cc(c, c->r[{r}]);")
        return lines, False
    if m == "REDD":
        lines.append(f"c->r[{r}] = s2650_data_r(c, S2650_DATA_PORT); s2650_set_cc(c, c->r[{r}]);")
        return lines, False
    if m == "WRTC":
        lines.append(f"s2650_data_w(c, S2650_CTRL_PORT, c->r[{r}]);")
        return lines, False
    if m == "WRTD":
        lines.append(f"s2650_data_w(c, S2650_DATA_PORT, c->r[{r}]);")
        return lines, False
    if m == "REDE":
        lines.append(f"c->r[{r}] = s2650_io_r(c, 0x{ins.imm:02X}u); s2650_set_cc(c, c->r[{r}]);")
        return lines, False
    if m == "WRTE":
        lines.append(f"s2650_io_w(c, 0x{ins.imm:02X}u, c->r[{r}]);")
        return lines, False

    # --- Immediate ALU/load ---
    imm_map = {
        "LODI": f"c->r[{r}] = 0x{ins.imm or 0:02X}u; s2650_set_cc(c, c->r[{r}]);",
        "EORI": f"c->r[{r}] ^= 0x{ins.imm or 0:02X}u; s2650_set_cc(c, c->r[{r}]);",
        "ANDI": f"c->r[{r}] &= 0x{ins.imm or 0:02X}u; s2650_set_cc(c, c->r[{r}]);",
        "IORI": f"c->r[{r}] |= 0x{ins.imm or 0:02X}u; s2650_set_cc(c, c->r[{r}]);",
        "ADDI": f"s2650_add(c, &c->r[{r}], 0x{ins.imm or 0:02X}u);",
        "SUBI": f"s2650_sub(c, &c->r[{r}], 0x{ins.imm or 0:02X}u);",
        "COMI": f"s2650_com(c, c->r[{r}], 0x{ins.imm or 0:02X}u);",
    }
    if m in imm_map:
        lines.append(imm_map[m])
        return lines, False

    # --- Relative data ops ---
    if m in ("LODR", "STRR", "EORR", "ANDR", "IORR", "ADDR", "SUBR", "COMR"):
        ea_expr, setup = _emit_rel_ea(ins)
        if m == "LODR":
            op_s = f"c->r[{r}] = s2650_r8(c, {ea_expr}); s2650_set_cc(c, c->r[{r}]);"
        elif m == "STRR":
            op_s = f"s2650_w8(c, {ea_expr}, c->r[{r}]);"
        elif m == "EORR":
            op_s = f"c->r[{r}] ^= s2650_r8(c, {ea_expr}); s2650_set_cc(c, c->r[{r}]);"
        elif m == "ANDR":
            op_s = f"c->r[{r}] &= s2650_r8(c, {ea_expr}); s2650_set_cc(c, c->r[{r}]);"
        elif m == "IORR":
            op_s = f"c->r[{r}] |= s2650_r8(c, {ea_expr}); s2650_set_cc(c, c->r[{r}]);"
        elif m == "ADDR":
            op_s = f"s2650_add(c, &c->r[{r}], s2650_r8(c, {ea_expr}));"
        elif m == "SUBR":
            op_s = f"s2650_sub(c, &c->r[{r}], s2650_r8(c, {ea_expr}));"
        else:  # COMR
            op_s = f"s2650_com(c, c->r[{r}], s2650_r8(c, {ea_expr}));"
        if setup:
            lines.append(f"{{ {setup} {op_s} }}")
        else:
            lines.append(op_s)
        return lines, False

    # --- Absolute data ops ---
    if m in ("LODA", "STRA", "EORA", "ANDA", "IORA", "ADDA", "SUBA", "COMA"):
        ea_expr, setup, dr = _emit_abs_data_ea(ins)
        if m == "LODA":
            op_s = f"c->r[{dr}] = s2650_r8(c, {ea_expr}); s2650_set_cc(c, c->r[{dr}]);"
        elif m == "STRA":
            op_s = f"s2650_w8(c, {ea_expr}, c->r[{dr}]);"
        elif m == "EORA":
            op_s = f"c->r[{dr}] ^= s2650_r8(c, {ea_expr}); s2650_set_cc(c, c->r[{dr}]);"
        elif m == "ANDA":
            op_s = f"c->r[{dr}] &= s2650_r8(c, {ea_expr}); s2650_set_cc(c, c->r[{dr}]);"
        elif m == "IORA":
            op_s = f"c->r[{dr}] |= s2650_r8(c, {ea_expr}); s2650_set_cc(c, c->r[{dr}]);"
        elif m == "ADDA":
            op_s = f"s2650_add(c, &c->r[{dr}], s2650_r8(c, {ea_expr}));"
        elif m == "SUBA":
            op_s = f"s2650_sub(c, &c->r[{dr}], s2650_r8(c, {ea_expr}));"
        else:  # COMA
            op_s = f"s2650_com(c, c->r[{dr}], s2650_r8(c, {ea_expr}));"
        if setup:
            lines.append(f"{{ {setup} {op_s} }}")
        else:
            lines.append(op_s)
        return lines, False

    # --- HALT ---
    if m == "HALT":
        lines.append(f"c->halted = 1u; c->pc = 0x{ins.addr:04X}u; break;")
        return lines, True

    # --- Returns ---
    if m == "RETC":
        assert ins.cond is not None
        cond = _cond_expr(ins.cond)
        if ins.cond == 3:
            lines.append(f"c->cycles += 6u; c->last_pc = 0x{ins.addr:04X}u; c->pc = s2650_pop_ras(c); continue;")
            return lines, True
        lines.append(
            f"if ({cond}) {{ c->cycles += 6u; c->last_pc = 0x{ins.addr:04X}u; c->pc = s2650_pop_ras(c); continue; }}"
        )
        return lines, False

    if m == "RETE":
        assert ins.cond is not None
        cond = _cond_expr(ins.cond)
        body = (
            f"c->last_pc = 0x{ins.addr:04X}u; "
            f"c->pc = s2650_pop_ras(c); "
            f"s2650_set_psu(c, (uint8_t)(c->psu & ~S2650_PSU_II)); continue;"
        )
        if ins.cond == 3:
            lines.append(body)
            return lines, True
        lines.append(f"if ({cond}) {{ {body} }}")
        return lines, False

    # --- Branches & calls ---
    def emit_goto_or_break(tgt_addr: int) -> str:
        if tgt_addr in block_starts:
            return (
                f"c->last_pc = 0x{ins.addr:04X}u; "
                f"if (c->cycles < target_cycles && !c->stop && !(c->irq_line && !(c->psu & S2650_PSU_II))) "
                f"goto L_{tgt_addr:04X}; "
                f"c->pc = 0x{tgt_addr:04X}u; continue;"
            )
        return f"c->last_pc = 0x{ins.addr:04X}u; c->pc = 0x{tgt_addr:04X}u; continue;"

    if m in ("BXA", "BSXA"):
        ea_expr = _emit_branch_ea(ins)
        if m == "BSXA":
            lines.append(f"s2650_push_ras(c, 0x{ins.next_pc:04X}u);")
        lines.append(
            f"c->last_pc = 0x{ins.addr:04X}u; "
            f"c->pc = (uint16_t)(({ea_expr} + c->r[3]) & S2650_AMSK); continue;"
        )
        return lines, True

    if m in ("BCTR", "BCTA", "ZBRR", "BCFR", "BCFA", "BRNR", "BRNA", "BIRR", "BIRA", "BDRR", "BDRA"):
        if m == "ZBRR":
            cond = "1"
        elif m in ("BCTR", "BCTA"):
            assert ins.cond is not None
            cond = _cond_expr(ins.cond)
        elif m in ("BCFR", "BCFA"):
            assert ins.cond is not None
            cond = f"((c->psl >> 6) != {ins.cond}u)"
        elif m in ("BRNR", "BRNA"):
            cond = f"(c->r[{r}] != 0u)"
        elif m in ("BIRR", "BIRA"):
            cond = f"((++c->r[{r}]) != 0u)"
        else:  # BDRR / BDRA
            cond = f"((--c->r[{r}]) != 0u)"

        if ins.indirect:
            ea_expr = _emit_branch_ea(ins)
            body = f"c->last_pc = 0x{ins.addr:04X}u; c->pc = {ea_expr}; continue;"
        else:
            assert ins.target is not None
            body = emit_goto_or_break(ins.target)

        if cond == "1":
            lines.append(body)
            return lines, True
        lines.append(f"if ({cond}) {{ {body} }}")
        lines.append(f"c->pc = 0x{ins.next_pc:04X}u; continue;")
        return lines, True

    if m in ("BSTR", "BSTA", "ZBSR", "BSFR", "BSFA", "BSNR", "BSNA"):
        if m == "ZBSR":
            cond = "1"
        elif m in ("BSTR", "BSTA"):
            assert ins.cond is not None
            cond = _cond_expr(ins.cond)
        elif m in ("BSFR", "BSFA"):
            assert ins.cond is not None
            cond = f"((c->psl >> 6) != {ins.cond}u)"
        else:  # BSNR / BSNA
            cond = f"(c->r[{r}] != 0u)"

        if ins.indirect:
            ea_expr = _emit_branch_ea(ins)
            body = (
                f"uint16_t _ea = {ea_expr}; "
                f"s2650_push_ras(c, 0x{ins.next_pc:04X}u); "
                f"c->last_pc = 0x{ins.addr:04X}u; c->pc = _ea; continue;"
            )
        else:
            assert ins.target is not None
            push_s = f"s2650_push_ras(c, 0x{ins.next_pc:04X}u);"
            body = f"{push_s} {emit_goto_or_break(ins.target)}"

        if cond == "1":
            lines.append(body)
            return lines, True
        lines.append(f"if ({cond}) {{ {body} }}")
        lines.append(f"c->pc = 0x{ins.next_pc:04X}u; continue;")
        return lines, True

    # Illegal fallback
    lines.append(f"c->last_pc = 0x{ins.addr:04X}u; s2650_log_missing(c, 0x{ins.addr:04X}u, c->last_pc); break;")
    return lines, True


def transpile_s2650(
    res: S2650AnalysisResult,
    *,
    out_dir: Path,
    prefix: str = "s2650_gen",
    func_name: str = "game_s2650_run",
) -> None:
    out_dir.mkdir(parents=True, exist_ok=True)
    h_path = out_dir / f"{prefix}.h"
    c_path = out_dir / f"{prefix}.c"

    guard = f"{prefix.upper()}_H"
    h_lines = [
        f"#ifndef {guard}",
        f"#define {guard}",
        "",
        '#include "s2650rt.h"',
        "",
        "#ifdef __cplusplus",
        'extern "C" {',
        "#endif",
        "",
        f"void {func_name}(S2650CPU *c, uint64_t target_cycles);",
        "",
        "#ifdef __cplusplus",
        "}",
        "#endif",
        "",
        f"#endif /* {guard} */",
        "",
    ]
    h_path.write_text("\n".join(h_lines), encoding="utf-8")

    block_starts = set(res.blocks.keys())
    c_lines: List[str] = [
        f'#include "{prefix}.h"',
        "",
        f"void {func_name}(S2650CPU *c, uint64_t target_cycles) {{",
        "    while (c->cycles < target_cycles && !c->stop) {",
        "        if (c->irq_line && !(c->psu & S2650_PSU_II)) {",
        "            s2650_take_irq(c);",
        "        }",
        "        if (c->halted) {",
        "            c->cycles = target_cycles;",
        "            break;",
        "        }",
        "        switch (c->pc) {",
    ]
    for start in sorted(res.blocks.keys()):
        c_lines.append(f"            case 0x{start:04X}u: goto L_{start:04X};")
    c_lines.extend([
        "            default:",
        "                s2650_log_missing(c, c->pc, c->last_pc);",
        "                break;",
        "        }",
        "        continue;",
    ])

    for start in sorted(res.blocks.keys()):
        blk = res.blocks[start]
        c_lines.append(f"    L_{start:04X}:")
        terminated = False
        for ins in blk:
            stmt_lines, terminated = _emit_instr(ins, block_starts)
            for s in stmt_lines:
                c_lines.append(f"        {s}")
            if terminated:
                break
        if not terminated:
            nxt = blk[-1].next_pc
            if nxt in block_starts:
                c_lines.append(
                    f"        if (c->cycles < target_cycles && !c->stop && !(c->irq_line && !(c->psu & S2650_PSU_II))) "
                    f"goto L_{nxt:04X};"
                )
            c_lines.append(f"        c->pc = 0x{nxt:04X}u; continue;")

    c_lines.extend([
        "    }",
        "}",
        "",
    ])
    c_path.write_text("\n".join(c_lines), encoding="utf-8")


def write_s2650_report(res: S2650AnalysisResult, path: Path, *, title: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    pct = (100.0 * res.covered_bytes / res.total_rom_bytes) if res.total_rom_bytes else 0.0
    lines = [
        f"Signetics 2650 Static Analysis Report: {title}",
        f"ROM bytes:     {res.total_rom_bytes} (ranges: {res.rom_ranges})",
        f"Covered bytes: {res.covered_bytes} ({pct:.2f}%)",
        f"Instructions:  {len(res.instructions)}",
        f"Basic blocks:  {len(res.blocks)}",
        f"Entries:       {len(res.entry_points)}",
        f"Indirect:      {len(res.indirect_sites)}",
        f"Illegal:       {len(res.illegal_sites)}",
        "",
    ]
    if res.indirect_sites:
        lines.append("Indirect / Indexed sites:")
        for ins in res.indirect_sites:
            lines.append(f"  0x{ins.addr:04X}: {ins.text}")
        lines.append("")
    if res.illegal_sites:
        lines.append("Illegal sites:")
        for ins in res.illegal_sites:
            lines.append(f"  0x{ins.addr:04X}: {ins.text}")
        lines.append("")
    path.write_text("\n".join(lines), encoding="utf-8")
