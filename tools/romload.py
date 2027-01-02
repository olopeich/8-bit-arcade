"""Validated ROM loader for supported Z80 arcade games.

Matches ROM entries by canonical lowercase filename first, and falls back to
exact (size, CRC32, SHA-1) matching so both older and newer MAME ROM naming
conventions work seamlessly.
"""

from __future__ import annotations

import hashlib
import os
import zipfile
import zlib
from pathlib import Path
from typing import Dict, List, Tuple

from .games import DKONG_SPEC, GameSpec, RomEntry

# Re-export DKONG_ROMS / REGION_SIZES for backward compatibility
REGION_SIZES: Dict[str, int] = DKONG_SPEC.region_sizes
DKONG_ROMS: Dict[str, List[RomEntry]] = DKONG_SPEC.roms


class RomLoadError(RuntimeError):
    """Raised when required ROM files are missing or fail integrity verification."""


def _read_source_files(rom_path: Path) -> Tuple[Dict[str, bytes], str]:
    if rom_path.is_dir():
        files: Dict[str, bytes] = {}
        for entry in rom_path.iterdir():
            if entry.is_file():
                files[entry.name.lower()] = entry.read_bytes()
        return files, f"directory '{rom_path}'"
    if rom_path.is_file() and rom_path.suffix.lower() == ".zip":
        files = {}
        with zipfile.ZipFile(rom_path, "r") as zf:
            for info in zf.infolist():
                if not info.is_dir():
                    base = os.path.basename(info.filename).lower()
                    files[base] = zf.read(info)
        return files, f"zip archive '{rom_path}'"
    raise RomLoadError(f"ROM source not found or unsupported: '{rom_path}'")


def resolve_rom_files(
    spec: GameSpec,
    files: Dict[str, bytes],
    src_desc: str = "source",
    verify: bool = True,
) -> Dict[str, bytes]:
    """Map canonical entry names -> verified ROM bytes using name or exact hash fallback."""
    hash_index: Dict[Tuple[int, int, str], bytes] | None = None
    resolved: Dict[str, bytes] = {}
    errors: List[str] = []

    for region_name, entries in spec.roms.items():
        for entry in entries:
            data = files.get(entry.name.lower())
            matched_by_hash = False

            if data is not None:
                if len(data) != entry.size:
                    errors.append(
                        f"  BAD SIZE {entry.name}: got {len(data)} bytes, expected {entry.size}"
                    )
                    continue
                if verify:
                    crc = zlib.crc32(data) & 0xFFFFFFFF
                    sha1 = hashlib.sha1(data).hexdigest().lower()
                    if crc != entry.crc32 or sha1 != entry.sha1.lower():
                        # Try hash fallback in case an unrelated file shares the name
                        data = None

            if data is None:
                if hash_index is None:
                    hash_index = {}
                    for raw in files.values():
                        crc = zlib.crc32(raw) & 0xFFFFFFFF
                        sha1 = hashlib.sha1(raw).hexdigest().lower()
                        hash_index[(len(raw), crc, sha1)] = raw
                key = (entry.size, entry.crc32 & 0xFFFFFFFF, entry.sha1.lower())
                data = hash_index.get(key)
                if data is not None:
                    matched_by_hash = True

            if data is None:
                if entry.name.lower() in files:
                    raw = files[entry.name.lower()]
                    crc = zlib.crc32(raw) & 0xFFFFFFFF
                    sha1 = hashlib.sha1(raw).hexdigest().lower()
                    errors.append(
                        f"  BAD HASH {entry.name}: "
                        f"got crc={crc:08x} sha1={sha1}, "
                        f"expected crc={entry.crc32:08x} sha1={entry.sha1}"
                    )
                else:
                    errors.append(f"  MISSING  {entry.name} (region '{region_name}')")
                continue

            _ = matched_by_hash
            resolved[entry.name] = data

    if errors:
        detail = "\n".join(errors)
        raise RomLoadError(
            f"{spec.title} ('{spec.id}') ROM verification failed from {src_desc}:\n{detail}"
        )

    return resolved


