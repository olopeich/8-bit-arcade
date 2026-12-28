# 8-bit Arcade Recomp / Decomp

A **Bring-Your-Own-ROM (BYOR)** static recompiler for classic **8-bit arcade CPUs** (currently **Zilog Z80**, **Motorola MC6809**, **Konami 052001**, **Motorola M6803 / Hitachi HD63701**, **MOS 6502 / Ricoh RP2A03**, and **Signetics 2650**, plus auxiliary MCUs such as Intel 8035 and Motorola MC68705P5, designed to support additional 8-bit arcade CPUs) targeting native **Windows x64**.

A shared CPU-agnostic runtime and isolated per-game hardware drivers currently support **35** games (with **30** more pending):

### Supported Games (35)

| Game | ROM Set | Hardware |
| --- | --- | --- |
| **Bagman** | `bagman.zip` | Valadon Automation 1982, Z80 @ 3.072 MHz, AY-3-8910 PSG + TI TMS5110A LPC speech, `224×256` `ROT270`, **60.61 Hz**, 15 files |
| **Black Tiger** | `blktiger.zip` | US, Capcom 1987, banked Z80 main + Z80 sound + Intel D8751H protection MCU table, dual YM2203 OPN, `256×224` `ROT0`, **59.64 Hz**, 20 files |
| **Bomb Jack** | `bombjack.zip` | Tehkan 1984, Z80 @ 4.0 MHz + Z80 @ 3.0 MHz sound, triple AY-3-8910 PSG, `224×256` `ROT90`, **59.19 Hz**, 16 files |
| **Choplifter (unprotected)** | `chplftb.zip` | Sega System 2 (`sys2row`) 1985, banked Z80 @ 4.0 MHz + Z80 sound @ 4.0 MHz, 8255 PPI, 16 KB banked VRAM with rowscroll, dual TI SN76489A PSG, hardware sprite/mixer collisions, `256×224` `ROT0`, **60.10 Hz**, 15 files |
| **Commando** | `commando.zip` | World, Capcom 85605, 1985, Z80A main + Z80A sound, dual YM2203 OPN, `224×256` `ROT270`, **59.64 Hz**, 22 files |
| **Contra** | `contra.zip` | US / Asia set 1, Konami GX633 1987, banked HD6309E/MC6809 main + MC6809 sound, dual K007121 video, K007452 math, stereo YM2151 OPM, `224×280` `ROT90`, **59.19 Hz**, 11 files |
| **Crazy Climber** | `cclimber.zip` | US set 1, Nichibutsu 1980, opcode-encrypted Z80 @ 3.07 MHz, twin-stick controls, AY-3-8910 PSG + 4-bit R-2R DAC PCM voices, `256×224` `ROT0`, **60.00 Hz**, 16 files |
| **Crazy Kong** | `ckong.zip` | Kyoei / Falcon, Nichibutsu *Crazy Climber* hardware, Z80 + AY-3-8910, **60.00 Hz**, 16 files |
| **Crazy Kong Part II** | `ckongpt2.zip` | Falcon, Nichibutsu *Crazy Climber* hardware, improved colors & extra attract screen, **60.00 Hz**, 17 files |
| **Crime Fighters** | `crimfght.zip` | World 2 players, Konami GX821 1989, banked Konami 052001 @ 3.0 MHz + Z80 @ 3.58 MHz sound, K052109 tilemaps + K051960/K051937 sprites, YM2151 OPM + K007232 dual-channel PCM, `320×224` `ROT0`, **59.17 Hz**, 11 files |
| **Do! Run Run** | `dorunrun.zip` | Universal 1984, dual Z80 @ 4.0 MHz, 4× SN76489A PSG, `240×192` `ROT0`, **59.66 Hz**, 12 files |
| **Donkey Kong** | `dkong.zip` | US set 1, Nintendo TKG-04 hardware, Z80 + I8035, **60.61 Hz**, 15 files |
| **Donkey Kong Jr.** | `dkongjr.zip` | US set F-2, Nintendo TKG-04 hardware, 24 KB interleaved ROM, 512 tiles, **60.61 Hz**, 12 files |
| **Double Dragon** | `ddragon.zip` | World set 1, Technos Japan 1987, banked HD6309E/MC6809 main + recompiled HD63701Y0 sub-CPU + MC6809 sound, YM2151 OPM + dual OKI MSM5205 ADPCM, `256×240` `ROT0`, **57.44 Hz**, 23 files |
| **Double Dragon II: The Revenge** | `ddragon2.zip` | World, Technos Japan 1988, banked HD6309E/MC6809 main + recompiled Z80 sub-CPU + Z80 sound, YM2151 OPM + OKI MSM6295 4-channel ADPCM, `256×240` `ROT0`, **57.44 Hz**, 19 files |
| **Ghosts'n Goblins** | `gng.zip` | World? set 2, Capcom MC6809 main + Z80 sound, 5 ROM banks, dual YM2203 OPN, `256×224`, **59.64 Hz**, 17 files |
| **Green Beret** | `gberet.zip` | Konami GX577, 1985, Z80 @ 3.072 MHz, K005849 video/IRQ controller, SN76489A PSG, `256×224`, **60.61 Hz**, 11 files |
| **Hunchback (set 1, CVS)** | `hunchbak.zip` | Century Electronics 1983 (CVS hardware), triple Signetics 2650 (1.79/0.89/0.89 MHz), 3× Signetics 2636 PVI, 8-bit & 4-bit R-2R DAC + discrete + TI TMS5100 LPC speech, `240×248` `ROT90`, **50.00 Hz**, 13 files |
| **Iron Horse** | `ironhors.zip` | Konami GX560, 1986, MC6809E @ 1.536 MHz + Z80 sound, YM2203 OPN + discrete RC filters, `240×224` `ROT0`, **60.61 Hz**, 12 files |
| **Kung-Fu Master** | `kungfum.zip` | World, Irem M62 1984, Z80 main + recompiled M6803 sound, dual AY-3-8910 + dual OKI MSM5205 ADPCM, `256×256` `ROT0`, **56.34 Hz**, 28 files |
| **Mario Bros.** | `mario.zip` | US rev G, Nintendo TMA1 1983, Z80 @ 4.0 MHz + Z80-DMA, M58715/I8039 sound MCU + 3 discrete analog circuits, `256×224` `ROT0`, **59.19 Hz**, 15 files |
| **Mikie** | `mikie.zip` | World, Konami GX469 1984, MC6809E @ 1.536 MHz + Z80 sound, dual TI SN76489A PSG, `224×256` `ROT270`, **60.59 Hz**, 14 files |
| **My Hero (US, not encrypted)** | `myhero.zip` | Coreland / Sega System 1 1985, unencrypted Z80 @ 4.0 MHz + Z80 sound @ 4.0 MHz, dual TI SN76489A PSG, hardware sprite/mixer collisions, `256×224` `ROT0`, **60.10 Hz**, 15 files |
| **Pengo** | `pengo.zip` | Japan, Sega `315-5010` encrypted Z80, rev C, *Popcorn* soundtrack, `224×288` `ROT90`, **60.61 Hz**, 14 files |
| **Phoenix** | `phoenix.zip` | Amstar 1980, Intel 8085A/8080 @ 2.75 MHz, dual-tilemap video, Matsushita MN6221AA melody IC + discrete noise/tone oscillators, `208×256` `ROT90`, **61.04 Hz**, 14 files |
| **Pitfall II (not encrypted)** | `pitfallu.zip` | Sega System 1 1985, unencrypted Z80 @ 4.0 MHz + Z80 sound @ 4.0 MHz, dual TI SN76489A PSG, hardware sprite/mixer collisions, `256×224` `ROT0`, **60.10 Hz**, 13 files |
| **Psychic 5** | `psychic5.zip` | Japan, Jaleco / NMK 1987, Z80 main + Z80 sound, dual YM2203 OPN, 768-color Jaleco blend, `16×16`/`32×32` sprites, `224×256` `ROT270`, **54.00 Hz**, 10 files |
| **Rally-X** | `rallyx.zip` | Namco 1980, Z80 @ 3.072 MHz, Namco 3-voice WSG + discrete `BANG` explosion circuit, `288×224` `ROT0`, **60.61 Hz**, 10 files |
| **Shoot Out** | `shootout.zip` | US, Data East USA 1985 (`DE-0219`), banked DECO 222 (opcode-encrypted MOS 6502) @ 2.00 MHz + MOS 6502 sound @ 1.50 MHz, YM2203 OPN, `256×240` `ROT180`, **59.64 Hz**, 14 files |
| **Splatterhouse** | `splatter.zip` | World SH3, Namco System 1 1988, triple MC6809E @ 1.54 MHz + HD63701V0 MCU, CUS117 MMU, CUS116/CUS123/CUS39 video, YM2151 OPM + Namco CUS30 stereo PSG + dual 8-bit DAC (3.3 kHz LPF), `288×224` `ROT180`, **60.61 Hz**, 30 files |
| **Tetris (set 1)** | `atetris.zip` | Atari Games 1988, MOS 6502 @ 1.79 MHz + Atari Slapstic (`137412-101`), dual Atari POKEY, `336×240` `ROT0`, **59.92 Hz**, 2 files |
| **Trojan** | `trojan.zip` | US set 1, Capcom 1986, banked Z80 main + Z80 sound + Z80 ADPCM, dual YM2203 OPN + OKI MSM5205 ADPCM, `256×240` `ROT0`, **55.41 Hz**, 27 files |
| **Vs. Super Mario Bros.** | `suprmrio.zip` | Nintendo VS. UniSystem 1986, Ricoh RP2A03/MOS 6502 @ 1.79 MHz, RP2C04-0004 PPU with Sprite 0 Hit & 4-screen VRAM, 5-channel RP2A03 APU, `256×240` `ROT0`, **60.10 Hz**, 6 files |
| **Wonder Boy** | `wboy.zip` | set 1, Escape / Sega System 1 1986, `315-5177` encrypted Z80 @ 4.0 MHz + Z80 sound @ 4.0 MHz, dual TI SN76489A PSG, hardware sprite/mixer collisions, `256×224` `ROT0`, **60.10 Hz**, 15 files |
| **Xain'd Sleena** | `xsleena.zip` | World, Technos Japan 1986, dual MC6809E main/sub + MC6809 sound + MC68705P5S MCU, dual YM2203 OPN, `256×240`, **57.44 Hz**, 30 files |

