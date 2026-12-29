"""Automated iterative jump-target discovery for multi-game Z80 recompilation.

Loops:
  faltantes_<game>.txt -> games/<game>/extra_entries.txt -> analyze() -> transpile()
  -> incremental gcc -> obj/<game>/test_boot.exe
until all reachable dynamic jump targets in the chosen scenario(s) are compiled
or --max-iters is reached.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path
from typing import List, Sequence, Tuple

_ROOT = Path(__file__).resolve().parent.parent
if str(_ROOT) not in sys.path:
    sys.path.insert(0, str(_ROOT))

from tools.build import (
    build_m6809_rom_image,
    build_m6809_rom_image_for,
    build_z80_rom_image,
    ensure_adpcm_generated_c,
    ensure_mcu_generated_c,
    ensure_sound_generated_c,
    ensure_sub_generated_c,
    prepare_roms,
)
from tools.analyze import analyze, load_addr_file, merge_missing_into_extra, save_extra_entries
from tools.games import GAMES, GameSpec, get_game_spec
from tools.harvest import (
    harvest_m6502_entries,
    harvest_m6809_entries,
    harvest_s2650_entries,
    harvest_z80_banked_entries,
    harvest_z80_entries,
)
from tools.m6809_dec import decode_m6809
from tools.konami_dec import decode_konami
from tools.m6809_analyze import (
    analyze_m6809,
    fmt_key,
    load_addr_file_24,
    merge_missing_into_extra_24,
    save_extra_entries_24,
)
from tools.m6809_transpile import list_m6809_gen_units, transpile_m6809, write_m6809_report
from tools.m6502_analyze import analyze_m6502, merge_missing_into_extra_range
from tools.m6502_transpile import transpile_m6502, write_m6502_report
from tools.s2650_analyze import analyze_s2650, merge_missing_into_extra_s2650
from tools.s2650_transpile import transpile_s2650, write_s2650_report
from tools.romload import RomLoadError
from tools.transpile import (
    list_z80_gen_units,
    transpile,
    transpile_z80_banked,
    write_report,
    write_z80_banked_report,
)
from tools.z80_banked_analyze import (
    analyze_z80_banked,
    fmt_key as fmt_z80_key,
    load_addr_file_24_z80,
    merge_missing_into_extra_24_z80,
    save_extra_entries_24_z80,
)


def find_gcc() -> Path | None:
    for p in (
        Path("toolchain/w64devkit/bin/gcc.exe"),
        Path("toolchain/bin/gcc.exe"),
        Path("w64devkit/bin/gcc.exe"),
    ):
        if p.exists():
            return p.resolve()
    which = shutil.which("gcc")
    return Path(which) if which else None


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


def build_test_boot(
    spec: GameSpec,
    gcc: Path,
    out_dir: Path,
    obj_dir: Path,
    exe_path: Path,
) -> None:
    include_dirs = [Path(d) for d in spec.include_dirs] + [out_dir]
    headers: List[Path] = []
    for inc in include_dirs:
        if inc.is_dir():
            headers.extend(sorted(inc.glob("*.h")))
    hkey = sha1_files(headers)

    key_file = obj_dir / "test_boot_key.txt"
    if not key_file.exists() or key_file.read_text(encoding="utf-8").strip() != hkey:
        if obj_dir.exists():
            for old in obj_dir.glob("tb_*.o*"):
                old.unlink()
        obj_dir.mkdir(parents=True, exist_ok=True)
        key_file.write_text(hkey + "\n", encoding="utf-8")

    def _collect_tb_m6809_shards(prefix: str) -> List[Tuple[Path, List[str]]]:
        gen_units = list_m6809_gen_units(out_dir, prefix)
        active_tb_stems = {
            "tb_" + p.as_posix().replace("/", "_").replace(".c", "") for p in gen_units
        }
        if obj_dir.exists():
            for old in obj_dir.glob(f"tb_*_{prefix}_s_*.o*"):
                stem = old.name[:-7] if old.name.endswith(".o.hash") else old.name[:-2]
                if stem not in active_tb_stems:
                    old.unlink()
        return [(p, ["-std=c11", "-O1", "-w"]) for p in gen_units]

    def _collect_tb_z80_shards(prefix: str) -> List[Tuple[Path, List[str]]]:
        gen_units = list_z80_gen_units(out_dir, prefix)
        active_tb_stems = {
            "tb_" + p.as_posix().replace("/", "_").replace(".c", "") for p in gen_units
        }
        if obj_dir.exists():
            for old in obj_dir.glob(f"tb_*_{prefix}_s_*.o*"):
                stem = old.name[:-7] if old.name.endswith(".o.hash") else old.name[:-2]
                if stem not in active_tb_stems:
                    old.unlink()
        return [(p, ["-std=c11", "-O1", "-w"]) for p in gen_units]

    if spec.cpu in ("m6809", "m6809_dual", "m6809_namcos1", "konami"):
        units: List[Tuple[Path, List[str]]] = _collect_tb_m6809_shards("m6809_gen")
        added_cpurt = False
        if spec.sub_cpu == "m6809":
            units.extend(_collect_tb_m6809_shards("m6809_sub_gen"))
        elif spec.sub_cpu == "m6803":
            units.append((Path("common/m6803rt.c"), ["-std=c11", "-O2", "-Wall", "-Wextra"]))
            units.append((out_dir / "m6803_sub_gen.c", ["-std=c11", "-O1", "-w"]))
        elif spec.sub_cpu == "z80":
            units.append((Path("common/cpurt.c"), ["-std=c11", "-O2", "-Wall", "-Wextra"]))
            added_cpurt = True
            units.append((out_dir / "z80_sub_gen.c", ["-std=c11", "-O1", "-w"]))
        if spec.cpu == "m6809_dual":
            units.extend([
                (Path("common/m6809rt.c"),    ["-std=c11", "-O2", "-Wall", "-Wextra"]),
                (Path("common/m68705.c"),     ["-std=c11", "-O2", "-Wall", "-Wextra"]),
                (Path("common/taito68705.c"), ["-std=c11", "-O2", "-Wall", "-Wextra"]),
            ])
        elif spec.cpu == "m6809_namcos1":
            units.extend([
                (Path("common/m6809rt.c"), ["-std=c11", "-O2", "-Wall", "-Wextra"]),
                (Path("common/m6803rt.c"), ["-std=c11", "-O2", "-Wall", "-Wextra"]),
            ])
        else:
            units.extend([
                (Path("common/m6809rt.c"),        ["-std=c11", "-O2", "-Wall", "-Wextra"]),
                (Path("common/cpu_host_m6809.c"), ["-std=c11", "-O2", "-Wall", "-Wextra"]),
            ])
        units.extend([
            (Path("common/config.c"),     ["-std=c11", "-O2", "-Wall", "-Wextra"]),
            (Path("common/test_boot.c"),  ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ])
        if spec.sound_cpu == "z80":
            if not added_cpurt:
                units.append((Path("common/cpurt.c"), ["-std=c11", "-O2", "-Wall", "-Wextra"]))
                added_cpurt = True
            units.append((out_dir / "z80_sound_gen.c", ["-std=c11", "-O1", "-w"]))
        elif spec.sound_cpu == "m6809":
            units.extend(_collect_tb_m6809_shards("m6809_sound_gen"))
        if spec.mcu_cpu == "hd63701":
            units.append((out_dir / "m6803_mcu_gen.c", ["-std=c11", "-O1", "-w"]))
    elif spec.cpu == "m6502":
        units = [
            (out_dir / "m6502_gen.c",       ["-std=c11", "-O1", "-w"]),
            (Path("common/m6502rt.c"),      ["-std=c11", "-O2", "-Wall", "-Wextra"]),
            (Path("common/cpu_host_m6502.c"), ["-std=c11", "-O2", "-Wall", "-Wextra"]),
            (Path("common/config.c"),       ["-std=c11", "-O2", "-Wall", "-Wextra"]),
            (Path("common/test_boot.c"),    ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ]
        if spec.sound_cpu == "m6502":
            units.append((out_dir / "m6502_sound_gen.c", ["-std=c11", "-O1", "-w"]))
        elif spec.sound_cpu == "m6809":
            units.append((Path("common/m6809rt.c"), ["-std=c11", "-O2", "-Wall", "-Wextra"]))
            units.extend(_collect_tb_m6809_shards("m6809_sound_gen"))
    elif spec.cpu == "s2650":
        units = [
            (out_dir / "s2650_gen.c",         ["-std=c11", "-O1", "-w"]),
            (Path("common/s2650rt.c"),        ["-std=c11", "-O2", "-Wall", "-Wextra"]),
            (Path("common/cpu_host_s2650.c"), ["-std=c11", "-O2", "-Wall", "-Wextra"]),
            (Path("common/config.c"),         ["-std=c11", "-O2", "-Wall", "-Wextra"]),
            (Path("common/test_boot.c"),      ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ]
        if spec.sub_cpu == "s2650":
            units.append((out_dir / "s2650_sub_gen.c", ["-std=c11", "-O1", "-w"]))
        if spec.sound_cpu == "s2650":
            units.append((out_dir / "s2650_sound_gen.c", ["-std=c11", "-O1", "-w"]))
        elif spec.sound_cpu == "z80":
            units.append((Path("common/cpurt.c"), ["-std=c11", "-O2", "-Wall", "-Wextra"]))
            units.append((out_dir / "z80_sound_gen.c", ["-std=c11", "-O1", "-w"]))
    else:
        units = _collect_tb_z80_shards("z80_gen")
        units.extend([
            (Path("common/cpurt.c"),      ["-std=c11", "-O2", "-Wall", "-Wextra"]),
            (Path("common/cpu_host_z80.c"), ["-std=c11", "-O2", "-Wall", "-Wextra"]),
            (Path("common/config.c"),     ["-std=c11", "-O2", "-Wall", "-Wextra"]),
            (Path("common/test_boot.c"),  ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ])
        if spec.sub_cpu == "z80":
            units.append((out_dir / "z80_sub_gen.c", ["-std=c11", "-O1", "-w"]))
        if spec.sound_cpu == "z80":
            units.append((out_dir / "z80_sound_gen.c", ["-std=c11", "-O1", "-w"]))
        elif spec.sound_cpu == "m6803":
            units.append((Path("common/m6803rt.c"), ["-std=c11", "-O2", "-Wall", "-Wextra"]))
            units.append((out_dir / "m6803_sound_gen.c", ["-std=c11", "-O1", "-w"]))
    if spec.adpcm_cpu == "z80":
        units.append((out_dir / "z80_adpcm_gen.c", ["-std=c11", "-O1", "-w"]))
    for src_s, flags in spec.c_units:
        units.append((Path(src_s), flags))

    def _compile_tb(src: Path, obj: Path, flags: List[str]) -> bool:
        stamp = obj.with_suffix(".o.hash")
        dig = f"{hkey}|{' '.join(flags)}|{sha1_file(src)}"
        if obj.exists() and stamp.exists() and stamp.read_text(encoding="utf-8").strip() == dig:
            return False
        cmd = [str(gcc), *flags]
        for inc in include_dirs:
            cmd.extend(["-I", str(inc)])
        cmd.extend(["-c", str(src), "-o", str(obj)])
        proc = subprocess.run(cmd, capture_output=True, text=True)
        if proc.returncode != 0:
            raise RuntimeError(f"Compile failed for {src}:\n{proc.stdout}{proc.stderr}")
        stamp.write_text(dig + "\n", encoding="utf-8")
        return True

    objs: List[Path] = []
    tasks: List[Tuple[Path, Path, List[str]]] = []
    for src, flags in units:
        obj_name = "tb_" + src.as_posix().replace("/", "_").replace(".c", ".o")
        obj = obj_dir / obj_name
        objs.append(obj)
        tasks.append((src, obj, flags))

    rebuilt = 0
    max_workers = max(2, (os.cpu_count() or 2) - 1)
    with concurrent.futures.ThreadPoolExecutor(max_workers=max_workers) as pool:
        for did_rebuild in pool.map(lambda t: _compile_tb(*t), tasks):
            if did_rebuild:
                rebuilt += 1

    if rebuilt > 0 or not exe_path.exists():
        cmd = [str(gcc), *[str(o) for o in objs], "-o", str(exe_path), "-luser32", "-lgdi32", "-lwinmm", "-lm"]
        proc = subprocess.run(cmd, capture_output=True, text=True)
        if proc.returncode != 0:
            raise RuntimeError(f"Link failed for {exe_path}:\n{proc.stdout}{proc.stderr}")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Automated Z80 jump-target discovery.")
    parser.add_argument("--game", choices=sorted(GAMES.keys()), default="dkong", help="Game ID (default: dkong)")
    parser.add_argument("--rom-dir", default=None, help="Override ROM folder or .zip")
    parser.add_argument("--scenario", choices=["attract", "play", "both"], default="both")
    parser.add_argument("--frames", type=int, default=600, help="Frames per scenario (default: 600)")
    parser.add_argument("--max-iters", type=int, default=30, help="Max discovery iterations (default: 30)")
    parser.add_argument("--no-harvest", action="store_true", help="Disable automatic static jump-table harvesting")
    parser.add_argument("--dump-ppm", default="", help="Optional PPM screenshot path after passing")
    args = parser.parse_args(argv)

    spec = get_game_spec(args.game)
    gcc = find_gcc()
    if gcc is None:
        print("[ERROR] gcc.exe not found in toolchain/ or w64devkit/.", file=sys.stderr)
        return 1

    try:
        runtime_rom_dir, regions = prepare_roms(spec, rom_override=args.rom_dir)
    except RomLoadError as exc:
        print(f"[ERROR] {exc}", file=sys.stderr)
        return 1

    main_rom = regions["maincpu"] if "maincpu" in regions else regions["mainrom"]
    main_opcodes = regions.get("maincpu_opcodes")
    extra_path = Path(spec.extra_entries)
    missing_path = Path(spec.missing_file)
    out_dir = Path("gen") / spec.id
    obj_dir = Path("obj") / spec.id
    exe_path = obj_dir / "test_boot.exe"
    scenarios = ["attract", "play"] if args.scenario == "both" else [args.scenario]

    t0 = time.monotonic()
    ensure_sub_generated_c(spec, regions, out_dir, obj_dir)
    ensure_sound_generated_c(spec, regions, out_dir, obj_dir)
    ensure_mcu_generated_c(spec, regions, out_dir, obj_dir)
    ensure_adpcm_generated_c(spec, regions, out_dir, obj_dir)
    rom_img_6809 = build_m6809_rom_image(spec, main_rom) if spec.cpu in ("m6809", "m6809_dual", "m6809_namcos1", "konami") else None
    rom_img_z80 = build_z80_rom_image(spec, main_rom) if (spec.cpu == "z80" and spec.bank_layout) else None
    for it in range(1, args.max_iters + 1):
        if spec.cpu in ("m6809", "m6809_dual", "m6809_namcos1", "konami"):
            assert rom_img_6809 is not None
            _dec = decode_konami if spec.cpu == "konami" else decode_m6809
            added, addrs = merge_missing_into_extra_24(missing_path, extra_path, rom_img_6809, clear_missing=True)
            if added > 0:
                print(f"[ITER {it:2d}] Merged +{added}: " + ", ".join(fmt_key(a) for a in addrs))

            extra_map = {a: c for a, c in load_addr_file_24(extra_path) if rom_img_6809.is_rom_key(a)}
            if not args.no_harvest and (it == 1 or added > 0):
                new_map = harvest_m6809_entries(
                    rom_img_6809,
                    extra_map,
                    bank_write_addr=spec.bank_write_addr,
                    bank_shift=spec.bank_shift,
                    bank_mask=spec.bank_mask,
                    decoder=_dec,
                )
                if new_map:
                    extra_map.update(new_map)
                    save_extra_entries_24(extra_path, extra_map)
                    print(f"[ITER {it:2d}] Harvested +{len(new_map)} static jump-table entries")
            extra_addrs = sorted(extra_map.keys())
            res = analyze_m6809(
                rom_img_6809,
                extra_entries=extra_addrs,
                bank_write_addr=spec.bank_write_addr,
                bank_shift=spec.bank_shift,
                bank_mask=spec.bank_mask,
                decoder=_dec,
            )
            transpile_m6809(res, out_dir=out_dir, prefix="m6809_gen", func_name="game_m6809_run")
            write_m6809_report(res, out_dir / "analysis_report.txt", title=spec.title)
            (obj_dir).mkdir(parents=True, exist_ok=True)
            (obj_dir / "extra_used.sha1").write_text(f"sharded-v1|{sha1_file(extra_path)}\n", encoding="utf-8")

            if spec.sub_cpu == "m6809":
                ensure_sub_generated_c(
                    spec, regions, out_dir, obj_dir,
                    auto_harvest=not args.no_harvest, force_harvest=False,
                )
            ensure_sound_generated_c(spec, regions, out_dir, obj_dir)
            ensure_mcu_generated_c(spec, regions, out_dir, obj_dir)

            build_test_boot(spec, gcc, out_dir, obj_dir, exe_path)

            pct = (100.0 * res.covered_bytes / res.total_rom_bytes) if res.total_rom_bytes else 0.0
            print(f"[ITER {it:2d}] extra={len(extra_addrs)} | instrs={len(res.instructions)} | blocks={len(res.blocks)} | cov={pct:.2f}% | ileg={len(res.illegal_sites)}")
        elif spec.cpu == "m6502":
            rom_base = spec.rom_base
            rom_end = min(0x10000, rom_base + len(main_rom))
            added, addrs = merge_missing_into_extra_range(missing_path, extra_path, rom_base, rom_end, clear_missing=True)
            if added > 0:
                print(f"[ITER {it:2d}] Merged +{added}: " + ", ".join(f"0x{a:04X}" for a in addrs))
            extra_map_65 = {a: c for a, c in load_addr_file(extra_path) if rom_base <= a < rom_end} if extra_path.exists() else {}
            op_tag_65 = hashlib.sha1(main_opcodes).hexdigest()[:12] if main_opcodes is not None else "plain"
            if not args.no_harvest and (it == 1 or added > 0):
                new_map_65 = harvest_m6502_entries(
                    main_rom,
                    extra_map_65,
                    rom_base=rom_base,
                    noreturn_calls=spec.noreturn_calls,
                    opcodes=main_opcodes,
                )
                if new_map_65:
                    extra_map_65.update(new_map_65)
                    save_extra_entries(extra_path, extra_map_65)
                    print(f"[ITER {it:2d}] Harvested +{len(new_map_65)} static jump-table entries")
            extra_addrs = sorted(extra_map_65.keys())
            res_65 = analyze_m6502(
                main_rom,
                rom_base=rom_base,
                extra_entries=extra_addrs,
                noreturn_calls=spec.noreturn_calls,
                opcodes=main_opcodes,
            )
            transpile_m6502(res_65, out_dir=out_dir, prefix="m6502_gen", func_name="game_m6502_run")
            write_m6502_report(res_65, out_dir / "analysis_report.txt", title=spec.title)
            obj_dir.mkdir(parents=True, exist_ok=True)
            (obj_dir / "extra_used.sha1").write_text(f"m6502-v3|{op_tag_65}|{sha1_file(extra_path)}\n", encoding="utf-8")

            if spec.sound_cpu in ("m6502", "m6809"):
                ensure_sound_generated_c(spec, regions, out_dir, obj_dir, auto_harvest=not args.no_harvest)

            build_test_boot(spec, gcc, out_dir, obj_dir, exe_path)

            pct = (100.0 * res_65.covered_bytes / res_65.total_rom_bytes) if res_65.total_rom_bytes else 0.0
            print(f"[ITER {it:2d}] extra={len(extra_addrs)} | instrs={len(res_65.instructions)} | blocks={len(res_65.blocks)} | cov={pct:.2f}% | ind={len(res_65.indirect_sites)} | ileg={len(res_65.illegal_sites)}")
        elif spec.cpu == "s2650":
            ranges = spec.rom_ranges or ((0x0000, min(len(main_rom), 0x8000)),)
            added, addrs = merge_missing_into_extra_s2650(missing_path, extra_path, ranges, clear_missing=True)
            if added > 0:
                print(f"[ITER {it:2d}] Merged +{added}: " + ", ".join(f"0x{a:04X}" for a in addrs))
            extra_map_s = {
                a: c for a, c in load_addr_file(extra_path)
                if any(lo <= a < hi for lo, hi in ranges)
            } if extra_path.exists() else {}
            if not args.no_harvest and (it == 1 or added > 0):
                new_map_s = harvest_s2650_entries(
                    main_rom, extra_map_s, rom_ranges=ranges, initial_seeds=spec.initial_seeds
                )
                if new_map_s:
                    extra_map_s.update(new_map_s)
                    save_extra_entries(extra_path, extra_map_s)
                    print(f"[ITER {it:2d}] Harvested +{len(new_map_s)} static jump-table entries")
            extra_addrs = sorted(extra_map_s.keys())
            res_s = analyze_s2650(
                main_rom, rom_ranges=ranges, extra_entries=extra_addrs, initial_seeds=spec.initial_seeds
            )
            transpile_s2650(res_s, out_dir=out_dir, prefix="s2650_gen", func_name="game_s2650_run")
            write_s2650_report(res_s, out_dir / "analysis_report.txt", title=spec.title)
            obj_dir.mkdir(parents=True, exist_ok=True)
            (obj_dir / "extra_used.sha1").write_text(f"s2650-v1|{sha1_file(extra_path)}\n", encoding="utf-8")

            if spec.sub_cpu == "s2650":
                ensure_sub_generated_c(spec, regions, out_dir, obj_dir, auto_harvest=not args.no_harvest)
            if spec.sound_cpu in ("s2650", "z80"):
                ensure_sound_generated_c(spec, regions, out_dir, obj_dir, auto_harvest=not args.no_harvest)

            build_test_boot(spec, gcc, out_dir, obj_dir, exe_path)

            pct = (100.0 * res_s.covered_bytes / res_s.total_rom_bytes) if res_s.total_rom_bytes else 0.0
            print(f"[ITER {it:2d}] extra={len(extra_addrs)} | instrs={len(res_s.instructions)} | blocks={len(res_s.blocks)} | cov={pct:.2f}% | ind={len(res_s.indirect_sites)} | ileg={len(res_s.illegal_sites)}")
        elif spec.cpu == "z80" and spec.bank_layout:
            assert rom_img_z80 is not None
            added, addrs = merge_missing_into_extra_24_z80(missing_path, extra_path, rom_img_z80, clear_missing=True)
            if added > 0:
                print(f"[ITER {it:2d}] Merged +{added}: " + ", ".join(fmt_z80_key(a) for a in addrs))

            extra_map_zb = {a: c for a, c in load_addr_file_24_z80(extra_path) if rom_img_z80.is_rom_key(a)}
            if not args.no_harvest and (it == 1 or added > 0):
                new_map_zb = harvest_z80_banked_entries(
                    rom_img_z80,
                    extra_map_zb,
                    noreturn_rst=spec.noreturn_rst,
                    initial_seeds=spec.initial_seeds,
                    bank_write_port=spec.bank_write_port,
                    bank_write_addr=spec.bank_write_addr,
                    bank_shift=spec.bank_shift,
                    bank_mask=spec.bank_mask,
                    noreturn_calls=spec.noreturn_calls,
                )
                if new_map_zb:
                    extra_map_zb.update(new_map_zb)
                    save_extra_entries_24_z80(extra_path, extra_map_zb)
                    print(f"[ITER {it:2d}] Harvested +{len(new_map_zb)} static jump-table entries")
            extra_addrs = sorted(extra_map_zb.keys())
            res_zb = analyze_z80_banked(
                rom_img_z80,
                extra_entries=extra_addrs,
                noreturn_rst=spec.noreturn_rst,
                initial_seeds=spec.initial_seeds,
                bank_write_port=spec.bank_write_port,
                bank_write_addr=spec.bank_write_addr,
                bank_shift=spec.bank_shift,
                bank_mask=spec.bank_mask,
                noreturn_calls=spec.noreturn_calls,
            )
            transpile_z80_banked(res_zb, out_dir=out_dir, prefix="z80_gen", func_name="game_z80_run")
            write_z80_banked_report(res_zb, out_dir / "analysis_report.txt", title=spec.title)
            (obj_dir).mkdir(parents=True, exist_ok=True)
            (obj_dir / "extra_used.sha1").write_text(f"z80-sharded-v2|{sha1_file(extra_path)}\n", encoding="utf-8")

            build_test_boot(spec, gcc, out_dir, obj_dir, exe_path)

            pct = (100.0 * res_zb.covered_bytes / res_zb.total_rom_bytes) if res_zb.total_rom_bytes else 0.0
            print(f"[ITER {it:2d}] extra={len(extra_addrs)} | instrs={len(res_zb.instructions)} | blocks={len(res_zb.blocks)} | cov={pct:.2f}% | ileg={len(res_zb.illegal_sites)}")
        else:
            added, addrs = merge_missing_into_extra(missing_path, extra_path, rom_size=len(main_rom), clear_missing=True)
            if added > 0:
                print(f"[ITER {it:2d}] Merged +{added}: " + ", ".join(f"0x{a:04X}" for a in addrs))

            def _in_flat_rom(addr: int) -> bool:
                if spec.rom_ranges is not None:
                    return any(lo <= addr < hi for lo, hi in spec.rom_ranges)
                return 0 <= addr < len(main_rom)

            extra_map_z = {a: c for a, c in load_addr_file(extra_path) if _in_flat_rom(a)}
            if not args.no_harvest and (it == 1 or added > 0):
                new_map_z = harvest_z80_entries(
                    main_rom,
                    extra_map_z,
                    noreturn_rst=spec.noreturn_rst,
                    opcodes=main_opcodes,
                    initial_seeds=spec.initial_seeds,
                    rom_ranges=spec.rom_ranges,
                    noreturn_calls=spec.noreturn_calls,
                    rst_skip_bytes=dict(spec.rst_skip_bytes),
                )
                if new_map_z:
                    extra_map_z.update(new_map_z)
                    save_extra_entries(extra_path, extra_map_z)
                    print(f"[ITER {it:2d}] Harvested +{len(new_map_z)} static jump-table entries")
            extra_addrs = sorted(extra_map_z.keys())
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
            (obj_dir).mkdir(parents=True, exist_ok=True)
            (obj_dir / "extra_used.sha1").write_text(f"z80-flat-sharded-v2|{sha1_file(extra_path)}\n", encoding="utf-8")

            build_test_boot(spec, gcc, out_dir, obj_dir, exe_path)

            denom = sum(hi - lo for lo, hi in spec.rom_ranges) if spec.rom_ranges else res.rom_size
            pct = (100.0 * res.covered_bytes / denom) if denom else 0.0
            print(f"[ITER {it:2d}] extra={len(extra_addrs)} | instrs={len(res.instructions)} | blocks={len(res.blocks)} | cov={pct:.2f}% | ileg={len(res.illegal_sites)}")

        hit_missing = False
        for sc in scenarios:
            dump = args.dump_ppm if (sc == scenarios[-1] and args.dump_ppm) else ""
            cmd = [str(exe_path), str(args.frames), str(runtime_rom_dir), str(missing_path), sc]
            if dump:
                cmd.append(dump)
            proc = subprocess.run(cmd, capture_output=True, text=True)
            out_line = (proc.stdout or "").strip()
            if out_line:
                print("  " + out_line)
            if proc.returncode == 2:
                hit_missing = True
                break
            if proc.returncode != 0:
                print(proc.stderr, file=sys.stderr)
                return proc.returncode

        if not hit_missing:
            dt = time.monotonic() - t0
            print(f"[DONE] ({spec.id}) All scenarios passed in {it} iteration(s) ({dt:.2f} s).")
            return 0

    print(f"[ERROR] Reached --max-iters={args.max_iters} with missing jumps remaining.", file=sys.stderr)
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