_SEGA_315_5010_CONV = (
    (0xA0, 0x80, 0xA8, 0x88), (0x28, 0xA8, 0x08, 0x88),
    (0x28, 0xA8, 0x08, 0x88), (0xA0, 0x80, 0xA8, 0x88),
    (0xA0, 0x80, 0x20, 0x00), (0xA0, 0x80, 0x20, 0x00),
    (0x08, 0x28, 0x88, 0xA8), (0xA0, 0x80, 0xA8, 0x88),
    (0x08, 0x00, 0x88, 0x80), (0x28, 0xA8, 0x08, 0x88),
    (0xA0, 0x80, 0x20, 0x00), (0x08, 0x00, 0x88, 0x80),
    (0xA0, 0x80, 0x20, 0x00), (0xA0, 0x80, 0x20, 0x00),
    (0xA0, 0x80, 0x20, 0x00), (0x00, 0x08, 0x20, 0x28),
    (0x88, 0x80, 0x08, 0x00), (0xA0, 0x80, 0x20, 0x00),
    (0x88, 0x80, 0x08, 0x00), (0x00, 0x08, 0x20, 0x28),
    (0x08, 0x28, 0x88, 0xA8), (0x08, 0x28, 0x88, 0xA8),
    (0xA0, 0x80, 0xA8, 0x88), (0xA0, 0x80, 0x20, 0x00),
    (0x08, 0x00, 0x88, 0x80), (0x88, 0x80, 0x08, 0x00),
    (0x00, 0x08, 0x20, 0x28), (0x88, 0x80, 0x08, 0x00),
    (0x08, 0x28, 0x88, 0xA8), (0x08, 0x28, 0x88, 0xA8),
    (0x08, 0x00, 0x88, 0x80), (0xA0, 0x80, 0x20, 0x00),
)


def _decrypt_sega_315_5010(raw: bytes) -> Tuple[bytes, bytes]:
    """Decrypt Sega 315-5010 ROM into (data_bytes, opcode_bytes) per MAME segacrpt_device.cpp."""
    n = len(raw)
    data = bytearray(n)
    opcodes = bytearray(n)
    conv = _SEGA_315_5010_CONV
    for addr, src in enumerate(raw):
        row = (addr & 1) + (((addr >> 4) & 1) << 1) + (((addr >> 8) & 1) << 2) + (((addr >> 12) & 1) << 3)
        col = ((src >> 3) & 1) + (((src >> 5) & 1) << 1)
        xorval = 0
        if src & 0x80:
            col = 3 - col
            xorval = 0xA8
        base = src & ~0xA8
        opcodes[addr] = base | (conv[2 * row][col] ^ xorval)
        data[addr] = base | (conv[2 * row + 1][col] ^ xorval)
    return bytes(data), bytes(opcodes)


_SEGA_CRPT2_SWAPTABLE = (
    (6, 4, 2, 0), (4, 6, 2, 0), (2, 4, 6, 0), (0, 4, 2, 6),
    (6, 2, 4, 0), (6, 0, 2, 4), (6, 4, 0, 2), (2, 6, 4, 0),
    (4, 2, 6, 0), (4, 6, 0, 2), (6, 0, 4, 2), (0, 6, 4, 2),
    (4, 0, 6, 2), (0, 4, 6, 2), (6, 2, 0, 4), (2, 6, 0, 4),
    (0, 6, 2, 4), (2, 0, 6, 4), (0, 2, 6, 4), (4, 2, 0, 6),
    (2, 4, 0, 6), (4, 0, 2, 6), (2, 0, 4, 6), (0, 2, 4, 6),
)

