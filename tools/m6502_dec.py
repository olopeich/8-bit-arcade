"""MOS 6502 / Ricoh RP2A03 official instruction decoder (151 opcodes)."""

from __future__ import annotations

from dataclasses import dataclass
from typing import Dict, Optional, Tuple


@dataclass(frozen=True)
class M6502Instr:
    pc: int
    size: int
    raw: bytes
    opcode: int
    mnemonic: str
    mode: str
    operand: Optional[int]
    flow: str
    target: Optional[int]
    cycles: int
    page_penalty: bool


# (mnemonic, mode, size, cycles, page_penalty)
_OPCODES: Dict[int, Tuple[str, str, int, int, bool]] = {
    # ADC
    0x69: ("ADC", "imm",  2, 2, False),
    0x65: ("ADC", "zp",   2, 3, False),
    0x75: ("ADC", "zpx",  2, 4, False),
    0x6D: ("ADC", "abs",  3, 4, False),
    0x7D: ("ADC", "absx", 3, 4, True),
    0x79: ("ADC", "absy", 3, 4, True),
    0x61: ("ADC", "indx", 2, 6, False),
    0x71: ("ADC", "indy", 2, 5, True),
    # AND
    0x29: ("AND", "imm",  2, 2, False),
    0x25: ("AND", "zp",   2, 3, False),
    0x35: ("AND", "zpx",  2, 4, False),
    0x2D: ("AND", "abs",  3, 4, False),
    0x3D: ("AND", "absx", 3, 4, True),
    0x39: ("AND", "absy", 3, 4, True),
    0x21: ("AND", "indx", 2, 6, False),
    0x31: ("AND", "indy", 2, 5, True),
    # ASL
    0x0A: ("ASL", "acc",  1, 2, False),
    0x06: ("ASL", "zp",   2, 5, False),
    0x16: ("ASL", "zpx",  2, 6, False),
    0x0E: ("ASL", "abs",  3, 6, False),
    0x1E: ("ASL", "absx", 3, 7, False),
    # Branches
    0x90: ("BCC", "rel",  2, 2, True),
    0xB0: ("BCS", "rel",  2, 2, True),
    0xF0: ("BEQ", "rel",  2, 2, True),
    0x30: ("BMI", "rel",  2, 2, True),
    0xD0: ("BNE", "rel",  2, 2, True),
    0x10: ("BPL", "rel",  2, 2, True),
    0x50: ("BVC", "rel",  2, 2, True),
    0x70: ("BVS", "rel",  2, 2, True),
    # BIT
    0x24: ("BIT", "zp",   2, 3, False),
    0x2C: ("BIT", "abs",  3, 4, False),
    # BRK
    0x00: ("BRK", "imp",  2, 7, False),
    # Clear flags
    0x18: ("CLC", "imp",  1, 2, False),
    0xD8: ("CLD", "imp",  1, 2, False),
    0x58: ("CLI", "imp",  1, 2, False),
    0xB8: ("CLV", "imp",  1, 2, False),
    # CMP
    0xC9: ("CMP", "imm",  2, 2, False),
    0xC5: ("CMP", "zp",   2, 3, False),
    0xD5: ("CMP", "zpx",  2, 4, False),
    0xCD: ("CMP", "abs",  3, 4, False),
    0xDD: ("CMP", "absx", 3, 4, True),
    0xD9: ("CMP", "absy", 3, 4, True),
    0xC1: ("CMP", "indx", 2, 6, False),
    0xD1: ("CMP", "indy", 2, 5, True),
    # CPX
    0xE0: ("CPX", "imm",  2, 2, False),
    0xE4: ("CPX", "zp",   2, 3, False),
    0xEC: ("CPX", "abs",  3, 4, False),
    # CPY
    0xC0: ("CPY", "imm",  2, 2, False),
    0xC4: ("CPY", "zp",   2, 3, False),
    0xCC: ("CPY", "abs",  3, 4, False),
    # DEC / DEX / DEY
    0xC6: ("DEC", "zp",   2, 5, False),
    0xD6: ("DEC", "zpx",  2, 6, False),
    0xCE: ("DEC", "abs",  3, 6, False),
    0xDE: ("DEC", "absx", 3, 7, False),
    0xCA: ("DEX", "imp",  1, 2, False),
    0x88: ("DEY", "imp",  1, 2, False),
    # EOR
    0x49: ("EOR", "imm",  2, 2, False),
    0x45: ("EOR", "zp",   2, 3, False),
    0x55: ("EOR", "zpx",  2, 4, False),
    0x4D: ("EOR", "abs",  3, 4, False),
    0x5D: ("EOR", "absx", 3, 4, True),
    0x59: ("EOR", "absy", 3, 4, True),
    0x41: ("EOR", "indx", 2, 6, False),
    0x51: ("EOR", "indy", 2, 5, True),
    # INC / INX / INY
    0xE6: ("INC", "zp",   2, 5, False),
    0xF6: ("INC", "zpx",  2, 6, False),
    0xEE: ("INC", "abs",  3, 6, False),
    0xFE: ("INC", "absx", 3, 7, False),
    0xE8: ("INX", "imp",  1, 2, False),
    0xC8: ("INY", "imp",  1, 2, False),
    # JMP / JSR
    0x4C: ("JMP", "abs",  3, 3, False),
    0x6C: ("JMP", "ind",  3, 5, False),
    0x20: ("JSR", "abs",  3, 6, False),
    # LDA
    0xA9: ("LDA", "imm",  2, 2, False),
    0xA5: ("LDA", "zp",   2, 3, False),
    0xB5: ("LDA", "zpx",  2, 4, False),
    0xAD: ("LDA", "abs",  3, 4, False),
    0xBD: ("LDA", "absx", 3, 4, True),
    0xB9: ("LDA", "absy", 3, 4, True),
    0xA1: ("LDA", "indx", 2, 6, False),
    0xB1: ("LDA", "indy", 2, 5, True),
    # LDX
    0xA2: ("LDX", "imm",  2, 2, False),
    0xA6: ("LDX", "zp",   2, 3, False),
    0xB6: ("LDX", "zpy",  2, 4, False),
    0xAE: ("LDX", "abs",  3, 4, False),
    0xBE: ("LDX", "absy", 3, 4, True),
    # LDY
    0xA0: ("LDY", "imm",  2, 2, False),
    0xA4: ("LDY", "zp",   2, 3, False),
    0xB4: ("LDY", "zpx",  2, 4, False),
    0xAC: ("LDY", "abs",  3, 4, False),
    0xBC: ("LDY", "absx", 3, 4, True),
    # LSR
    0x4A: ("LSR", "acc",  1, 2, False),
    0x46: ("LSR", "zp",   2, 5, False),
    0x56: ("LSR", "zpx",  2, 6, False),
    0x4E: ("LSR", "abs",  3, 6, False),
    0x5E: ("LSR", "absx", 3, 7, False),
    # NOP
    0xEA: ("NOP", "imp",  1, 2, False),
    # ORA
    0x09: ("ORA", "imm",  2, 2, False),
    0x05: ("ORA", "zp",   2, 3, False),
    0x15: ("ORA", "zpx",  2, 4, False),
    0x0D: ("ORA", "abs",  3, 4, False),
    0x1D: ("ORA", "absx", 3, 4, True),
    0x19: ("ORA", "absy", 3, 4, True),
    0x01: ("ORA", "indx", 2, 6, False),
    0x11: ("ORA", "indy", 2, 5, True),
    # Stack
    0x48: ("PHA", "imp",  1, 3, False),
    0x08: ("PHP", "imp",  1, 3, False),
    0x68: ("PLA", "imp",  1, 4, False),
    0x28: ("PLP", "imp",  1, 4, False),
    # ROL
    0x2A: ("ROL", "acc",  1, 2, False),
    0x26: ("ROL", "zp",   2, 5, False),
    0x36: ("ROL", "zpx",  2, 6, False),
    0x2E: ("ROL", "abs",  3, 6, False),
    0x3E: ("ROL", "absx", 3, 7, False),
    # ROR
    0x6A: ("ROR", "acc",  1, 2, False),
    0x66: ("ROR", "zp",   2, 5, False),
    0x76: ("ROR", "zpx",  2, 6, False),
    0x6E: ("ROR", "abs",  3, 6, False),
    0x7E: ("ROR", "absx", 3, 7, False),
    # Returns
    0x40: ("RTI", "imp",  1, 6, False),
    0x60: ("RTS", "imp",  1, 6, False),
    # SBC
    0xE9: ("SBC", "imm",  2, 2, False),
    0xE5: ("SBC", "zp",   2, 3, False),
    0xF5: ("SBC", "zpx",  2, 4, False),
    0xED: ("SBC", "abs",  3, 4, False),
    0xFD: ("SBC", "absx", 3, 4, True),
    0xF9: ("SBC", "absy", 3, 4, True),
    0xE1: ("SBC", "indx", 2, 6, False),
    0xF1: ("SBC", "indy", 2, 5, True),
    # Set flags
    0x38: ("SEC", "imp",  1, 2, False),
    0xF8: ("SED", "imp",  1, 2, False),
    0x78: ("SEI", "imp",  1, 2, False),
    # STA
    0x85: ("STA", "zp",   2, 3, False),
    0x95: ("STA", "zpx",  2, 4, False),
    0x8D: ("STA", "abs",  3, 4, False),
    0x9D: ("STA", "absx", 3, 5, False),
    0x99: ("STA", "absy", 3, 5, False),
    0x81: ("STA", "indx", 2, 6, False),
    0x91: ("STA", "indy", 2, 6, False),
    # STX
    0x86: ("STX", "zp",   2, 3, False),
    0x96: ("STX", "zpy",  2, 4, False),
    0x8E: ("STX", "abs",  3, 4, False),
    # STY
    0x84: ("STY", "zp",   2, 3, False),
    0x94: ("STY", "zpx",  2, 4, False),
    0x8C: ("STY", "abs",  3, 4, False),
    # Transfers
    0xAA: ("TAX", "imp",  1, 2, False),
    0xA8: ("TAY", "imp",  1, 2, False),
    0xBA: ("TSX", "imp",  1, 2, False),
    0x8A: ("TXA", "imp",  1, 2, False),
    0x9A: ("TXS", "imp",  1, 2, False),
    0x98: ("TYA", "imp",  1, 2, False),
}

