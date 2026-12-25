# 8-bit Arcade Recomp / Decomp

A **Bring-Your-Own-ROM (BYOR)** static recompiler for classic **8-bit arcade CPUs** (currently **Zilog Z80**, **Motorola MC6809**, **Motorola M6803**, and **MOS 6502 / Ricoh RP2A03**, plus auxiliary MCUs such as Intel 8035 and Motorola MC68705P5, designed to support additional 8-bit arcade CPUs) targeting native **Windows x64**.

A shared CPU-agnostic runtime and isolated per-game hardware drivers currently support:

- **Donkey Kong** (`dkong` — US set 1, Nintendo TKG-04 hardware, **60.61 Hz**, 15 files)
- **Crazy Kong** (`ckong` — Kyoei / Falcon, Nichibutsu *Crazy Climber* hardware, **60.00 Hz**, 16 files)
- **Crazy Kong Part II** (`ckongpt2` — Falcon, Nichibutsu *Crazy Climber* hardware, improved colors & extra attract screen, **60.00 Hz**, 17 files)
- **Donkey Kong Jr.** (`dkongjr` — US set F-2, Nintendo TKG-04 hardware, 24 KB interleaved ROM, 512 tiles, **60.61 Hz**, 12 files)
- **Pengo** (`pengo` — Japan, Sega `315-5010` encrypted Z80, rev C, *Popcorn* soundtrack, `224×288` `ROT90`, **60.61 Hz**, 14 files)
- **Ghosts'n Goblins** (`gng` — World? set 2, Capcom MC6809 main + Z80 sound, 5 ROM banks, dual YM2203 OPN, `256×224`, **59.64 Hz**, 17 files)
- **Xain'd Sleena** (`xsleena` — World, Technos Japan 1986, dual MC6809E main/sub + MC6809 sound + MC68705P5S MCU, dual YM2203 OPN, `256×240`, **57.44 Hz**, 30 files)
- **Green Beret** (`gberet` — Konami GX577, 1985, Z80 @ 3.072 MHz, K005849 video/IRQ controller, SN76489A PSG, `256×224`, **60.61 Hz**, 11 files)
- **Commando** (`commando` — World, Capcom 85605, 1985, Z80A main + Z80A sound, dual YM2203 OPN, `224×256` `ROT270`, **59.64 Hz**, 22 files)
- **Psychic 5** (`psychic5` — Japan, Jaleco / NMK 1987, Z80 main + Z80 sound, dual YM2203 OPN, 768-color Jaleco blend, `16×16`/`32×32` sprites, `224×256` `ROT270`, **54.00 Hz**, 10 files)
- **Kung-Fu Master** (`kungfum` — World, Irem M62 1984, Z80 main + recompiled M6803 sound, dual AY-3-8910 + dual OKI MSM5205 ADPCM, `256×256` `ROT0`, **56.34 Hz**, 28 files)
- **Black Tiger** (`blktiger` — US, Capcom 1987, banked Z80 main + Z80 sound + Intel D8751H protection MCU table, dual YM2203 OPN, `256×224` `ROT0`, **59.64 Hz**, 20 files)
- **Trojan** (`trojan` — US set 1, Capcom 1986, banked Z80 main + Z80 sound + Z80 ADPCM, dual YM2203 OPN + OKI MSM5205 ADPCM, `256×240` `ROT0`, **55.41 Hz**, 27 files)
- **Double Dragon** (`ddragon` — World set 1, Technos Japan 1987, banked HD6309E/MC6809 main + recompiled HD63701Y0 sub-CPU + MC6809 sound, YM2151 OPM + dual OKI MSM5205 ADPCM, `256×240` `ROT0`, **57.44 Hz**, 23 files)
- **Double Dragon II: The Revenge** (`ddragon2` — World, Technos Japan 1988, banked HD6309E/MC6809 main + recompiled Z80 sub-CPU + Z80 sound, YM2151 OPM + OKI MSM6295 4-channel ADPCM, `256×240` `ROT0`, **57.44 Hz**, 19 files)
- **Bagman** (`bagman` — Valadon Automation 1982, Z80 @ 3.072 MHz, AY-3-8910 PSG + TI TMS5110A LPC speech, `224×256` `ROT270`, **60.61 Hz**, 15 files)
- **Do! Run Run** (`dorunrun` — Universal 1984, dual Z80 @ 4.0 MHz, 4× SN76489A PSG, `240×192` `ROT0`, **59.66 Hz**, 12 files)
- **Iron Horse** (`ironhors` — Konami GX560, 1986, MC6809E @ 1.536 MHz + Z80 sound, YM2203 OPN + discrete RC filters, `240×224` `ROT0`, **60.61 Hz**, 12 files)
- **Mario Bros.** (`mario` — US rev G, Nintendo TMA1 1983, Z80 @ 4.0 MHz + Z80-DMA, M58715/I8039 sound MCU + 3 discrete analog circuits, `256×224` `ROT0`, **59.19 Hz**, 15 files)
- **Mikie** (`mikie` — World, Konami GX469 1984, MC6809E @ 1.536 MHz + Z80 sound, dual TI SN76489A PSG, `224×256` `ROT270`, **60.59 Hz**, 14 files)
- **Rally-X** (`rallyx` — Namco 1980, Z80 @ 3.072 MHz, Namco 3-voice WSG + discrete `BANG` explosion circuit, `288×224` `ROT0`, **60.61 Hz**, 10 files)
- **Phoenix** (`phoenix` — Amstar 1980, Intel 8085A/8080 @ 2.75 MHz, dual-tilemap video, Matsushita MN6221AA melody IC + discrete noise/tone oscillators, `208×256` `ROT90`, **61.04 Hz**, 14 files)
- **Contra** (`contra` — US / Asia set 1, Konami GX633 1987, banked HD6309E/MC6809 main + MC6809 sound, dual K007121 video, K007452 math, stereo YM2151 OPM, `224×280` `ROT90`, **59.19 Hz**, 11 files)
- **Vs. Super Mario Bros.** (`suprmrio` — Nintendo VS. UniSystem 1986, Ricoh RP2A03/MOS 6502 @ 1.79 MHz, RP2C04-0004 PPU with Sprite 0 Hit & 4-screen VRAM, 5-channel RP2A03 APU, `256×240` `ROT0`, **60.10 Hz**, 6 files)
- **Wonder Boy** (`wboy` — set 1, Escape / Sega System 1 1986, `315-5177` encrypted Z80 @ 4.0 MHz + Z80 sound @ 4.0 MHz, dual TI SN76489A PSG, hardware sprite/mixer collisions, `256×224` `ROT0`, **60.10 Hz**, 15 files)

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
2. It displays a dynamic **game selection menu** listing all supported titles and indicating which ROM archives are detected as ready.
3. After you choose a game, it validates and extracts the ROMs into `rom/<game>/`, statically recompiles the game's 8-bit CPU ROM(s) to C into `gen/<game>/`, compiles `<game>.exe` in parallel, runs a first-time **control setup wizard** if `cfg/<game>.cfg` does not exist yet, and launches the game.

