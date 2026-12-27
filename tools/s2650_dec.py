"""Complete 256-opcode Signetics 2650 decoder.

Reference specification: MAME src/devices/cpu/s2650/s2650.cpp.
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Optional

PMSK = 0x1FFF
PAGE = 0x6000
AMSK = 0x7FFF


def _sext7(v: int) -> int:
    v &= 0x7F
    return v - 0x80 if (v & 0x40) else v


@dataclass(frozen=True)
class S2650Instr:
    addr: int
    opcode: int
    mnemonic: str
    size: int
    cycles: int
    next_pc: int
    reg: int = 0
    imm: Optional[int] = None
    target: Optional[int] = None
    raw13: Optional[int] = None
    indirect: bool = False
    index_mode: int = 0  # 0=none, 1=auto-inc, 2=auto-dec, 3=indexed
    cond: Optional[int] = None  # 0=Z, 1=P, 2=M, 3=uncond
    flow: str = "seq"  # seq | jump | cond_jump | call | cond_call | ret | cond_ret | halt | ind_jump | ind_call | illegal
    text: str = ""


def _read_page_byte(rom: bytes, page: int, off: int) -> int:
    a = page | (off & PMSK)
    if 0 <= a < len(rom):
        return rom[a]
    return 0


def decode_s2650(rom: bytes, pc: int) -> S2650Instr:
    """Decode one Signetics 2650 instruction at 15-bit address `pc`."""
    pc &= AMSK
    page = pc & PAGE
    op = rom[pc] if pc < len(rom) else 0xC0
    r = op & 3

    def make(
        mnem: str,
        size: int,
        cycles: int,
        *,
        reg: int = 0,
        imm: Optional[int] = None,
        target: Optional[int] = None,
        raw13: Optional[int] = None,
        indirect: bool = False,
        index_mode: int = 0,
        cond: Optional[int] = None,
        flow: str = "seq",
        text: str = "",
    ) -> S2650Instr:
        nxt = page | ((pc + size) & PMSK)
        return S2650Instr(
            addr=pc,
            opcode=op,
            mnemonic=mnem,
            size=size,
            cycles=cycles,
            next_pc=nxt,
            reg=reg,
            imm=imm,
            target=target,
            raw13=raw13,
            indirect=indirect,
            index_mode=index_mode,
            cond=cond,
            flow=flow,
            text=text or mnem,
        )

    def rel_ea(base_page: int, nxt: int, hr: int) -> tuple[int, bool]:
        ind = bool(hr & 0x80)
        tgt = (base_page & PAGE) | ((nxt + _sext7(hr)) & PMSK)
        return tgt, ind

    def rel_zero_ea(hr: int) -> tuple[int, bool]:
        ind = bool(hr & 0x80)
        tgt = _sext7(hr) & PMSK
        return tgt, ind

    # --- 1-byte ALU/register/control opcodes ---
    if op <= 0x03:
        return make("LODZ", 1, 6, reg=r, text=f"LODZ,r{r}")
    if op in (0x12, 0x13):
        m = "SPSU" if op == 0x12 else "SPSL"
        return make(m, 1, 6, text=m)
    if 0x14 <= op <= 0x17:
        return make("RETC", 1, 9, cond=r, flow="ret" if r == 3 else "cond_ret", text=f"RETC,{r}")
    if 0x20 <= op <= 0x23:
        return make("EORZ", 1, 6, reg=r, text=f"EORZ,r{r}")
    if 0x30 <= op <= 0x33:
        return make("REDC", 1, 6, reg=r, text=f"REDC,r{r}")
    if 0x34 <= op <= 0x37:
        return make("RETE", 1, 9, cond=r, flow="ret" if r == 3 else "cond_ret", text=f"RETE,{r}")
    if op == 0x40:
        return make("HALT", 1, 6, flow="halt", text="HALT")
    if 0x41 <= op <= 0x43:
        return make("ANDZ", 1, 6, reg=r, text=f"ANDZ,r{r}")
    if 0x50 <= op <= 0x53:
        return make("RRR", 1, 6, reg=r, text=f"RRR,r{r}")
    if 0x60 <= op <= 0x63:
        return make("IORZ", 1, 6, reg=r, text=f"IORZ,r{r}")
    if 0x70 <= op <= 0x73:
        return make("REDD", 1, 6, reg=r, text=f"REDD,r{r}")
    if 0x80 <= op <= 0x83:
        return make("ADDZ", 1, 6, reg=r, text=f"ADDZ,r{r}")
    if op in (0x92, 0x93):
        m = "LPSU" if op == 0x92 else "LPSL"
        return make(m, 1, 6, text=m)
    if 0x94 <= op <= 0x97:
        return make("DAR", 1, 9, reg=r, text=f"DAR,r{r}")
    if 0xA0 <= op <= 0xA3:
        return make("SUBZ", 1, 6, reg=r, text=f"SUBZ,r{r}")
    if 0xB0 <= op <= 0xB3:
        return make("WRTC", 1, 6, reg=r, text=f"WRTC,r{r}")
    if op == 0xC0:
        return make("NOP", 1, 6, text="NOP")
    if 0xC1 <= op <= 0xC3:
        return make("STRZ", 1, 6, reg=r, text=f"STRZ,r{r}")
    if 0xD0 <= op <= 0xD3:
        return make("RRL", 1, 6, reg=r, text=f"RRL,r{r}")
    if 0xE0 <= op <= 0xE3:
        return make("COMZ", 1, 6, reg=r, text=f"COMZ,r{r}")
    if 0xF0 <= op <= 0xF3:
        return make("WRTD", 1, 6, reg=r, text=f"WRTD,r{r}")

    # --- Illegal 1-byte opcodes ---
    if op in (0x10, 0x11, 0x90, 0x91, 0xB6, 0xB7, 0xC4, 0xC5, 0xC6, 0xC7):
        return make("ILL", 1, 6, flow="illegal", text=f"ILL 0x{op:02X}")

    b1 = _read_page_byte(rom, page, pc + 1)
    nxt2 = page | ((pc + 2) & PMSK)

    # --- 2-byte immediate opcodes ---
    if 0x04 <= op <= 0x07:
        return make("LODI", 2, 6, reg=r, imm=b1, text=f"LODI,r{r} 0x{b1:02X}")
    if 0x24 <= op <= 0x27:
        return make("EORI", 2, 6, reg=r, imm=b1, text=f"EORI,r{r} 0x{b1:02X}")
    if 0x44 <= op <= 0x47:
        return make("ANDI", 2, 6, reg=r, imm=b1, text=f"ANDI,r{r} 0x{b1:02X}")
    if 0x54 <= op <= 0x57:
        return make("REDE", 2, 9, reg=r, imm=b1, text=f"REDE,r{r} 0x{b1:02X}")
    if 0x64 <= op <= 0x67:
        return make("IORI", 2, 6, reg=r, imm=b1, text=f"IORI,r{r} 0x{b1:02X}")
    if 0x74 <= op <= 0x77:
        m = {0x74: "CPSU", 0x75: "CPSL", 0x76: "PPSU", 0x77: "PPSL"}[op]
        return make(m, 2, 9, imm=b1, text=f"{m} 0x{b1:02X}")
    if 0x84 <= op <= 0x87:
        return make("ADDI", 2, 6, reg=r, imm=b1, text=f"ADDI,r{r} 0x{b1:02X}")
    if 0xA4 <= op <= 0xA7:
        return make("SUBI", 2, 6, reg=r, imm=b1, text=f"SUBI,r{r} 0x{b1:02X}")
    if op in (0xB4, 0xB5):
        m = "TPSU" if op == 0xB4 else "TPSL"
        return make(m, 2, 9, imm=b1, text=f"{m} 0x{b1:02X}")
    if 0xD4 <= op <= 0xD7:
        return make("WRTE", 2, 9, reg=r, imm=b1, text=f"WRTE,r{r} 0x{b1:02X}")
    if 0xE4 <= op <= 0xE7:
        return make("COMI", 2, 6, reg=r, imm=b1, text=f"COMI,r{r} 0x{b1:02X}")
    if 0xF4 <= op <= 0xF7:
        return make("TMI", 2, 9, reg=r, imm=b1, text=f"TMI,r{r} 0x{b1:02X}")

    # --- 2-byte relative opcodes ---
    if (op & 0x0C) == 0x08:
        if op == 0x9B:
            tgt, ind = rel_zero_ea(b1)
            return make("ZBRR", 2, 9, target=tgt, indirect=ind, flow="ind_jump" if ind else "jump",
                        text=f"ZBRR {'@' if ind else ''}0x{tgt:04X}")
        if op == 0xBB:
            tgt, ind = rel_zero_ea(b1)
            return make("ZBSR", 2, 9, target=tgt, indirect=ind, flow="ind_call" if ind else "call",
                        text=f"ZBSR {'@' if ind else ''}0x{tgt:04X}")

        tgt, ind = rel_ea(page, nxt2, b1)
        pref = "@" if ind else ""
        if 0x08 <= op <= 0x0B:
            return make("LODR", 2, 9, reg=r, target=tgt, indirect=ind, text=f"LODR,r{r} {pref}0x{tgt:04X}")
        if 0x18 <= op <= 0x1B:
            if r == 3:
                fl = "ind_jump" if ind else "jump"
            else:
                fl = "ind_jump" if ind else "cond_jump"
            return make("BCTR", 2, 9, cond=r, target=tgt, indirect=ind, flow=fl,
                        text=f"BCTR,{r} {pref}0x{tgt:04X}")
        if 0x28 <= op <= 0x2B:
            return make("EORR", 2, 9, reg=r, target=tgt, indirect=ind, text=f"EORR,r{r} {pref}0x{tgt:04X}")
        if 0x38 <= op <= 0x3B:
            fl = "ind_call" if ind else ("call" if r == 3 else "cond_call")
            return make("BSTR", 2, 9, cond=r, target=tgt, indirect=ind, flow=fl,
                        text=f"BSTR,{r} {pref}0x{tgt:04X}")
        if 0x48 <= op <= 0x4B:
            return make("ANDR", 2, 9, reg=r, target=tgt, indirect=ind, text=f"ANDR,r{r} {pref}0x{tgt:04X}")
        if 0x58 <= op <= 0x5B:
            return make("BRNR", 2, 9, reg=r, target=tgt, indirect=ind, flow="ind_jump" if ind else "cond_jump",
                        text=f"BRNR,r{r} {pref}0x{tgt:04X}")
        if 0x68 <= op <= 0x6B:
            return make("IORR", 2, 9, reg=r, target=tgt, indirect=ind, text=f"IORR,r{r} {pref}0x{tgt:04X}")
        if 0x78 <= op <= 0x7B:
            return make("BSNR", 2, 9, reg=r, target=tgt, indirect=ind, flow="ind_call" if ind else "cond_call",
                        text=f"BSNR,r{r} {pref}0x{tgt:04X}")
        if 0x88 <= op <= 0x8B:
            return make("ADDR", 2, 9, reg=r, target=tgt, indirect=ind, text=f"ADDR,r{r} {pref}0x{tgt:04X}")
        if 0x98 <= op <= 0x9A:
            return make("BCFR", 2, 9, cond=r, target=tgt, indirect=ind, flow="ind_jump" if ind else "cond_jump",
                        text=f"BCFR,{r} {pref}0x{tgt:04X}")
        if 0xA8 <= op <= 0xAB:
            return make("SUBR", 2, 9, reg=r, target=tgt, indirect=ind, text=f"SUBR,r{r} {pref}0x{tgt:04X}")
        if 0xB8 <= op <= 0xBA:
            return make("BSFR", 2, 9, cond=r, target=tgt, indirect=ind, flow="ind_call" if ind else "cond_call",
                        text=f"BSFR,{r} {pref}0x{tgt:04X}")
        if 0xC8 <= op <= 0xCB:
            return make("STRR", 2, 9, reg=r, target=tgt, indirect=ind, text=f"STRR,r{r} {pref}0x{tgt:04X}")
        if 0xD8 <= op <= 0xDB:
            return make("BIRR", 2, 9, reg=r, target=tgt, indirect=ind, flow="ind_jump" if ind else "cond_jump",
                        text=f"BIRR,r{r} {pref}0x{tgt:04X}")
        if 0xE8 <= op <= 0xEB:
            return make("COMR", 2, 9, reg=r, target=tgt, indirect=ind, text=f"COMR,r{r} {pref}0x{tgt:04X}")
        if 0xF8 <= op <= 0xFB:
            return make("BDRR", 2, 9, reg=r, target=tgt, indirect=ind, flow="ind_jump" if ind else "cond_jump",
                        text=f"BDRR,r{r} {pref}0x{tgt:04X}")

    # --- 3-byte absolute opcodes ---
    b2 = _read_page_byte(rom, page, pc + 2)
    ind = bool(b1 & 0x80)
    idx_mode = (b1 >> 5) & 3
    raw13 = ((b1 & 0x1F) << 8) | b2
    abs15 = ((b1 & 0x7F) << 8) | b2
    pref = "@" if ind else ""

    # Absolute data ops (12 cycles, page-local base + optional indirect/index)
    data_map = {
        0x0C: "LODA", 0x2C: "EORA", 0x4C: "ANDA", 0x6C: "IORA",
        0x8C: "ADDA", 0xAC: "SUBA", 0xCC: "STRA", 0xEC: "COMA",
    }
    base_op = op & 0xFC
    if base_op in data_map:
        m = data_map[base_op]
        suf = {0: "", 1: ",+", 2: ",-", 3: ",X"}[idx_mode]
        return make(
            m, 3, 12,
            reg=r,
            raw13=raw13,
            target=page | raw13,
            indirect=ind,
            index_mode=idx_mode,
            text=f"{m},r{r} {pref}0x{(page | raw13):04X}{suf}",
        )

    # Absolute branch/call ops (9 cycles, full 15-bit target)
    if 0x1C <= op <= 0x1F:
        fl = "ind_jump" if ind else ("jump" if r == 3 else "cond_jump")
        return make("BCTA", 3, 9, cond=r, target=abs15, indirect=ind, flow=fl,
                    text=f"BCTA,{r} {pref}0x{abs15:04X}")
    if 0x3C <= op <= 0x3F:
        fl = "ind_call" if ind else ("call" if r == 3 else "cond_call")
        return make("BSTA", 3, 9, cond=r, target=abs15, indirect=ind, flow=fl,
                    text=f"BSTA,{r} {pref}0x{abs15:04X}")
    if 0x5C <= op <= 0x5F:
        return make("BRNA", 3, 9, reg=r, target=abs15, indirect=ind,
                    flow="ind_jump" if ind else "cond_jump",
                    text=f"BRNA,r{r} {pref}0x{abs15:04X}")
    if 0x7C <= op <= 0x7F:
        return make("BSNA", 3, 9, reg=r, target=abs15, indirect=ind,
                    flow="ind_call" if ind else "cond_call",
                    text=f"BSNA,r{r} {pref}0x{abs15:04X}")
    if 0x9C <= op <= 0x9E:
        return make("BCFA", 3, 9, cond=r, target=abs15, indirect=ind,
                    flow="ind_jump" if ind else "cond_jump",
                    text=f"BCFA,{r} {pref}0x{abs15:04X}")
    if op == 0x9F:
        return make("BXA", 3, 9, target=abs15, indirect=ind, flow="ind_jump",
                    text=f"BXA {pref}0x{abs15:04X},r3")
    if 0xBC <= op <= 0xBE:
        return make("BSFA", 3, 9, cond=r, target=abs15, indirect=ind,
                    flow="ind_call" if ind else "cond_call",
                    text=f"BSFA,{r} {pref}0x{abs15:04X}")
    if op == 0xBF:
        return make("BSXA", 3, 9, target=abs15, indirect=ind, flow="ind_call",
                    text=f"BSXA {pref}0x{abs15:04X},r3")
    if 0xDC <= op <= 0xDF:
        return make("BIRA", 3, 9, reg=r, target=abs15, indirect=ind,
                    flow="ind_jump" if ind else "cond_jump",
                    text=f"BIRA,r{r} {pref}0x{abs15:04X}")
    if 0xFC <= op <= 0xFF:
        return make("BDRA", 3, 9, reg=r, target=abs15, indirect=ind,
                    flow="ind_jump" if ind else "cond_jump",
                    text=f"BDRA,r{r} {pref}0x{abs15:04X}")

    return make("ILL", 1, 6, flow="illegal", text=f"ILL 0x{op:02X}")
