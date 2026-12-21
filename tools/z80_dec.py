"""Complete Zilog Z80 instruction decoder (1-4+ bytes).

Covers base opcodes, 0xCB, 0xED, 0xDD (IX), 0xFD (IY), 0xDD 0xCB d op,
0xFD 0xCB d op, undocumented IXH/IXL/IYH/IYL and SLL, and redundant prefixes.
"""

from __future__ import annotations

from dataclasses import dataclass
from typing import Any, Tuple


@dataclass(frozen=True)
class Instr:
    pc: int
    size: int
    raw: bytes
    mnemonic: str
    op: str
    args: Tuple[Any, ...]
    flow: str
    target: int | None
    cycles: int
    cycles_taken: int


REG8 = ("B", "C", "D", "E", "H", "L", "(HL)", "A")
RP = ("BC", "DE", "HL", "SP")
RP2 = ("BC", "DE", "HL", "AF")
CC = ("NZ", "Z", "NC", "C", "PO", "PE", "P", "M")
ALU_OPS = ("ADD", "ADC", "SUB", "SBC", "AND", "XOR", "OR", "CP")
ROT_OPS = ("RLC", "RRC", "RL", "RR", "SLA", "SRA", "SLL", "SRL")

# Base opcode cycles (not-taken / base)
_CB_OP_CYCLES_REG = 8
_CB_OP_CYCLES_HL = 15
_CB_BIT_CYCLES_HL = 12


def _s8(b: int) -> int:
    return b - 0x100 if b & 0x80 else b


def _fmt_disp(reg: str, d: int) -> str:
    if d >= 0:
        return f"({reg}+{d:d})"
    return f"({reg}-{(-d):d})"


def _fmt_arg(a: Tuple[Any, ...]) -> str:
    k = a[0]
    if k == "r":
        return a[1]
    if k == "rr":
        return a[1]
    if k == "cc":
        return a[1]
    if k == "imm8":
        return f"0x{a[1]:02X}"
    if k == "imm16":
        return f"0x{a[1]:04X}"
    if k == "mem16":
        return f"(0x{a[1]:04X})"
    if k == "ind_rr":
        return f"({a[1]})"
    if k == "ind_d":
        return _fmt_disp(a[1], a[2])
    if k == "port8":
        return f"(0x{a[1]:02X})"
    if k == "bit":
        return str(a[1])
    if k == "rst":
        return f"0x{a[1]:02X}"
    if k == "im":
        return str(a[1])
    return str(a)


def _fmt_mnem(op: str, *args: Tuple[Any, ...]) -> str:
    if not args:
        return op
    return f"{op} " + ",".join(_fmt_arg(a) for a in args)


def _make_reg8(idx: int, ix: str | None, disp: int | None, allow_half: bool) -> Tuple[Tuple[Any, ...], int]:
    """Return (operand_tuple, extra_cycles)."""
    if idx == 6:
        if ix is not None:
            assert disp is not None
            return ("ind_d", ix, disp), 0
        return ("ind_rr", "HL"), 0
    if allow_half and ix is not None:
        if idx == 4:
            return ("r", ix + "H"), 0
        if idx == 5:
            return ("r", ix + "L"), 0
    return ("r", REG8[idx]), 0