### Pending Games (30)

Grouped by hardware reuse against the current drivers and runtime (**6** direct reuse/trivial, **7** easy, **13** moderate, **4** hard / new 8-bit CPU architecture):

#### Tier 1 — Direct Board Reuse / Trivial (6)

| Game | ROM Set | Hardware | Reuse / Missing |
| --- | --- | --- | --- |
| **Lode Runner** | `ldrun.zip` | Irem M62 1984, Z80 @ 4.00 MHz + M6803 @ 3.58 MHz sound, dual AY-3-8910A PSG + dual OKI MSM5205 ADPCM, `384×256` `ROT0`, **55.02 Hz** | Reuses `kungfum` (Irem M62); ROM decryption & minor video variant |
| **Spelunker** | `spelunkr.zip` | Irem M62 1985, Z80 @ 4.00 MHz + M6803 @ 3.58 MHz sound, dual AY-3-8910A PSG + dual OKI MSM5205 ADPCM, `384×256` `ROT0`, **55.02 Hz** | Reuses `kungfum` (Irem M62); ROM decryption & minor video variant |
| **Pac-Man** | `pacman.zip` | Namco / Midway 1980, Z80 @ 3.07 MHz, Namco 3-voice WSG, `288×224` `ROT90`, **60.61 Hz** | Reuses `pengo` (unencrypted Z80) + `rallyx` 3-voice WSG |
| **Shao-lin's Road** | `shaolins.zip` | Konami 1985, MC6809E @ 1.54 MHz, dual SN76489A PSG, `256×224` `ROT90`, **60.61 Hz** | Reuses `mikie` (MC6809E + dual SN76489A, single CPU); video driver |
| **Gun.Smoke** | `gunsmoke.zip` | Capcom 1985, dual Z80 @ 3.00 MHz, dual YM2203 OPN, `256×224` `ROT270`, **59.64 Hz** | Reuses `commando` (dual Z80 + dual YM2203 OPN); video driver |
| **Hyper Dyne Side Arms** | `sidearms.zip` | Capcom 1986, Z80 @ 8.00 MHz + Z80 @ 4.00 MHz sound, dual YM2203 OPN, `384×224` `ROT0`, **61.04 Hz** | Reuses `commando` / `blktiger` (dual Z80 + dual YM2203 OPN); video driver |