_SEGA_315_5177_XOR = (
    0x04,0x54,0x51,0x15,0x40,0x44,0x01,0x51,0x55,0x10,0x44,0x41,
    0x05,0x55,0x50,0x14,0x41,0x45,0x00,0x50,0x54,0x11,0x45,0x40,
    0x04,0x54,0x51,0x15,0x40,0x44,0x01,0x51,0x55,0x10,0x44,0x41,
    0x05,0x55,0x50,0x14,0x41,0x45,0x00,0x50,0x54,0x11,0x45,0x40,
    0x04,0x54,0x51,0x15,0x40,0x44,0x01,0x51,0x55,0x10,0x44,0x41,
    0x05,0x55,0x50,0x14,
    0x04,0x54,0x51,0x15,0x40,0x44,0x01,0x51,0x55,0x10,0x44,0x41,
    0x05,0x55,0x50,0x14,0x41,0x45,0x00,0x50,0x54,0x11,0x45,0x40,
    0x04,0x54,0x51,0x15,0x40,0x44,0x01,0x51,0x55,0x10,0x44,0x41,
    0x05,0x55,0x50,0x14,0x41,0x45,0x00,0x50,0x54,0x11,0x45,0x40,
    0x04,0x54,0x51,0x15,0x40,0x44,0x01,0x51,0x55,0x10,0x44,0x41,
    0x05,0x55,0x50,0x14,
)

_SEGA_315_5177_SWAP = (
    0,0,0,0,
    1,1,1,1,1,
    2,2,2,2,2,
    3,3,3,3,
    4,4,4,4,4,
    5,5,5,5,5,
    6,6,6,6,6,
    7,7,7,7,7,
    8,8,8,8,
    9,9,9,9,9,
    10,10,10,10,10,
    11,11,11,11,11,
    12,12,12,12,12,
    13,13,
    8,8,8,8,
    9,9,9,9,9,
    10,10,10,10,10,
    11,11,11,11,
    12,12,12,12,12,
    13,13,13,13,13,
    14,14,14,14,14,
    15,15,15,15,15,
    16,16,16,16,
    17,17,17,17,17,
    18,18,18,18,18,
    19,19,19,19,19,
    20,20,20,20,20,
    21,21,
)


def _decrypt_sega_315_5177(raw: bytes) -> Tuple[bytes, bytes]:
    """Decrypt Sega 315-5177 ROM (0x0000..0x7FFF) into (data_bytes, opcode_bytes)."""
    data = bytearray(raw)
    opcodes = bytearray(raw)
    limit = min(0x8000, len(raw))
    swaptbl = _SEGA_CRPT2_SWAPTABLE
    xortbl = _SEGA_315_5177_XOR
    swapidx = _SEGA_315_5177_SWAP
    for addr in range(limit):
        src = raw[addr]
        row = (
            (((addr >> 14) & 1) << 5)
            | (((addr >> 12) & 1) << 4)
            | (((addr >> 9) & 1) << 3)
            | (((addr >> 6) & 1) << 2)
            | (((addr >> 3) & 1) << 1)
            | (addr & 1)
        )
        base = src & 0xAA
        t_op = swaptbl[swapidx[2 * row]]
        opcodes[addr] = (
            base
            | (((src >> t_op[0]) & 1) << 6)
            | (((src >> t_op[1]) & 1) << 4)
            | (((src >> t_op[2]) & 1) << 2)
            | ((src >> t_op[3]) & 1)
        ) ^ xortbl[2 * row]
        t_da = swaptbl[swapidx[2 * row + 1]]
        data[addr] = (
            base
            | (((src >> t_da[0]) & 1) << 6)
            | (((src >> t_da[1]) & 1) << 4)
            | (((src >> t_da[2]) & 1) << 2)
            | ((src >> t_da[3]) & 1)
        ) ^ xortbl[2 * row + 1]
    return bytes(data), bytes(opcodes)


def _decrypt_commando(raw: bytes) -> bytes:
    """Decrypt Commando main CPU opcodes per MAME commando.cpp:1048-1059."""
    opcodes = bytearray(len(raw))
    if raw:
        opcodes[0] = raw[0]
    for addr in range(1, len(raw)):
        src = raw[addr]
        opcodes[addr] = (src & 0x11) | ((src & 0xE0) >> 4) | ((src & 0x0E) << 4)
    return bytes(opcodes)


