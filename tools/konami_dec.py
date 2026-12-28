"""Clean-room Konami 052001 (custom HD6309 derivative) instruction decoder.

Follows MAME src/devices/cpu/m6809/konami.lst, konami.cpp, and 6x09dasm.cpp.
Emits M6809Instr objects compatible with the shared MC6809 analyzer, harvester,
and sharded C transpiler.
"""

from __future__ import annotations

from typing import Callable, Dict, Optional, Tuple

from .m6809_dec import M6809Instr

_IDX_REGS: Dict[int, str] = {
    0x20: "X",
    0x30: "Y",
    0x50: "U",
    0x60: "S",
    0x70: "PC",
}

_KEXG_REGS = ("A", "B", "X", "Y", "DP", "U", "S", "PC")

_COND_POS: Tuple[Tuple[str, Optional[str]], ...] = (
    ("BRA", None),     # 0x60 / 0x68
    ("BHI", "HI"),     # 0x61 / 0x69
    ("BCC", "CC"),     # 0x62 / 0x6A
    ("BNE", "NE"),     # 0x63 / 0x6B
    ("BVC", "VC"),     # 0x64 / 0x6C
    ("BPL", "PL"),     # 0x65 / 0x6D
    ("BGE", "GE"),     # 0x66 / 0x6E
    ("BGT", "GT"),     # 0x67 / 0x6F
)

_COND_NEG: Tuple[Tuple[str, Optional[str]], ...] = (
    ("BRN", "NEVER"),  # 0x70 / 0x78
    ("BLS", "LS"),     # 0x71 / 0x79
    ("BCS", "CS"),     # 0x72 / 0x7A
    ("BEQ", "EQ"),     # 0x73 / 0x7B
    ("BVS", "VS"),     # 0x74 / 0x7C
    ("BMI", "MI"),     # 0x75 / 0x7D
    ("BLT", "LT"),     # 0x76 / 0x7E
    ("BLE", "LE"),     # 0x77 / 0x7F
)

_ALU8_OPS: Tuple[str, ...] = (
    "LD",   # 0x10..0x13
    "ADD",  # 0x14..0x17
    "ADC",  # 0x18..0x1B
    "SUB",  # 0x1C..0x1F
    "SBC",  # 0x20..0x23
    "AND",  # 0x24..0x27
    "BIT",  # 0x28..0x2B
    "EOR",  # 0x2C..0x2F
    "OR",   # 0x30..0x33
    "CMP",  # 0x34..0x37
)

_SINGLE8_OPS: Tuple[str, ...] = (
    "CLR",  # 0x80..0x82
    "COM",  # 0x83..0x85
    "NEG",  # 0x86..0x88
    "INC",  # 0x89..0x8B
    "DEC",  # 0x8C..0x8E
    "TST",  # 0x90..0x92
    "LSR",  # 0x93..0x95
    "ROR",  # 0x96..0x98
    "ASR",  # 0x99..0x9B
    "ASL",  # 0x9C..0x9E
    "ROL",  # 0xA0..0xA2
)

_SHIFT16_IND: Dict[int, str] = {
    0xA3: "LSR16",
    0xA4: "ROR16",
    0xA5: "ASR16",
    0xA6: "ASL16",
    0xA7: "ROL16",
}

_SHIFT_DI_OPS: Tuple[str, ...] = (
    "LSRDI",  # 0xB8/0xB9
    "RORDI",  # 0xBA/0xBB
    "ASRDI",  # 0xBC/0xBD
    "ASLDI",  # 0xBE/0xBF
    "ROLDI",  # 0xC0/0xC1
)

_WORD_OPS: Tuple[str, ...] = (
    "CLR16",  # 0xC2/0xC3
    "NEG16",  # 0xC4/0xC5
    "INC16",  # 0xC6/0xC7
    "DEC16",  # 0xC8/0xC9
    "TST16",  # 0xCA/0xCB
)

_REG16_TABLE: Tuple[str, ...] = ("D", "X", "Y", "U", "S")


def _s8(v: int) -> int:
    return v - 0x100 if v >= 0x80 else v


def _s16(v: int) -> int:
    return v - 0x10000 if v >= 0x8000 else v


def _fmt_push_mask(mask: int, is_s: bool) -> str:
    order = (
        (0x01, "CC"), (0x02, "A"), (0x04, "B"), (0x08, "DP"),
        (0x10, "X"), (0x20, "Y"), (0x40, "U" if is_s else "S"), (0x80, "PC"),
    )
    names = [name for bit, name in order if mask & bit]
    return ",".join(names) if names else "0"