def _decode_cb(
    mem: bytes | bytearray,
    pc: int,
    start_pc: int,
    pos: int,
    ix: str | None,
    prefix_cycles: int,
    op_mem: bytes | bytearray | None = None,
) -> Instr:
    n = len(mem)
    om = mem if op_mem is None else op_mem

    def rb(p: int) -> int:
        return mem[p] if 0 <= p < n else 0

    def rop(p: int) -> int:
        return om[p] if 0 <= p < len(om) else 0

    if ix is not None:
        # Order is critical: DD/FD CB d op
        if pos + 2 > n:
            raw = bytes(mem[start_pc:n])
            return Instr(start_pc, max(1, len(raw)), raw, "DB ?", "ILL", (), "illegal", None, 4, 4)
        disp = _s8(rb(pos))
        opb = rb(pos + 1)
        end = pos + 2
        target_op: Tuple[Any, ...] = ("ind_d", ix, disp)
        x = (opb >> 6) & 3
        y = (opb >> 3) & 7
        z = opb & 7
        raw = bytes(mem[start_pc:end])
        size = end - start_pc

        extra_p = max(0, prefix_cycles - 4)
        if x == 0:
            op = ROT_OPS[y]
            if z == 6:
                return Instr(start_pc, size, raw, _fmt_mnem(op, target_op), op, (target_op,), "fallthrough", None, 23 + extra_p, 23 + extra_p)
            dest = ("r", REG8[z])
            return Instr(start_pc, size, raw, _fmt_mnem(op, target_op, dest), f"{op}_COPY", (target_op, dest), "fallthrough", None, 23 + extra_p, 23 + extra_p)
        elif x == 1:
            bit_op = ("bit", y)
            return Instr(start_pc, size, raw, _fmt_mnem("BIT", bit_op, target_op), "BIT", (bit_op, target_op), "fallthrough", None, 20 + extra_p, 20 + extra_p)
        elif x == 2:
            bit_op = ("bit", y)
            if z == 6:
                return Instr(start_pc, size, raw, _fmt_mnem("RES", bit_op, target_op), "RES", (bit_op, target_op), "fallthrough", None, 23 + extra_p, 23 + extra_p)
            dest = ("r", REG8[z])
            return Instr(start_pc, size, raw, _fmt_mnem("RES", bit_op, target_op, dest), "RES_COPY", (bit_op, target_op, dest), "fallthrough", None, 23 + extra_p, 23 + extra_p)
        else:
            bit_op = ("bit", y)
            if z == 6:
                return Instr(start_pc, size, raw, _fmt_mnem("SET", bit_op, target_op), "SET", (bit_op, target_op), "fallthrough", None, 23 + extra_p, 23 + extra_p)
            dest = ("r", REG8[z])
            return Instr(start_pc, size, raw, _fmt_mnem("SET", bit_op, target_op, dest), "SET_COPY", (bit_op, target_op, dest), "fallthrough", None, 23 + extra_p, 23 + extra_p)

    if pos + 1 > n:
        raw = bytes(mem[start_pc:n])
        return Instr(start_pc, max(1, len(raw)), raw, "DB ?", "ILL", (), "illegal", None, 4, 4)
    opb = rop(pos)
    end = pos + 1
    x = (opb >> 6) & 3
    y = (opb >> 3) & 7
    z = opb & 7
    raw = bytes(mem[start_pc:end])
    size = end - start_pc
    target_op = ("ind_rr", "HL") if z == 6 else ("r", REG8[z])

    if x == 0:
        op = ROT_OPS[y]
        cyc = (_CB_OP_CYCLES_HL if z == 6 else _CB_OP_CYCLES_REG) + prefix_cycles
        return Instr(start_pc, size, raw, _fmt_mnem(op, target_op), op, (target_op,), "fallthrough", None, cyc, cyc)
    elif x == 1:
        bit_op = ("bit", y)
        cyc = (_CB_BIT_CYCLES_HL if z == 6 else _CB_OP_CYCLES_REG) + prefix_cycles
        return Instr(start_pc, size, raw, _fmt_mnem("BIT", bit_op, target_op), "BIT", (bit_op, target_op), "fallthrough", None, cyc, cyc)
    elif x == 2:
        bit_op = ("bit", y)
        cyc = (_CB_OP_CYCLES_HL if z == 6 else _CB_OP_CYCLES_REG) + prefix_cycles
        return Instr(start_pc, size, raw, _fmt_mnem("RES", bit_op, target_op), "RES", (bit_op, target_op), "fallthrough", None, cyc, cyc)
    else:
        bit_op = ("bit", y)
        cyc = (_CB_OP_CYCLES_HL if z == 6 else _CB_OP_CYCLES_REG) + prefix_cycles
        return Instr(start_pc, size, raw, _fmt_mnem("SET", bit_op, target_op), "SET", (bit_op, target_op), "fallthrough", None, cyc, cyc)