# Crazy Climber (US set 1) opcode decryption table (BSD-3-Clause, MAME cclimber.cpp)
_CCLIMBER_CONVTBL = (
    (0x44, 0x14, 0x54, 0x10, 0x11, 0x41, 0x05, 0x50, 0x51, 0x00, 0x40, 0x55, 0x45, 0x04, 0x01, 0x15),
    (0x44, 0x10, 0x15, 0x55, 0x00, 0x41, 0x40, 0x51, 0x14, 0x45, 0x11, 0x50, 0x01, 0x54, 0x04, 0x05),
    (0x45, 0x10, 0x11, 0x44, 0x05, 0x50, 0x51, 0x04, 0x41, 0x14, 0x15, 0x40, 0x01, 0x54, 0x55, 0x00),
    (0x04, 0x51, 0x45, 0x00, 0x44, 0x10, 0xFF, 0x55, 0x11, 0x54, 0x50, 0x40, 0x05, 0xFF, 0x14, 0x01),
    (0x54, 0x51, 0x15, 0x45, 0x44, 0x01, 0x11, 0x41, 0x04, 0x55, 0x50, 0xFF, 0x00, 0x10, 0x40, 0xFF),
    (0xFF, 0x54, 0x14, 0x50, 0x51, 0x01, 0xFF, 0x40, 0x41, 0x10, 0x00, 0x55, 0x05, 0x44, 0x11, 0x45),
    (0x51, 0x04, 0x10, 0xFF, 0x50, 0x40, 0x00, 0xFF, 0x41, 0x01, 0x05, 0x15, 0x11, 0x14, 0x44, 0x54),
    (0xFF, 0xFF, 0x54, 0x01, 0x15, 0x40, 0x45, 0x41, 0x51, 0x04, 0x50, 0x05, 0x11, 0x44, 0x10, 0x14),
)


def _decrypt_cclimber(raw: bytes) -> bytes:
    """Decrypt Crazy Climber (US set 1) main CPU opcodes (AS_OPCODES only)."""
    opcodes = bytearray(len(raw))
    tbl = _CCLIMBER_CONVTBL
    for addr, src in enumerate(raw):
        i = (addr & 1) | (src & 0x02) | ((src & 0x80) >> 5)
        j = (src & 0x01) | ((src & 0x04) >> 1) | ((src & 0x10) >> 2) | ((src & 0x40) >> 3)
        opcodes[addr] = (src & 0xAA) | tbl[i][j]
    return bytes(opcodes)


def _decrypt_deco_222(raw: bytes) -> bytes:
    """Data East DECO 222 opcode-only decryption: swap bits 5 and 6."""
    return bytes((b & 0x9F) | ((b & 0x40) >> 1) | ((b & 0x20) << 1) for b in raw)


def _decrypt_mooncrst(raw: bytes) -> bytes:
    """Moon Cresta in-place decryption (opcodes + data) per MAME galaxian_state::decode_mooncrst."""
    out = bytearray(len(raw))
    for offs, data in enumerate(raw):
        res = data
        if data & 0x02:
            res ^= 0x40
        if data & 0x20:
            res ^= 0x04
        if (offs & 1) == 0:
            b6 = (res >> 6) & 1
            b2 = (res >> 2) & 1
            res = (res & ~0x44) | (b2 << 6) | (b6 << 2)
        out[offs] = res
    return bytes(out)


def _decrypt_popeye_tpp2(raw: bytes) -> bytes:
    """Popeye (TPP2) in-place decryption (opcodes + data) per MAME tpp2_state::decrypt_rom."""
    out = bytearray(len(raw))
    for i in range(len(raw)):
        # bitswap<16>(i, 15,14,13,12,11,10,8,7,6,3,9,5,4,2,1,0) ^ 0x3F
        src_addr = (
            (i & 0xFC00)
            | (((i >> 8) & 1) << 9)
            | (((i >> 7) & 1) << 8)
            | (((i >> 6) & 1) << 7)
            | (((i >> 3) & 1) << 6)
            | (((i >> 9) & 1) << 5)
            | (((i >> 5) & 1) << 4)
            | (((i >> 4) & 1) << 3)
            | (i & 0x0007)
        ) ^ 0x3F
        v = raw[src_addr]
        # bitswap<8>(v, 3,4,2,5,1,6,0,7)
        out[i] = (
            (((v >> 3) & 1) << 7)
            | (((v >> 4) & 1) << 6)
            | (((v >> 2) & 1) << 5)
            | (((v >> 5) & 1) << 4)
            | (((v >> 1) & 1) << 3)
            | (((v >> 6) & 1) << 2)
            | ((v & 1) << 1)
            | ((v >> 7) & 1)
        )
    return bytes(out)