#### Tier 2 — Easy (7)

| Game | ROM Set | Hardware | Reuse / Missing |
| --- | --- | --- | --- |
| **Popeye** | `popeye.zip` | Nintendo 1982, Z80 @ 4.00 MHz, AY-3-8910A PSG, `512×448` `ROT0`, **59.94 Hz** | Existing Z80 & AY-3-8910A; new `512×448` video/driver |
| **Vigilante** | `vigilant.zip` | Irem M75 1988, dual Z80 @ 3.58 MHz, YM2151 OPM + 8-bit DAC, `256×256` `ROT0`, **56.34 Hz** | Existing dual Z80, YM2151 (`contra`/`splatter`) & DAC; new video/driver |
| **Elevator Action (bootleg)** | `elevatob.zip` | Taito 1983, dual Z80 (4.00/3.00 MHz), quad AY-3-8910A PSG + 8-bit DAC + discrete, `256×224` `ROT0`, **59.19 Hz** | Existing dual Z80, AY-3-8910A & DAC; minor discrete FX + video/driver |
| **Rolling Thunder** | `rthunder.zip` | Namco System 86 1986, dual MC6809E @ 1.54 MHz + HD63701V0 MCU, YM2151 OPM + Namco CUS30 + 63701X DAC, `288×224` `ROT0`, **60.61 Hz** | Reuses `splatter` core (MC6809E, HD63701, YM2151, CUS30, DAC); simpler video |
| **Amidar** | `amidar.zip` | Konami 1982, Z80 @ 3.07 MHz + Z80 @ 1.79 MHz sound, dual AY-3-8910A PSG, `768×224` `ROT90`, **60.61 Hz** | Existing dual Z80 & AY-3-8910A (*Scramble* family); new video/driver |
| **Frogger** | `frogger.zip` | Konami 1981, Z80 @ 3.07 MHz + Z80 @ 1.79 MHz sound, AY-3-8910A PSG, `768×224` `ROT90`, **60.61 Hz** | Existing dual Z80 & AY-3-8910A (*Scramble* family); new video/driver |
| **Scramble** | `scramble.zip` | Konami 1981, Z80 @ 3.07 MHz + Z80 @ 1.79 MHz sound, dual AY-3-8910A PSG, `768×224` `ROT90`, **60.61 Hz** | Existing dual Z80 & AY-3-8910A (*Scramble* family base); new video/driver |

#### Tier 3 — Moderate (13)