def _decode_ed(
    mem: bytes | bytearray,
    start_pc: int,
    pos: int,
    prefix_cycles: int,
    op_mem: bytes | bytearray | None = None,
) -> Instr:
    n = len(mem)
    om = mem if op_mem is None else op_mem

    def rb(p: int) -> int:
        return mem[p] if 0 <= p < n else 0

    def rop(p: int) -> int:
        return om[p] if 0 <= p < len(om) else 0

    def rw(p: int) -> int:
        return rb(p) | (rb(p + 1) << 8)

    if pos + 1 > n:
        raw = bytes(mem[start_pc:n])
        return Instr(start_pc, max(1, len(raw)), raw, "DB ?", "ILL", (), "illegal", None, 4, 4)

    opb = rop(pos)
    p = pos + 1
    x = (opb >> 6) & 3
    y = (opb >> 3) & 7
    z = opb & 7
    pp = (opb >> 4) & 3
    q = (opb >> 3) & 1

    flow = "fallthrough"
    target: int | None = None
    op = "NOP"
    args: Tuple[Any, ...] = ()
    cyc = 8
    cyc_t = 8

    if x == 1:
        if z == 0:
            # IN r,(C) / IN (C)
            if y == 6:
                op = "IN_F_C"
                args = ()
                mnem = "IN (C)"
            else:
                op = "IN_R_C"
                args = (("r", REG8[y]),)
                mnem = _fmt_mnem("IN", ("r", REG8[y]), ("r", "(C)"))
            cyc = cyc_t = 12
        elif z == 1:
            # OUT (C),r / OUT (C),0
            if y == 6:
                op = "OUT_C_0"
                args = ()
                mnem = "OUT (C),0"
            else:
                op = "OUT_C_R"
                args = (("r", REG8[y]),)
                mnem = _fmt_mnem("OUT", ("r", "(C)"), ("r", REG8[y]))
            cyc = cyc_t = 12
        elif z == 2:
            rr = ("rr", RP[pp])
            if q == 0:
                op = "SBC16"
                args = (("rr", "HL"), rr)
                mnem = _fmt_mnem("SBC", ("rr", "HL"), rr)
            else:
                op = "ADC16"
                args = (("rr", "HL"), rr)
                mnem = _fmt_mnem("ADC", ("rr", "HL"), rr)
            cyc = cyc_t = 15
        elif z == 3:
            if p + 2 > n:
                raw = bytes(mem[start_pc:n])
                return Instr(start_pc, max(1, len(raw)), raw, "DB ?", "ILL", (), "illegal", None, 4, 4)
            nn = rw(p)
            p += 2
            rr = ("rr", RP[pp])
            mem16 = ("mem16", nn)
            if q == 0:
                op = "LD16_M_R"
                args = (mem16, rr)
                mnem = _fmt_mnem("LD", mem16, rr)
            else:
                op = "LD16_R_M"
                args = (rr, mem16)
                mnem = _fmt_mnem("LD", rr, mem16)
            cyc = cyc_t = 20
        elif z == 4:
            op = "NEG"
            mnem = "NEG"
            cyc = cyc_t = 8
        elif z == 5:
            if y == 1:
                op = "RETI"
                mnem = "RETI"
            else:
                op = "RETN"
                mnem = "RETN"
            flow = "ret"
            cyc = cyc_t = 14
        elif z == 6:
            im_map = (0, 0, 1, 2, 0, 0, 1, 2)
            im = im_map[y]
            op = "IM"
            args = (("im", im),)
            mnem = f"IM {im}"
            cyc = cyc_t = 8
        else:  # z == 7
            special = {
                0: ("LD_I_A", "LD I,A", 9),
                1: ("LD_R_A", "LD R,A", 9),
                2: ("LD_A_I", "LD A,I", 9),
                3: ("LD_A_R", "LD A,R", 9),
                4: ("RRD", "RRD", 18),
                5: ("RLD", "RLD", 18),
                6: ("NOP", "NOP", 8),
                7: ("NOP", "NOP", 8),
            }
            op, mnem, cyc = special[y]
            cyc_t = cyc
        raw = bytes(mem[start_pc:p])
        return Instr(start_pc, p - start_pc, raw, mnem, op, args, flow, target, cyc + prefix_cycles, cyc_t + prefix_cycles)

    elif x == 2 and z <= 3 and y >= 4:
        blk = {
            (4, 0): ("LDI", 16, 16),
            (4, 1): ("CPI", 16, 16),
            (4, 2): ("INI", 16, 16),
            (4, 3): ("OUTI", 16, 16),
            (5, 0): ("LDD", 16, 16),
            (5, 1): ("CPD", 16, 16),
            (5, 2): ("IND", 16, 16),
            (5, 3): ("OUTD", 16, 16),
            (6, 0): ("LDIR", 16, 21),
            (6, 1): ("CPIR", 16, 21),
            (6, 2): ("INIR", 16, 21),
            (6, 3): ("OTIR", 16, 21),
            (7, 0): ("LDDR", 16, 21),
            (7, 1): ("CPDR", 16, 21),
            (7, 2): ("INDR", 16, 21),
            (7, 3): ("OTDR", 16, 21),
        }
        op, cyc, cyc_t = blk[(y, z)]
        raw = bytes(mem[start_pc:p])
        return Instr(start_pc, p - start_pc, raw, op, op, (), "fallthrough", None, cyc + prefix_cycles, cyc_t + prefix_cycles)

    # Undocumented ED opcodes act as 8-cycle NOP
    raw = bytes(mem[start_pc:p])
    return Instr(start_pc, p - start_pc, raw, f"NOP (ED {opb:02X})", "NOP", (), "fallthrough", None, 8 + prefix_cycles, 8 + prefix_cycles)