def _kabuki_bitswap1(src: int, key: int, select: int) -> int:
    if select & (1 << ((key >> 0) & 7)):
        src = (src & 0xFC) | ((src & 0x01) << 1) | ((src & 0x02) >> 1)
    if select & (1 << ((key >> 4) & 7)):
        src = (src & 0xF3) | ((src & 0x04) << 1) | ((src & 0x08) >> 1)
    if select & (1 << ((key >> 8) & 7)):
        src = (src & 0xCF) | ((src & 0x10) << 1) | ((src & 0x20) >> 1)
    if select & (1 << ((key >> 12) & 7)):
        src = (src & 0x3F) | ((src & 0x40) << 1) | ((src & 0x80) >> 1)
    return src


def _kabuki_bitswap2(src: int, key: int, select: int) -> int:
    if select & (1 << ((key >> 12) & 7)):
        src = (src & 0xFC) | ((src & 0x01) << 1) | ((src & 0x02) >> 1)
    if select & (1 << ((key >> 8) & 7)):
        src = (src & 0xF3) | ((src & 0x04) << 1) | ((src & 0x08) >> 1)
    if select & (1 << ((key >> 4) & 7)):
        src = (src & 0xCF) | ((src & 0x10) << 1) | ((src & 0x20) >> 1)
    if select & (1 << ((key >> 0) & 7)):
        src = (src & 0x3F) | ((src & 0x40) << 1) | ((src & 0x80) >> 1)
    return src


def _kabuki_bytedecode(src: int, swap_key1: int, swap_key2: int, xor_key: int, select: int) -> int:
    src = _kabuki_bitswap1(src, swap_key1 & 0xFFFF, select & 0xFF)
    src = ((src & 0x7F) << 1) | ((src & 0x80) >> 7)
    src = _kabuki_bitswap2(src, (swap_key1 >> 16) & 0xFFFF, select & 0xFF)
    src ^= xor_key
    src = ((src & 0x7F) << 1) | ((src & 0x80) >> 7)
    src = _kabuki_bitswap2(src, swap_key2 & 0xFFFF, (select >> 8) & 0xFF)
    src = ((src & 0x7F) << 1) | ((src & 0x80) >> 7)
    src = _kabuki_bitswap1(src, (swap_key2 >> 16) & 0xFFFF, (select >> 8) & 0xFF)
    return src