| Game | ROM Set | Hardware | Reuse / Missing |
| --- | --- | --- | --- |
| **Rygar** | `rygar.zip` | Tecmo 1986, Z80 @ 6.00 MHz + Z80 @ 4.00 MHz sound, YM3526 OPL + OKI MSM5205 ADPCM, `256×224` `ROT0`, **59.19 Hz** | Existing dual Z80 & MSM5205; missing **YM3526 OPL** core + video |
| **Renegade** | `renegade.zip` | Technos Japan 1986, MC6809 @ 6.00 MHz + MOS 6502 @ 1.50 MHz + MC68705P5 MCU, YM3526 OPL + OKI MSM5205 ADPCM, `256×238` `ROT0`, **57.44 Hz** | Existing MC6809, 6502, MC68705P5 & MSM5205; missing **YM3526 OPL** core + mixed-CPU host |
| **Bubble Bobble** | `bublbobl.zip` | Taito 1986, triple Z80 (6.00/6.00/3.00 MHz) + MC6801U4 MCU, YM2203 OPN + YM3526 OPL, `256×224` `ROT0`, **59.19 Hz** | Existing triple Z80, M6801/M6803 & YM2203; missing **YM3526 OPL** core + video |
| **Pang** | `pang.zip` | Mitchell 1989, Z80 @ 8.00 MHz (Kabuki encrypted), YM2413 OPLL + OKI MSM6295 ADPCM, `384×240` `ROT0`, **57.42 Hz** | Existing Z80 & MSM6295; missing **Kabuki decryption** + **YM2413 OPLL** core + video |
| **Centipede** | `centiped.zip` | Atari 1980, MOS 6502 @ 1.51 MHz, Atari POKEY, `256×240` `ROT270`, **60.00 Hz** | Existing MOS 6502 & POKEY (`atetris`); missing trackball/video |
| **Jail Break** | `jailbrek.zip` | Konami 1986, Konami-1 (encrypted MC6809) @ 1.54 MHz, SN76489A PSG + Sanyo VLM5030 speech, `240×224` `ROT0`, **60.61 Hz** | Existing MC6809 & SN76489A; missing **Konami-1 decrypt** + **VLM5030** speech + video |
| **Punch-Out!!** | `punchout.zip` | Nintendo 1984, Z80 @ 4.00 MHz + Ricoh RP2A03 @ 1.79 MHz sound, RP2A03 APU + Sanyo VLM5030 speech, dual `256×224` `ROT0`, **60.00 Hz** | Existing Z80 & RP2A03 (`suprmrio`); missing **VLM5030** speech + dual-screen host/video |
| **Galaxian** | `galaxian.zip` | Namco 1979, Z80 @ 3.07 MHz, discrete custom sound, `768×224` `ROT90`, **60.61 Hz** | Existing Z80; missing **custom discrete sound** + starfield/video |
| **Moon Cresta** | `mooncrst.zip` | Nichibutsu 1980, Z80 @ 3.07 MHz, discrete sound, `768×224` `ROT90`, **60.61 Hz** | Existing Z80 (*Galaxian* base); missing **discrete sound** + video |
| **Space Panic** | `panic.zip` | Universal 1980, Z80 @ 1.80 MHz, 1-bit DAC + discrete/samples, `256×192` `ROT270`, **58.64 Hz** | Existing Z80; missing **1-bit DAC / discrete sound** + video |
| **Space Invaders** | `invaders.zip` | Taito / Midway 1978, Intel 8080 @ 2.00 MHz, TI SN76477 CSG + discrete sound, `260×224` `ROT270`, **59.54 Hz** | Existing 8080 (`phoenix`); missing **SN76477 / discrete sound** + shifter/video |
| **Galaga** | `galaga.zip` | Namco 1981, triple Z80 @ 3.07 MHz + MB8843/MB8844 MCUs, Namco WSG + discrete, `288×224` `ROT90`, **60.61 Hz** | Existing triple Z80 & WSG (`rallyx`); missing **MB8843/44 MCUs (or HLE)** + discrete sound |
| **Xevious** | `xevious.zip` | Namco 1982, triple Z80 @ 3.07 MHz + MB8842/43/44 MCUs, Namco WSG + discrete, `288×224` `ROT90`, **60.61 Hz** | Existing triple Z80 & WSG (`rallyx`); missing **MB8842/43/44 MCUs (or HLE)** + discrete sound |

#### Tier 4 — Hard / New 8-bit CPU Architecture (4)

| Game | ROM Set | Hardware | Reuse / Missing |
| --- | --- | --- | --- |
| **Hunchback (DK conversion)** | `hunchbkd.zip` | Century Electronics 1983 (*Donkey Kong* hardware), Signetics 2650 @ 1.54 MHz + I8035/MB8884 @ 6.00 MHz sound, discrete sound, `256×224` `ROT270`, **60.61 Hz** | Existing **Signetics 2650** (`hunchbak`) + `dkong` video, I8035 & discrete sound |
| **Hunchback (Scramble hardware)** | `hunchbks.zip` | Century Electronics 1983 (*Scramble* hardware), Signetics 2650 @ 3.07 MHz + Z80 @ 1.79 MHz sound, dual AY-3-8910A PSG, `256×224` `ROT90`, **60.61 Hz** | Existing **Signetics 2650** (`hunchbak`) + AY-3-8910; missing *Scramble* video/driver |
| **Hunchback (Galaxian hardware)** | `hunchbkg.zip` | Century Electronics 1983 (*Galaxian* hardware), Signetics 2650 @ 1.54 MHz, discrete sound, `256×224` `ROT90`, **60.61 Hz** | Existing **Signetics 2650** (`hunchbak`); missing *Galaxian* video & discrete sound |
| **Vendetta / Crime Fighters 2 (Japan)** | `vendettj.zip` | Konami 1991, Konami custom CPU @ 12.00 MHz + Z80 @ 3.58 MHz sound, YM2151 OPM + K053260 KDSC, `304×224` `ROT0`, **59.19 Hz** | Existing **Konami 052001** (`crimfght`), Z80 & YM2151; missing **K053260** KDSC + video |

The generated executables run natively on Windows with hardware-accurate graphics, palette PROMs / RAM palettes, audio synthesis, a built-in MAME-style OpenGL CRT shader with VSync, gamepad support, and **zero external runtime dependencies**.

> **Legal Notice / Disclaimer**
>
> This repository contains **NO** arcade ROMs, **NO** copyrighted artwork or audio assets, and **NO** recompiled C source code derived from any game ROM. It distributes only the original Python recompiler tools, clean-room hardware runtime code written in C, and hexadecimal entry-point offsets (`games/<game>/*extra_entries.txt`).
>
> You must supply your own legally obtained ROM sets to build and play. This is an independent educational/preservation project.

---

## Quick Start (Windows x64)

1. Download or clone this repository into a local folder.
2. Place the `.zip` archive(s) for any of the supported games listed above in the `roms/` folder.
3. Double-click **`play.bat`**.

