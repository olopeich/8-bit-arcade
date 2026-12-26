"""Motorola M6803 (M6801 family) instruction decoder.

Opcode table and cycle counts match MAME src/devices/cpu/m6800/m6801.cpp
(`m6803_insn` and `cycles_6803`).
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Optional

# Cycle counts from MAME m6801.cpp:136-155 (cycles_6803)
CYCLES_6803 = [
    # 0  1  2  3  4  5  6  7  8  9  A  B  C  D  E  F
      4, 2, 4, 4, 3, 3, 2, 2, 3, 3, 2, 2, 2, 2, 2, 2,  # 0x00
      2, 2, 4, 4, 4, 4, 2, 2, 4, 2, 4, 2, 4, 4, 4, 4,  # 0x10
      3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,  # 0x20
      3, 3, 4, 4, 3, 3, 3, 3, 5, 5, 3,10, 4,10, 9,12,  # 0x30
      2, 4, 4, 2, 2, 4, 2, 2, 2, 2, 2, 4, 2, 2, 4, 2,  # 0x40
      2, 4, 4, 2, 2, 4, 2, 2, 2, 2, 2, 4, 2, 2, 4, 2,  # 0x50
      6, 4, 4, 6, 6, 4, 6, 6, 6, 6, 6, 4, 6, 6, 3, 6,  # 0x60
      6, 4, 4, 6, 6, 4, 6, 6, 6, 6, 6, 4, 6, 6, 3, 6,  # 0x70
      2, 2, 2, 4, 2, 2, 2, 2, 2, 2, 2, 2, 4, 6, 3, 3,  # 0x80
      3, 3, 3, 5, 3, 3, 3, 3, 3, 3, 3, 3, 5, 5, 4, 4,  # 0x90
      4, 4, 4, 6, 4, 4, 4, 4, 4, 4, 4, 4, 6, 6, 5, 5,  # 0xA0
      4, 4, 4, 6, 4, 4, 4, 4, 4, 4, 4, 4, 6, 6, 5, 5,  # 0xB0
      2, 2, 2, 4, 2, 2, 2, 2, 2, 2, 2, 2, 3, 4, 3, 3,  # 0xC0
      3, 3, 3, 5, 3, 3, 3, 3, 3, 3, 3, 3, 4, 4, 4, 4,  # 0xD0
      4, 4, 4, 6, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5,  # 0xE0
      4, 4, 4, 6, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5,  # 0xF0
]

# Official M6803 opcode table: opcode -> (mnemonic, mode, flow)
_OP_TABLE = {
    0x01: ("NOP",  "inh", "next"),
    0x04: ("LSRD", "inh", "next"),
    0x05: ("ASLD", "inh", "next"),
    0x06: ("TAP",  "inh", "next"),
    0x07: ("TPA",  "inh", "next"),
    0x08: ("INX",  "inh", "next"),
    0x09: ("DEX",  "inh", "next"),
    0x0A: ("CLV",  "inh", "next"),
    0x0B: ("SEV",  "inh", "next"),
    0x0C: ("CLC",  "inh", "next"),
    0x0D: ("SEC",  "inh", "next"),
    0x0E: ("CLI",  "inh", "next"),
    0x0F: ("SEI",  "inh", "next"),

    0x10: ("SBA",  "inh", "next"),
    0x11: ("CBA",  "inh", "next"),
    0x16: ("TAB",  "inh", "next"),
    0x17: ("TBA",  "inh", "next"),
    0x19: ("DAA",  "inh", "next"),
    0x1B: ("ABA",  "inh", "next"),

    0x20: ("BRA",  "rel", "jump"),
    0x21: ("BRN",  "rel", "next"),
    0x22: ("BHI",  "rel", "branch"),
    0x23: ("BLS",  "rel", "branch"),
    0x24: ("BCC",  "rel", "branch"),
    0x25: ("BCS",  "rel", "branch"),
    0x26: ("BNE",  "rel", "branch"),
    0x27: ("BEQ",  "rel", "branch"),
    0x28: ("BVC",  "rel", "branch"),
    0x29: ("BVS",  "rel", "branch"),
    0x2A: ("BPL",  "rel", "branch"),
    0x2B: ("BMI",  "rel", "branch"),
    0x2C: ("BGE",  "rel", "branch"),
    0x2D: ("BLT",  "rel", "branch"),
    0x2E: ("BGT",  "rel", "branch"),
    0x2F: ("BLE",  "rel", "branch"),

    0x30: ("TSX",  "inh", "next"),
    0x31: ("INS",  "inh", "next"),
    0x32: ("PULA", "inh", "next"),
    0x33: ("PULB", "inh", "next"),
    0x34: ("DES",  "inh", "next"),
    0x35: ("TXS",  "inh", "next"),
    0x36: ("PSHA", "inh", "next"),
    0x37: ("PSHB", "inh", "next"),
    0x38: ("PULX", "inh", "next"),
    0x39: ("RTS",  "inh", "ret"),
    0x3A: ("ABX",  "inh", "next"),
    0x3B: ("RTI",  "inh", "ret"),
    0x3C: ("PSHX", "inh", "next"),
    0x3D: ("MUL",  "inh", "next"),
    0x3E: ("WAI",  "inh", "next"),
    0x3F: ("SWI",  "inh", "call_ind"),

    0x40: ("NEGA", "inh", "next"),
    0x43: ("COMA", "inh", "next"),
    0x44: ("LSRA", "inh", "next"),
    0x46: ("RORA", "inh", "next"),
    0x47: ("ASRA", "inh", "next"),
    0x48: ("ASLA", "inh", "next"),
    0x49: ("ROLA", "inh", "next"),
    0x4A: ("DECA", "inh", "next"),
    0x4C: ("INCA", "inh", "next"),
    0x4D: ("TSTA", "inh", "next"),
    0x4F: ("CLRA", "inh", "next"),

    0x50: ("NEGB", "inh", "next"),
    0x53: ("COMB", "inh", "next"),
    0x54: ("LSRB", "inh", "next"),
    0x56: ("RORB", "inh", "next"),
    0x57: ("ASRB", "inh", "next"),
    0x58: ("ASLB", "inh", "next"),
    0x59: ("ROLB", "inh", "next"),
    0x5A: ("DECB", "inh", "next"),
    0x5C: ("INCB", "inh", "next"),
    0x5D: ("TSTB", "inh", "next"),
    0x5F: ("CLRB", "inh", "next"),
}

_RMW_OPS = {
    0x0: "NEG", 0x3: "COM", 0x4: "LSR", 0x6: "ROR", 0x7: "ASR",
    0x8: "ASL", 0x9: "ROL", 0xA: "DEC", 0xC: "INC", 0xD: "TST",
    0xE: "JMP", 0xF: "CLR",
}
for _lo, _mn in _RMW_OPS.items():
    _OP_TABLE[0x60 | _lo] = (_mn, "idx", "jump_ind" if _mn == "JMP" else "next")
    _OP_TABLE[0x70 | _lo] = (_mn, "ext", "jump" if _mn == "JMP" else "next")

_ALU_A_OPS = {
    0x0: ("SUBA", 8),  0x1: ("CMPA", 8),  0x2: ("SBCA", 8),  0x3: ("SUBD", 16),
    0x4: ("ANDA", 8),  0x5: ("BITA", 8),  0x6: ("LDAA", 8),  0x7: ("STAA", 8),
    0x8: ("EORA", 8),  0x9: ("ADCA", 8),  0xA: ("ORAA", 8),  0xB: ("ADDA", 8),
    0xC: ("CPX",  16), 0xD: ("JSR",  0),  0xE: ("LDS",  16), 0xF: ("STS",  16),
}
_ALU_B_OPS = {
    0x0: ("SUBB", 8),  0x1: ("CMPB", 8),  0x2: ("SBCB", 8),  0x3: ("ADDD", 16),
    0x4: ("ANDB", 8),  0x5: ("BITB", 8),  0x6: ("LDAB", 8),  0x7: ("STAB", 8),
    0x8: ("EORB", 8),  0x9: ("ADCB", 8),  0xA: ("ORAB", 8),  0xB: ("ADDB", 8),
    0xC: ("LDD",  16), 0xD: ("STD",  16), 0xE: ("LDX",  16), 0xF: ("STX",  16),
}

for _lo, (_mn, _w) in _ALU_A_OPS.items():
    if _mn == "JSR":
        _OP_TABLE[0x80 | _lo] = ("BSR", "rel", "call")
        _OP_TABLE[0x90 | _lo] = ("JSR", "dir", "call")
        _OP_TABLE[0xA0 | _lo] = ("JSR", "idx", "call_ind")
        _OP_TABLE[0xB0 | _lo] = ("JSR", "ext", "call")
    else:
        _OP_TABLE[0x80 | _lo] = (_mn, "imm16" if _w == 16 else "imm8", "next")
        _OP_TABLE[0x90 | _lo] = (_mn, "dir", "next")
        _OP_TABLE[0xA0 | _lo] = (_mn, "idx", "next")
        _OP_TABLE[0xB0 | _lo] = (_mn, "ext", "next")

for _lo, (_mn, _w) in _ALU_B_OPS.items():
    _OP_TABLE[0xC0 | _lo] = (_mn, "imm16" if _w == 16 else "imm8", "next")
    _OP_TABLE[0xD0 | _lo] = (_mn, "dir", "next")
    _OP_TABLE[0xE0 | _lo] = (_mn, "idx", "next")
    _OP_TABLE[0xF0 | _lo] = (_mn, "ext", "next")

# Illegal store-immediate opcodes on M6803 exist in m6803_insn as sta_im/sts_im/stb_im/std_im/stx_im,
# which are invalid in real code — mark as illegal if encountered by static decoder.
for _ill in (0x87, 0x8F, 0xC7, 0xCD, 0xCF):
    _OP_TABLE.pop(_ill, None)

# Cycle counts from MAME m6801.cpp:158-176 (cycles_63701)
CYCLES_63701 = [
    # 0  1  2  3  4  5  6  7  8  9  A  B  C  D  E  F
      4, 1, 4, 4, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,  # 0x00
      1, 1, 4, 4, 4, 4, 1, 1, 2, 2, 4, 1, 4, 4, 4, 4,  # 0x10
      3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,  # 0x20
      1, 1, 3, 3, 1, 1, 4, 4, 4, 5, 1,10, 5, 7, 9,12,  # 0x30
      1, 4, 4, 1, 1, 4, 1, 1, 1, 1, 1, 4, 1, 1, 4, 1,  # 0x40
      1, 4, 4, 1, 1, 4, 1, 1, 1, 1, 1, 4, 1, 1, 4, 1,  # 0x50
      6, 7, 7, 6, 6, 7, 6, 6, 6, 6, 6, 5, 6, 4, 3, 5,  # 0x60
      6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 4, 6, 4, 3, 5,  # 0x70
      2, 2, 2, 3, 2, 2, 2, 4, 2, 2, 2, 2, 3, 5, 3, 4,  # 0x80
      3, 3, 3, 4, 3, 3, 3, 3, 3, 3, 3, 3, 4, 5, 4, 4,  # 0x90
      4, 4, 4, 5, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5,  # 0xA0
      4, 4, 4, 5, 4, 4, 4, 4, 4, 4, 4, 4, 5, 6, 5, 5,  # 0xB0
      2, 2, 2, 3, 2, 2, 2, 4, 2, 2, 2, 2, 3, 4, 3, 4,  # 0xC0
      3, 3, 3, 4, 3, 3, 3, 3, 3, 3, 3, 3, 4, 4, 4, 4,  # 0xD0
      4, 4, 4, 5, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5,  # 0xE0
      4, 4, 4, 5, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5,  # 0xF0
]

# Hitachi HD63701 / HD6301 extra instructions
_HD63701_EXTRA_OPS = {
    0x18: ("XGDX", "inh", "next"),
    0x1A: ("SLP",  "inh", "next"),
    0x61: ("AIM",  "imm_idx", "next"),
    0x62: ("OIM",  "imm_idx", "next"),
    0x65: ("EIM",  "imm_idx", "next"),
    0x6B: ("TIM",  "imm_idx", "next"),
    0x71: ("AIM",  "imm_dir", "next"),
    0x72: ("OIM",  "imm_dir", "next"),
    0x75: ("EIM",  "imm_dir", "next"),
    0x7B: ("TIM",  "imm_dir", "next"),
}

_MODE_SIZE = {
    "inh": 1,
    "imm8": 2,
    "dir": 2,
    "idx": 2,
    "rel": 2,
    "imm16": 3,
    "ext": 3,
    "imm_idx": 3,
    "imm_dir": 3,
}


@dataclass(frozen=True)
class M6803Instr:
    pc: int
    op: int
    op_name: str
    mode: str
    size: int
    cycles: int
    arg: int
    flow: str
    target: Optional[int]
    mnemonic: str


def decode_m6803(rom: bytes, pc: int, hd63701: bool = False) -> M6803Instr:
    op = rom[pc]
    info = _HD63701_EXTRA_OPS.get(op) if hd63701 else None
    if info is None:
        info = _OP_TABLE.get(op)
    cyc_table = CYCLES_63701 if hd63701 else CYCLES_6803
    if info is None:
        return M6803Instr(
            pc=pc, op=op, op_name="ILL", mode="inh", size=1, cycles=cyc_table[op],
            arg=0, flow="illegal", target=None, mnemonic=f"FCB 0x{op:02X}",
        )
    name, mode, flow = info
    size = _MODE_SIZE[mode]
    cycles = cyc_table[op]
    arg = 0
    target: Optional[int] = None

    if size == 2:
        arg = rom[(pc + 1) & 0xFFFF]
    elif size == 3:
        arg = (rom[(pc + 1) & 0xFFFF] << 8) | rom[(pc + 2) & 0xFFFF]

    if mode == "rel":
        off = arg - 256 if arg >= 128 else arg
        target = (pc + 2 + off) & 0xFFFF
        mnem = f"{name} 0x{target:04X}"
    elif mode == "inh":
        mnem = name
    elif mode == "imm8":
        mnem = f"{name} #0x{arg:02X}"
    elif mode == "imm16":
        mnem = f"{name} #0x{arg:04X}"
    elif mode == "dir":
        mnem = f"{name} <0x{arg:02X}"
        if flow == "call":
            target = arg
    elif mode == "idx":
        mnem = f"{name} 0x{arg:02X},X"
    elif mode == "imm_idx":
        imm8 = (arg >> 8) & 0xFF
        off8 = arg & 0xFF
        mnem = f"{name} #0x{imm8:02X}, 0x{off8:02X},X"
    elif mode == "imm_dir":
        imm8 = (arg >> 8) & 0xFF
        dir8 = arg & 0xFF
        mnem = f"{name} #0x{imm8:02X}, <0x{dir8:02X}"
    else:  # ext
        mnem = f"{name} 0x{arg:04X}"
        if flow in ("jump", "call"):
            target = arg

    return M6803Instr(
        pc=pc, op=op, op_name=name, mode=mode, size=size, cycles=cycles,
        arg=arg, flow=flow, target=target, mnemonic=mnem,
    )