def decode(mem: bytes | bytearray, pc: int, op_mem: bytes | bytearray | None = None) -> Instr:
    """Decode one Z80 instruction at `pc` inside `mem` (optional separate M1 `op_mem`)."""
    n = len(mem)
    om = mem if op_mem is None else op_mem
    if pc < 0 or pc >= n:
        return Instr(pc, 0, b"", "OUT_OF_RANGE", "ILL", (), "illegal", None, 4, 4)

    def rb(p: int) -> int:
        return mem[p] if 0 <= p < n else 0

    def rop(p: int) -> int:
        return om[p] if 0 <= p < len(om) else 0

    def rw(p: int) -> int:
        return rb(p) | (rb(p + 1) << 8)

    def need(p: int, count: int) -> bool:
        return p + count <= n

    start_pc = pc
    p = pc
    ix: str | None = None
    prefix_cycles = 0

    # Consume any redundant DD/FD prefix chain; last DD/FD wins.
    # If followed by ED, ED cancels DD/FD (while consuming prefix cycles).
    while p < n and rop(p) in (0xDD, 0xFD):
        ix = "IX" if rop(p) == 0xDD else "IY"
        prefix_cycles += 4
        p += 1
        # Avoid runaway prefix chains
        if prefix_cycles >= 32:
            raw = bytes(mem[start_pc:p])
            return Instr(start_pc, p - start_pc, raw, "NOP", "NOP", (), "fallthrough", None, prefix_cycles, prefix_cycles)

    if p >= n:
        raw = bytes(mem[start_pc:n])
        return Instr(start_pc, max(1, len(raw)), raw, "NOP", "NOP", (), "fallthrough", None, max(4, prefix_cycles), max(4, prefix_cycles))

    opb = rop(p)
    p += 1

    if opb == 0xCB:
        return _decode_cb(mem, pc, start_pc, p, ix, prefix_cycles, op_mem=om)
    if opb == 0xED:
        return _decode_ed(mem, start_pc, p, prefix_cycles, op_mem=om)

    hl_name = ix if ix is not None else "HL"
    x = (opb >> 6) & 3
    y = (opb >> 3) & 7
    z = opb & 7
    pp = (opb >> 4) & 3
    q = (opb >> 3) & 1

    def rp_name(i: int) -> str:
        name = RP[i]
        return hl_name if name == "HL" else name

    def rp2_name(i: int) -> str:
        name = RP2[i]
        return hl_name if name == "HL" else name

    def ill() -> Instr:
        raw = bytes(mem[start_pc:n])
        return Instr(start_pc, max(1, len(raw)), raw, "DB ?", "ILL", (), "illegal", None, 4, 4)

    def finish(
        mnem: str,
        op: str,
        args: Tuple[Any, ...] = (),
        flow: str = "fallthrough",
        target: int | None = None,
        cyc: int = 4,
        cyc_t: int | None = None,
    ) -> Instr:
        raw = bytes(mem[start_pc:p])
        ct = cyc if cyc_t is None else cyc_t
        return Instr(
            start_pc,
            p - start_pc,
            raw,
            mnem,
            op,
            args,
            flow,
            target,
            cyc + prefix_cycles,
            ct + prefix_cycles,
        )

    if x == 0:
        if z == 0:
            if y == 0:
                return finish("NOP", "NOP", (), cyc=4)
            elif y == 1:
                return finish("EX AF,AF'", "EX_AF_AF", (), cyc=4)
            elif y == 2:
                if not need(p, 1):
                    return ill()
                d = _s8(rb(p))
                p += 1
                tgt = (p + d) & 0xFFFF
                return finish(f"DJNZ 0x{tgt:04X}", "DJNZ", (("imm16", tgt),), "cond_jump", tgt, cyc=8, cyc_t=13)
            elif y == 3:
                if not need(p, 1):
                    return ill()
                d = _s8(rb(p))
                p += 1
                tgt = (p + d) & 0xFFFF
                return finish(f"JR 0x{tgt:04X}", "JP", (("imm16", tgt),), "jump", tgt, cyc=12)
            else:
                if not need(p, 1):
                    return ill()
                d = _s8(rb(p))
                p += 1
                tgt = (p + d) & 0xFFFF
                cc = CC[y - 4]
                return finish(f"JR {cc},0x{tgt:04X}", "JP_CC", (("cc", cc), ("imm16", tgt)), "cond_jump", tgt, cyc=7, cyc_t=12)

        elif z == 1:
            if q == 0:
                if not need(p, 2):
                    return ill()
                nn = rw(p)
                p += 2
                rr = ("rr", rp_name(pp))
                imm = ("imm16", nn)
                return finish(_fmt_mnem("LD", rr, imm), "LD16", (rr, imm), cyc=10)
            else:
                dst = ("rr", hl_name)
                src = ("rr", rp_name(pp))
                return finish(_fmt_mnem("ADD", dst, src), "ADD16", (dst, src), cyc=11)

        elif z == 2:
            if q == 0:
                if pp == 0:
                    return finish("LD (BC),A", "LD8", (("ind_rr", "BC"), ("r", "A")), cyc=7)
                elif pp == 1:
                    return finish("LD (DE),A", "LD8", (("ind_rr", "DE"), ("r", "A")), cyc=7)
                elif pp == 2:
                    if not need(p, 2):
                        return ill()
                    nn = rw(p)
                    p += 2
                    return finish(_fmt_mnem("LD", ("mem16", nn), ("rr", hl_name)), "LD16_M_R", (("mem16", nn), ("rr", hl_name)), cyc=16)
                else:
                    if not need(p, 2):
                        return ill()
                    nn = rw(p)
                    p += 2
                    return finish(_fmt_mnem("LD", ("mem16", nn), ("r", "A")), "LD8", (("mem16", nn), ("r", "A")), cyc=13)
            else:
                if pp == 0:
                    return finish("LD A,(BC)", "LD8", (("r", "A"), ("ind_rr", "BC")), cyc=7)
                elif pp == 1:
                    return finish("LD A,(DE)", "LD8", (("r", "A"), ("ind_rr", "DE")), cyc=7)
                elif pp == 2:
                    if not need(p, 2):
                        return ill()
                    nn = rw(p)
                    p += 2
                    return finish(_fmt_mnem("LD", ("rr", hl_name), ("mem16", nn)), "LD16_R_M", (("rr", hl_name), ("mem16", nn)), cyc=16)
                else:
                    if not need(p, 2):
                        return ill()
                    nn = rw(p)
                    p += 2
                    return finish(_fmt_mnem("LD", ("r", "A"), ("mem16", nn)), "LD8", (("r", "A"), ("mem16", nn)), cyc=13)

        elif z == 3:
            rr = ("rr", rp_name(pp))
            if q == 0:
                return finish(_fmt_mnem("INC", rr), "INC16", (rr,), cyc=6)
            else:
                return finish(_fmt_mnem("DEC", rr), "DEC16", (rr,), cyc=6)

        elif z == 4:
            disp: int | None = None
            if y == 6 and ix is not None:
                if not need(p, 1):
                    return ill()
                disp = _s8(rb(p))
                p += 1
                cyc = 19
            elif y == 6:
                cyc = 11
            else:
                cyc = 4
            dst, _ = _make_reg8(y, ix, disp, allow_half=True)
            return finish(_fmt_mnem("INC", dst), "INC8", (dst,), cyc=cyc)

        elif z == 5:
            disp = None
            if y == 6 and ix is not None:
                if not need(p, 1):
                    return ill()
                disp = _s8(rb(p))
                p += 1
                cyc = 19
            elif y == 6:
                cyc = 11
            else:
                cyc = 4
            dst, _ = _make_reg8(y, ix, disp, allow_half=True)
            return finish(_fmt_mnem("DEC", dst), "DEC8", (dst,), cyc=cyc)

        elif z == 6:
            disp = None
            if y == 6 and ix is not None:
                if not need(p, 2):
                    return ill()
                disp = _s8(rb(p))
                p += 1
                imm = rb(p)
                p += 1
                cyc = 15  # 19 total with 4-cycle prefix
            else:
                if not need(p, 1):
                    return ill()
                imm = rb(p)
                p += 1
                cyc = 10 if y == 6 else 7
            dst, _ = _make_reg8(y, ix, disp, allow_half=True)
            return finish(_fmt_mnem("LD", dst, ("imm8", imm)), "LD8", (dst, ("imm8", imm)), cyc=cyc)

        else:  # z == 7
            ops = ("RLCA", "RRCA", "RLA", "RRA", "DAA", "CPL", "SCF", "CCF")
            op = ops[y]
            return finish(op, op, (), cyc=4)

    elif x == 1:
        if y == 6 and z == 6:
            return finish("HALT", "HALT", (), flow="halt", cyc=4)
        disp = None
        uses_ind = (y == 6 or z == 6)
        if uses_ind and ix is not None:
            if not need(p, 1):
                return ill()
            disp = _s8(rb(p))
            p += 1
            cyc = 15  # 19 total with 4-cycle prefix
            # When one operand is (IX+d), H/L refer to real H/L, NOT IXH/IXL!
            allow_half = False
        else:
            cyc = 7 if uses_ind else 4
            allow_half = True
        dst, _ = _make_reg8(y, ix, disp, allow_half=allow_half)
        src, _ = _make_reg8(z, ix, disp, allow_half=allow_half)
        return finish(_fmt_mnem("LD", dst, src), "LD8", (dst, src), cyc=cyc)

    elif x == 2:
        disp = None
        if z == 6 and ix is not None:
            if not need(p, 1):
                return ill()
            disp = _s8(rb(p))
            p += 1
            cyc = 15  # 19 total with 4-cycle prefix
        else:
            cyc = 7 if z == 6 else 4
        src, _ = _make_reg8(z, ix, disp, allow_half=True)
        op = ALU_OPS[y]
        return finish(_fmt_mnem(op, ("r", "A"), src), op, (src,), cyc=cyc)

    else:  # x == 3
        if z == 0:
            cc = CC[y]
            return finish(f"RET {cc}", "RET_CC", (("cc", cc),), "cond_ret", None, cyc=5, cyc_t=11)

        elif z == 1:
            if q == 0:
                rr = ("rr", rp2_name(pp))
                return finish(_fmt_mnem("POP", rr), "POP", (rr,), cyc=10)
            else:
                if pp == 0:
                    return finish("RET", "RET", (), "ret", None, cyc=10)
                elif pp == 1:
                    return finish("EXX", "EXX", (), cyc=4)
                elif pp == 2:
                    return finish(f"JP ({hl_name})", "JP_IND", (("rr", hl_name),), "indirect_jump", None, cyc=4)
                else:
                    return finish(f"LD SP,{hl_name}", "LD16", (("rr", "SP"), ("rr", hl_name)), cyc=6)

        elif z == 2:
            if not need(p, 2):
                return ill()
            nn = rw(p)
            p += 2
            cc = CC[y]
            return finish(f"JP {cc},0x{nn:04X}", "JP_CC", (("cc", cc), ("imm16", nn)), "cond_jump", nn, cyc=10, cyc_t=10)

        elif z == 3:
            if y == 0:
                if not need(p, 2):
                    return ill()
                nn = rw(p)
                p += 2
                return finish(f"JP 0x{nn:04X}", "JP", (("imm16", nn),), "jump", nn, cyc=10)
            elif y == 2:
                if not need(p, 1):
                    return ill()
                port = rb(p)
                p += 1
                return finish(f"OUT (0x{port:02X}),A", "OUT_N_A", (("port8", port),), cyc=11)
            elif y == 3:
                if not need(p, 1):
                    return ill()
                port = rb(p)
                p += 1
                return finish(f"IN A,(0x{port:02X})", "IN_A_N", (("port8", port),), cyc=11)
            elif y == 4:
                return finish(f"EX (SP),{hl_name}", "EX_SP", (("rr", hl_name),), cyc=19)
            elif y == 5:
                # EX DE,HL is NOT affected by DD/FD prefix
                return finish("EX DE,HL", "EX_DE_HL", (), cyc=4)
            elif y == 6:
                return finish("DI", "DI", (), cyc=4)
            elif y == 7:
                return finish("EI", "EI", (), cyc=4)
            else:
                return ill()

        elif z == 4:
            if not need(p, 2):
                return ill()
            nn = rw(p)
            p += 2
            cc = CC[y]
            return finish(f"CALL {cc},0x{nn:04X}", "CALL_CC", (("cc", cc), ("imm16", nn)), "cond_call", nn, cyc=10, cyc_t=17)

        elif z == 5:
            if q == 0:
                rr = ("rr", rp2_name(pp))
                return finish(_fmt_mnem("PUSH", rr), "PUSH", (rr,), cyc=11)
            else:
                if pp == 0:
                    if not need(p, 2):
                        return ill()
                    nn = rw(p)
                    p += 2
                    return finish(f"CALL 0x{nn:04X}", "CALL", (("imm16", nn),), "call", nn, cyc=17)
                return ill()

        elif z == 6:
            if not need(p, 1):
                return ill()
            imm = rb(p)
            p += 1
            op = ALU_OPS[y]
            return finish(_fmt_mnem(op, ("r", "A"), ("imm8", imm)), op, (("imm8", imm),), cyc=7)

        else:  # z == 7
            tgt = y * 8
            return finish(f"RST 0x{tgt:02X}", "RST", (("rst", tgt),), "rst", tgt, cyc=11)