When launched via `play.bat`:
1. On the first run, it downloads the **exact pinned, isolated build toolchain** into `toolchain/` (it does **not** probe or touch any system-installed Python or C compiler; no administrator rights or system-wide installs required).
2. It launches the fullscreen **arcade game launcher (`tools/launcher.py`)**, displaying an alphabetical `4×3` grid of all supported games whose ROM archives are detected in `roms/` (or `rom/<game>/`), with keyboard and gamepad navigation (`Launcher Controls` button at the bottom bar).
3. Selecting a game opens its detail view showing build status, assigned controls, and current settings, with buttons to **Play**, **Compile / Recompile**, **Configure** (keyboard/gamepad bindings and DIP/video/audio settings), or go **Back**. Clicking **Play** automatically compiles the game first if not built yet, hides the launcher, and supervises the game process (handling exit-code `2` auto-rebuild & resume seamlessly).

### Running via `play.bat` vs. Launching `games/<game>.exe` Directly

- **Via `play.bat` / `tools/launcher.py` (recommended):** Both `tools/launcher.py` and `tools/build.py --run --auto-relaunch` supervise the game process. If gameplay ever reaches a code address that was not discovered during static analysis (see [Why Static Coverage Is Never 100%](#why-static-coverage-is-never-100)), `games/<game>.exe` logs the missing address, saves the complete machine state, and exits cleanly with code `2`. The launcher then automatically merges the new entry point(s), incrementally recompiles only the affected generated C unit(s), and relaunches `games/<game>.exe` resuming from the **exact interrupted frame**.
- **Launching `games/<game>.exe` directly:** If you double-click `games/<game>.exe` outside the launcher, the automatic recompile-and-resume supervisor is **not** active. When an uncompiled code path is reached, `games/<game>.exe` still logs the missing address and **terminates** without recompiling or resuming. Simply launch that game once through `play.bat` afterward to merge and recompile the newly discovered code permanently.

Each game is **completely isolated** (`gen/<game>/`, `obj/<game>/`, `rom/<game>/`, `games/<game>.exe`, `games/<game>/<game>.cfg`, `faltantes_<game>*.txt`, `resume_<game>.bin`). You only need the corresponding `.zip` in `roms/` (extracted automatically into `rom/<game>/`) for the game you want to play. Launcher navigation bindings are stored in `tools/launcher.cfg`.

> **Note:** `tools/romload.py` matches files by canonical filename first and falls back to exact `(size, CRC32, SHA-1)` matching, so both older and newer MAME ROM naming conventions work automatically.

---

## Dependencies

### Build-Time Dependencies (Isolated & Pinned in `toolchain/`)

This project **never probes or uses any system-installed Python or C compiler**. On the first run, `play.bat` and `tools/build.py` automatically download the exact verified versions below into the project-local `toolchain/` folder and use them exclusively for this project:

| Tool | Pinned Version | Size | Purpose & Download Source |
| --- | --- | --- | --- |
| **Python Embeddable (x64)** | **`3.12.10`** | ~11 MB | ROM validator, 8-bit CPU analyzer/transpiler (Z80, MC6809, Konami 052001, M6803, MOS 6502, Signetics 2650), and incremental builder (stdlib only — **zero `pip` packages**). [python.org](https://www.python.org/ftp/python/3.12.10/python-3.12.10-embed-amd64.zip) → `toolchain/python/` |
| **`w64devkit` (x64)** | **`2.11.0`** (GCC **`16.2.0`**) | ~68.8 MB | Compiles generated C and hardware runtime into `<game>.exe`. [`skeeto/w64devkit` v2.11.0](https://github.com/skeeto/w64devkit/releases/download/v2.11.0/w64devkit-x64-2.11.0.7z.exe) → `toolchain/w64devkit/` |

### Runtime Dependencies (`<game>.exe`)

All generated executables are **completely standalone** — zero third-party or MinGW runtime DLLs (no `SDL`, no `libgcc`, no Visual C++ redistributables).

- **Static PE imports** (all built into every 64-bit Windows installation):
  - `KERNEL32.dll`, `USER32.dll`, `GDI32.dll`, `WINMM.dll`, `msvcrt.dll`
- **Optional dynamic DLLs** (`LoadLibraryA` at runtime with automatic fallback):
  - `opengl32.dll` — MAME-style GLSL CRT shader (falls back to CPU/GDI scanline renderer if OpenGL 2.0 is unavailable).
  - `xinput1_4.dll` (fallback `xinput9_1_0.dll`, `xinput1_3.dll`) — Xbox/XInput gamepad support (falls back to keyboard + WinMM joysticks).

Once built, copying `<game>.exe` + `rom/<game>/` runs on any Windows x64 PC without Python or GCC.

---

## Architecture & How This Project Was Developed

This project was developed with **Gemini Neon High** as orchestrator and for hardware/ROM analysis, and **Gemini Helium** for developing the Python tooling and pipeline code.

The codebase separates **shared multi-architecture 8-bit CPU infrastructure** (currently **Zilog Z80** and **Motorola MC6809**, auxiliary MCUs, and a CPU-agnostic frontend) from **per-hardware game drivers** so adding new 8-bit arcade boards and CPU families is clean and self-contained:

- **Shared Python Pipeline (`tools/`)**:
  - `build.py`, `launcher.py`, `discover.py`: incremental parallel build/toolchain manager, fullscreen Win32 arcade launcher, and automated headless jump-target discovery tool.
  - `games.py`: declarative game registry (ROM hashes, memory/RST rules, C build units).
  - `romload.py`: generic CRC32/SHA-1 validator (supports folders and `.zip` archives).
  - `z80_dec.py` / `m6809_dec.py` / `konami_dec.py` / `m6803_dec.py` / `m6502_dec.py` / `s2650_dec.py`: complete Z80, Motorola MC6809, Konami 052001, Motorola M6803, MOS 6502/RP2A03, and Signetics 2650 instruction decoders (including indexed/indirect/PCR modes and cycle counts).
  - `analyze.py` / `z80_banked_analyze.py` / `m6809_analyze.py` / `m6803_analyze.py` / `m6502_analyze.py` / `s2650_analyze.py`: recursive-descent CFG analyzers handling non-returning inline jump tables (`RST 0x28` / `0x30`, `JSR JumpEngine`), looping-op dispatch splits (`LDIR`, `LDDR`, `EI`, `CLI`, `WAI`, `HALT`, `CPSU`, `LPSU`), and bank-aware 24-bit `bank:pc` addressing for Z80, MC6809, and Konami 052001 (with `SETLN` static bank tracking).
  - `harvest.py`: automatic iterative static jump-table harvester for flat/banked Z80 (`RST` inline tables, `JP (HL)`, helper dispatchers), MC6809 / Konami 052001 (`[A/B, X/U/Y]`, loaded-pointer `,reg`, 2-level nested tables, unique-bank probes), and Signetics 2650 (`BXA`/`BSXA` branch tables & indirect pointers) with strict `0`-illegal-instruction validation.
  - `transpile.py` / `m6809_transpile.py` / `m6803_transpile.py` / `m6502_transpile.py` / `s2650_transpile.py`: Z80-to-C (flat and sharded banked), sharded parallel MC6809/Konami 052001-to-C, M6803-to-C, MOS 6502-to-C, and Signetics 2650-to-C code generators emitting `switch` dispatchers.
- **Shared C Runtime (`common/`)**:
  - `cpurt.h / .c`, `m6809rt.h / .c`, `m6803rt.h / .c`, `m6502rt.h / .c`, & `s2650rt.h / .c`: exact Z80, MC6809 / Konami 052001 (including `SETLN`, `BMOVE`/`MOVE`/`BSET`/`LMUL`/`DIVX`/`DBJNZ`/`DXJNZ`), M6803 (with internal RAM & Port 1/2 DDR/data registers), MOS 6502 / RP2A03 (with optional BCD disable and page-wrap bugs), and Signetics 2650 (with 8 KB paging, `RAS[8]`, `PSU`/`PSL`, `FLAG`/`SENSE`, and register-bank swap) ALU/flag/interrupt semantics.
  - `m68705.h / .c` & `taito68705.h / .c`: clean-room Motorola **MC68705P5** MCU interpreter and standard Taito/Technos semaphore interface (`data_r`/`data_w`/`reset_w`/Port B latch control).
  - `cpu_host.h`, `cpu_host_z80.c`, `cpu_host_m6809.c`, `cpu_host_m6502.c`, `cpu_host_s2650.c`: CPU-agnostic host interface decoupling the frontend from the main CPU architecture (dual-CPU titles supply their own `CpuHost` implementation).
  - `game_api.h`: minimal `GameDriver` vtable decoupling the frontend from hardware specifics (supporting 1-, 2-, or 3-button layouts and optional difficulty DIP switches).
  - `crt_gl.h / .c`: dynamic OpenGL 2.0 `crt-geom`-style GLSL shader (4-tap Lanczos2, gamma 2.4, beam-dilated Gaussian scanlines with 3× vertical oversampling, phosphor halation, aperture grille mask, optional barrel curvature) + GDI fallback.
  - `config.h / .c`: `.cfg` parser/writer, reserved hotkey guard, XInput & WinMM joystick support.
  - `win_main.c`: Win32 window, OpenGL VSync & display-synced audio pacing, fullscreen startup, save-state/auto-resume, and interactive control setup wizard.
- **Game Drivers (`games/`)**: each `games/<game>/` folder holds the game-specific C hardware/driver files used by the static recompilation pipeline, its entry-point list (`*extra_entries.txt`), and its configuration file (`games/<game>/<game>.cfg`). Compiled executables are placed in `games/<game>.exe`, and ROM-transpiled C source files are generated locally inside `gen/<game>/`.

---

## Why Static Coverage Is Never 100%

Static analysis only follows control-flow paths reachable from known entry points (reset/interrupt vectors, discovered jump tables, and previously logged runtime entries). It cannot simply scan a ROM linearly from start to finish with heuristics because classic 8-bit arcade CPUs (Z80, MC6809, M6803) are **CISC architectures with variable-length instructions and opcode prefixes** (1 to 4+ bytes, e.g. `0xCB`, `0xED`, `0xDD`/`0xFD` on Z80, or `0x10`/`0x11` and indexed postbytes on MC6809). Because almost any byte sequence decodes as valid instructions depending on the starting alignment, non-executable regions — data tables (level layouts, speeds, scores, strings), inline pointer tables (e.g. `RST 0x28`), music/sequence data, and EPROM padding (`0x00`/`0xFF`) — are indistinguishable from real code by linear scanning alone, and misinterpreting data as code would generate invalid jumps or break disassembly boundaries.

In addition, these ROMs rely heavily on dynamic indirect jumps — such as Z80 `JP (HL)` and `RST 0x28` inline tables, or MC6809 indexed indirect `JMP`/`JSR [A/B, X/Y/U]` and bank-switched dispatchers — so static analysis cannot guarantee 100% discovery of every rare code path ahead of time.

### Automatic Recompile-and-Resume (`play.bat`)

When launched via **`play.bat`**, reaching an uncompiled branch during gameplay is handled automatically:
1. `<game>.exe` appends the missing CPU address (and bank, where applicable) to **`faltantes_<game>.txt`** (or a per-CPU file such as `faltantes_<game>_sub.txt` on multi-CPU games).
2. It saves the complete machine state (CPU registers, RAM, hardware, audio chips, frame cycle offset, window mode) to **`resume_<game>.bin`** and exits with code `2`.
3. `tools/build.py` merges the missing entry file(s) into `games/<game>/*extra_entries.txt`, regenerates and recompiles only the affected generated C unit or shard(s) inside `gen/<game>/`, and relaunches `<game>.exe --resume resume_<game>.bin`.
4. Gameplay resumes from the **exact interrupted frame**, and that code path is permanently compiled for future sessions.

> **Important:** Automatic recompile-and-resume **only** runs when launching through **`play.bat`**. If you run `<game>.exe` directly and hit an uncompiled code path, the missing address is still logged, and the executable **terminates**. Launch the game once via `play.bat` afterward to merge and recompile the new address.

---

## Configuration (`games/<game>/<game>.cfg` & `tools/launcher.cfg`)

Each game maintains its own **`games/<game>/<game>.cfg`** file (alongside its driver sources; legacy `cfg/<game>.cfg` files are auto-migrated on first load) storing:
- Hardware DIP switches (such as lives, bonus threshold, coinage, cabinet type, and difficulty where supported by the original board).
- Video and audio settings (fullscreen mode, CRT shader, VSync, low-latency mode, window scale, audio toggle, and game-specific options such as CPU overclock).
- Gameplay keyboard and gamepad bindings.

The `.cfg` files are **self-explanatory**: every parameter is documented directly inside the file with inline comments describing its purpose and valid values. You can edit controls and settings directly inside **`tools/launcher.py`** via each game's **Configure** screen (no console wizard needed). To run the legacy CLI wizard manually, pass `--setup` to `games/<game>.exe`. Launcher navigation controls (keyboard + XInput/WinMM gamepad) are configured under **Launcher Controls** and saved to **`tools/launcher.cfg`**.

### VSync (`vsync`)

Classic arcade boards run at slightly non-standard refresh rates (for example `54.00 Hz`, `55.41 Hz`, `56.34 Hz`, `57.44 Hz`, `59.64 Hz`, or `60.61 Hz`). The `vsync` setting controls how frame presentation is synchronized with your monitor:

- **`vsync = 1` (default — smooth, display-synced):** Uses OpenGL VSync (`wglSwapIntervalEXT(1)`) to align buffer swaps with the monitor's refresh (typically `60 Hz`). This eliminates screen tearing and produces smooth scrolling, keeps **CPU usage very low** (blocking cleanly instead of busy-waiting), and adjusts audio resampling slightly via dynamic rate control so pitch and tempo stay glitch-free with no crackles or dropouts. Game speed differs marginally from native hardware (e.g. `~0.6%` faster for `59.64 Hz` games, `~4.5%` faster for `57.44 Hz`).
- **`vsync = 2` (aligned at native Hz):** Keeps exact original game speed and audio pitch while still aligning buffer swaps with the monitor refresh. Scrolling can show occasional micro-stutter on `60 Hz` displays when the game's native rate differs significantly.
- **`vsync = 0` (off):** Disables OpenGL VSync and paces frames using software timers at the exact native refresh rate. CPU usage is slightly higher and tearing/micro-stutter may appear during fast horizontal or vertical scrolling.

### Low-Latency Mode (`low_latency`)

Because each recompiled frame runs in a fraction of a millisecond, this project enables two complementary techniques by default (`low_latency = 1`; set `0` to disable, or override at launch with `--low-latency 0|1`) to minimize extra input lag on top of the original arcade hardware:

- **OpenGL Hard GPU Sync (`glFinish()`):** Calls `glFinish()` immediately after `SwapBuffers()` to drain the GPU driver's 1–2 frame swapchain queue, cutting up to ~16–33 ms of hidden buffering lag while VSync is active.
- **Adaptive Frame Delay:** Waits right after each VBlank and wakes up shortly before the next one so keyboard and gamepad inputs are sampled at the latest possible moment before executing the frame and presenting it. It continuously measures actual per-frame CPU, audio, and render time (starting with a conservative safety margin) and automatically backs off if a spike or missed VBlank occurs.

Interaction with each `vsync` mode:

| `vsync` Mode | Hard GPU Sync (`glFinish`) | Adaptive Frame Delay | Behavior |
| --- | --- | --- | --- |
| **`vsync = 1`** (default, 60 Hz / multiple) | **Active** | **Active** | Lowest latency with tear-free, smooth scrolling; removes both the driver swapchain queue and up to most of a frame of polling wait. |
| **`vsync = 2`** (aligned at native Hz) | **Active** | **Inactive** | Drains the driver swapchain queue while keeping native-Hz timer pacing (Frame Delay is disabled because game cadence does not match the monitor's VBlank). |
| **`vsync = 0`** (off) | **Inactive** | **Inactive** | Frames already present immediately without a VSync queue, so neither technique applies. |
| GDI software fallback | **Inactive** | **Inactive** | OpenGL is not in use. |

**Trade-offs:** Keeping `low_latency = 1` reduces the buffering cushion that hides external background CPU/GPU spikes and may raise single-core CPU usage slightly during the short fine-wait spin or driver sync. On a busy system or with heavy `overclock` multipliers / very high resolutions (e.g. 4K CRT shader), if you ever notice occasional stutter, set **`low_latency = 0`** in `games/<game>/<game>.cfg` to restore driver buffering.

### Overclock (`games/xsleena/xsleena.cfg`, `games/ddragon/ddragon.cfg`, `games/ddragon2/ddragon2.cfg` — `overclock`)

*Xain'd Sleena* (`xsleena`), *Double Dragon* (`ddragon`), and *Double Dragon II* (`ddragon2`) suffered from noticeable slowdown on the original arcade PCBs whenever many enemies and sprites appeared on screen at once. Their `.cfg` files expose an **`overclock`** multiplier (`1` to `4`, default `1`):

- **`overclock = 1`:** Original hardware CPU speed, preserving authentic arcade slowdown.
- **`overclock = 2`–`4`:** Multiplies the main CPU cycle budget per frame (and sub CPU on *Xain'd Sleena*), greatly reducing or eliminating heavy slowdown during busy scenes while keeping game logic, video refresh, and audio speed unchanged.

### Fixed Application Hotkeys (Non-Redefinable)

| Key | Action |
| --- | --- |
| `Esc` (configurable: `ctrl_quit`) | Quit / return to launcher (supports keyboard and gamepad) |
| `P` | Pause / resume |
| `M` | Mute / unmute audio |
| `F2` | Hard reset |
| `F5` / `F9` | Quicksave / quickload (`quicksave_<game>.bin`) |
| `F6` | Cycle CRT filter (`Curved` → `Flat` → `Off`) |
| `F11` / `Alt+Enter` | Toggle fullscreen / windowed |
| `F12` | Save screenshot (`screenshot_<game>.ppm`) |

### Command-Line Parameters (`games/<game>.exe`)

| Parameter | Description |
| --- | --- |
| `--config FILE` | Path to the `.cfg` file (default: `games/<game>/<game>.cfg`). |
| `--setup` | Run the legacy interactive console control setup wizard. |
| `--no-wizard` | Legacy no-op flag kept for compatibility (the wizard only runs with `--setup`). |
| `--rom-dir DIR` | Override the extracted ROM directory (default: `rom/<game>`). |
| `--missing FILE` | File path where uncompiled ROM jump addresses are logged (default: `faltantes_<game>.txt`). |
| `--save-on-missing FILE` | Save full machine state to `FILE` before exiting with code `2` on an uncompiled jump (used by the auto-relaunch supervisor). |
| `--resume FILE` | Load a saved machine state file and resume execution from the exact interrupted frame. |
| `--scale 1..6` | Override initial windowed scale factor (overrides `scale` in `.cfg`). |
| `--fullscreen` / `--windowed` | Force starting in fullscreen or windowed mode (overrides `fullscreen` in `.cfg`). |
| `--crt 0\|1\|2` | Override CRT shader mode (`0` = off, `1` = curved, `2` = flat). |
| `--vsync 0\|1\|2` | Override VSync mode (`0` = off, `1` = 60 Hz sync, `2` = native-Hz aligned). |
| `--low-latency 0\|1` | Override low-latency mode (`1` = Hard GPU Sync + Adaptive Frame Delay, `0` = off). |
| `--no-audio` | Start with audio muted / disabled (overrides `audio` in `.cfg`). |
| `--overclock 1..4` | Override CPU overclock multiplier on games that support it (overrides `overclock` in `.cfg`). |
| `--test-frames N` | Run `N` frames automatically and exit with timing/FPS diagnostics (useful for automated verification). |
| `--dump-screen FILE` | Save the final rendered framebuffer to a PPM image (`FILE`) on exit. |
| `--help`, `-h` | Print CLI usage and fixed hotkeys and exit. |

---

## Credits & License

- Released under the **BSD 3-Clause License** — see [LICENSE](LICENSE).
- Hardware specifications referenced from the **MAME** project (*Donkey Kong / Donkey Kong Jr.* by *Couriersud*, *Crazy Climber / Crazy Kong* by *Nicola Salmoria*, *hap*, and contributors; *Pengo* by *Nicola Salmoria* and contributors; *Ghosts'n Goblins* by *Paul Leaman* and contributors; *Xain'd Sleena* by *Carlos A. Lozano*, *Bryan McPhail*, and contributors; *Green Beret* and *Commando* by *Nicola Salmoria* and contributors; *Psychic 5* by *Jarek Parchanski*, *David Haywood*, *Luca Elia*, and contributors; *Kung-Fu Master / Irem M62* by *smf*, *David Haywood*, *Couriersud*, *Aaron Giles*, and contributors; *Black Tiger* and *Trojan / Legendary Wings* by *Paul Leaman* and contributors; *Double Dragon / Double Dragon II* by *Philip Bennett*, *Carlos A. Lozano*, *Rob Rosenbrock*, *Phil Stroffolino*, *Ernesto Corvi*, *David Haywood*, *R. Belmont*, and contributors; *Bagman* & *TMS5110A* by *Nicola Salmoria*, *Jarek Burczynski*, *Frank Palazzolo*, *Jonathan Gevaryahu*, *Couriersud*, and contributors; *Do! Run Run / Mr. Do's Castle* by *Brad Oliver*, *Nicola Salmoria*, *hap*, and contributors; *Iron Horse* by *Mirko Buffoni*, *Couriersud*, and contributors; *Mario Bros.* by *Mirko Buffoni*, *Couriersud*, and contributors; *Wonder Boy / Sega System 1* by *Jarek Parchanski*, *Nicola Salmoria*, *Mirko Buffoni*, *Aaron Giles*, and contributors — BSD-3-Clause).
- CRT shader design inspired by **`crt-geom`** (*cgwg*, *Themaister*, *DOLLS*).