def _decrypt_kabuki_mitchell(
    raw: bytes, swap_key1: int, swap_key2: int, addr_key: int, xor_key: int
) -> Tuple[bytes, bytes]:
    """Decrypt Mitchell/Capcom Kabuki-encrypted Z80 ROM into (data_bytes, opcode_bytes)."""
    data = bytearray(raw)
    opcodes = bytearray(raw)

    def decode_range(off: int, base_addr: int, length: int) -> None:
        end = min(len(raw), off + length)
        for a in range(end - off):
            src = raw[off + a]
            sel_op = (a + base_addr + addr_key) & 0xFFFF
            sel_da = (((a + base_addr) ^ 0x1FC0) + addr_key + 1) & 0xFFFF
            opcodes[off + a] = _kabuki_bytedecode(src, swap_key1, swap_key2, xor_key, sel_op)
            data[off + a] = _kabuki_bytedecode(src, swap_key1, swap_key2, xor_key, sel_da)

    decode_range(0x0000, 0x0000, 0x8000)
    num_banks = max(0, (len(raw) - 0x10000) // 0x4000)
    for b in range(num_banks):
        decode_range(0x10000 + b * 0x4000, 0x8000, 0x4000)

    return bytes(data), bytes(opcodes)


def _decrypt_frogger_sound(raw: bytes) -> bytes:
    """Frogger sound ROM (0x0000..0x07FF, frogger.608) has data bits D0 and D1 swapped."""
    out = bytearray(raw)
    end = min(0x0800, len(out))
    for i in range(end):
        b = out[i]
        out[i] = (b & 0xFC) | ((b & 0x01) << 1) | ((b & 0x02) >> 1)
    return bytes(out)


def load_game_roms(spec: GameSpec, rom_dir: str | Path, verify: bool = True) -> Dict[str, bytes]:
    """Load and optionally verify all ROM regions for the given GameSpec."""
    rom_path = Path(rom_dir)
    files, src_desc = _read_source_files(rom_path)
    resolved = resolve_rom_files(spec, files, src_desc=src_desc, verify=verify)

    regions: Dict[str, bytes] = {}
    for region_name, entries in spec.roms.items():
        buf = bytearray(spec.region_sizes[region_name])
        for entry in entries:
            data = resolved[entry.name]
            if entry.chunks:
                for file_off, dst_off, sz in entry.chunks:
                    buf[dst_off : dst_off + sz] = data[file_off : file_off + sz]
            else:
                buf[entry.offset : entry.offset + entry.size] = data
                if entry.reload_offset is not None:
                    buf[entry.reload_offset : entry.reload_offset + entry.size] = data
        regions[region_name] = bytes(buf)

    if spec.decrypt == "sega_315_5010" and "maincpu" in regions:
        dec_data, dec_ops = _decrypt_sega_315_5010(regions["maincpu"])
        regions["maincpu"] = dec_data
        regions["maincpu_opcodes"] = dec_ops
    elif spec.decrypt == "sega_315_5177" and "maincpu" in regions:
        dec_data, dec_ops = _decrypt_sega_315_5177(regions["maincpu"])
        regions["maincpu"] = dec_data
        regions["maincpu_opcodes"] = dec_ops
    elif spec.decrypt == "commando" and "maincpu" in regions:
        regions["maincpu_opcodes"] = _decrypt_commando(regions["maincpu"])
    elif spec.decrypt == "cclimber" and "maincpu" in regions:
        regions["maincpu_opcodes"] = _decrypt_cclimber(regions["maincpu"])
    elif spec.decrypt == "deco_222" and "maincpu" in regions:
        regions["maincpu_opcodes"] = _decrypt_deco_222(regions["maincpu"])
    elif spec.decrypt == "mooncrst" and "maincpu" in regions:
        regions["maincpu"] = _decrypt_mooncrst(regions["maincpu"])
    elif spec.decrypt == "popeye_tpp2" and "maincpu" in regions:
        regions["maincpu"] = _decrypt_popeye_tpp2(regions["maincpu"])
    elif spec.decrypt == "kabuki_pang" and "maincpu" in regions:
        dec_data, dec_ops = _decrypt_kabuki_mitchell(
            regions["maincpu"], 0x01234567, 0x76543210, 0x6548, 0x24
        )
        regions["maincpu"] = dec_data
        regions["maincpu_opcodes"] = dec_ops
    elif spec.decrypt == "frogger_sound" and "audiocpu" in regions:
        regions["audiocpu"] = _decrypt_frogger_sound(regions["audiocpu"])

    return regions


def extract_verified_zip(spec: GameSpec, zip_path: str | Path, extract_dir: str | Path) -> int:
    """Validate and extract canonical ROM files from `zip_path` into `extract_dir`."""
    zp = Path(zip_path)
    dst = Path(extract_dir)
    files, src_desc = _read_source_files(zp)
    resolved = resolve_rom_files(spec, files, src_desc=src_desc, verify=True)

    dst.mkdir(parents=True, exist_ok=True)
    for canon_name, data in resolved.items():
        (dst / canon_name).write_bytes(data)
    return len(resolved)


def load_dkong_roms(rom_dir: str | Path = "rom", verify: bool = True) -> Dict[str, bytes]:
    """Compatibility wrapper to load Donkey Kong (US set 1) ROMs."""
    return load_game_roms(DKONG_SPEC, rom_dir, verify=verify)


if __name__ == "__main__":
    import sys
    from .games import get_game_spec

    game_id = sys.argv[1] if len(sys.argv) > 1 else "dkong"
    spec = get_game_spec(game_id)
    path = sys.argv[2] if len(sys.argv) > 2 else spec.zip_name
    regs = load_game_roms(spec, path, verify=True)
    print(f"OK: verified {spec.title} ('{spec.id}') ROMs from '{path}'")
    for name, data in regs.items():
        print(f"  {name:10s}: {len(data):5d} bytes (0x{len(data):04X})")