_BRANCHES = {"BCC", "BCS", "BEQ", "BMI", "BNE", "BPL", "BVC", "BVS"}


def decode_m6502(mem: bytes, pc: int, opcodes: Optional[bytes] = None) -> M6502Instr:
    pc &= 0xFFFF
    op = opcodes[pc] if opcodes is not None else mem[pc]
    info = _OPCODES.get(op)
    if info is None:
        return M6502Instr(
            pc=pc, size=1, raw=bytes([op]), opcode=op,
            mnemonic="ILL", mode="imp", operand=None,
            flow="illegal", target=None, cycles=2, page_penalty=False,
        )

    mnem, mode, size, cycles, penalty = info
    raw = bytes([op]) + bytes(mem[(pc + i) & 0xFFFF] for i in range(1, size))

    operand: Optional[int] = None
    target: Optional[int] = None
    flow = "fallthrough"

    if mode in ("imm", "zp", "zpx", "zpy", "indx", "indy"):
        operand = raw[1]
    elif mode in ("abs", "absx", "absy", "ind"):
        operand = raw[1] | (raw[2] << 8)
    elif mode == "rel":
        off = raw[1]
        if off & 0x80:
            off -= 0x100
        operand = raw[1]
        target = (pc + 2 + off) & 0xFFFF
        flow = "cond_jump"

    if mnem == "JMP":
        if mode == "abs":
            flow = "jump"
            target = operand
        else:
            flow = "ind_jump"
    elif mnem == "JSR":
        flow = "call"
        target = operand
    elif mnem in ("RTS", "RTI"):
        flow = "ret"
    elif mnem == "BRK":
        flow = "brk"

    return M6502Instr(
        pc=pc, size=size, raw=raw, opcode=op,
        mnemonic=mnem, mode=mode, operand=operand,
        flow=flow, target=target, cycles=cycles, page_penalty=penalty,
    )