def _decode_k_indexed(
    read8: Callable[[int], int], pos: int
) -> Optional[Tuple[str, Optional[int], Optional[Dict[str, object]], int, str]]:
    """Decode Konami 052001 indexed postbyte starting at `pos` (pc+1).

    Returns (mode, imm, idx_dict, next_pos, operand_text) or None if invalid.
    NOTE: Konami captures PC right after reading the postbyte (pos + 1),
    NOT after reading any subsequent 8-bit/16-bit displacement bytes!
    """
    pb = read8(pos) & 0xFF
    pos = (pos + 1) & 0xFFFF
    pc_after_pb = pos
    ind = bool(pb & 0x08)
    m = pb & 0xF7
    extra_ind = 3 if ind else 0

    def r16(addr: int) -> int:
        return ((read8(addr) & 0xFF) << 8) | (read8((addr + 1) & 0xFFFF) & 0xFF)

    # Extended / Extended indirect
    if m == 0x07:
        addr = r16(pos)
        pos = (pos + 2) & 0xFFFF
        if ind:
            idx = {
                "kind": "ext_ind", "reg": None, "offset": addr,
                "indirect": True, "extra_cycles": 4, "pc_rel_ea": None,
            }
            return "idx", None, idx, pos, f"[${addr:04X}]"
        return "ext", addr, None, pos, f"${addr:04X}"

    # Direct / Direct indirect
    if m == 0xC4:
        off = read8(pos) & 0xFF
        pos = (pos + 1) & 0xFFFF
        if ind:
            idx = {
                "kind": "dir_ind", "reg": None, "offset": off,
                "indirect": True, "extra_cycles": 3, "pc_rel_ea": None,
            }
            return "idx", None, idx, pos, f"[<${off:02X}]"
        return "dir", off, None, pos, f"<${off:02X}"

    hi = pb & 0x70
    reg = _IDX_REGS.get(hi)
    if reg is None:
        return None

    low = pb & 0x07
    if (pb & 0x80) == 0:
        if low == 0:
            idx = {"kind": "postinc1", "reg": reg, "offset": 0, "indirect": ind,
                   "extra_cycles": 2 + extra_ind, "pc_rel_ea": pc_after_pb if reg == "PC" else None}
            op = f"[,{reg}+]" if ind else f",{reg}+"
            return "idx", None, idx, pos, op
        if low == 1:
            idx = {"kind": "postinc2", "reg": reg, "offset": 0, "indirect": ind,
                   "extra_cycles": 3 + extra_ind, "pc_rel_ea": pc_after_pb if reg == "PC" else None}
            op = f"[,{reg}++]" if ind else f",{reg}++"
            return "idx", None, idx, pos, op
        if low == 2:
            idx = {"kind": "predec1", "reg": reg, "offset": 0, "indirect": ind,
                   "extra_cycles": 2 + extra_ind, "pc_rel_ea": pc_after_pb if reg == "PC" else None}
            op = f"[,-{reg}]" if ind else f",-{reg}"
            return "idx", None, idx, pos, op
        if low == 3:
            idx = {"kind": "predec2", "reg": reg, "offset": 0, "indirect": ind,
                   "extra_cycles": 3 + extra_ind, "pc_rel_ea": pc_after_pb if reg == "PC" else None}
            op = f"[,--{reg}]" if ind else f",--{reg}"
            return "idx", None, idx, pos, op
        if low == 4:
            off = _s8(read8(pos) & 0xFF)
            pos = (pos + 1) & 0xFFFF
            if reg == "PC":
                ea = (pc_after_pb + off) & 0xFFFF
                idx = {"kind": "pc8", "reg": "PC", "offset": off, "indirect": ind,
                       "extra_cycles": 2 + extra_ind, "pc_rel_ea": ea}
                op = f"[${ea:04X},PCR]" if ind else f"${ea:04X},PCR"
                return "idx", None, idx, pos, op
            idx = {"kind": "off8", "reg": reg, "offset": off, "indirect": ind,
                   "extra_cycles": 2 + extra_ind, "pc_rel_ea": None}
            op = f"[{off},{reg}]" if ind else f"{off},{reg}"
            return "idx", None, idx, pos, op
        if low == 5:
            off = _s16(r16(pos))
            pos = (pos + 2) & 0xFFFF
            if reg == "PC":
                ea = (pc_after_pb + off) & 0xFFFF
                idx = {"kind": "pc16", "reg": "PC", "offset": off, "indirect": ind,
                       "extra_cycles": 3 + extra_ind, "pc_rel_ea": ea}
                op = f"[${ea:04X},PCR]" if ind else f"${ea:04X},PCR"
                return "idx", None, idx, pos, op
            idx = {"kind": "off16", "reg": reg, "offset": off, "indirect": ind,
                   "extra_cycles": 3 + extra_ind, "pc_rel_ea": None}
            op = f"[{off},{reg}]" if ind else f"{off},{reg}"
            return "idx", None, idx, pos, op
        if low == 6:
            idx = {"kind": "zero", "reg": reg, "offset": 0, "indirect": ind,
                   "extra_cycles": 1 + extra_ind, "pc_rel_ea": pc_after_pb if reg == "PC" else None}
            op = f"[,{reg}]" if ind else f",{reg}"
            return "idx", None, idx, pos, op
        return None

    # Accumulator-indexed (pb & 0x80)
    if low == 0:
        kind, aname = "acc_a", "A"
    elif low == 1:
        kind, aname = "acc_b", "B"
    elif low == 7:
        kind, aname = "acc_d", "D"
    else:
        return None
    idx = {"kind": kind, "reg": reg, "offset": 0, "indirect": ind,
           "extra_cycles": 2 + extra_ind, "pc_rel_ea": pc_after_pb if reg == "PC" else None}
    op = f"[{aname},{reg}]" if ind else f"{aname},{reg}"
    return "idx", None, idx, pos, op


