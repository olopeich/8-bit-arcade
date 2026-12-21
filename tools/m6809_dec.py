"""Complete Motorola MC6809 instruction decoder (pages 0x00, 0x10, 0x11).

Follows MAME src/devices/cpu/m6809/m6809.lst and base6x09.lst semantics.
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Any, Callable, Dict, Optional

_IDX_REGS = ("X", "Y", "U", "S")
_TFR_REGS = {
    0: "D", 1: "X", 2: "Y", 3: "U", 4: "S", 5: "PC",
    8: "A", 9: "B", 10: "CC", 11: "DP",
}
_BRANCH_COND = (
    ("BRA", None),   # 0x20
    ("BRN", "NEVER"),# 0x21
    ("BHI", "HI"),   # 0x22
    ("BLS", "LS"),   # 0x23
    ("BCC", "CC"),   # 0x24
    ("BCS", "CS"),   # 0x25
    ("BNE", "NE"),   # 0x26
    ("BEQ", "EQ"),   # 0x27
    ("BVC", "VC"),   # 0x28
    ("BVS", "VS"),   # 0x29
    ("BPL", "PL"),   # 0x2A
    ("BMI", "MI"),   # 0x2B
    ("BGE", "GE"),   # 0x2C
    ("BLT", "LT"),   # 0x2D
    ("BGT", "GT"),   # 0x2E
    ("BLE", "LE"),   # 0x2F
)
_SINGLE_OPS = (
    "NEG", "NEG", "XNC", "COM",
    "LSR", "LSR", "ROR", "ASR",
    "ASL", "ROL", "DEC", "XDEC",
    "INC", "TST", "JMP", "CLR",
)
_SINGLE_INH_OPS = (
    "NEG", "NEG", "XNC", "COM",
    "LSR", "LSR", "ROR", "ASR",
    "ASL", "ROL", "DEC", "XDEC",
    "INC", "TST", "XCLR", "CLR",
)


def _s8(v: int) -> int:
    return v - 0x100 if v >= 0x80 else v


def _s16(v: int) -> int:
    return v - 0x10000 if v >= 0x8000 else v


def _fmt_push_mask(mask: int, is_s: bool) -> str:
    names = []
    order = (
        (0x01, "CC"),
        (0x02, "A"),
        (0x04, "B"),
        (0x08, "DP"),
        (0x10, "X"),
        (0x20, "Y"),
        (0x40, "U" if is_s else "S"),
        (0x80, "PC"),
    )
    for bit, name in order:
        if mask & bit:
            names.append(name)
    return ",".join(names) if names else "0"


@dataclass
class M6809Instr:
    pc: int
    size: int
    raw: bytes
    mnemonic: str
    op: str
    mode: str                     # inh, imm8, imm16, dir, idx, ext, rel8, rel16, tfr, mask
    reg: Optional[str] = None
    imm: Optional[int] = None
    cond: Optional[str] = None
    idx: Optional[Dict[str, Any]] = None
    flow: str = "fallthrough"     # fallthrough, jump, cond_jump, call, ind_jump, ind_call, ret, swi, sync, cwai, illegal
    target: Optional[int] = None
    cycles: int = 2
    cycles_taken: int = 2


def decode_indexed(read8: Callable[[int], int], pos: int) -> tuple[Dict[str, Any], int, str]:
    """Decode MC6809 indexed post-byte starting at `pos`.

    Returns (idx_dict, next_pos, formatted_operand).
    """
    pb = read8(pos) & 0xFF
    pos = (pos + 1) & 0xFFFF
    reg = _IDX_REGS[(pb >> 5) & 3]

    if (pb & 0x80) == 0:
        off = pb & 0x1F
        if off & 0x10:
            off -= 0x20
        idx = {
            "kind": "const_off",
            "reg": reg,
            "offset": off,
            "indirect": False,
            "extra_cycles": 1,
            "pc_rel_ea": None,
        }
        return idx, pos, f"{off},{reg}"

    sub = pb & 0x0F
    ind = bool(pb & 0x10)
    extra = 3 if ind else 0
    off: Optional[int] = None
    pc_rel_ea: Optional[int] = None

    if sub == 0x00:
        kind, text, cyc = "postinc1", f",{reg}+", 2
    elif sub == 0x01:
        kind, text, cyc = "postinc2", f",{reg}++", 3
    elif sub == 0x02:
        kind, text, cyc = "predec1", f",-{reg}", 2
    elif sub == 0x03:
        kind, text, cyc = "predec2", f",--{reg}", 3
    elif sub == 0x04:
        kind, text, cyc = "zero", f",{reg}", 0
    elif sub == 0x05:
        kind, text, cyc = "acc_b", f"B,{reg}", 1
    elif sub == 0x06:
        kind, text, cyc = "acc_a", f"A,{reg}", 1
    elif sub == 0x08:
        off = _s8(read8(pos) & 0xFF)
        pos = (pos + 1) & 0xFFFF
        kind, text, cyc = "off8", f"{off},{reg}", 1
    elif sub == 0x09:
        hi = read8(pos) & 0xFF
        lo = read8((pos + 1) & 0xFFFF) & 0xFF
        off = _s16((hi << 8) | lo)
        pos = (pos + 2) & 0xFFFF
        kind, text, cyc = "off16", f"{off},{reg}", 4
    elif sub == 0x0B:
        kind, text, cyc = "acc_d", f"D,{reg}", 4
    elif sub == 0x0C:
        off = _s8(read8(pos) & 0xFF)
        pos = (pos + 1) & 0xFFFF
        pc_rel_ea = (pos + off) & 0xFFFF
        kind, text, cyc = "pc8", f"${pc_rel_ea:04X},PCR", 1
    elif sub == 0x0D:
        hi = read8(pos) & 0xFF
        lo = read8((pos + 1) & 0xFFFF) & 0xFF
        off = _s16((hi << 8) | lo)
        pos = (pos + 2) & 0xFFFF
        pc_rel_ea = (pos + off) & 0xFFFF
        kind, text, cyc = "pc16", f"${pc_rel_ea:04X},PCR", 5
    elif sub == 0x0F and ind:
        hi = read8(pos) & 0xFF
        lo = read8((pos + 1) & 0xFFFF) & 0xFF
        off = (hi << 8) | lo
        pos = (pos + 2) & 0xFFFF
        # MAME m6809.lst:584-603 -> 5 extra cycles total for [n16]
        idx = {
            "kind": "ext_ind",
            "reg": None,
            "offset": off,
            "indirect": True,
            "extra_cycles": 5,
            "pc_rel_ea": None,
        }
        return idx, pos, f"[${off:04X}]"
    else:
        # Illegal indexed post-byte
        idx = {
            "kind": "illegal",
            "reg": reg,
            "offset": pb,
            "indirect": ind,
            "extra_cycles": 0,
            "pc_rel_ea": None,
        }
        return idx, pos, f"ILLEGAL_IDX(${pb:02X})"

    if ind:
        text = f"[{text}]"
    idx = {
        "kind": kind,
        "reg": reg,
        "offset": off,
        "indirect": ind,
        "extra_cycles": cyc + extra,
        "pc_rel_ea": pc_rel_ea,
    }
    return idx, pos, text


def _read_u16(read8: Callable[[int], int], pos: int) -> int:
    return ((read8(pos) & 0xFF) << 8) | (read8((pos + 1) & 0xFFFF) & 0xFF)


def _fmt_tfr_pair(pb: int) -> str:
    src = _TFR_REGS.get((pb >> 4) & 0x0F, f"?{(pb >> 4) & 0x0F}")
    dst = _TFR_REGS.get(pb & 0x0F, f"?{pb & 0x0F}")
    return f"{src},{dst}"


def decode_m6809(read8: Callable[[int], int], pc: int) -> M6809Instr:
    """Decode one MC6809 instruction at `pc` using `read8(addr)`."""
    pc &= 0xFFFF
    pos = pc
    op_byte = read8(pos) & 0xFF
    pos = (pos + 1) & 0xFFFF

    def finish(
        mnemonic: str,
        op: str,
        mode: str,
        *,
        reg: Optional[str] = None,
        imm: Optional[int] = None,
        cond: Optional[str] = None,
        idx: Optional[Dict[str, Any]] = None,
        flow: str = "fallthrough",
        target: Optional[int] = None,
        cycles: int = 2,
        cycles_taken: Optional[int] = None,
    ) -> M6809Instr:
        size = (pos - pc) & 0xFFFF
        raw = bytes(read8((pc + i) & 0xFFFF) & 0xFF for i in range(size))
        return M6809Instr(
            pc=pc,
            size=size,
            raw=raw,
            mnemonic=mnemonic,
            op=op,
            mode=mode,
            reg=reg,
            imm=imm,
            cond=cond,
            idx=idx,
            flow=flow,
            target=target,
            cycles=cycles,
            cycles_taken=cycles if cycles_taken is None else cycles_taken,
        )

    # ---------------- Page 2 (0x10 xx) ----------------
    if op_byte == 0x10:
        b2 = read8(pos) & 0xFF
        pos = (pos + 1) & 0xFFFF

        if 0x20 <= b2 <= 0x2F:
            short_mn, cond = _BRANCH_COND[b2 - 0x20]
            mn = "L" + short_mn
            off = _s16(_read_u16(read8, pos))
            pos = (pos + 2) & 0xFFFF
            tgt = (pos + off) & 0xFFFF
            if b2 == 0x20:
                return finish(f"LBRA ${tgt:04X}", "LBRA", "rel16", flow="jump", target=tgt, cycles=5)
            if b2 == 0x21:
                return finish(f"LBRN ${tgt:04X}", "LBRN", "rel16", flow="fallthrough", target=tgt, cycles=5)
            return finish(
                f"{mn} ${tgt:04X}", mn, "rel16", cond=cond,
                flow="cond_jump", target=tgt, cycles=5, cycles_taken=6,
            )

        if b2 == 0x3F:
            return finish("SWI2", "SWI2", "inh", flow="swi", cycles=20)

        p2_16 = {
            0x83: ("CMPD", "D", "imm16", 5),
            0x8C: ("CMPY", "Y", "imm16", 5),
            0x8E: ("LDY",  "Y", "imm16", 4),
            0x93: ("CMPD", "D", "dir",   7),
            0x9C: ("CMPY", "Y", "dir",   7),
            0x9E: ("LDY",  "Y", "dir",   6),
            0x9F: ("STY",  "Y", "dir",   6),
            0xA3: ("CMPD", "D", "idx",   7),
            0xAC: ("CMPY", "Y", "idx",   7),
            0xAE: ("LDY",  "Y", "idx",   6),
            0xAF: ("STY",  "Y", "idx",   6),
            0xB3: ("CMPD", "D", "ext",   8),
            0xBC: ("CMPY", "Y", "ext",   8),
            0xBE: ("LDY",  "Y", "ext",   7),
            0xBF: ("STY",  "Y", "ext",   7),
            0xCE: ("LDS",  "S", "imm16", 4),
            0xDE: ("LDS",  "S", "dir",   6),
            0xDF: ("STS",  "S", "dir",   6),
            0xEE: ("LDS",  "S", "idx",   6),
            0xEF: ("STS",  "S", "idx",   6),
            0xFE: ("LDS",  "S", "ext",   7),
            0xFF: ("STS",  "S", "ext",   7),
        }
        if b2 in p2_16:
            mn, reg, mode, base_cyc = p2_16[b2]
            if mode == "imm16":
                imm = _read_u16(read8, pos)
                pos = (pos + 2) & 0xFFFF
                return finish(f"{mn} #${imm:04X}", mn, mode, reg=reg, imm=imm, cycles=base_cyc)
            if mode == "dir":
                imm = read8(pos) & 0xFF
                pos = (pos + 1) & 0xFFFF
                return finish(f"{mn} <${imm:02X}", mn, mode, reg=reg, imm=imm, cycles=base_cyc)
            if mode == "ext":
                imm = _read_u16(read8, pos)
                pos = (pos + 2) & 0xFFFF
                return finish(f"{mn} ${imm:04X}", mn, mode, reg=reg, imm=imm, cycles=base_cyc)
            idx, pos, text = decode_indexed(read8, pos)
            if idx["kind"] == "illegal":
                return finish(f"ILL10 {b2:02X}", "ILLEGAL", "inh", flow="illegal", cycles=2)
            return finish(f"{mn} {text}", mn, mode, reg=reg, idx=idx, cycles=base_cyc + idx["extra_cycles"])

        return finish(f"ILL10 {b2:02X}", "ILLEGAL", "inh", flow="illegal", cycles=2)

    # ---------------- Page 3 (0x11 xx) ----------------
    if op_byte == 0x11:
        b2 = read8(pos) & 0xFF
        pos = (pos + 1) & 0xFFFF

        if b2 == 0x3F:
            return finish("SWI3", "SWI3", "inh", flow="swi", cycles=20)

        p3_16 = {
            0x83: ("CMPU", "U", "imm16", 5),
            0x8C: ("CMPS", "S", "imm16", 5),
            0x93: ("CMPU", "U", "dir",   7),
            0x9C: ("CMPS", "S", "dir",   7),
            0xA3: ("CMPU", "U", "idx",   7),
            0xAC: ("CMPS", "S", "idx",   7),
            0xB3: ("CMPU", "U", "ext",   8),
            0xBC: ("CMPS", "S", "ext",   8),
        }
        if b2 in p3_16:
            mn, reg, mode, base_cyc = p3_16[b2]
            if mode == "imm16":
                imm = _read_u16(read8, pos)
                pos = (pos + 2) & 0xFFFF
                return finish(f"{mn} #${imm:04X}", mn, mode, reg=reg, imm=imm, cycles=base_cyc)
            if mode == "dir":
                imm = read8(pos) & 0xFF
                pos = (pos + 1) & 0xFFFF
                return finish(f"{mn} <${imm:02X}", mn, mode, reg=reg, imm=imm, cycles=base_cyc)
            if mode == "ext":
                imm = _read_u16(read8, pos)
                pos = (pos + 2) & 0xFFFF
                return finish(f"{mn} ${imm:04X}", mn, mode, reg=reg, imm=imm, cycles=base_cyc)
            idx, pos, text = decode_indexed(read8, pos)
            if idx["kind"] == "illegal":
                return finish(f"ILL11 {b2:02X}", "ILLEGAL", "inh", flow="illegal", cycles=2)
            return finish(f"{mn} {text}", mn, mode, reg=reg, idx=idx, cycles=base_cyc + idx["extra_cycles"])

        return finish(f"ILL11 {b2:02X}", "ILLEGAL", "inh", flow="illegal", cycles=2)

    # ---------------- Page 0 (0x00..0xFF) ----------------
    hi_nib = op_byte >> 4
    lo_nib = op_byte & 0x0F

    # 0x00..0x0F: Direct single-operand
    if hi_nib == 0x0:
        mn = _SINGLE_OPS[lo_nib]
        imm = read8(pos) & 0xFF
        pos = (pos + 1) & 0xFFFF
        if mn == "JMP":
            return finish(f"JMP <${imm:02X}", "JMP", "dir", imm=imm, flow="ind_jump", cycles=3)
        if mn in ("XNC", "XDEC"):
            return finish(f"ILL {op_byte:02X}", "ILLEGAL", "inh", flow="illegal", cycles=2)
        return finish(f"{mn} <${imm:02X}", mn, "dir", imm=imm, cycles=6)

    # 0x12..0x1F: Misc
    if hi_nib == 0x1:
        if op_byte in (0x12, 0x1B):
            return finish("NOP", "NOP", "inh", cycles=2)
        if op_byte == 0x13:
            return finish("SYNC", "SYNC", "inh", flow="sync", cycles=4)
        if op_byte == 0x16:
            off = _s16(_read_u16(read8, pos))
            pos = (pos + 2) & 0xFFFF
            tgt = (pos + off) & 0xFFFF
            return finish(f"LBRA ${tgt:04X}", "LBRA", "rel16", flow="jump", target=tgt, cycles=5)
        if op_byte == 0x17:
            off = _s16(_read_u16(read8, pos))
            pos = (pos + 2) & 0xFFFF
            tgt = (pos + off) & 0xFFFF
            return finish(f"LBSR ${tgt:04X}", "LBSR", "rel16", flow="call", target=tgt, cycles=9)
        if op_byte == 0x19:
            return finish("DAA", "DAA", "inh", cycles=2)
        if op_byte == 0x1A:
            imm = read8(pos) & 0xFF
            pos = (pos + 1) & 0xFFFF
            return finish(f"ORCC #${imm:02X}", "ORCC", "imm8", imm=imm, cycles=3)
        if op_byte == 0x1C:
            imm = read8(pos) & 0xFF
            pos = (pos + 1) & 0xFFFF
            return finish(f"ANDCC #${imm:02X}", "ANDCC", "imm8", imm=imm, cycles=3)
        if op_byte == 0x1D:
            return finish("SEX", "SEX", "inh", cycles=2)
        if op_byte == 0x1E:
            pb = read8(pos) & 0xFF
            pos = (pos + 1) & 0xFFFF
            fl = "ind_jump" if ((pb & 0x0F) == 5 or (pb >> 4) == 5) else "fallthrough"
            return finish(f"EXG {_fmt_tfr_pair(pb)}", "EXG", "tfr", imm=pb, flow=fl, cycles=8)
        if op_byte == 0x1F:
            pb = read8(pos) & 0xFF
            pos = (pos + 1) & 0xFFFF
            fl = "ind_jump" if (pb & 0x0F) == 5 else "fallthrough"
            return finish(f"TFR {_fmt_tfr_pair(pb)}", "TFR", "tfr", imm=pb, flow=fl, cycles=6)
        return finish(f"ILL {op_byte:02X}", "ILLEGAL", "inh", flow="illegal", cycles=2)

    # 0x20..0x2F: Short branches
    if hi_nib == 0x2:
        mn, cond = _BRANCH_COND[lo_nib]
        off = _s8(read8(pos) & 0xFF)
        pos = (pos + 1) & 0xFFFF
        tgt = (pos + off) & 0xFFFF
        if lo_nib == 0:
            return finish(f"BRA ${tgt:04X}", "BRA", "rel8", flow="jump", target=tgt, cycles=3)
        if lo_nib == 1:
            return finish(f"BRN ${tgt:04X}", "BRN", "rel8", flow="fallthrough", target=tgt, cycles=3)
        return finish(f"{mn} ${tgt:04X}", mn, "rel8", cond=cond, flow="cond_jump", target=tgt, cycles=3)

    # 0x30..0x3F: LEA, stack, misc
    if hi_nib == 0x3:
        if 0x30 <= op_byte <= 0x33:
            reg = ("X", "Y", "S", "U")[lo_nib]
            mn = "LEA" + reg
            idx, pos, text = decode_indexed(read8, pos)
            if idx["kind"] == "illegal":
                return finish(f"ILL {op_byte:02X}", "ILLEGAL", "inh", flow="illegal", cycles=2)
            return finish(f"{mn} {text}", mn, "idx", reg=reg, idx=idx, cycles=4 + idx["extra_cycles"])
        if 0x34 <= op_byte <= 0x37:
            mn = ("PSHS", "PULS", "PSHU", "PULU")[lo_nib - 4]
            mask = read8(pos) & 0xFF
            pos = (pos + 1) & 0xFFFF
            is_s = mn.endswith("S")
            is_pull = mn.startswith("PUL")
            fl = "ret" if (is_pull and (mask & 0x80)) else "fallthrough"
            return finish(
                f"{mn} {_fmt_push_mask(mask, is_s)}", mn, "mask",
                reg=("S" if is_s else "U"), imm=mask, flow=fl, cycles=5,
            )
        if op_byte == 0x39:
            return finish("RTS", "RTS", "inh", flow="ret", cycles=5)
        if op_byte == 0x3A:
            return finish("ABX", "ABX", "inh", cycles=3)
        if op_byte == 0x3B:
            return finish("RTI", "RTI", "inh", flow="ret", cycles=6, cycles_taken=15)
        if op_byte == 0x3C:
            imm = read8(pos) & 0xFF
            pos = (pos + 1) & 0xFFFF
            return finish(f"CWAI #${imm:02X}", "CWAI", "imm8", imm=imm, flow="cwai", cycles=20)
        if op_byte == 0x3D:
            return finish("MUL", "MUL", "inh", cycles=11)
        if op_byte == 0x3F:
            return finish("SWI", "SWI", "inh", flow="swi", cycles=19)
        return finish(f"ILL {op_byte:02X}", "ILLEGAL", "inh", flow="illegal", cycles=2)

    # 0x40..0x4F, 0x50..0x5F: Inherent A / B single-operand
    if hi_nib in (0x4, 0x5):
        reg = "A" if hi_nib == 0x4 else "B"
        mn = _SINGLE_INH_OPS[lo_nib]
        if mn in ("XNC", "XDEC", "XCLR"):
            return finish(f"ILL {op_byte:02X}", "ILLEGAL", "inh", flow="illegal", cycles=2)
        return finish(f"{mn}{reg}", mn, "inh", reg=reg, cycles=2)

    # 0x60..0x6F: Indexed single-operand
    if hi_nib == 0x6:
        mn = _SINGLE_OPS[lo_nib]
        idx, pos, text = decode_indexed(read8, pos)
        if idx["kind"] == "illegal":
            return finish(f"ILL {op_byte:02X}", "ILLEGAL", "inh", flow="illegal", cycles=2)
        if mn in ("XNC", "XDEC"):
            return finish(f"ILL {op_byte:02X}", "ILLEGAL", "inh", flow="illegal", cycles=2)
        if mn == "JMP":
            if idx["kind"] in ("pc8", "pc16") and not idx["indirect"]:
                return finish(f"JMP {text}", "JMP", "idx", idx=idx, flow="jump", target=idx["pc_rel_ea"], cycles=3 + idx["extra_cycles"])
            return finish(f"JMP {text}", "JMP", "idx", idx=idx, flow="ind_jump", cycles=3 + idx["extra_cycles"])
        return finish(f"{mn} {text}", mn, "idx", idx=idx, cycles=6 + idx["extra_cycles"])

    # 0x70..0x7F: Extended single-operand
    if hi_nib == 0x7:
        mn = _SINGLE_OPS[lo_nib]
        addr = _read_u16(read8, pos)
        pos = (pos + 2) & 0xFFFF
        if mn in ("XNC", "XDEC"):
            return finish(f"ILL {op_byte:02X}", "ILLEGAL", "inh", flow="illegal", cycles=2)
        if mn == "JMP":
            return finish(f"JMP ${addr:04X}", "JMP", "ext", imm=addr, flow="jump", target=addr, cycles=4)
        return finish(f"{mn} ${addr:04X}", mn, "ext", imm=addr, cycles=7)

    # 0x80..0xFF: Two-operand ALU / LD / ST / BSR / JSR
    is_group_b = hi_nib >= 0xC
    mode_nib = hi_nib & 0x3  # 0=imm, 1=dir, 2=idx, 3=ext
    mode = ("imm", "dir", "idx", "ext")[mode_nib]
    acc = "B" if is_group_b else "A"
    idx_reg = "U" if is_group_b else "X"

    # Special column 0xD
    if lo_nib == 0xD:
        if op_byte == 0x8D:
            off = _s8(read8(pos) & 0xFF)
            pos = (pos + 1) & 0xFFFF
            tgt = (pos + off) & 0xFFFF
            return finish(f"BSR ${tgt:04X}", "BSR", "rel8", flow="call", target=tgt, cycles=7)
        if op_byte == 0x9D:
            imm = read8(pos) & 0xFF
            pos = (pos + 1) & 0xFFFF
            return finish(f"JSR <${imm:02X}", "JSR", "dir", imm=imm, flow="ind_call", cycles=7)
        if op_byte == 0xAD:
            idx, pos, text = decode_indexed(read8, pos)
            if idx["kind"] == "illegal":
                return finish(f"ILL {op_byte:02X}", "ILLEGAL", "inh", flow="illegal", cycles=2)
            if idx["kind"] in ("pc8", "pc16") and not idx["indirect"]:
                return finish(f"JSR {text}", "JSR", "idx", idx=idx, flow="call", target=idx["pc_rel_ea"], cycles=7 + idx["extra_cycles"])
            return finish(f"JSR {text}", "JSR", "idx", idx=idx, flow="ind_call", cycles=7 + idx["extra_cycles"])
        if op_byte == 0xBD:
            addr = _read_u16(read8, pos)
            pos = (pos + 2) & 0xFFFF
            return finish(f"JSR ${addr:04X}", "JSR", "ext", imm=addr, flow="call", target=addr, cycles=8)
        if op_byte == 0xCD:
            return finish("ILL CD", "ILLEGAL", "inh", flow="illegal", cycles=2)
        # 0xDD/0xED/0xFD: STD
        if mode == "dir":
            imm = read8(pos) & 0xFF
            pos = (pos + 1) & 0xFFFF
            return finish(f"STD <${imm:02X}", "STD", "dir", reg="D", imm=imm, cycles=5)
        if mode == "ext":
            addr = _read_u16(read8, pos)
            pos = (pos + 2) & 0xFFFF
            return finish(f"STD ${addr:04X}", "STD", "ext", reg="D", imm=addr, cycles=6)
        idx, pos, text = decode_indexed(read8, pos)
        if idx["kind"] == "illegal":
            return finish(f"ILL {op_byte:02X}", "ILLEGAL", "inh", flow="illegal", cycles=2)
        return finish(f"STD {text}", "STD", "idx", reg="D", idx=idx, cycles=5 + idx["extra_cycles"])

    # Columns 0x3, 0xC, 0xE, 0xF (16-bit)
    if lo_nib in (0x3, 0xC, 0xE, 0xF):
        if lo_nib == 0x3:
            mn, reg = ("ADDD", "D") if is_group_b else ("SUBD", "D")
            base_cyc = (4, 6, 6, 7)[mode_nib]
        elif lo_nib == 0xC:
            mn, reg = ("LDD", "D") if is_group_b else ("CMPX", "X")
            base_cyc = ((3, 5, 5, 6) if is_group_b else (4, 6, 6, 7))[mode_nib]
        elif lo_nib == 0xE:
            mn, reg = ("LD" + idx_reg, idx_reg)
            base_cyc = (3, 5, 5, 6)[mode_nib]
        else:
            if mode == "imm":
                return finish(f"ILL {op_byte:02X}", "ILLEGAL", "inh", flow="illegal", cycles=2)
            mn, reg = ("ST" + idx_reg, idx_reg)
            base_cyc = (3, 5, 5, 6)[mode_nib]

        if mode == "imm":
            imm = _read_u16(read8, pos)
            pos = (pos + 2) & 0xFFFF
            return finish(f"{mn} #${imm:04X}", mn, "imm16", reg=reg, imm=imm, cycles=base_cyc)
        if mode == "dir":
            imm = read8(pos) & 0xFF
            pos = (pos + 1) & 0xFFFF
            return finish(f"{mn} <${imm:02X}", mn, "dir", reg=reg, imm=imm, cycles=base_cyc)
        if mode == "ext":
            addr = _read_u16(read8, pos)
            pos = (pos + 2) & 0xFFFF
            return finish(f"{mn} ${addr:04X}", mn, "ext", reg=reg, imm=addr, cycles=base_cyc)
        idx, pos, text = decode_indexed(read8, pos)
        if idx["kind"] == "illegal":
            return finish(f"ILL {op_byte:02X}", "ILLEGAL", "inh", flow="illegal", cycles=2)
        return finish(f"{mn} {text}", mn, "idx", reg=reg, idx=idx, cycles=base_cyc + idx["extra_cycles"])

    # Remaining columns (8-bit A or B ALU / LD / ST)
    col_8 = {
        0x0: "SUB", 0x1: "CMP", 0x2: "SBC", 0x4: "AND", 0x5: "BIT",
        0x6: "LD",  0x7: "ST",  0x8: "EOR", 0x9: "ADC", 0xA: "OR", 0xB: "ADD",
    }
    base_op = col_8[lo_nib]
    if base_op == "ST" and mode == "imm":
        return finish(f"ILL {op_byte:02X}", "ILLEGAL", "inh", flow="illegal", cycles=2)
    mn = base_op + acc
    base_cyc = (2, 4, 4, 5)[mode_nib]

    if mode == "imm":
        imm = read8(pos) & 0xFF
        pos = (pos + 1) & 0xFFFF
        return finish(f"{mn} #${imm:02X}", base_op, "imm8", reg=acc, imm=imm, cycles=base_cyc)
    if mode == "dir":
        imm = read8(pos) & 0xFF
        pos = (pos + 1) & 0xFFFF
        return finish(f"{mn} <${imm:02X}", base_op, "dir", reg=acc, imm=imm, cycles=base_cyc)
    if mode == "ext":
        addr = _read_u16(read8, pos)
        pos = (pos + 2) & 0xFFFF
        return finish(f"{mn} ${addr:04X}", base_op, "ext", reg=acc, imm=addr, cycles=base_cyc)
    idx, pos, text = decode_indexed(read8, pos)
    if idx["kind"] == "illegal":
        return finish(f"ILL {op_byte:02X}", "ILLEGAL", "inh", flow="illegal", cycles=2)
    return finish(f"{mn} {text}", base_op, "idx", reg=acc, idx=idx, cycles=base_cyc + idx["extra_cycles"])
