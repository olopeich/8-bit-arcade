"""Multi-game incremental parallel build & launch pipeline (Windows x64).

Supports any Z80 arcade game registered in `tools/games.py` (`dkong`, `ckong`,
`ckongpt2`, `dkongjr`, `pengo`) using a shared `common/` runtime and per-game `games/<id>/` drivers.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import os
import subprocess
import sys
import time
import urllib.request
from pathlib import Path
from typing import Dict, List, Sequence, Tuple

_ROOT = Path(__file__).resolve().parent.parent
if str(_ROOT) not in sys.path:
    sys.path.insert(0, str(_ROOT))

from tools.analyze import analyze, load_addr_file, merge_missing_into_extra, save_extra_entries
from tools.games import GAME_ORDER, GAMES, GameSpec, get_game_spec
from tools.harvest import (
    harvest_m6502_entries,
    harvest_m6809_entries,
    harvest_s2650_entries,
    harvest_z80_banked_entries,
    harvest_z80_entries,
)
from tools.m6803_analyze import analyze_m6803
from tools.m6803_transpile import transpile_m6803, write_m6803_report
from tools.m6502_analyze import analyze_m6502, merge_missing_into_extra_range
from tools.m6502_transpile import transpile_m6502, write_m6502_report
from tools.s2650_analyze import analyze_s2650, merge_missing_into_extra_s2650
from tools.s2650_transpile import transpile_s2650, write_s2650_report
from tools.m6809_dec import decode_m6809
from tools.konami_dec import decode_konami
from tools.m6809_analyze import (
    M6809RomImage,
    analyze_m6809,
    fmt_key,
    load_addr_file_24,
    merge_missing_into_extra_24,
    save_extra_entries_24,
)
from tools.m6809_transpile import list_m6809_gen_units, transpile_m6809, write_m6809_report
from tools.romload import RomLoadError, extract_verified_zip, load_game_roms
from tools.transpile import (
    list_z80_gen_units,
    transpile,
    transpile_z80_banked,
    write_report,
    write_z80_banked_report,
)
from tools.z80_banked_analyze import (
    Z80RomImage,
    analyze_z80_banked,
    fmt_key as fmt_z80_key,
    load_addr_file_24_z80,
    merge_missing_into_extra_24_z80,
    save_extra_entries_24_z80,
)


def build_m6809_rom_image_for(
    layout: str | None,
    bank_start: int,
    bank_end: int,
    rom_bytes: bytes,
) -> M6809RomImage:
    """Build a bank-aware MC6809 ROM image matching the driver's memory map."""
    if layout == "gng":
        return M6809RomImage(
            fixed_regions=[(0x6000, rom_bytes[0x6000:0x10000])],
            bank_start=bank_start,
            bank_end=bank_end,
            banks={
                0: rom_bytes[0x10000:0x12000],
                1: rom_bytes[0x12000:0x14000],
                2: rom_bytes[0x14000:0x16000],
                3: rom_bytes[0x16000:0x18000],
                4: rom_bytes[0x04000:0x06000],
            },
        )
    if layout == "xsleena":
        return M6809RomImage(
            fixed_regions=[(0x8000, rom_bytes[0x8000:0x10000])],
            bank_start=bank_start,
            bank_end=bank_end,
            banks={
                0: rom_bytes[0x04000:0x08000],
                1: rom_bytes[0x10000:0x14000],
            },
        )
    if layout == "fixed_high":
        return M6809RomImage(
            fixed_regions=[(0x8000, rom_bytes[0x8000:0x10000])],
            bank_start=0,
            bank_end=0,
            banks={},
        )
    if layout == "fixed_4000":
        return M6809RomImage(
            fixed_regions=[(0x4000, rom_bytes[0x4000:0x10000])],
            bank_start=0,
            bank_end=0,
            banks={},
        )
    if layout == "fixed_6000":
        return M6809RomImage(
            fixed_regions=[(0x6000, rom_bytes[0x6000:0x10000])],
            bank_start=0,
            bank_end=0,
            banks={},
        )
    if layout == "ddragon":
        return M6809RomImage(
            fixed_regions=[(0x8000, rom_bytes[0x08000:0x10000])],
            bank_start=bank_start,
            bank_end=bank_end,
            banks={
                b: rom_bytes[0x10000 + b * 0x4000 : 0x10000 + (b + 1) * 0x4000]
                for b in range(6)
            },
        )
    if layout == "contra":
        return M6809RomImage(
            fixed_regions=[(0x8000, rom_bytes[0x18000:0x20000])],
            bank_start=bank_start,
            bank_end=bank_end,
            banks={
                b: rom_bytes[b * 0x2000 : (b + 1) * 0x2000]
                for b in range(16)
            },
        )
    if layout == "fixed_8000":
        return M6809RomImage(
            fixed_regions=[(0x8000, rom_bytes[0x0000:0x8000])],
            bank_start=0,
            bank_end=0,
            banks={},
        )
    if layout == "fixed_c000":
        return M6809RomImage(
            fixed_regions=[(0xC000, rom_bytes[0x0000:0x4000])],
            bank_start=0,
            bank_end=0,
            banks={},
        )
    if layout == "namcos1_main":
        pages = {p: rom_bytes[p * 0x2000 : (p + 1) * 0x2000] for p in range(len(rom_bytes) // 0x2000)}
        return M6809RomImage(
            fixed_regions=[],
            mmu_pages=pages,
            mmu_default_windows={4: 58, 5: 61, 6: 62, 7: 63},
        )
    if layout == "namcos1_sub":
        pages = {p: rom_bytes[p * 0x2000 : (p + 1) * 0x2000] for p in range(len(rom_bytes) // 0x2000)}
        return M6809RomImage(
            fixed_regions=[],
            mmu_pages=pages,
            mmu_default_windows={3: 40, 6: 46, 7: 47},
        )
    raise ValueError(f"Unsupported MC6809 bank_layout: {layout!r}")


def build_m6809_rom_image(spec: GameSpec, main_rom: bytes) -> M6809RomImage:
    """Build a bank-aware MC6809 ROM image for `spec`'s main CPU."""
    return build_m6809_rom_image_for(spec.bank_layout, spec.bank_start, spec.bank_end, main_rom)


def build_z80_rom_image(spec: GameSpec, main_rom: bytes, op_rom: bytes | None = None) -> Z80RomImage:
    """Build a bank-aware Z80 ROM image matching the driver's memory map."""
    if spec.bank_layout in ("blktiger", "fixed32k_banks16k"):
        bank_count = max(0, (len(main_rom) - 0x10000) // 0x4000)
        banks = {
            b: main_rom[0x10000 + b * 0x4000 : 0x10000 + (b + 1) * 0x4000]
            for b in range(bank_count)
        }
        op_fixed = [(0x0000, op_rom[0x0000:0x8000])] if op_rom is not None else None
        op_banks = (
            {
                b: op_rom[0x10000 + b * 0x4000 : 0x10000 + (b + 1) * 0x4000]
                for b in range(bank_count)
            }
            if op_rom is not None
            else None
        )
        return Z80RomImage(
            fixed_regions=[(0x0000, main_rom[0x0000:0x8000])],
            bank_start=spec.bank_start,
            bank_end=spec.bank_end,
            banks=banks,
            op_fixed_regions=op_fixed,
            op_banks=op_banks,
        )
    if spec.bank_layout == "fixed48k_banks2k":
        bank_count = max(0, (len(main_rom) - 0x10000) // 0x0800)
        banks = {
            b: main_rom[0x10000 + b * 0x0800 : 0x10000 + (b + 1) * 0x0800]
            for b in range(bank_count)
        }
        op_fixed = [(0x0000, op_rom[0x0000:0xC000])] if op_rom is not None else None
        op_banks = (
            {
                b: op_rom[0x10000 + b * 0x0800 : 0x10000 + (b + 1) * 0x0800]
                for b in range(bank_count)
            }
            if op_rom is not None
            else None
        )
        return Z80RomImage(
            fixed_regions=[(0x0000, main_rom[0x0000:0xC000])],
            bank_start=spec.bank_start,
            bank_end=spec.bank_end,
            banks=banks,
            op_fixed_regions=op_fixed,
            op_banks=op_banks,
        )
    raise ValueError(f"Unsupported Z80 bank_layout: {spec.bank_layout!r}")

W64DEVKIT_VERSION = "2.11.0"
W64DEVKIT_GCC_VERSION = "16.2.0"
W64DEVKIT_URL = (
    "https://github.com/skeeto/w64devkit/releases/download/v2.11.0/"
    "w64devkit-x64-2.11.0.7z.exe"
)

COMMON_UNITS: List[Tuple[str, List[str]]] = [
    ("common/config.c",   ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ("common/crt_gl.c",   ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ("common/win_main.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
]

CPU_UNITS: Dict[str, List[Tuple[str, List[str]]]] = {
    "z80": [
        ("common/cpurt.c",        ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("common/cpu_host_z80.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    "m6809": [
        ("common/m6809rt.c",        ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("common/cpu_host_m6809.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    "konami": [
        ("common/m6809rt.c",        ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("common/cpu_host_m6809.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    "m6809_dual": [
        ("common/m6809rt.c",    ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("common/m68705.c",     ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("common/taito68705.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    "m6809_namcos1": [
        ("common/m6809rt.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("common/m6803rt.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    "m6502": [
        ("common/m6502rt.c",        ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("common/cpu_host_m6502.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    "s2650": [
        ("common/s2650rt.c",        ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("common/cpu_host_s2650.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
}


def find_gcc() -> Path | None:
    """Locate the project-local portable GCC inside toolchain/ (never probes system PATH)."""
    for p in (Path("toolchain/w64devkit/bin/gcc.exe"), Path("toolchain/bin/gcc.exe")):
        if p.exists():
            return p.resolve()
    return None


def download_w64devkit(dest_root: Path = Path("toolchain")) -> Path:
    """Download and extract pinned w64devkit 2.11.0 (GCC 16.2.0) into toolchain/."""
    dest_root.mkdir(parents=True, exist_ok=True)
    sfx_path = dest_root / f"w64devkit-x64-{W64DEVKIT_VERSION}.7z.exe"

    print(
        f"[TOOLCHAIN] Downloading w64devkit {W64DEVKIT_VERSION} "
        f"(GCC {W64DEVKIT_GCC_VERSION}, x64) into '{dest_root}\\'..."
    )
    print(f"            {W64DEVKIT_URL}")
    req = urllib.request.Request(W64DEVKIT_URL, headers={"User-Agent": "arcade-recomp"})
    try:
        with urllib.request.urlopen(req, timeout=60) as resp, sfx_path.open("wb") as out:
            total = int(resp.headers.get("Content-Length") or 0)
            downloaded = 0
            last_pct = -1
            while True:
                chunk = resp.read(256 * 1024)
                if not chunk:
                    break
                out.write(chunk)
                downloaded += len(chunk)
                if total > 0:
                    pct = (downloaded * 100) // total
                    if pct >= last_pct + 5 or pct == 100:
                        mb = downloaded / (1024 * 1024)
                        tot_mb = total / (1024 * 1024)
                        print(f"\r[TOOLCHAIN] Progress: {pct:3d}% ({mb:.1f} / {tot_mb:.1f} MB)", end="", flush=True)
                        last_pct = pct
            if total > 0:
                print()

        print(f"[TOOLCHAIN] Extracting to '{dest_root.resolve()}'...")
        subprocess.run([str(sfx_path), "-y", f"-o{dest_root.resolve()}"], check=True)
    finally:
        if sfx_path.exists():
            sfx_path.unlink()

    for candidate in (dest_root / "w64devkit" / "bin" / "gcc.exe", dest_root / "bin" / "gcc.exe"):
        if candidate.exists():
            return candidate.resolve()
    raise RuntimeError(f"gcc.exe not found after extracting w64devkit {W64DEVKIT_VERSION} to '{dest_root}'.")


def _extract_validated_zip(spec: GameSpec, zip_path: Path, extract_dir: Path) -> None:
    """Extract all canonical ROM files for `spec` from a validated ZIP archive."""
    extracted = extract_verified_zip(spec, zip_path, extract_dir)
    print(f"[ROM] Extracted {extracted} verified files from '{zip_path}' -> '{extract_dir}/'")


def _dir_has_spec_roms(spec: GameSpec, folder: Path) -> bool:
    if not folder.is_dir():
        return False
    present = {p.name.lower() for p in folder.iterdir() if p.is_file()}
    needed = {e.name.lower() for entries in spec.roms.values() for e in entries}
    return needed.issubset(present)


ROMS_ZIP_DIR = Path("roms")


def locate_rom_source(spec: GameSpec, rom_override: str | None = None) -> Tuple[Path | None, str]:
    """Return (source_path_or_None, human_status_label)."""
    if rom_override:
        src = Path(rom_override)
        if src.is_file() and src.suffix.lower() == ".zip":
            return src, f"READY: {src}"
        if src.is_dir() and _dir_has_spec_roms(spec, src):
            return src, f"READY: {src}/"
        return None, f"MISSING: {src}"

    per_game_dir = Path(spec.rom_dir)
    if _dir_has_spec_roms(spec, per_game_dir):
        return per_game_dir, f"READY: {per_game_dir}/"

    roms_zip = ROMS_ZIP_DIR / spec.zip_name
    if roms_zip.is_file():
        return roms_zip, f"READY: {roms_zip.as_posix()}"

    zip_path = Path(spec.zip_name)
    if zip_path.is_file():
        return zip_path, f"READY: {zip_path}"

    if spec.legacy_rom_dir:
        leg = Path(spec.legacy_rom_dir)
        if _dir_has_spec_roms(spec, leg):
            return leg, f"READY: {leg}/"

    return None, f"MISSING: place {spec.zip_name} in roms/"


def prepare_roms(
    spec: GameSpec,
    rom_override: str | None = None,
    extract_dir: Path | None = None,
) -> Tuple[Path, Dict[str, bytes]]:
    """Locate, verify, and (if ZIP) extract ROMs for `spec`."""
    source_path, _ = locate_rom_source(spec, rom_override)
    if source_path is None:
        needed_count = sum(len(v) for v in spec.roms.values())
        raise RomLoadError(
            f"{spec.title} ('{spec.id}') ROMs not found.\n"
            f"  Place '{spec.zip_name}' in the 'roms/' folder (auto-extracted)\n"
            f"  or extract all {needed_count} ROM files into '{spec.rom_dir}/'."
        )

    regions = load_game_roms(spec, source_path, verify=True)
    if source_path.is_file() and source_path.suffix.lower() == ".zip":
        dst = extract_dir if extract_dir is not None else Path(spec.rom_dir)
        _extract_validated_zip(spec, source_path, dst)
        return dst, regions
    return source_path, regions


def sha1_file(path: Path) -> str:
    return hashlib.sha1(path.read_bytes()).hexdigest()


def sha1_files(paths: Sequence[Path]) -> str:
    h = hashlib.sha1()
    for p in paths:
        h.update(str(p.as_posix()).encode("utf-8"))
        h.update(b"\0")
        h.update(p.read_bytes())
        h.update(b"\0")
    return h.hexdigest()


def compile_unit(
    gcc: Path,
    src: Path,
    obj: Path,
    flags: Sequence[str],
    include_dirs: Sequence[Path],
    header_key: str,
) -> Tuple[str, bool]:
    stamp_path = obj.with_suffix(obj.suffix + ".hash")
    digest = f"{header_key}|{' '.join(flags)}|{sha1_file(src)}"

    if obj.exists() and stamp_path.exists():
        if stamp_path.read_text(encoding="utf-8").strip() == digest:
            return str(src), False

    obj.parent.mkdir(parents=True, exist_ok=True)
    cmd = [str(gcc), *flags]
    for inc in include_dirs:
        cmd.extend(["-I", str(inc)])
    cmd.extend(["-c", str(src), "-o", str(obj)])

    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        msg = (proc.stdout or "") + (proc.stderr or "")
        raise RuntimeError(f"Failed to compile {src} (exit {proc.returncode}):\n{msg}")
    if proc.stderr:
        print(proc.stderr, file=sys.stderr, end="")

    stamp_path.write_text(digest + "\n", encoding="utf-8")
    return str(src), True


def ensure_generated_c(
    spec: GameSpec,
    main_rom: bytes,
    extra_path: Path,
    missing_path: Path,
    out_dir: Path,
    obj_dir: Path,
    main_opcodes: bytes | None = None,
    auto_harvest: bool = True,
    force_harvest: bool = False,
) -> Tuple[bool, int]:
    """Merge missing jump log and regenerate gen/<game>/z80_gen.* if needed."""
    if spec.cpu == "m6502":
        rom_base = spec.rom_base
        rom_end = min(0x10000, rom_base + len(main_rom))
        added_count, added_addrs = merge_missing_into_extra_range(
            missing_path, extra_path, rom_base, rom_end, clear_missing=True
        )
        if added_count > 0:
            print(
                f"[MERGE] ({spec.id}) +{added_count} entry/entries from '{missing_path}' -> '{extra_path}': "
                + ", ".join(f"0x{a:04X}" for a in added_addrs)
            )

        gen_h = out_dir / "m6502_gen.h"
        gen_c = out_dir / "m6502_gen.c"
        extra_stamp = obj_dir / "extra_used.sha1"
        extra_hash = sha1_file(extra_path) if extra_path.exists() else ""
        op_tag = hashlib.sha1(main_opcodes).hexdigest()[:12] if main_opcodes is not None else "plain"
        stamp_val = f"m6502-v3|{op_tag}|{extra_hash}"

        need_gen = (
            force_harvest
            or not gen_h.exists()
            or not gen_c.exists()
            or not extra_stamp.exists()
            or extra_stamp.read_text(encoding="utf-8").strip() != stamp_val
        )
        if not need_gen:
            return False, added_count

        existing_map = {
            a: c for a, c in load_addr_file(extra_path) if rom_base <= a < rom_end
        } if extra_path.exists() else {}
        if auto_harvest:
            new_map = harvest_m6502_entries(
                main_rom,
                existing_map,
                rom_base=rom_base,
                noreturn_calls=spec.noreturn_calls,
                opcodes=main_opcodes,
            )
            if new_map:
                existing_map.update(new_map)
                save_extra_entries(extra_path, existing_map)
                added_count += len(new_map)
                extra_hash = sha1_file(extra_path) if extra_path.exists() else ""
                stamp_val = f"m6502-v3|{op_tag}|{extra_hash}"
                print(
                    f"[HARVEST] ({spec.id}) +{len(new_map)} static jump-table entry/entries -> '{extra_path}'"
                )
            elif force_harvest:
                print(f"[HARVEST] ({spec.id}) No new static jump-table entries found.")
                if (
                    gen_h.exists()
                    and gen_c.exists()
                    and extra_stamp.exists()
                    and extra_stamp.read_text(encoding="utf-8").strip() == stamp_val
                ):
                    return False, added_count

        extra_addrs = sorted(existing_map.keys())
        res = analyze_m6502(
            main_rom,
            rom_base=rom_base,
            extra_entries=extra_addrs,
            noreturn_calls=spec.noreturn_calls,
            opcodes=main_opcodes,
        )
        transpile_m6502(res, out_dir=out_dir, prefix="m6502_gen", func_name="game_m6502_run")
        write_m6502_report(res, out_dir / "analysis_report.txt", title=spec.title)
        obj_dir.mkdir(parents=True, exist_ok=True)
        extra_stamp.write_text(stamp_val + "\n", encoding="utf-8")

        pct = (100.0 * res.covered_bytes / res.total_rom_bytes) if res.total_rom_bytes else 0.0
        print(
            f"[GEN] ({spec.id}) M6502 extra={len(extra_addrs)} | instrs={len(res.instructions)} | "
            f"blocks={len(res.blocks)} | cov={pct:.2f}% | ind={len(res.indirect_sites)} | illegal={len(res.illegal_sites)}"
        )
        return True, added_count

    if spec.cpu == "s2650":
        ranges = spec.rom_ranges or ((0x0000, min(len(main_rom), 0x8000)),)
        added_count, added_addrs = merge_missing_into_extra_s2650(
            missing_path, extra_path, ranges, clear_missing=True
        )
        if added_count > 0:
            print(
                f"[MERGE] ({spec.id}) +{added_count} entry/entries from '{missing_path}' -> '{extra_path}': "
                + ", ".join(f"0x{a:04X}" for a in added_addrs)
            )

        gen_h = out_dir / "s2650_gen.h"
        gen_c = out_dir / "s2650_gen.c"
        extra_stamp = obj_dir / "extra_used.sha1"
        extra_hash = sha1_file(extra_path) if extra_path.exists() else ""
        stamp_val = f"s2650-v1|{extra_hash}"

        need_gen = (
            force_harvest
            or not gen_h.exists()
            or not gen_c.exists()
            or not extra_stamp.exists()
            or extra_stamp.read_text(encoding="utf-8").strip() != stamp_val
        )
        if not need_gen:
            return False, added_count

        existing_map = {
            a: c for a, c in load_addr_file(extra_path)
            if any(lo <= a < hi for lo, hi in ranges)
        } if extra_path.exists() else {}
        if auto_harvest:
            new_map = harvest_s2650_entries(
                main_rom,
                existing_map,
                rom_ranges=ranges,
                initial_seeds=spec.initial_seeds,
            )
            if new_map:
                existing_map.update(new_map)
                save_extra_entries(extra_path, existing_map)
                added_count += len(new_map)
                extra_hash = sha1_file(extra_path) if extra_path.exists() else ""
                stamp_val = f"s2650-v1|{extra_hash}"
                print(
                    f"[HARVEST] ({spec.id}) +{len(new_map)} static jump-table entry/entries -> '{extra_path}'"
                )
            elif force_harvest:
                print(f"[HARVEST] ({spec.id}) No new static jump-table entries found.")
                if (
                    gen_h.exists()
                    and gen_c.exists()
                    and extra_stamp.exists()
                    and extra_stamp.read_text(encoding="utf-8").strip() == stamp_val
                ):
                    return False, added_count

        extra_addrs = sorted(existing_map.keys())
        res = analyze_s2650(
            main_rom,
            rom_ranges=ranges,
            extra_entries=extra_addrs,
            initial_seeds=spec.initial_seeds,
        )
        transpile_s2650(res, out_dir=out_dir, prefix="s2650_gen", func_name="game_s2650_run")
        write_s2650_report(res, out_dir / "analysis_report.txt", title=spec.title)
        obj_dir.mkdir(parents=True, exist_ok=True)
        extra_stamp.write_text(stamp_val + "\n", encoding="utf-8")

        pct = (100.0 * res.covered_bytes / res.total_rom_bytes) if res.total_rom_bytes else 0.0
        print(
            f"[GEN] ({spec.id}) S2650 extra={len(extra_addrs)} | instrs={len(res.instructions)} | "
            f"blocks={len(res.blocks)} | cov={pct:.2f}% | ind={len(res.indirect_sites)} | illegal={len(res.illegal_sites)}"
        )
        return True, added_count

    if spec.cpu in ("m6809", "m6809_dual", "m6809_namcos1", "konami"):
        _dec = decode_konami if spec.cpu == "konami" else decode_m6809
        rom_img = build_m6809_rom_image(spec, main_rom)
        added_count, added_addrs = merge_missing_into_extra_24(
            missing_path, extra_path, rom_img, clear_missing=True
        )
        if added_count > 0:
            print(
                f"[MERGE] ({spec.id}) +{added_count} entry/entries from '{missing_path}' -> '{extra_path}': "
                + ", ".join(fmt_key(a) for a in added_addrs)
            )

        gen_h = out_dir / "m6809_gen.h"
        gen_c = out_dir / "m6809_gen.c"
        extra_stamp = obj_dir / "extra_used.sha1"
        extra_hash = sha1_file(extra_path) if extra_path.exists() else ""
        stamp_prefix = "konami-v2" if spec.cpu == "konami" else "sharded-v1"
        stamp_val = f"{stamp_prefix}|{extra_hash}"

        need_gen = (
            force_harvest
            or not gen_h.exists()
            or not gen_c.exists()
            or not extra_stamp.exists()
            or extra_stamp.read_text(encoding="utf-8").strip() != stamp_val
        )
        if not need_gen:
            return False, added_count

        existing_map = {a: c for a, c in load_addr_file_24(extra_path) if rom_img.is_rom_key(a)}
        if auto_harvest:
            new_map = harvest_m6809_entries(
                rom_img,
                existing_map,
                bank_write_addr=spec.bank_write_addr,
                bank_shift=spec.bank_shift,
                bank_mask=spec.bank_mask,
                decoder=_dec,
            )
            if new_map:
                existing_map.update(new_map)
                save_extra_entries_24(extra_path, existing_map)
                added_count += len(new_map)
                extra_hash = sha1_file(extra_path) if extra_path.exists() else ""
                stamp_val = f"{stamp_prefix}|{extra_hash}"
                print(
                    f"[HARVEST] ({spec.id}) +{len(new_map)} static jump-table entry/entries -> '{extra_path}'"
                )
            elif force_harvest:
                print(f"[HARVEST] ({spec.id}) No new static jump-table entries found.")
                if (
                    gen_h.exists()
                    and gen_c.exists()
                    and extra_stamp.exists()
                    and extra_stamp.read_text(encoding="utf-8").strip() == stamp_val
                ):
                    return False, added_count

        extra_addrs = sorted(existing_map.keys())
        res = analyze_m6809(
            rom_img,
            extra_entries=extra_addrs,
            bank_write_addr=spec.bank_write_addr,
            bank_shift=spec.bank_shift,
            bank_mask=spec.bank_mask,
            decoder=_dec,
        )
        transpile_m6809(res, out_dir=out_dir, prefix="m6809_gen", func_name="game_m6809_run")
        write_m6809_report(res, out_dir / "analysis_report.txt", title=spec.title)
        obj_dir.mkdir(parents=True, exist_ok=True)
        extra_stamp.write_text(stamp_val + "\n", encoding="utf-8")

        pct = (100.0 * res.covered_bytes / res.total_rom_bytes) if res.total_rom_bytes else 0.0
        print(
            f"[GEN] ({spec.id}) extra={len(extra_addrs)} | instrs={len(res.instructions)} | "
            f"blocks={len(res.blocks)} | cov={pct:.2f}% | illegal={len(res.illegal_sites)}"
        )
        return True, added_count

    if spec.cpu == "z80" and spec.bank_layout:
        rom_img_z = build_z80_rom_image(spec, main_rom, op_rom=main_opcodes)
        added_count, added_addrs = merge_missing_into_extra_24_z80(
            missing_path, extra_path, rom_img_z, clear_missing=True
        )
        if added_count > 0:
            print(
                f"[MERGE] ({spec.id}) +{added_count} entry/entries from '{missing_path}' -> '{extra_path}': "
                + ", ".join(fmt_z80_key(a) for a in added_addrs)
            )

        gen_h = out_dir / "z80_gen.h"
        gen_c = out_dir / "z80_gen.c"
        extra_stamp = obj_dir / "extra_used.sha1"
        extra_hash = sha1_file(extra_path) if extra_path.exists() else ""
        op_tag = hashlib.sha1(main_opcodes).hexdigest()[:12] if main_opcodes is not None else "plain"
        stamp_val = f"z80-sharded-v3|{op_tag}|{extra_hash}"

        need_gen = (
            force_harvest
            or not gen_h.exists()
            or not gen_c.exists()
            or not extra_stamp.exists()
            or extra_stamp.read_text(encoding="utf-8").strip() != stamp_val
        )
        if not need_gen:
            return False, added_count

        existing_map = {a: c for a, c in load_addr_file_24_z80(extra_path) if rom_img_z.is_rom_key(a)}
        if auto_harvest:
            new_map = harvest_z80_banked_entries(
                rom_img_z,
                existing_map,
                noreturn_rst=spec.noreturn_rst,
                initial_seeds=spec.initial_seeds,
                bank_write_port=spec.bank_write_port,
                bank_write_addr=spec.bank_write_addr,
                bank_shift=spec.bank_shift,
                bank_mask=spec.bank_mask,
                noreturn_calls=spec.noreturn_calls,
            )
            if new_map:
                existing_map.update(new_map)
                save_extra_entries_24_z80(extra_path, existing_map)
                added_count += len(new_map)
                extra_hash = sha1_file(extra_path) if extra_path.exists() else ""
                stamp_val = f"z80-sharded-v3|{op_tag}|{extra_hash}"
                print(
                    f"[HARVEST] ({spec.id}) +{len(new_map)} static jump-table entry/entries -> '{extra_path}'"
                )
            elif force_harvest:
                print(f"[HARVEST] ({spec.id}) No new static jump-table entries found.")
                if (
                    gen_h.exists()
                    and gen_c.exists()
                    and extra_stamp.exists()
                    and extra_stamp.read_text(encoding="utf-8").strip() == stamp_val
                ):
                    return False, added_count

        extra_addrs = sorted(existing_map.keys())
        res_z = analyze_z80_banked(
            rom_img_z,
            extra_entries=extra_addrs,
            noreturn_rst=spec.noreturn_rst,
            initial_seeds=spec.initial_seeds,
            bank_write_port=spec.bank_write_port,
            bank_write_addr=spec.bank_write_addr,
            bank_shift=spec.bank_shift,
            bank_mask=spec.bank_mask,
            noreturn_calls=spec.noreturn_calls,
        )
        transpile_z80_banked(res_z, out_dir=out_dir, prefix="z80_gen", func_name="game_z80_run")
        write_z80_banked_report(res_z, out_dir / "analysis_report.txt", title=spec.title)
        obj_dir.mkdir(parents=True, exist_ok=True)
        extra_stamp.write_text(stamp_val + "\n", encoding="utf-8")

        pct = (100.0 * res_z.covered_bytes / res_z.total_rom_bytes) if res_z.total_rom_bytes else 0.0
        print(
            f"[GEN] ({spec.id}) extra={len(extra_addrs)} | instrs={len(res_z.instructions)} | "
            f"blocks={len(res_z.blocks)} | cov={pct:.2f}% | illegal={len(res_z.illegal_sites)}"
        )
        return True, added_count

    added_count, added_addrs = merge_missing_into_extra(
        missing_path, extra_path, rom_size=len(main_rom), clear_missing=True
    )
    if added_count > 0:
        print(
            f"[MERGE] ({spec.id}) +{added_count} entry/entries from '{missing_path}' -> '{extra_path}': "
            + ", ".join(f"0x{a:04X}" for a in added_addrs)
        )

    gen_h = out_dir / "z80_gen.h"
    gen_c = out_dir / "z80_gen.c"
    extra_stamp = obj_dir / "extra_used.sha1"
    extra_hash = sha1_file(extra_path) if extra_path.exists() else ""
    stamp_val = f"z80-flat-sharded-v2|{extra_hash}"

    need_gen = (
        force_harvest
        or not gen_h.exists()
        or not gen_c.exists()
        or not any(out_dir.glob("z80_gen_s_*.c"))
        or not extra_stamp.exists()
        or extra_stamp.read_text(encoding="utf-8").strip() != stamp_val
    )
    if not need_gen:
        return False, added_count

    def _in_flat_rom(addr: int) -> bool:
        if spec.rom_ranges is not None:
            return any(lo <= addr < hi for lo, hi in spec.rom_ranges)
        return 0 <= addr < len(main_rom)

    existing_map = {a: c for a, c in load_addr_file(extra_path) if _in_flat_rom(a)}
    if auto_harvest:
        new_map = harvest_z80_entries(
            main_rom,
            existing_map,
            noreturn_rst=spec.noreturn_rst,
            opcodes=main_opcodes,
            initial_seeds=spec.initial_seeds,
            rom_ranges=spec.rom_ranges,
            noreturn_calls=spec.noreturn_calls,
            rst_skip_bytes=dict(spec.rst_skip_bytes),
        )
        if new_map:
            existing_map.update(new_map)
            save_extra_entries(extra_path, existing_map)
            added_count += len(new_map)
            extra_hash = sha1_file(extra_path) if extra_path.exists() else ""
            stamp_val = f"z80-flat-sharded-v2|{extra_hash}"
            print(
                f"[HARVEST] ({spec.id}) +{len(new_map)} static jump-table entry/entries -> '{extra_path}'"
            )
        elif force_harvest:
            print(f"[HARVEST] ({spec.id}) No new static jump-table entries found.")
            if (
                gen_h.exists()
                and gen_c.exists()
                and any(out_dir.glob("z80_gen_s_*.c"))
                and extra_stamp.exists()
                and extra_stamp.read_text(encoding="utf-8").strip() == stamp_val
            ):
                return False, added_count

    extra_addrs = sorted(existing_map.keys())
    res = analyze(
        main_rom,
        extra_entries=extra_addrs,
        noreturn_rst=spec.noreturn_rst,
        opcodes=main_opcodes,
        initial_seeds=spec.initial_seeds,
        noreturn_calls=spec.noreturn_calls,
        rst_skip_bytes=dict(spec.rst_skip_bytes),
    )
    transpile(res, out_dir=out_dir, prefix="z80_gen", func_name="game_z80_run", sharded=True)
    write_report(res, out_dir / "analysis_report.txt", title=spec.title)
    obj_dir.mkdir(parents=True, exist_ok=True)
    extra_stamp.write_text(stamp_val + "\n", encoding="utf-8")

    denom = sum(hi - lo for lo, hi in spec.rom_ranges) if spec.rom_ranges else res.rom_size
    pct = (100.0 * res.covered_bytes / denom) if denom else 0.0
    print(
        f"[GEN] ({spec.id}) extra={len(extra_addrs)} | instrs={len(res.instructions)} | "
        f"blocks={len(res.blocks)} | cov={pct:.2f}% | illegal={len(res.illegal_sites)}"
    )
    return True, added_count


def ensure_sub_generated_c(
    spec: GameSpec,
    regions: Dict[str, bytes] | None,
    out_dir: Path,
    obj_dir: Path,
    auto_harvest: bool = True,
    force_harvest: bool = False,
) -> Tuple[bool, int]:
    """Regenerate gen/<game>/{m6809,m6803}_sub_gen.* if spec has a recompiled sub CPU."""
    if spec.sub_cpu == "s2650" and regions:
        sub_rom = regions.get("sub") or regions.get("speechcpu")
        if sub_rom is None:
            return False, 0
        ranges = ((0x0000, min(len(sub_rom), 0x8000)),)
        sub_extra = Path(spec.sub_extra_entries) if spec.sub_extra_entries else None
        sub_missing = Path(spec.sub_missing_file) if spec.sub_missing_file else None
        added_count = 0
        if sub_missing is not None and sub_extra is not None:
            added_count, added_addrs = merge_missing_into_extra_s2650(
                sub_missing, sub_extra, ranges, clear_missing=True
            )
            if added_count > 0:
                print(
                    f"[MERGE-SUB] ({spec.id}) +{added_count} entry/entries from '{sub_missing}' -> '{sub_extra}': "
                    + ", ".join(f"0x{a:04X}" for a in added_addrs)
                )
        gen_h = out_dir / "s2650_sub_gen.h"
        gen_c = out_dir / "s2650_sub_gen.c"
        stamp = obj_dir / "sub_s2650_used.sha1"
        ehash = sha1_file(sub_extra) if (sub_extra and sub_extra.exists()) else ""
        rhash = hashlib.sha1(sub_rom).hexdigest()
        stamp_val = f"s2650-sub-v1|{rhash}|{ehash}"
        need_gen = (
            force_harvest
            or not gen_h.exists()
            or not gen_c.exists()
            or not stamp.exists()
            or stamp.read_text(encoding="utf-8").strip() != stamp_val
        )
        if not need_gen:
            return False, added_count
        extra_map = {
            a: c for a, c in load_addr_file(sub_extra)
            if any(lo <= a < hi for lo, hi in ranges)
        } if (sub_extra and sub_extra.exists()) else {}
        if auto_harvest and sub_extra is not None:
            new_map = harvest_s2650_entries(
                sub_rom, extra_map, rom_ranges=ranges, initial_seeds=(0x0000,)
            )
            if new_map:
                extra_map.update(new_map)
                save_extra_entries(sub_extra, extra_map)
                added_count += len(new_map)
                ehash = sha1_file(sub_extra) if sub_extra.exists() else ""
                stamp_val = f"s2650-sub-v1|{rhash}|{ehash}"
                print(
                    f"[HARVEST-SUB] ({spec.id}) +{len(new_map)} static jump-table entry/entries -> '{sub_extra}'"
                )
        extra_addrs = sorted(extra_map.keys())
        res_sub = analyze_s2650(
            sub_rom, rom_ranges=ranges, extra_entries=extra_addrs, initial_seeds=(0x0000,)
        )
        fn_name = f"{spec.id}_sub_s2650_run"
        transpile_s2650(res_sub, out_dir=out_dir, prefix="s2650_sub_gen", func_name=fn_name)
        write_s2650_report(res_sub, out_dir / "sub_analysis_report.txt", title=f"{spec.title} (Sub S2650)")
        obj_dir.mkdir(parents=True, exist_ok=True)
        stamp.write_text(stamp_val + "\n", encoding="utf-8")
        pct = (100.0 * res_sub.covered_bytes / res_sub.total_rom_bytes) if res_sub.total_rom_bytes else 0.0
        print(
            f"[GEN-SUB] ({spec.id}) S2650 extra={len(extra_addrs)} | instrs={len(res_sub.instructions)} | "
            f"blocks={len(res_sub.blocks)} | cov={pct:.2f}% | ind={len(res_sub.indirect_sites)} | illegal={len(res_sub.illegal_sites)}"
        )
        return True, added_count
    if spec.sub_cpu == "z80" and regions and "sub" in regions:
        sub_rom = regions["sub"][:0xC000] if len(regions["sub"]) > 0xC000 else regions["sub"]
        sub_extra = Path(spec.sub_extra_entries) if spec.sub_extra_entries else None
        added_count = 0
        if spec.sub_missing_file and sub_extra is not None:
            sub_missing = Path(spec.sub_missing_file)
            added_count, added_addrs = merge_missing_into_extra_range(
                sub_missing, sub_extra, 0x0000, len(sub_rom), clear_missing=True
            )
            if added_count > 0:
                print(
                    f"[MERGE-SUB] ({spec.id}) +{added_count} entry/entries from '{sub_missing}' -> '{sub_extra}': "
                    + ", ".join(f"0x{a:04X}" for a in added_addrs)
                )
        gen_h = out_dir / "z80_sub_gen.h"
        gen_c = out_dir / "z80_sub_gen.c"
        stamp = obj_dir / "sub_z80_used.sha1"
        rhash = hashlib.sha1(sub_rom).hexdigest()
        ehash = sha1_file(sub_extra) if (sub_extra and sub_extra.exists()) else ""
        stamp_val = f"z80-v3|{rhash}|{ehash}" if ehash else f"z80-v2|{rhash}"
        need_gen = (
            not gen_h.exists()
            or not gen_c.exists()
            or not stamp.exists()
            or stamp.read_text(encoding="utf-8").strip() != stamp_val
        )
        if not need_gen:
            return False, added_count

        extra_addrs = sorted({
            a for a, _ in load_addr_file(sub_extra) if 0 <= a < len(sub_rom)
        }) if (sub_extra and sub_extra.exists()) else []
        res_sub = analyze(
            sub_rom,
            extra_entries=extra_addrs,
            noreturn_rst=frozenset(),
            initial_seeds=(0x0000, 0x0038, 0x0066),
        )
        fn_name = f"{spec.id}_sub_z80_run"
        transpile(res_sub, out_dir=out_dir, prefix="z80_sub_gen", func_name=fn_name)
        write_report(res_sub, out_dir / "sub_analysis_report.txt", title=f"{spec.title} (Sub Z80)")
        obj_dir.mkdir(parents=True, exist_ok=True)
        stamp.write_text(stamp_val + "\n", encoding="utf-8")
        pct = (100.0 * res_sub.covered_bytes / res_sub.rom_size) if res_sub.rom_size else 0.0
        print(
            f"[GEN-SUB] ({spec.id}) Z80 extra={len(extra_addrs)} | instrs={len(res_sub.instructions)} | "
            f"blocks={len(res_sub.blocks)} | cov={pct:.2f}% | ind={len(res_sub.indirect_sites)} | illegal={len(res_sub.illegal_sites)}"
        )
        return True, added_count
    if spec.sub_cpu == "m6803" and regions and "sub" in regions:
        sub_rom = regions["sub"]
        code_start = 0x10000 - len(sub_rom)
        sub_img = bytes(code_start) + sub_rom
        gen_h = out_dir / "m6803_sub_gen.h"
        gen_c = out_dir / "m6803_sub_gen.c"
        stamp = obj_dir / "sub_m6803_used.sha1"
        rhash = hashlib.sha1(sub_rom).hexdigest()
        stamp_val = f"m6803-v1|{rhash}"
        need_gen = (
            not gen_h.exists()
            or not gen_c.exists()
            or not stamp.exists()
            or stamp.read_text(encoding="utf-8").strip() != stamp_val
        )
        if not need_gen:
            return False, 0

        res_sub = analyze_m6803(sub_img, code_start=code_start, code_end=0x10000, extra_entries=[])
        fn_name = f"{spec.id}_sub_m6803_run"
        transpile_m6803(res_sub, out_dir=out_dir, prefix="m6803_sub_gen", func_name=fn_name)
        write_m6803_report(res_sub, out_dir / "sub_analysis_report.txt", title=f"{spec.title} (Sub M6803/HD63701)")
        obj_dir.mkdir(parents=True, exist_ok=True)
        stamp.write_text(stamp_val + "\n", encoding="utf-8")
        pct = (100.0 * res_sub.covered_bytes / res_sub.total_rom_bytes) if res_sub.total_rom_bytes else 0.0
        print(
            f"[GEN-SUB] ({spec.id}) M6803 instrs={len(res_sub.instructions)} | "
            f"blocks={len(res_sub.blocks)} | cov={pct:.2f}% | ind={len(res_sub.indirect_sites)} | illegal={len(res_sub.illegal_sites)}"
        )
        return True, 0
    sub_rom = regions.get("sub") if regions else None
    if sub_rom is None and regions and spec.sub_bank_layout == "namcos1_sub":
        sub_rom = regions.get("mainrom")
    if spec.sub_cpu != "m6809" or sub_rom is None:
        return False, 0
    sub_extra = Path(spec.sub_extra_entries) if spec.sub_extra_entries else (out_dir / "sub_extra_entries.txt")
    sub_missing = Path(spec.sub_missing_file) if spec.sub_missing_file else (out_dir / "sub_missing.txt")
    rom_img = build_m6809_rom_image_for(
        spec.sub_bank_layout, spec.sub_bank_start, spec.sub_bank_end, sub_rom
    )

    added_count, added_addrs = merge_missing_into_extra_24(
        sub_missing, sub_extra, rom_img, clear_missing=True
    )
    if added_count > 0:
        print(
            f"[MERGE-SUB] ({spec.id}) +{added_count} entry/entries from '{sub_missing}' -> '{sub_extra}': "
            + ", ".join(fmt_key(a) for a in added_addrs)
        )

    gen_h = out_dir / "m6809_sub_gen.h"
    gen_c = out_dir / "m6809_sub_gen.c"
    extra_stamp = obj_dir / "sub_extra_used.sha1"
    extra_hash = sha1_file(sub_extra) if sub_extra.exists() else ""
    stamp_val = f"sharded-v1|{extra_hash}"

    need_gen = (
        force_harvest
        or not gen_h.exists()
        or not gen_c.exists()
        or not extra_stamp.exists()
        or extra_stamp.read_text(encoding="utf-8").strip() != stamp_val
    )
    if not need_gen:
        return False, added_count

    existing_map = {a: c for a, c in load_addr_file_24(sub_extra) if rom_img.is_rom_key(a)}
    if auto_harvest:
        new_map = harvest_m6809_entries(
            rom_img,
            existing_map,
            bank_write_addr=spec.sub_bank_write_addr,
            bank_shift=spec.sub_bank_shift,
            bank_mask=spec.sub_bank_mask,
        )
        if new_map:
            existing_map.update(new_map)
            save_extra_entries_24(sub_extra, existing_map)
            added_count += len(new_map)
            extra_hash = sha1_file(sub_extra) if sub_extra.exists() else ""
            stamp_val = f"sharded-v1|{extra_hash}"
            print(
                f"[HARVEST-SUB] ({spec.id}) +{len(new_map)} static jump-table entry/entries -> '{sub_extra}'"
            )
        elif force_harvest:
            print(f"[HARVEST-SUB] ({spec.id}) No new static jump-table entries found.")
            if (
                gen_h.exists()
                and gen_c.exists()
                and extra_stamp.exists()
                and extra_stamp.read_text(encoding="utf-8").strip() == stamp_val
            ):
                return False, added_count

    extra_addrs = sorted(existing_map.keys())
    res = analyze_m6809(
        rom_img,
        extra_entries=extra_addrs,
        bank_write_addr=spec.sub_bank_write_addr,
        bank_shift=spec.sub_bank_shift,
        bank_mask=spec.sub_bank_mask,
    )
    transpile_m6809(res, out_dir=out_dir, prefix="m6809_sub_gen", func_name="game_m6809_sub_run")
    write_m6809_report(res, out_dir / "sub_analysis_report.txt", title=f"{spec.title} (Sub MC6809)")
    obj_dir.mkdir(parents=True, exist_ok=True)
    extra_stamp.write_text(stamp_val + "\n", encoding="utf-8")

    pct = (100.0 * res.covered_bytes / res.total_rom_bytes) if res.total_rom_bytes else 0.0
    print(
        f"[GEN-SUB] ({spec.id}) extra={len(extra_addrs)} | instrs={len(res.instructions)} | "
        f"blocks={len(res.blocks)} | cov={pct:.2f}% | illegal={len(res.illegal_sites)}"
    )
    return True, added_count


def ensure_sound_generated_c(
    spec: GameSpec,
    regions: Dict[str, bytes] | None,
    out_dir: Path,
    obj_dir: Path,
    auto_harvest: bool = True,
    force_harvest: bool = False,
) -> Tuple[bool, int]:
    """Regenerate gen/<game>/{z80,m6809,m6803}_sound_gen.* if spec has a recompiled sound CPU."""
    if not regions or "audiocpu" not in regions:
        return False, 0
    snd_rom = regions["audiocpu"]
    snd_extra = Path(spec.sound_extra_entries) if spec.sound_extra_entries else None
    added_count = 0

    if spec.sound_cpu == "m6809":
        snd_layout = spec.sound_bank_layout or "fixed_high"
        rom_img = build_m6809_rom_image_for(snd_layout, 0, 0, snd_rom)
        if spec.sound_missing_file and snd_extra is not None:
            snd_missing = Path(spec.sound_missing_file)
            added_count, added_addrs = merge_missing_into_extra_24(
                snd_missing, snd_extra, rom_img, clear_missing=True
            )
            if added_count > 0:
                print(
                    f"[MERGE-SND] ({spec.id}) +{added_count} entry/entries from '{snd_missing}' -> '{snd_extra}': "
                    + ", ".join(fmt_key(a) for a in added_addrs)
                )
        gen_h = out_dir / "m6809_sound_gen.h"
        gen_c = out_dir / "m6809_sound_gen.c"
        stamp = obj_dir / "sound_extra_used.sha1"
        ehash = sha1_file(snd_extra) if (snd_extra and snd_extra.exists()) else ""
        raw_seeds = tuple(spec.sound_initial_seeds) if spec.sound_initial_seeds else ()
        snd_seeds = tuple(s for s in raw_seeds if rom_img.is_rom_key(s)) or None
        seed_tag = ",".join(f"{s:04X}" for s in snd_seeds) if snd_seeds else "vec"
        stamp_val = f"sharded-v1|{snd_layout}|{seed_tag}|{ehash}"
        need_gen = (
            force_harvest
            or not gen_h.exists()
            or not gen_c.exists()
            or not stamp.exists()
            or stamp.read_text(encoding="utf-8").strip() != stamp_val
        )
        if not need_gen:
            return False, added_count

        existing_map = (
            {a: c for a, c in load_addr_file_24(snd_extra) if rom_img.is_rom_key(a)}
            if (snd_extra and snd_extra.exists())
            else {}
        )
        if auto_harvest and snd_extra is not None:
            new_map = harvest_m6809_entries(rom_img, existing_map, initial_seeds=snd_seeds)
            if new_map:
                existing_map.update(new_map)
                save_extra_entries_24(snd_extra, existing_map)
                added_count += len(new_map)
                ehash = sha1_file(snd_extra) if snd_extra.exists() else ""
                stamp_val = f"sharded-v1|{snd_layout}|{seed_tag}|{ehash}"
                print(
                    f"[HARVEST-SND] ({spec.id}) +{len(new_map)} static jump-table entry/entries -> '{snd_extra}'"
                )
            elif force_harvest and (
                gen_h.exists()
                and gen_c.exists()
                and stamp.exists()
                and stamp.read_text(encoding="utf-8").strip() == stamp_val
            ):
                return False, added_count

        extra_addrs = sorted(existing_map.keys())
        if snd_seeds:
            res = analyze_m6809(rom_img, extra_entries=extra_addrs, include_vectors=False, initial_seeds=snd_seeds)
        else:
            res = analyze_m6809(rom_img, extra_entries=extra_addrs)
        fn_name = f"{spec.id}_sound_m6809_run"
        transpile_m6809(res, out_dir=out_dir, prefix="m6809_sound_gen", func_name=fn_name)
        write_m6809_report(res, out_dir / "sound_analysis_report.txt", title=f"{spec.title} (Sound MC6809)")
        obj_dir.mkdir(parents=True, exist_ok=True)
        stamp.write_text(stamp_val + "\n", encoding="utf-8")
        pct = (100.0 * res.covered_bytes / res.total_rom_bytes) if res.total_rom_bytes else 0.0
        print(
            f"[GEN-SND] ({spec.id}) extra={len(extra_addrs)} | instrs={len(res.instructions)} | "
            f"blocks={len(res.blocks)} | cov={pct:.2f}% | illegal={len(res.illegal_sites)}"
        )
        return True, added_count

    if spec.sound_cpu == "m6803":
        gen_h = out_dir / "m6803_sound_gen.h"
        gen_c = out_dir / "m6803_sound_gen.c"
        stamp = obj_dir / "sound_extra_used.sha1"
        ehash = sha1_file(snd_extra) if (snd_extra and snd_extra.exists()) else ""
        stamp_val = f"m6803-v1|{ehash}"
        need_gen = (
            not gen_h.exists()
            or not gen_c.exists()
            or not stamp.exists()
            or stamp.read_text(encoding="utf-8").strip() != stamp_val
        )
        if not need_gen:
            return False, 0

        extra_addrs = (
            [a for a, _ in load_addr_file(snd_extra) if spec.sound_rom_base <= a < 0xFFF0]
            if (snd_extra and snd_extra.exists())
            else []
        )
        res = analyze_m6803(
            snd_rom,
            code_start=spec.sound_rom_base,
            code_end=0x10000,
            extra_entries=extra_addrs,
        )
        fn_name = f"{spec.id}_sound_m6803_run"
        transpile_m6803(res, out_dir=out_dir, prefix="m6803_sound_gen", func_name=fn_name)
        write_m6803_report(res, out_dir / "sound_analysis_report.txt", title=f"{spec.title} (Sound M6803)")
        obj_dir.mkdir(parents=True, exist_ok=True)
        stamp.write_text(stamp_val + "\n", encoding="utf-8")
        pct = (100.0 * res.covered_bytes / res.total_rom_bytes) if res.total_rom_bytes else 0.0
        print(
            f"[GEN-SND] ({spec.id}) M6803 extra={len(extra_addrs)} | instrs={len(res.instructions)} | "
            f"blocks={len(res.blocks)} | cov={pct:.2f}% | ind={len(res.indirect_sites)} | illegal={len(res.illegal_sites)}"
        )
        return True, 0

    if spec.sound_cpu == "m6502":
        snd_rom_base = spec.sound_rom_base
        snd_rom_end = min(0x10000, snd_rom_base + len(snd_rom))
        if spec.sound_missing_file and snd_extra is not None:
            snd_missing = Path(spec.sound_missing_file)
            added_count, added_addrs = merge_missing_into_extra_range(
                snd_missing, snd_extra, snd_rom_base, snd_rom_end, clear_missing=True
            )
            if added_count > 0:
                print(
                    f"[MERGE-SND] ({spec.id}) +{added_count} entry/entries from '{snd_missing}' -> '{snd_extra}': "
                    + ", ".join(f"0x{a:04X}" for a in added_addrs)
                )
        gen_h = out_dir / "m6502_sound_gen.h"
        gen_c = out_dir / "m6502_sound_gen.c"
        stamp = obj_dir / "sound_extra_used.sha1"
        ehash = sha1_file(snd_extra) if (snd_extra and snd_extra.exists()) else ""
        rhash = hashlib.sha1(snd_rom).hexdigest()
        stamp_val = f"m6502-snd-v1|{rhash}|{ehash}"
        need_gen = (
            force_harvest
            or not gen_h.exists()
            or not gen_c.exists()
            or not stamp.exists()
            or stamp.read_text(encoding="utf-8").strip() != stamp_val
        )
        if not need_gen:
            return False, added_count
        extra_map = {
            a: c for a, c in load_addr_file(snd_extra)
            if snd_rom_base <= a < snd_rom_end
        } if (snd_extra and snd_extra.exists()) else {}
        if auto_harvest and snd_extra is not None:
            new_map = harvest_m6502_entries(
                snd_rom, extra_map, rom_base=snd_rom_base
            )
            if new_map:
                extra_map.update(new_map)
                save_extra_entries(snd_extra, extra_map)
                added_count += len(new_map)
                ehash = sha1_file(snd_extra) if snd_extra.exists() else ""
                stamp_val = f"m6502-snd-v1|{rhash}|{ehash}"
                print(
                    f"[HARVEST-SND] ({spec.id}) +{len(new_map)} static jump-table entry/entries -> '{snd_extra}'"
                )
        extra_addrs = sorted(extra_map.keys())
        res = analyze_m6502(
            snd_rom, rom_base=snd_rom_base, extra_entries=extra_addrs
        )
        fn_name = f"{spec.id}_sound_m6502_run"
        transpile_m6502(res, out_dir=out_dir, prefix="m6502_sound_gen", func_name=fn_name)
        write_m6502_report(res, out_dir / "sound_analysis_report.txt", title=f"{spec.title} (Sound M6502)")
        obj_dir.mkdir(parents=True, exist_ok=True)
        stamp.write_text(stamp_val + "\n", encoding="utf-8")
        pct = (100.0 * res.covered_bytes / res.total_rom_bytes) if res.total_rom_bytes else 0.0
        print(
            f"[GEN-SND] ({spec.id}) M6502 extra={len(extra_addrs)} | instrs={len(res.instructions)} | "
            f"blocks={len(res.blocks)} | cov={pct:.2f}% | ind={len(res.indirect_sites)} | illegal={len(res.illegal_sites)}"
        )
        return True, added_count

    if spec.sound_cpu == "s2650":
        ranges = ((0x0000, min(len(snd_rom), 0x8000)),)
        if spec.sound_missing_file and snd_extra is not None:
            snd_missing = Path(spec.sound_missing_file)
            added_count, added_addrs = merge_missing_into_extra_s2650(
                snd_missing, snd_extra, ranges, clear_missing=True
            )
            if added_count > 0:
                print(
                    f"[MERGE-SND] ({spec.id}) +{added_count} entry/entries from '{snd_missing}' -> '{snd_extra}': "
                    + ", ".join(f"0x{a:04X}" for a in added_addrs)
                )
        gen_h = out_dir / "s2650_sound_gen.h"
        gen_c = out_dir / "s2650_sound_gen.c"
        stamp = obj_dir / "sound_extra_used.sha1"
        ehash = sha1_file(snd_extra) if (snd_extra and snd_extra.exists()) else ""
        rhash = hashlib.sha1(snd_rom).hexdigest()
        stamp_val = f"s2650-snd-v1|{rhash}|{ehash}"
        need_gen = (
            force_harvest
            or not gen_h.exists()
            or not gen_c.exists()
            or not stamp.exists()
            or stamp.read_text(encoding="utf-8").strip() != stamp_val
        )
        if not need_gen:
            return False, added_count
        extra_map = {
            a: c for a, c in load_addr_file(snd_extra)
            if any(lo <= a < hi for lo, hi in ranges)
        } if (snd_extra and snd_extra.exists()) else {}
        if auto_harvest and snd_extra is not None:
            new_map = harvest_s2650_entries(
                snd_rom, extra_map, rom_ranges=ranges, initial_seeds=spec.sound_initial_seeds
            )
            if new_map:
                extra_map.update(new_map)
                save_extra_entries(snd_extra, extra_map)
                added_count += len(new_map)
                ehash = sha1_file(snd_extra) if snd_extra.exists() else ""
                stamp_val = f"s2650-snd-v1|{rhash}|{ehash}"
                print(
                    f"[HARVEST-SND] ({spec.id}) +{len(new_map)} static jump-table entry/entries -> '{snd_extra}'"
                )
        extra_addrs = sorted(extra_map.keys())
        res = analyze_s2650(
            snd_rom, rom_ranges=ranges, extra_entries=extra_addrs, initial_seeds=spec.sound_initial_seeds
        )
        fn_name = f"{spec.id}_sound_s2650_run"
        transpile_s2650(res, out_dir=out_dir, prefix="s2650_sound_gen", func_name=fn_name)
        write_s2650_report(res, out_dir / "sound_analysis_report.txt", title=f"{spec.title} (Sound S2650)")
        obj_dir.mkdir(parents=True, exist_ok=True)
        stamp.write_text(stamp_val + "\n", encoding="utf-8")
        pct = (100.0 * res.covered_bytes / res.total_rom_bytes) if res.total_rom_bytes else 0.0
        print(
            f"[GEN-SND] ({spec.id}) S2650 extra={len(extra_addrs)} | instrs={len(res.instructions)} | "
            f"blocks={len(res.blocks)} | cov={pct:.2f}% | ind={len(res.indirect_sites)} | illegal={len(res.illegal_sites)}"
        )
        return True, added_count

    if spec.sound_cpu != "z80":
        return False, 0
    if spec.sound_missing_file and snd_extra is not None:
        snd_missing = Path(spec.sound_missing_file)
        added_count, added_addrs = merge_missing_into_extra(
            snd_missing, snd_extra, len(snd_rom), clear_missing=True
        )
        if added_count > 0:
            print(
                f"[MERGE-SND] ({spec.id}) +{added_count} entry/entries from '{snd_missing}' -> '{snd_extra}': "
                + ", ".join(f"0x{a:04X}" for a in added_addrs)
            )
    gen_h = out_dir / "z80_sound_gen.h"
    gen_c = out_dir / "z80_sound_gen.c"
    stamp = obj_dir / "sound_extra_used.sha1"
    ehash = sha1_file(snd_extra) if (snd_extra and snd_extra.exists()) else ""
    stamp_val = f"z80-v3|{ehash}"

    need_gen = (
        not gen_h.exists()
        or not gen_c.exists()
        or not stamp.exists()
        or stamp.read_text(encoding="utf-8").strip() != stamp_val
    )
    if not need_gen:
        return False, added_count

    extra_map = {a: c for a, c in load_addr_file(snd_extra) if 0 <= a < len(snd_rom)} if (snd_extra and snd_extra.exists()) else {}
    if snd_extra:
        new_map = harvest_z80_entries(
            snd_rom,
            extra_map,
            noreturn_rst=spec.sound_noreturn_rst,
            initial_seeds=spec.sound_initial_seeds,
        )
        if new_map:
            extra_map.update(new_map)
            save_extra_entries(snd_extra, extra_map)
            ehash = sha1_file(snd_extra) if snd_extra.exists() else ""
            stamp_val = f"z80-v3|{ehash}"
            print(f"[HARVEST-SND] ({spec.id}) +{len(new_map)} static jump-table entry/entries -> '{snd_extra}'")
    extra_addrs = sorted(extra_map.keys())
    res = analyze(
        snd_rom,
        extra_entries=extra_addrs,
        noreturn_rst=spec.sound_noreturn_rst,
        initial_seeds=spec.sound_initial_seeds,
    )
    fn_name = f"{spec.id}_sound_z80_run"
    transpile(res, out_dir=out_dir, prefix="z80_sound_gen", func_name=fn_name)
    write_report(res, out_dir / "sound_analysis_report.txt", title=f"{spec.title} (Sound Z80)")
    obj_dir.mkdir(parents=True, exist_ok=True)
    stamp.write_text(stamp_val + "\n", encoding="utf-8")
    pct = (100.0 * res.covered_bytes / res.rom_size) if res.rom_size else 0.0
    print(
        f"[GEN-SND] ({spec.id}) extra={len(extra_addrs)} | instrs={len(res.instructions)} | "
        f"blocks={len(res.blocks)} | cov={pct:.2f}% | illegal={len(res.illegal_sites)}"
    )
    return True, added_count


def ensure_mcu_generated_c(
    spec: GameSpec,
    regions: Dict[str, bytes] | None,
    out_dir: Path,
    obj_dir: Path,
) -> Tuple[bool, int]:
    """Regenerate gen/<game>/m6803_mcu_gen.* if spec has a recompiled M6801/M6803/HD63701 MCU."""
    if spec.mcu_cpu not in ("hd63701", "m6801", "m6803") or not regions or "mcu" not in regions:
        return False, 0
    mcu_rom = regions["mcu"]
    rom_base = spec.mcu_rom_base
    mcu_img = bytearray(0x10000)
    mcu_img[rom_base : rom_base + len(mcu_rom)] = mcu_rom
    code_start = rom_base
    ext_seed: int | None = None
    if "voice" in regions and len(regions["voice"]) >= 0x10000:
        bank1 = regions["voice"][0x8000:0x10000]
        if bank1[0x7FFE] == 0xA6:
            mcu_img[0x4000:0xC000] = bank1
            code_start = 0x4000
            ext_seed = (bank1[0x7FFC] << 8) | bank1[0x7FFD]
    mcu_extra = Path(spec.mcu_extra_entries) if spec.mcu_extra_entries else None
    added_count = 0
    if spec.mcu_missing_file and mcu_extra is not None:
        mcu_missing = Path(spec.mcu_missing_file)
        added_count, added_addrs = merge_missing_into_extra_range(
            mcu_missing, mcu_extra, code_start, 0xFFF0, clear_missing=True
        )
        if added_count > 0:
            print(
                f"[MERGE-MCU] ({spec.id}) +{added_count} entry/entries from '{mcu_missing}' -> '{mcu_extra}': "
                + ", ".join(f"0x{a:04X}" for a in added_addrs)
            )

    gen_h = out_dir / "m6803_mcu_gen.h"
    gen_c = out_dir / "m6803_mcu_gen.c"
    stamp = obj_dir / "mcu_extra_used.sha1"
    ehash = sha1_file(mcu_extra) if (mcu_extra and mcu_extra.exists()) else ""
    is_hd63701 = spec.mcu_cpu == "hd63701"
    stamp_val = f"{spec.mcu_cpu}-v2|{ehash}"
    need_gen = (
        not gen_h.exists()
        or not gen_c.exists()
        or not stamp.exists()
        or stamp.read_text(encoding="utf-8").strip() != stamp_val
    )
    if not need_gen:
        return False, added_count

    extra_set = {
        a for a, _ in load_addr_file(mcu_extra) if code_start <= a < 0xFFF0
    } if (mcu_extra and mcu_extra.exists()) else set()
    if ext_seed is not None and code_start <= ext_seed < 0xFFF0:
        extra_set.add(ext_seed)
    extra_addrs = sorted(extra_set)
    res = analyze_m6803(
        bytes(mcu_img),
        code_start=code_start,
        code_end=0x10000,
        extra_entries=extra_addrs,
        hd63701=is_hd63701,
    )
    fn_name = f"{spec.id}_mcu_hd63701_run"
    transpile_m6803(res, out_dir=out_dir, prefix="m6803_mcu_gen", func_name=fn_name)
    label = "HD63701V0" if is_hd63701 else spec.mcu_cpu.upper()
    write_m6803_report(res, out_dir / "mcu_analysis_report.txt", title=f"{spec.title} (MCU {label})")
    obj_dir.mkdir(parents=True, exist_ok=True)
    stamp.write_text(stamp_val + "\n", encoding="utf-8")
    pct = (100.0 * res.covered_bytes / res.total_rom_bytes) if res.total_rom_bytes else 0.0
    print(
        f"[GEN-MCU] ({spec.id}) {label} extra={len(extra_addrs)} | instrs={len(res.instructions)} | "
        f"blocks={len(res.blocks)} | cov={pct:.2f}% | ind={len(res.indirect_sites)} | illegal={len(res.illegal_sites)}"
    )
    return True, added_count


def ensure_adpcm_generated_c(
    spec: GameSpec,
    regions: Dict[str, bytes] | None,
    out_dir: Path,
    obj_dir: Path,
) -> bool:
    """Regenerate gen/<game>/z80_adpcm_gen.* if spec has a recompiled ADPCM Z80 CPU."""
    if spec.adpcm_cpu != "z80" or not regions or "adpcmcpu" not in regions:
        return False
    adpcm_rom = regions["adpcmcpu"]
    gen_h = out_dir / "z80_adpcm_gen.h"
    gen_c = out_dir / "z80_adpcm_gen.c"
    stamp = obj_dir / "adpcm_used.sha1"
    rhash = hashlib.sha1(adpcm_rom).hexdigest()
    stamp_val = f"z80-v2|{rhash}"

    need_gen = (
        not gen_h.exists()
        or not gen_c.exists()
        or not stamp.exists()
        or stamp.read_text(encoding="utf-8").strip() != stamp_val
    )
    if not need_gen:
        return False

    res = analyze(
        adpcm_rom,
        extra_entries=[],
        noreturn_rst=frozenset(),
        initial_seeds=(0x0000, 0x0038),
    )
    fn_name = f"{spec.id}_adpcm_z80_run"
    transpile(res, out_dir=out_dir, prefix="z80_adpcm_gen", func_name=fn_name)
    write_report(res, out_dir / "adpcm_analysis_report.txt", title=f"{spec.title} (ADPCM Z80)")
    obj_dir.mkdir(parents=True, exist_ok=True)
    stamp.write_text(stamp_val + "\n", encoding="utf-8")
    pct = (100.0 * res.covered_bytes / res.rom_size) if res.rom_size else 0.0
    print(
        f"[GEN-ADPCM] ({spec.id}) instrs={len(res.instructions)} | "
        f"blocks={len(res.blocks)} | cov={pct:.2f}% | illegal={len(res.illegal_sites)}"
    )
    return True


def build_exe(
    spec: GameSpec,
    gcc: Path,
    main_rom: bytes,
    extra_path: Path,
    missing_path: Path,
    out_dir: Path,
    obj_dir: Path,
    exe_path: Path,
    gui: bool,
    main_opcodes: bytes | None = None,
    regions: Dict[str, bytes] | None = None,
    auto_harvest: bool = True,
    force_harvest: bool = False,
) -> Tuple[int, bool, int]:
    """Build `<game>.exe` incrementally. Returns (rebuilt_count, relinked, added_entries)."""
    _, added_count = ensure_generated_c(
        spec,
        main_rom,
        extra_path,
        missing_path,
        out_dir,
        obj_dir,
        main_opcodes=main_opcodes,
        auto_harvest=auto_harvest,
        force_harvest=force_harvest,
    )
    _, sub_added = ensure_sub_generated_c(
        spec,
        regions,
        out_dir,
        obj_dir,
        auto_harvest=auto_harvest,
        force_harvest=force_harvest,
    )
    added_count += sub_added
    _, snd_added = ensure_sound_generated_c(
        spec, regions, out_dir, obj_dir,
        auto_harvest=auto_harvest, force_harvest=force_harvest,
    )
    added_count += snd_added
    _, mcu_added = ensure_mcu_generated_c(spec, regions, out_dir, obj_dir)
    added_count += mcu_added
    ensure_adpcm_generated_c(spec, regions, out_dir, obj_dir)

    include_dirs = [Path(d) for d in spec.include_dirs] + [out_dir]
    headers: List[Path] = []
    for inc in include_dirs:
        if inc.is_dir():
            headers.extend(sorted(inc.glob("*.h")))

    cc_ver = subprocess.run([str(gcc), "--version"], capture_output=True, text=True).stdout.splitlines()
    ver_line = cc_ver[0].strip() if cc_ver else str(gcc)
    header_key = f"{ver_line}|{sha1_files(headers)}"

    key_path = obj_dir / "build_key.txt"
    if not key_path.exists() or key_path.read_text(encoding="utf-8").strip() != header_key:
        if obj_dir.exists():
            for old in obj_dir.glob("*.o*"):
                old.unlink()
        obj_dir.mkdir(parents=True, exist_ok=True)
        key_path.write_text(header_key + "\n", encoding="utf-8")

    def _collect_m6809_shards(prefix: str) -> List[Tuple[Path, List[str]]]:
        gen_units = list_m6809_gen_units(out_dir, prefix)
        active_obj_stems = {
            p.as_posix().replace("/", "_").replace(".c", "") for p in gen_units
        }
        if obj_dir.exists():
            for old in obj_dir.glob(f"*_{prefix}_s_*.o*"):
                stem = old.name[:-7] if old.name.endswith(".o.hash") else old.name[:-2]
                if stem not in active_obj_stems:
                    old.unlink()
        return [(p, ["-std=c11", "-O1", "-w"]) for p in gen_units]

    def _collect_z80_shards(prefix: str) -> List[Tuple[Path, List[str]]]:
        gen_units = list_z80_gen_units(out_dir, prefix)
        active_obj_stems = {
            p.as_posix().replace("/", "_").replace(".c", "") for p in gen_units
        }
        if obj_dir.exists():
            for old in obj_dir.glob(f"*_{prefix}_s_*.o*"):
                stem = old.name[:-7] if old.name.endswith(".o.hash") else old.name[:-2]
                if stem not in active_obj_stems:
                    old.unlink()
        return [(p, ["-std=c11", "-O1", "-w"]) for p in gen_units]

    if spec.cpu in ("m6809", "m6809_dual", "m6809_namcos1", "konami"):
        unit_defs: List[Tuple[Path, List[str]]] = _collect_m6809_shards("m6809_gen")
    elif spec.cpu == "m6502":
        unit_defs = [(out_dir / "m6502_gen.c", ["-std=c11", "-O1", "-w"])]
    elif spec.cpu == "s2650":
        unit_defs = [(out_dir / "s2650_gen.c", ["-std=c11", "-O1", "-w"])]
    else:
        unit_defs = _collect_z80_shards("z80_gen")
    added_cpurt = (spec.cpu == "z80")
    added_m6803rt = (spec.cpu == "m6809_namcos1")
    if spec.sub_cpu == "m6809":
        unit_defs.extend(_collect_m6809_shards("m6809_sub_gen"))
    elif spec.sub_cpu == "m6803":
        if not added_m6803rt:
            unit_defs.append((Path("common/m6803rt.c"), ["-std=c11", "-O2", "-Wall", "-Wextra"]))
            added_m6803rt = True
        unit_defs.append((out_dir / "m6803_sub_gen.c", ["-std=c11", "-O1", "-w"]))
    elif spec.sub_cpu == "z80":
        if not added_cpurt:
            unit_defs.append((Path("common/cpurt.c"), ["-std=c11", "-O2", "-Wall", "-Wextra"]))
            added_cpurt = True
        unit_defs.append((out_dir / "z80_sub_gen.c", ["-std=c11", "-O1", "-w"]))
    elif spec.sub_cpu == "s2650":
        unit_defs.append((out_dir / "s2650_sub_gen.c", ["-std=c11", "-O1", "-w"]))
    for src_s, flags in CPU_UNITS[spec.cpu]:
        unit_defs.append((Path(src_s), flags))
    if spec.sound_cpu == "z80":
        if not added_cpurt:
            unit_defs.append((Path("common/cpurt.c"), ["-std=c11", "-O2", "-Wall", "-Wextra"]))
            added_cpurt = True
        unit_defs.append((out_dir / "z80_sound_gen.c", ["-std=c11", "-O1", "-w"]))
    elif spec.sound_cpu == "m6809":
        if spec.cpu not in ("m6809", "m6809_dual", "m6809_namcos1", "konami"):
            unit_defs.append((Path("common/m6809rt.c"), ["-std=c11", "-O2", "-Wall", "-Wextra"]))
        unit_defs.extend(_collect_m6809_shards("m6809_sound_gen"))
    elif spec.sound_cpu == "m6803":
        if not added_m6803rt:
            unit_defs.append((Path("common/m6803rt.c"), ["-std=c11", "-O2", "-Wall", "-Wextra"]))
            added_m6803rt = True
        unit_defs.append((out_dir / "m6803_sound_gen.c", ["-std=c11", "-O1", "-w"]))
    elif spec.sound_cpu == "m6502":
        if spec.cpu != "m6502":
            unit_defs.append((Path("common/m6502rt.c"), ["-std=c11", "-O2", "-Wall", "-Wextra"]))
        unit_defs.append((out_dir / "m6502_sound_gen.c", ["-std=c11", "-O1", "-w"]))
    elif spec.sound_cpu == "s2650":
        unit_defs.append((out_dir / "s2650_sound_gen.c", ["-std=c11", "-O1", "-w"]))
    if spec.mcu_cpu in ("hd63701", "m6801", "m6803"):
        if not added_m6803rt:
            unit_defs.append((Path("common/m6803rt.c"), ["-std=c11", "-O2", "-Wall", "-Wextra"]))
            added_m6803rt = True
        unit_defs.append((out_dir / "m6803_mcu_gen.c", ["-std=c11", "-O1", "-w"]))
    if spec.adpcm_cpu == "z80":
        unit_defs.append((out_dir / "z80_adpcm_gen.c", ["-std=c11", "-O1", "-w"]))
    for src_s, flags in COMMON_UNITS:
        unit_defs.append((Path(src_s), flags))
    for src_s, flags in spec.c_units:
        unit_defs.append((Path(src_s), flags))

    units: List[Tuple[Path, Path, List[str]]] = []
    for src, flags in unit_defs:
        obj_name = src.as_posix().replace("/", "_").replace(".c", ".o")
        units.append((src, obj_dir / obj_name, flags))

    rebuilt_count = 0
    max_workers = max(2, (os.cpu_count() or 2) - 1)
    with concurrent.futures.ThreadPoolExecutor(max_workers=max_workers) as pool:
        futs = [
            pool.submit(compile_unit, gcc, src, obj, flags, include_dirs, header_key)
            for src, obj, flags in units
        ]
        for fut in concurrent.futures.as_completed(futs):
            name, rebuilt = fut.result()
            if rebuilt:
                rebuilt_count += 1
                print(f"[CC] {name}")

    relinked = False
    if rebuilt_count > 0 or not exe_path.exists():
        exe_path.parent.mkdir(parents=True, exist_ok=True)
        objs = [str(obj) for _, obj, _ in units]
        link_cmd = [str(gcc), *objs, "-o", str(exe_path), "-luser32", "-lgdi32", "-lwinmm", "-lm"]
        if gui:
            link_cmd.append("-mwindows")
        proc = subprocess.run(link_cmd, capture_output=True, text=True)
        if proc.returncode != 0:
            msg = (proc.stdout or "") + (proc.stderr or "")
            raise RuntimeError(f"Failed to link {exe_path} (exit {proc.returncode}):\n{msg}")
        if proc.stderr:
            print(proc.stderr, file=sys.stderr, end="")
        print(f"[LINK] {exe_path}")
        relinked = True

    return rebuilt_count, relinked, added_count


def choose_game_menu() -> GameSpec | None:
    """Display interactive game selector showing detected ROM status."""
    ROMS_ZIP_DIR.mkdir(exist_ok=True)
    print()
    print("========================================")
    print("   Arcade Static Recompiler (Z80 / 6809 / 6803 -> C)")
    print("========================================")
    for idx, spec in enumerate(GAME_ORDER, start=1):
        _, status = locate_rom_source(spec)
        print(f"  {idx}) {spec.title:<28s} [{status}]")
    print("  0) Exit")
    print()

    while True:
        try:
            choice = input("Select a game: ").strip()
        except (EOFError, KeyboardInterrupt):
            print()
            return None
        if choice == "0" or choice.lower() in ("q", "quit", "exit"):
            return None
        if choice.isdigit():
            n = int(choice)
            if 1 <= n <= len(GAME_ORDER):
                return GAME_ORDER[n - 1]
        if choice.lower() in GAMES:
            return GAMES[choice.lower()]
        print(f"Invalid selection '{choice}'. Enter 1-{len(GAME_ORDER)} or 0 to exit.")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Build (and optionally run) recompiled Z80 arcade games.")
    parser.add_argument("--game", choices=sorted(GAMES.keys()), default=None, help="Game ID to build/run (e.g. dkong, ckong)")
    parser.add_argument("--menu", action="store_true", help="Show interactive game selection menu")
    parser.add_argument("--rom-dir", default=None, help="Override ROM folder or .zip path")
    parser.add_argument("--rom-extract-dir", default=None, help="Override destination folder when extracting from .zip")
    parser.add_argument("--no-auto-toolchain", action="store_true", help="Do not download w64devkit automatically if gcc.exe is missing")
    parser.add_argument("--ensure-toolchain", action="store_true", help="Ensure w64devkit is installed in toolchain/ and exit")
    parser.add_argument("--extra", default=None, help="Override extra entries file path")
    parser.add_argument("--missing", default=None, help="Override missing jump targets log path")
    parser.add_argument("--state-file", default=None, help="Override save-state file for auto-resume")
    parser.add_argument("--out-dir", default=None, help="Override generated C output folder")
    parser.add_argument("--obj-dir", default=None, help="Override object cache folder")
    parser.add_argument("--exe", default=None, help="Override output executable path")
    parser.add_argument("--gui", action="store_true", help="Build with -mwindows (no console window)")
    parser.add_argument("--run", action="store_true", help="Launch game executable after building")
    parser.add_argument("--auto-relaunch", action="store_true", help="On missing jump (exit 2), rebuild and resume from the same frame")
    parser.add_argument("--scale", type=int, default=None, help="Override initial window scale (default: use game .cfg)")
    parser.add_argument("--harvest", action="store_true", help="Force-run static jump-table harvester even if cached")
    parser.add_argument("--no-harvest", action="store_true", help="Disable automatic static jump-table harvesting")
    parser.add_argument("--extra-args", nargs=argparse.REMAINDER, default=[], help="Extra arguments forwarded to game executable")
    args = parser.parse_args(argv)

    t0 = time.monotonic()
    gcc = find_gcc()
    if gcc is None:
        if args.no_auto_toolchain:
            print("[ERROR] gcc.exe (w64devkit) not found in toolchain/.", file=sys.stderr)
            return 1
        try:
            gcc = download_w64devkit(Path("toolchain"))
        except Exception as exc:
            print(f"[ERROR] Failed to install w64devkit automatically: {exc}", file=sys.stderr)
            return 1

    if args.ensure_toolchain:
        print(f"[OK] Toolchain ready: {gcc}")
        return 0

    if args.game:
        spec = get_game_spec(args.game)
    elif args.menu:
        spec = choose_game_menu()
        if spec is None:
            return 0
    else:
        spec = get_game_spec("dkong")

    extract_dir = Path(args.rom_extract_dir) if args.rom_extract_dir else Path(spec.rom_dir)
    try:
        runtime_rom_dir, regions = prepare_roms(spec, rom_override=args.rom_dir, extract_dir=extract_dir)
    except RomLoadError as exc:
        print(f"[ERROR] {exc}", file=sys.stderr)
        return 1

    main_rom = regions["maincpu"] if "maincpu" in regions else regions["mainrom"]
    main_opcodes = regions.get("maincpu_opcodes")
    extra_path = Path(args.extra) if args.extra else Path(spec.extra_entries)
    missing_path = Path(args.missing) if args.missing else Path(spec.missing_file)
    state_path = Path(args.state_file) if args.state_file else Path(spec.state_file)
    out_dir = Path(args.out_dir) if args.out_dir else Path("gen") / spec.id
    obj_dir = Path(args.obj_dir) if args.obj_dir else Path("obj") / spec.id
    exe_path = Path(args.exe) if args.exe else Path(spec.exe_name)

    rebuilt, relinked, _ = build_exe(
        spec, gcc, main_rom, extra_path, missing_path, out_dir, obj_dir, exe_path, gui=args.gui,
        main_opcodes=main_opcodes, regions=regions,
        auto_harvest=not args.no_harvest, force_harvest=args.harvest,
    )
    dt = time.monotonic() - t0
    if rebuilt == 0 and not relinked:
        print(f"[OK] {exe_path} up to date (SHA-1 cache, {dt:.2f} s)")
    else:
        print(f"[OK] {exe_path} ready ({rebuilt} unit(s) compiled, {dt:.2f} s)")

    if not args.run:
        return 0

    resume_pending: Path | None = None
    while True:
        cmd = [
            str(exe_path.resolve()),
            "--rom-dir", str(runtime_rom_dir),
            "--config", str(spec.effective_cfg_path),
            "--no-wizard",
            "--missing", str(missing_path),
            "--save-on-missing", str(state_path),
        ]
        if args.scale is not None:
            cmd.extend(["--scale", str(args.scale)])
        if resume_pending is not None and resume_pending.exists():
            cmd.extend(["--resume", str(resume_pending)])
        resume_pending = None

        if args.extra_args:
            cmd.extend(args.extra_args)

        rc = subprocess.run(cmd).returncode
        sub_missing_path = Path(spec.sub_missing_file) if spec.sub_missing_file else None
        snd_missing_path = Path(spec.sound_missing_file) if spec.sound_missing_file else None
        mcu_missing_path = Path(spec.mcu_missing_file) if spec.mcu_missing_file else None
        if rc == 2 and (
            missing_path.exists()
            or (sub_missing_path is not None and sub_missing_path.exists())
            or (snd_missing_path is not None and snd_missing_path.exists())
            or (mcu_missing_path is not None and mcu_missing_path.exists())
        ):
            print(f"[AUTO] ({spec.id}) Uncompiled jump target logged; rebuilding...")
            _, _, added_count = build_exe(
                spec, gcc, main_rom, extra_path, missing_path, out_dir, obj_dir, exe_path, gui=args.gui,
                main_opcodes=main_opcodes, regions=regions,
                auto_harvest=not args.no_harvest,
            )
            if added_count == 0:
                print(
                    f"[ERROR] Loop protection: {missing_path} added no new ROM addresses.",
                    file=sys.stderr,
                )
                return 1
            if args.auto_relaunch:
                if state_path.exists():
                    resume_pending = state_path
                continue
            return rc

        if state_path.exists():
            state_path.unlink()
        return rc


if __name__ == "__main__":
    raise SystemExit(main())