### Running via `play.bat` vs. Launching `<game>.exe` Directly

- **Via `play.bat` (recommended):** `play.bat` supervises the game process. If gameplay ever reaches a code address that was not discovered during static analysis (see [Why Static Coverage Is Never 100%](#why-static-coverage-is-never-100)), `<game>.exe` logs the missing address, saves the complete machine state, and exits cleanly with code `2`. `build.py` then automatically merges the new entry point(s), incrementally recompiles only the affected generated C unit(s), and relaunches `<game>.exe` resuming from the **exact interrupted frame**.
- **Launching `<game>.exe` directly:** If you double-click `<game>.exe` outside `play.bat`, the automatic recompile-and-resume supervisor is **not** active. When an uncompiled code path is reached, `<game>.exe` still logs the missing address and **terminates** without recompiling or resuming. Simply launch that game once through `play.bat` afterward to merge and recompile the newly discovered code permanently.

Each game is **completely isolated** (`gen/<game>/`, `obj/<game>/`, `rom/<game>/`, `<game>.exe`, `cfg/<game>.cfg`, `faltantes_<game>*.txt`, `resume_<game>.bin`). You only need the corresponding `.zip` in `roms/` (extracted automatically into `rom/<game>/`) for the game you want to play.

> **Note:** `tools/romload.py` matches files by canonical filename first and falls back to exact `(size, CRC32, SHA-1)` matching, so both older and newer MAME ROM naming conventions work automatically.

---

## Dependencies

### Build-Time Dependencies (Isolated & Pinned in `toolchain/`)

This project **never probes or uses any system-installed Python or C compiler**. On the first run, `play.bat` and `build.py` automatically download the exact verified versions below into the project-local `toolchain/` folder and use them exclusively for this project:

| Tool | Pinned Version | Size | Purpose & Download Source |
| --- | --- | --- | --- |
| **Python Embeddable (x64)** | **`3.12.10`** | ~11 MB | ROM validator, 8-bit CPU analyzer/transpiler (Z80, MC6809, M6803, MOS 6502), and incremental builder (stdlib only — **zero `pip` packages**). [python.org](https://www.python.org/ftp/python/3.12.10/python-3.12.10-embed-amd64.zip) → `toolchain/python/` |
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

The codebase separates **shared multi-architecture 8-bit CPU infrastructure** (currently **Zilog Z80** and **Motorola MC6809**, auxiliary MCUs, and a CPU-agnostic frontend) from **per-hardware game drivers** so adding new 8-bit arcade boards and CPU families is clean and self-contained:

- **Shared Python Pipeline (`tools/`)**:
  - `games.py`: declarative game registry (ROM hashes, memory/RST rules, C build units).
  - `romload.py`: generic CRC32/SHA-1 validator (supports folders and `.zip` archives).
  - `z80_dec.py` / `m6809_dec.py` / `m6803_dec.py` / `m6502_dec.py`: complete Z80, Motorola MC6809, Motorola M6803, and MOS 6502/RP2A03 instruction decoders (including indexed/indirect/PCR modes and cycle counts).
  - `analyze.py` / `z80_banked_analyze.py` / `m6809_analyze.py` / `m6803_analyze.py` / `m6502_analyze.py`: recursive-descent CFG analyzers handling non-returning inline jump tables (`RST 0x28` / `0x30`, `JSR JumpEngine`), looping-op dispatch splits (`LDIR`, `LDDR`, `EI`, `CLI`, `WAI`), and bank-aware 24-bit `bank:pc` addressing for both Z80 and MC6809.
  - `harvest.py`: automatic iterative static jump-table harvester for flat/banked Z80 (`RST` inline tables, `JP (HL)`, helper dispatchers) and MC6809 (`[A/B, X/U/Y]`, loaded-pointer `,reg`, 2-level nested tables, unique-bank probes) with strict `0`-illegal-instruction validation.
  - `transpile.py` / `m6809_transpile.py` / `m6803_transpile.py` / `m6502_transpile.py`: Z80-to-C (flat and sharded banked), sharded parallel MC6809-to-C, M6803-to-C, and MOS 6502-to-C code generators emitting `switch` dispatchers.
- **Shared C Runtime (`common/`)**:
  - `cpurt.h / .c`, `m6809rt.h / .c`, `m6803rt.h / .c`, & `m6502rt.h / .c`: exact Z80, MC6809, M6803 (with internal RAM & Port 1/2 DDR/data registers), and MOS 6502 / RP2A03 (with optional BCD disable and page-wrap bugs) ALU/flag/interrupt semantics.
  - `m68705.h / .c` & `taito68705.h / .c`: clean-room Motorola **MC68705P5** MCU interpreter and standard Taito/Technos semaphore interface (`data_r`/`data_w`/`reset_w`/Port B latch control).
  - `cpu_host.h`, `cpu_host_z80.c`, `cpu_host_m6809.c`, `cpu_host_m6502.c`: CPU-agnostic host interface decoupling the frontend from the main CPU architecture (dual-CPU titles supply their own `CpuHost` implementation).
  - `game_api.h`: minimal `GameDriver` vtable decoupling the frontend from hardware specifics (supporting 1-, 2-, or 3-button layouts and optional difficulty DIP switches).
  - `crt_gl.h / .c`: dynamic OpenGL 2.0 `crt-geom`-style GLSL shader (4-tap Lanczos2, gamma 2.4, beam-dilated Gaussian scanlines with 3× vertical oversampling, phosphor halation, aperture grille mask, optional barrel curvature) + GDI fallback.
  - `config.h / .c`: `.cfg` parser/writer, reserved hotkey guard, XInput & WinMM joystick support.
  - `win_main.c`: Win32 window, OpenGL VSync & display-synced audio pacing, fullscreen startup, save-state/auto-resume, and interactive control setup wizard.
- **Game Drivers (`games/`)** — modeled directly from MAME's open-source hardware documentation:
  - `games/dkong/`: Nintendo TKG-04 MMIO map + **Intel 8257 DMA**, Sanyo EZV20 resistor-network PROM palette, `ROT270` tile/sprite renderer, **Intel 8035/MB8884 sound MCU**, and 3 **discrete analog circuits** (`Walk`, `Jump`, `Stomp`).
  - `games/ckong/`: Nichibutsu *Crazy Climber* MMIO + Z80 I/O port map (no DMA), per-column vertical scroll + **Big Sprite** layer, PROM resistor palette, **AY-3-8910 PSG** emulator (`ay8910.c`), and **4-bit R2R PCM sample player**.
  - `games/ckongpt2/`: standalone driver for *Crazy Kong Part II* (24 KB Z80 ROM, improved Falcon color PROMs, extra attract screen).
  - `games/dkongjr/`: standalone driver for *Donkey Kong Jr.* (`ROM_CONTINUE` interleaved 24 KB Z80 ROM, 512-tile `gfx_bank` switching, Intel 8035 MCU with `ls174.3d` / `ls259.4h`, and 4 **discrete analog circuits**: `Walk` + mode switch, `Jump`, `Climb` 16-bit LFSR noise, and `Fall` 74LS624 VCO).
  - `games/pengo/`: standalone driver for *Pengo* (Sega `315-5010` dual opcode/data decryption, Z80 IM 1 maskable IRQs, 3-byte RAM `CB` trampoline hook, `224×288` `ROT90` tile/sprite renderer, and **Namco 3-voice WSG** wavetable synth).
  - `games/gng/`: standalone driver for *Ghosts'n Goblins* (Capcom MC6809 main CPU with 5 switchable 8 KB ROM banks and boot-time checksum hook, 3-layer `256×224` renderer with `RGBx_444` RAM palette & buffered sprite DMA, recompiled **Z80 sound CPU**, and clean-room **dual Yamaha YM2203 OPN** FM+SSG synthesizer).
  - `games/xsleena/`: standalone driver for *Xain'd Sleena* (dual Technos MC6809E main/sub CPUs interleaved single-threaded per scanline over 8 KB shared RAM, **MC68705P5S** protection MCU, 4-layer `256×240` scanline renderer with 512-color `xBGR_444` RAM palette & 8 priority modes, recompiled **MC6809 sound CPU**, and **dual Yamaha YM2203 OPN** @ 3.0 MHz).
  - `games/gberet/`: standalone driver for *Green Beret* (Konami GX577 Z80 @ 3.072 MHz, **K005849** video controller with 9-bit row scroll, double-buffered sprite RAM, edge masking, 8×/frame NMI + VBlank IRQ/FIRQ scanline timer, 3-pass `256×224` renderer, and clean-room **TI SN76489A PSG** @ 1.536 MHz).
  - `games/commando/`: standalone driver for *Commando* (Capcom 85605 Z80A main @ 3.0 MHz with opcode bit-swap and **IM 0 `RST` vectors** from `vtb5.6l`, buffered sprite DMA, 3-layer `224×256` `ROT270` renderer with RGB 4-4-4 PROMs, recompiled **Z80A sound CPU** @ 3.0 MHz, and **dual Yamaha YM2203 OPN** @ 1.5 MHz).
  - `games/psychic5/`: standalone driver for *Psychic 5* (Jaleco/NMK Z80 @ 6.0 MHz with banked data ROM, banked VRAM/IO/palette, IM 0 `RST 0x08`/`0x10`, 768-color dynamic RAM palette with **Jaleco additive/subtractive blending** & greyscale BG mode, `16×16`/`32×32` sprites, recompiled **Z80 sound CPU** @ 5.0 MHz, and **dual Yamaha YM2203 OPN** @ 1.5 MHz on Z80 I/O ports with YM1 Timer IRQ).
  - `games/kungfum/`: standalone driver for *Kung-Fu Master* (Irem M62 Z80 @ 3.072 MHz, `64×32` 3-bpp tilemap with row-split HUD/scroll & priority categories, 1×/2×/4× height PROM-driven sprites, resistor-network PROM palettes with contrast amplification, recompiled **Motorola M6803 sound CPU** @ 894.9 kHz E-clock, **dual AY-3-8910 PSG**, and **dual OKI MSM5205** 4-bit ADPCM voice synthesizers).
  - `games/blktiger/`: standalone driver for *Black Tiger* (Capcom banked Z80 @ 6.0 MHz with 32 KB fixed + 16 × 16 KB switchable ROM banks and 2 IRQs/frame, Intel D8751H protection MCU table read from `bd.6k`, `256×224` renderer with dynamic 1024-color `xBRG_444` RAM palette, paged BG tilemaps (`8×4` / `4×8`) with split priority, buffered sprite DMA, recompiled **Z80 sound CPU** @ 3.579545 MHz, and **dual Yamaha YM2203 OPN** @ 3.579545 MHz).
  - `games/trojan/`: standalone driver for *Trojan* (Capcom banked Z80 @ 3.0 MHz with 32 KB fixed + 4 × 16 KB switchable ROM banks, scanline IRQ + masked NMI, 4-layer `256×240` renderer with 1024-color `RGBx_444` RAM palette, BG2 ROM parallax, split-priority BG1, and VBlank-gated sprite DMA, recompiled **Z80 sound CPU** @ 3.0 MHz with **dual Yamaha YM2203 OPN** @ 1.5 MHz, and recompiled **RAM-less Z80 ADPCM CPU** @ 3.0 MHz driving an **OKI MSM5205** @ 384 kHz).
  - `games/ddragon/`: standalone driver for *Double Dragon* (Technos banked HD6309E/MC6809 @ 3.0 MHz with 32 KB fixed + 6 × 16 KB switchable ROM banks, scanline NMI/FIRQ timer, bus-gated shared RAM with lockstep recompiled **HD63701Y0 sub-CPU** @ 1.5 MHz, 3-layer `256×240` scanline renderer with 512-color `xBGR_444` RAM palette and 1×1/1×2/2×1/2×2 sprites, recompiled **MC6809 sound CPU** @ 1.5 MHz, clean-room **Yamaha YM2151 OPM** @ 3.579545 MHz, and **dual OKI MSM5205** 4-bit ADPCM @ 7.8125 kHz).
  - `games/ddragon2/`: standalone driver for *Double Dragon II: The Revenge* (Technos banked HD6309E/MC6809 @ 3.0 MHz with 32 KB fixed + 6 × 16 KB switchable ROM banks, 6 KB work RAM, lockstep recompiled **Z80 sub-CPU** @ 4.0 MHz, 3-layer `256×240` scanline renderer with 2048 chars, 6144 13-bit sprites, and 512-color `xBGR_444` RAM palette, recompiled **Z80 sound CPU** @ 3.579545 MHz, **Yamaha YM2151 OPM** @ 3.579545 MHz, and clean-room **OKI MSM6295** 4-channel ADPCM @ 1.056 MHz).
  - `games/bagman/`: standalone driver for *Bagman* (Valadon Automation Z80 @ 3.072 MHz, clean-room 56-state **PAL16R6** guard-control counter, 2-bank 512-tile + 8-sprite `224×256` `ROT270` renderer with 64-color resistor-network PROM palette, **AY-3-8910 PSG** @ 1.536 MHz, and clean-room **Texas Instruments TMS5110A + TMSPROM** LPC-10 voice synthesizer @ 640 kHz).
  - `games/dorunrun/`: standalone driver for *Do! Run Run* (Universal `docastle` hardware, dual lockstep recompiled Z80 main/sub CPUs @ 4.0 MHz over 9-byte dual-port handshake buffers, TMS1025 delayed-read input mux, `240×192` 3-pass renderer with foreground tile priority over sprites & 512-color PROM palette, and **quad TI SN76489A PSG** @ 4.0 MHz).
  - `games/ironhors/`: standalone driver for *Iron Horse* (Konami GX560 MC6809E @ 1.536 MHz with 48 KB flat ROM, **Konami 005885** video/IRQ controller with per-row horizontal scroll, double-buffered 5-byte sprites in 4 sizes, resistor-network PROM palette + 8 banks, recompiled **Z80 sound CPU** @ 3.072 MHz, and **Yamaha YM2203 OPN** with switchable discrete RC filters).
  - `games/mario/`: standalone driver for *Mario Bros.* (Nintendo TMA1 Z80 @ 4.0 MHz with split 28 KB ROM and **Zilog Z80-DMA** sprite transfer, `256×224` `ROT0` renderer with vertical POW scroll, 512 2-bpp tiles, 256 3-bpp sprites, Sanyo EZV20 resistor-network PROM palette, **M58715/Intel 8039** @ 11.0 MHz DAC sound MCU, and 3 **discrete analog circuits** for Mario/Luigi footsteps and skid).
  - `games/mikie/`: standalone driver for *Mikie* (Konami GX469 MC6809E @ 1.536 MHz with 40 KB flat ROM, 74LS259 latch & VBlank IRQ, `224×256` `ROT270` 3-pass renderer with foreground tile priority over sprites, 2-bank interleaved 16×16 sprites, resistor-network PROM palette + 8 banks, recompiled **Z80 sound CPU** @ 3.58 MHz with `sh_timer_r`, and **dual TI SN76489A PSG** at `1.79 MHz` / `3.58 MHz`).
  - `games/rallyx/`: standalone driver for *Rally-X* (Namco Z80 @ 3.072 MHz with 16 KB flat ROM and IM 2 POST / IM 0 `RST 0x30` gameplay interrupts, `288×224` `ROT0` renderer with scrolling playfield, fixed 8-column radar panel, sprite priority, and 2-pass radar-dot shadow mixer, resistor-network PROM palette, **Namco 3-voice WSG** @ 96 kHz, and clean-room **discrete `BANG` explosion circuit**).
  - `games/phoenix/`: standalone driver for *Phoenix* (Amstar Intel 8085A @ 2.75 MHz running pure 8080 opcodes over the Z80 pipeline with 16 KB flat ROM, 2-page 4 KB VRAM banking, and VBlank polling, `208×256` `ROT90` dual-tilemap renderer with scrolling BG, transparent FG, and open-collector resistor-network PROM palette, clean-room **Matsushita MN6221AA** melody synthesizer (*Für Elise* / *Romance de Amor*), **CD4006** 18-bit LFSR noise with `C24`/`C25` RC envelopes, and discrete **NE555** Effect 1/2 tone oscillators).
  - `games/contra/`: standalone driver for *Contra* (Konami GX633 banked HD6309E/MC6809 @ 3.0 MHz with 32 KB fixed + 16 × 8 KB switchable ROM banks, **Konami 007452** multiplier/divider, **dual Konami 007121** video controllers with 3 tilemaps, fixed 40-pixel HUD bar, dual sprite banks, `xBGR_555` RAM palette, 4 lookup PROMs, and `224×280` `ROT90` output, recompiled **MC6809 sound CPU** @ 1.79 MHz, and clean-room stereo **Yamaha YM2151 OPM** @ 3.579545 MHz).
  - `games/suprmrio/`: standalone driver for *Vs. Super Mario Bros.* (Nintendo VS. UniSystem **Ricoh RP2A03 / MOS 6502** @ 1.79 MHz with 32 KB flat PRG ROM and 2 KB SRAM/NVRAM, scanline-rendered **Ricoh RP2C04-0004 PPU** with fixed 64-color RGB palette, 4 KB 4-screen nametable RAM, CHR bank switching, Loopy scroll, OAM DMA, and pixel-accurate **Sprite 0 Hit**, and clean-room 5-channel **RP2A03 APU** with non-linear NES mixer).
  - `games/wboy/`: standalone driver for *Wonder Boy* (Sega System 1 `sys1pio` Z80 @ 4.0 MHz with `315-5177` dual opcode/data decryption, Z80 PIO, `256×224` scanline renderer with internal `512×224` hardware sprite-to-sprite and PROM-driven mixer collision RAM, resistor-network `BBGGGRRR` RAM palette, recompiled **Z80 sound CPU** @ 4.0 MHz, and **dual TI SN76489A PSG** at `2.0 MHz` / `4.0 MHz`).

---

## Why Static Coverage Is Never 100%

Static analysis only follows control-flow paths reachable from known entry points (reset/interrupt vectors, discovered jump tables, and previously logged runtime entries). It cannot simply scan a ROM linearly from start to finish with heuristics because classic 8-bit arcade CPUs (Z80, MC6809, M6803) are **CISC architectures with variable-length instructions and opcode prefixes** (1 to 4+ bytes, e.g. `0xCB`, `0xED`, `0xDD`/`0xFD` on Z80, or `0x10`/`0x11` and indexed postbytes on MC6809). Because almost any byte sequence decodes as valid instructions depending on the starting alignment, non-executable regions — data tables (level layouts, speeds, scores, strings), inline pointer tables (e.g. `RST 0x28`), music/sequence data, and EPROM padding (`0x00`/`0xFF`) — are indistinguishable from real code by linear scanning alone, and misinterpreting data as code would generate invalid jumps or break disassembly boundaries.

In addition, these ROMs rely heavily on dynamic indirect jumps — such as Z80 `JP (HL)` and `RST 0x28` inline tables, or MC6809 indexed indirect `JMP`/`JSR [A/B, X/Y/U]` and bank-switched dispatchers — so static analysis cannot guarantee 100% discovery of every rare code path ahead of time.

### Automatic Recompile-and-Resume (`play.bat`)

When launched via **`play.bat`**, reaching an uncompiled branch during gameplay is handled automatically:
1. `<game>.exe` appends the missing CPU address (and bank, where applicable) to **`faltantes_<game>.txt`** (or a per-CPU file such as `faltantes_<game>_sub.txt` on multi-CPU games).
2. It saves the complete machine state (CPU registers, RAM, hardware, audio chips, frame cycle offset, window mode) to **`resume_<game>.bin`** and exits with code `2`.
3. `build.py` merges the missing entry file(s) into `games/<game>/*extra_entries.txt`, regenerates and recompiles only the affected generated C unit or shard(s) inside `gen/<game>/`, and relaunches `<game>.exe --resume resume_<game>.bin`.
4. Gameplay resumes from the **exact interrupted frame**, and that code path is permanently compiled for future sessions.

> **Important:** Automatic recompile-and-resume **only** runs when launching through **`play.bat`**. If you run `<game>.exe` directly and hit an uncompiled code path, the missing address is still logged, and the executable **terminates**. Launch the game once via `play.bat` afterward to merge and recompile the new address.

---

## Configuration (`cfg/<game>.cfg`)

Each game maintains its own **`cfg/<game>.cfg`** file storing:
- Hardware DIP switches (such as lives, bonus threshold, coinage, cabinet type, and difficulty where supported by the original board).
- Video and audio settings (fullscreen mode, CRT shader, VSync, low-latency mode, window scale, audio toggle, and game-specific options such as CPU overclock).
- Gameplay keyboard and gamepad bindings.

The `.cfg` files are **self-explanatory**: every parameter is documented directly inside the file with inline comments describing its purpose and valid values. If `cfg/<game>.cfg` does not exist on startup, it is **automatically created** with default values and the interactive control setup wizard runs so you can bind your keyboard or gamepad.

To **redefine keyboard or gamepad controls**, simply **delete `cfg/<game>.cfg`** (or launch `<game>.exe --setup`) to trigger the setup wizard again.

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

**Trade-offs:** Keeping `low_latency = 1` reduces the buffering cushion that hides external background CPU/GPU spikes and may raise single-core CPU usage slightly during the short fine-wait spin or driver sync. On a busy system or with heavy `overclock` multipliers / very high resolutions (e.g. 4K CRT shader), if you ever notice occasional stutter, set **`low_latency = 0`** in `cfg/<game>.cfg` to restore driver buffering.

### Overclock (`cfg/xsleena.cfg`, `cfg/ddragon.cfg`, `cfg/ddragon2.cfg` — `overclock`)

*Xain'd Sleena* (`xsleena`), *Double Dragon* (`ddragon`), and *Double Dragon II* (`ddragon2`) suffered from noticeable slowdown on the original arcade PCBs whenever many enemies and sprites appeared on screen at once. Their `.cfg` files expose an **`overclock`** multiplier (`1` to `4`, default `1`):

- **`overclock = 1`:** Original hardware CPU speed, preserving authentic arcade slowdown.
- **`overclock = 2`–`4`:** Multiplies the main CPU cycle budget per frame (and sub CPU on *Xain'd Sleena*), greatly reducing or eliminating heavy slowdown during busy scenes while keeping game logic, video refresh, and audio speed unchanged.

### Fixed Application Hotkeys (Non-Redefinable)

| Key | Action |
| --- | --- |
| `Esc` | Quit |
| `P` | Pause / resume |
| `M` | Mute / unmute audio |
| `F2` | Hard reset |
| `F5` / `F9` | Quicksave / quickload (`quicksave_<game>.bin`) |
| `F6` | Cycle CRT filter (`Curved` → `Flat` → `Off`) |
| `F11` / `Alt+Enter` | Toggle fullscreen / windowed |
| `F12` | Save screenshot (`screenshot_<game>.ppm`) |

---

## Credits & License

- Released under the **BSD 3-Clause License** — see [LICENSE](LICENSE).
- Hardware specifications referenced from the **MAME** project (*Donkey Kong / Donkey Kong Jr.* by *Couriersud*, *Crazy Climber / Crazy Kong* by *Nicola Salmoria*, *hap*, and contributors; *Pengo* by *Nicola Salmoria* and contributors; *Ghosts'n Goblins* by *Paul Leaman* and contributors; *Xain'd Sleena* by *Carlos A. Lozano*, *Bryan McPhail*, and contributors; *Green Beret* and *Commando* by *Nicola Salmoria* and contributors; *Psychic 5* by *Jarek Parchanski*, *David Haywood*, *Luca Elia*, and contributors; *Kung-Fu Master / Irem M62* by *smf*, *David Haywood*, *Couriersud*, *Aaron Giles*, and contributors; *Black Tiger* and *Trojan / Legendary Wings* by *Paul Leaman* and contributors; *Double Dragon / Double Dragon II* by *Philip Bennett*, *Carlos A. Lozano*, *Rob Rosenbrock*, *Phil Stroffolino*, *Ernesto Corvi*, *David Haywood*, *R. Belmont*, and contributors; *Bagman* & *TMS5110A* by *Nicola Salmoria*, *Jarek Burczynski*, *Frank Palazzolo*, *Jonathan Gevaryahu*, *Couriersud*, and contributors; *Do! Run Run / Mr. Do's Castle* by *Brad Oliver*, *Nicola Salmoria*, *hap*, and contributors; *Iron Horse* by *Mirko Buffoni*, *Couriersud*, and contributors; *Mario Bros.* by *Mirko Buffoni*, *Couriersud*, and contributors; *Wonder Boy / Sega System 1* by *Jarek Parchanski*, *Nicola Salmoria*, *Mirko Buffoni*, *Aaron Giles*, and contributors — BSD-3-Clause).
- CRT shader design inspired by **`crt-geom`** (*cgwg*, *Themaister*, *DOLLS*).