def decode_konami(read8: Callable[[int], int], pc: int) -> M6809Instr:
    """Decode one Konami 052001 instruction at `pc`."""
    pc &= 0xFFFF
    op = read8(pc) & 0xFF
    pos = (pc + 1) & 0xFFFF

    def finish(
        mnem: str,
        op_id: str,
        mode: str,
        *,
        reg: Optional[str] = None,
        imm: Optional[int] = None,
        cond: Optional[str] = None,
        idx: Optional[Dict[str, object]] = None,
        flow: str = "fallthrough",
        target: Optional[int] = None,
        cycles: int = 2,
        cycles_taken: Optional[int] = None,
    ) -> M6809Instr:
        size = (pos - pc) & 0xFFFF
        raw = bytes(read8((pc + i) & 0xFFFF) & 0xFF for i in range(size))
        return M6809Instr(
            pc=pc, size=size, raw=raw, mnemonic=mnem, op=op_id, mode=mode,
            reg=reg, imm=imm, cond=cond, idx=idx, flow=flow, target=target,
            cycles=cycles, cycles_taken=(cycles if cycles_taken is None else cycles_taken),
        )

    def r16(addr: int) -> int:
        return ((read8(addr) & 0xFF) << 8) | (read8((addr + 1) & 0xFFFF) & 0xFF)

    def illegal() -> M6809Instr:
        return finish(f"ILL_${op:02X}", "ILLEGAL", "inh", flow="illegal", cycles=2)

    def with_indexed(base_cyc: int) -> Optional[Tuple[str, Optional[int], Optional[Dict[str, object]], str, int]]:
        nonlocal pos
        res = _decode_k_indexed(read8, pos)
        if res is None:
            return None
        mode, imm, idx, new_pos, optxt = res
        pos = new_pos
        ex = int(idx["extra_cycles"]) if idx is not None else (2 if mode == "ext" else 1)
        return mode, imm, idx, optxt, base_cyc + ex

    # 0x08..0x0B: LEAX/Y/U/S
    if 0x08 <= op <= 0x0B:
        reg = ("X", "Y", "U", "S")[op - 0x08]
        r = with_indexed(2)
        if r is None:
            return illegal()
        mode, imm, idx, optxt, cyc = r
        return finish(f"LEA{reg} {optxt}", f"LEA{reg}", mode, reg=reg, imm=imm, idx=idx, cycles=cyc)

    # 0x0C..0x0F: PSHS / PSHU / PULS / PULU
    if 0x0C <= op <= 0x0F:
        mn = ("PSHS", "PSHU", "PULS", "PULU")[op - 0x0C]
        mask = read8(pos) & 0xFF
        pos = (pos + 1) & 0xFFFF
        is_s = mn.endswith("S")
        flow = "ret" if (mn.startswith("PUL") and (mask & 0x80)) else "fallthrough"
        return finish(f"{mn} {_fmt_push_mask(mask, is_s)}", mn, "mask", imm=mask, flow=flow, cycles=4)

    # 0x10..0x37: 8-bit ALU + LD
    if 0x10 <= op <= 0x37:
        grp = (op - 0x10) >> 2
        sub = op & 3
        alu = _ALU8_OPS[grp]
        reg = "B" if (sub & 1) else "A"
        if (sub & 2) == 0:
            imm = read8(pos) & 0xFF
            pos = (pos + 1) & 0xFFFF
            return finish(f"{alu}{reg} #${imm:02X}", alu, "imm8", reg=reg, imm=imm, cycles=2)
        r = with_indexed(2)
        if r is None:
            return illegal()
        mode, imm, idx, optxt, cyc = r
        return finish(f"{alu}{reg} {optxt}", alu, mode, reg=reg, imm=imm, idx=idx, cycles=cyc)

    # 0x38 / 0x39: SETLN
    if op == 0x38:
        imm = read8(pos) & 0xFF
        pos = (pos + 1) & 0xFFFF
        return finish(f"SETLN #${imm:02X}", "SETLN", "imm8", imm=imm, cycles=2)
    if op == 0x39:
        r = with_indexed(2)
        if r is None:
            return illegal()
        mode, imm, idx, optxt, cyc = r
        return finish(f"SETLN {optxt}", "SETLN", mode, imm=imm, idx=idx, cycles=cyc)

    # 0x3A / 0x3B: STA / STB
    if op in (0x3A, 0x3B):
        reg = "B" if op == 0x3B else "A"
        r = with_indexed(2)
        if r is None:
            return illegal()
        mode, imm, idx, optxt, cyc = r
        return finish(f"ST{reg} {optxt}", "ST", mode, reg=reg, imm=imm, idx=idx, cycles=cyc)

    # 0x3C / 0x3D: ANDCC / ORCC
    if op in (0x3C, 0x3D):
        mn = "ANDCC" if op == 0x3C else "ORCC"
        imm = read8(pos) & 0xFF
        pos = (pos + 1) & 0xFFFF
        return finish(f"{mn} #${imm:02X}", mn, "imm8", imm=imm, cycles=3)

    # 0x3E / 0x3F: Konami EXG / TFR (arg bit 7 selects TFR vs EXG)
    if op in (0x3E, 0x3F):
        param = read8(pos) & 0xFF
        pos = (pos + 1) & 0xFFFF
        is_tfr = bool(param & 0x80)
        src_r = param & 7
        dst_r = (param >> 4) & 7
        mn = "TFR" if is_tfr else "EXG"
        flow = "ind_jump" if (dst_r == 7 or (not is_tfr and src_r == 7)) else "fallthrough"
        return finish(f"{mn} {_KEXG_REGS[src_r]},{_KEXG_REGS[dst_r]}", "KEXGTFR", "imm8", imm=param, flow=flow, cycles=4 if is_tfr else 5)

    # 0x40..0x49: LDD/X/Y/U/S
    if 0x40 <= op <= 0x49:
        reg = _REG16_TABLE[(op - 0x40) >> 1]
        if (op & 1) == 0:
            imm = r16(pos)
            pos = (pos + 2) & 0xFFFF
            return finish(f"LD{reg} #${imm:04X}", f"LD{reg}", "imm16", reg=reg, imm=imm, cycles=3)
        r = with_indexed(3)
        if r is None:
            return illegal()
        mode, imm, idx, optxt, cyc = r
        return finish(f"LD{reg} {optxt}", f"LD{reg}", mode, reg=reg, imm=imm, idx=idx, cycles=cyc)

    # 0x4A..0x53: CMPD/X/Y/U/S
    if 0x4A <= op <= 0x53:
        reg = _REG16_TABLE[(op - 0x4A) >> 1]
        if (op & 1) == 0:
            imm = r16(pos)
            pos = (pos + 2) & 0xFFFF
            return finish(f"CMP{reg} #${imm:04X}", f"CMP{reg}", "imm16", reg=reg, imm=imm, cycles=4)
        r = with_indexed(3)
        if r is None:
            return illegal()
        mode, imm, idx, optxt, cyc = r
        return finish(f"CMP{reg} {optxt}", f"CMP{reg}", mode, reg=reg, imm=imm, idx=idx, cycles=cyc)

    # 0x54..0x57: ADDD / SUBD
    if 0x54 <= op <= 0x57:
        mn = "ADDD" if op < 0x56 else "SUBD"
        if (op & 1) == 0:
            imm = r16(pos)
            pos = (pos + 2) & 0xFFFF
            return finish(f"{mn} #${imm:04X}", mn, "imm16", reg="D", imm=imm, cycles=4)
        r = with_indexed(3)
        if r is None:
            return illegal()
        mode, imm, idx, optxt, cyc = r
        return finish(f"{mn} {optxt}", mn, mode, reg="D", imm=imm, idx=idx, cycles=cyc)

    # 0x58..0x5C: STD/X/Y/U/S
    if 0x58 <= op <= 0x5C:
        reg = _REG16_TABLE[op - 0x58]
        r = with_indexed(3)
        if r is None:
            return illegal()
        mode, imm, idx, optxt, cyc = r
        return finish(f"ST{reg} {optxt}", f"ST{reg}", mode, reg=reg, imm=imm, idx=idx, cycles=cyc)

    # 0x60..0x7F: Short & long branches
    if 0x60 <= op <= 0x7F:
        table = _COND_POS if op < 0x70 else _COND_NEG
        is_long = bool(op & 0x08)
        mn, cond = table[op & 7]
        if is_long:
            off = _s16(r16(pos))
            pos = (pos + 2) & 0xFFFF
            tgt = (pos + off) & 0xFFFF
            mn = "L" + mn
            if cond is None:
                return finish(f"{mn} ${tgt:04X}", mn, "rel16", flow="jump", target=tgt, cycles=5)
            if cond == "NEVER":
                return finish(f"{mn} ${tgt:04X}", mn, "rel16", flow="fallthrough", target=tgt, cycles=5)
            return finish(f"{mn} ${tgt:04X}", mn, "rel16", cond=cond, flow="cond_jump", target=tgt, cycles=5, cycles_taken=6)
        off = _s8(read8(pos) & 0xFF)
        pos = (pos + 1) & 0xFFFF
        tgt = (pos + off) & 0xFFFF
        if cond is None:
            return finish(f"{mn} ${tgt:04X}", mn, "rel8", flow="jump", target=tgt, cycles=3)
        if cond == "NEVER":
            return finish(f"{mn} ${tgt:04X}", mn, "rel8", flow="fallthrough", target=tgt, cycles=3)
        return finish(f"{mn} ${tgt:04X}", mn, "rel8", cond=cond, flow="cond_jump", target=tgt, cycles=3, cycles_taken=3)

    # 0x80..0x8E, 0x90..0x9E, 0xA0..0xA2: 8-bit single-operand ops
    if (0x80 <= op <= 0x8E) or (0x90 <= op <= 0x9E) or (0xA0 <= op <= 0xA2):
        slot = op - 0x80
        if op >= 0x90:
            slot -= 1
        if op >= 0xA0:
            slot -= 1
        s_op = _SINGLE8_OPS[slot // 3]
        sub = slot % 3
        if sub < 2:
            reg = "A" if sub == 0 else "B"
            return finish(f"{s_op}{reg}", s_op, "inh", reg=reg, cycles=2)
        r = with_indexed(4 if s_op != "TST" else 3)
        if r is None:
            return illegal()
        mode, imm, idx, optxt, cyc = r
        return finish(f"{s_op} {optxt}", s_op, mode, imm=imm, idx=idx, cycles=cyc)

    if op == 0x8F:
        return finish("RTS", "RTS", "inh", flow="ret", cycles=5)
    if op == 0x9F:
        return finish("RTI", "RTI", "inh", flow="ret", cycles=12)

    # 0xA3..0xA7: 16-bit shifts (indexed)
    if op in _SHIFT16_IND:
        s_op = _SHIFT16_IND[op]
        r = with_indexed(4)
        if r is None:
            return illegal()
        mode, imm, idx, optxt, cyc = r
        return finish(f"{s_op} {optxt}", s_op, mode, imm=imm, idx=idx, cycles=cyc)

    # 0xA8 / 0xA9: JMP / JSR
    if op in (0xA8, 0xA9):
        mn = "JMP" if op == 0xA8 else "JSR"
        r = with_indexed(2 if op == 0xA8 else 4)
        if r is None:
            return illegal()
        mode, imm, idx, optxt, cyc = r
        if mode == "ext":
            return finish(f"{mn} {optxt}", mn, mode, imm=imm, flow=("jump" if op == 0xA8 else "call"), target=imm, cycles=cyc)
        if mode == "idx" and idx is not None and not idx["indirect"] and idx["kind"] in ("pc8", "pc16"):
            tgt = int(idx["pc_rel_ea"])
            return finish(f"{mn} {optxt}", mn, mode, idx=idx, flow=("jump" if op == 0xA8 else "call"), target=tgt, cycles=cyc)
        return finish(f"{mn} {optxt}", mn, mode, imm=imm, idx=idx, flow=("ind_jump" if op == 0xA8 else "ind_call"), cycles=cyc)

    # 0xAA / 0xAB: BSR / LBSR
    if op == 0xAA:
        off = _s8(read8(pos) & 0xFF)
        pos = (pos + 1) & 0xFFFF
        tgt = (pos + off) & 0xFFFF
        return finish(f"BSR ${tgt:04X}", "BSR", "rel8", flow="call", target=tgt, cycles=6)
    if op == 0xAB:
        off = _s16(r16(pos))
        pos = (pos + 2) & 0xFFFF
        tgt = (pos + off) & 0xFFFF
        return finish(f"LBSR ${tgt:04X}", "LBSR", "rel16", flow="call", target=tgt, cycles=8)

    # 0xAC / 0xAD: DBJNZ / DXJNZ
    if op in (0xAC, 0xAD):
        mn = "DBJNZ" if op == 0xAC else "DXJNZ"
        off = _s8(read8(pos) & 0xFF)
        pos = (pos + 1) & 0xFFFF
        tgt = (pos + off) & 0xFFFF
        return finish(f"{mn} ${tgt:04X}", mn, "rel8", cond="NE", flow="cond_jump", target=tgt, cycles=4, cycles_taken=4)

    if op == 0xAE:
        return finish("NOP", "NOP", "inh", cycles=2)

    # 0xB0..0xB7: Misc inherent & block ops
    if op == 0xB0:
        return finish("ABX", "ABX", "inh", cycles=3)
    if op == 0xB1:
        return finish("DAA", "DAA", "inh", cycles=2)
    if op == 0xB2:
        return finish("SEX", "SEX", "inh", cycles=2)
    if op == 0xB3:
        return finish("MUL", "MUL", "inh", cycles=11)
    if op == 0xB4:
        return finish("LMUL", "LMUL", "inh", cycles=23)
    if op == 0xB5:
        return finish("DIVX", "DIVX", "inh", cycles=12)
    if op == 0xB6:
        return finish("BMOVE Y,X,U", "BMOVE", "inh", cycles=2)
    if op == 0xB7:
        return finish("MOVE Y,X,U", "MOVE", "inh", cycles=4)

    # 0xB8..0xC1: Variable 16-bit shifts (imm count on D, or indexed count in A)
    if 0xB8 <= op <= 0xC1:
        s_op = _SHIFT_DI_OPS[(op - 0xB8) >> 1]
        if (op & 1) == 0:
            imm = read8(pos) & 0xFF
            pos = (pos + 1) & 0xFFFF
            return finish(f"{s_op} #${imm:02X}", s_op, "imm8", reg="D", imm=imm, cycles=3)
        r = with_indexed(4)
        if r is None:
            return illegal()
        mode, imm, idx, optxt, cyc = r
        return finish(f"{s_op} {optxt}", s_op, mode, imm=imm, idx=idx, cycles=cyc)

    # 0xC2..0xCB: 16-bit word ops (D or indexed)
    if 0xC2 <= op <= 0xCB:
        w_op = _WORD_OPS[(op - 0xC2) >> 1]
        if (op & 1) == 0:
            return finish(f"{w_op} D", w_op, "inh", reg="D", cycles=3)
        r = with_indexed(4 if w_op != "TST16" else 3)
        if r is None:
            return illegal()
        mode, imm, idx, optxt, cyc = r
        return finish(f"{w_op} {optxt}", w_op, mode, imm=imm, idx=idx, cycles=cyc)

    # 0xCC..0xCE: ABSA / ABSB / ABSD
    if op == 0xCC:
        return finish("ABSA", "ABS8", "inh", reg="A", cycles=2)
    if op == 0xCD:
        return finish("ABSB", "ABS8", "inh", reg="B", cycles=2)
    if op == 0xCE:
        return finish("ABSD", "ABS16", "inh", reg="D", cycles=3)

    # 0xCF / 0xD0: BSET / BSETW
    if op == 0xCF:
        return finish("BSET A,X,U", "BSET", "inh", cycles=2)
    if op == 0xD0:
        return finish("BSETW D,X,U", "BSETW", "inh", cycles=2)

    return illegal()
