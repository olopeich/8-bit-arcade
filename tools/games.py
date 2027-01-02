"""Game registry for multi-game Z80 arcade static recompilation."""

from __future__ import annotations

from dataclasses import dataclass, field
from typing import Dict, FrozenSet, List, Tuple


@dataclass(frozen=True)
class RomEntry:
    name: str
    offset: int
    size: int
    crc32: int
    sha1: str
    reload_offset: int | None = None
    chunks: Tuple[Tuple[int, int, int], ...] | None = None


@dataclass(frozen=True)
class GameSpec:
    id: str
    title: str
    zip_name: str
    rom_dir: str
    extra_entries: str
    missing_file: str
    state_file: str
    exe_name: str
    region_sizes: Dict[str, int]
    roms: Dict[str, List[RomEntry]]
    c_units: List[Tuple[str, List[str]]]
    include_dirs: List[str]
    noreturn_rst: FrozenSet[int] = field(default_factory=lambda: frozenset({0x0028}))
    rst_skip_bytes: Tuple[Tuple[int, int], ...] = ()
    initial_seeds: Tuple[int, ...] = (0x0000, 0x0066)
    decrypt: str | None = None
    legacy_rom_dir: str | None = None
    cpu: str = "z80"
    bank_start: int = 0
    bank_end: int = 0
    bank_write_port: int | None = None
    bank_write_addr: int | None = None
    bank_layout: str | None = None
    bank_shift: int = 0
    bank_mask: int = 0xFF
    sub_cpu: str | None = None
    sub_extra_entries: str | None = None
    sub_missing_file: str | None = None
    sub_bank_start: int = 0
    sub_bank_end: int = 0
    sub_bank_write_addr: int | None = None
    sub_bank_layout: str | None = None
    sub_bank_shift: int = 0
    sub_bank_mask: int = 0xFF
    sound_cpu: str | None = None
    sound_extra_entries: str | None = None
    sound_noreturn_rst: FrozenSet[int] = field(default_factory=frozenset)
    sound_initial_seeds: Tuple[int, ...] = (0x0000, 0x0038)
    sound_rom_base: int = 0x0000
    sound_bank_layout: str | None = None
    sound_missing_file: str | None = None
    mcu_cpu: str | None = None
    mcu_extra_entries: str | None = None
    mcu_missing_file: str | None = None
    mcu_rom_base: int = 0xF000
    adpcm_cpu: str | None = None
    rom_ranges: Tuple[Tuple[int, int], ...] | None = None
    rom_base: int = 0x0000
    noreturn_calls: FrozenSet[int] = field(default_factory=frozenset)
    display_name: str = ""
    set_name: str = ""
    year: int = 0
    manufacturer: str = ""
    hardware: str = ""
    cfg_path: str = ""
    directions: int = 4
    num_buttons: int = 1
    btn1_label: str = "Jump / Action"
    btn2_label: str = "Button 2"
    btn3_label: str = "Button 3"
    has_difficulty: bool = True
    has_overclock: bool = False
    twin_stick: bool = False

    @property
    def effective_cfg_path(self) -> str:
        return self.cfg_path or f"games/{self.id}/{self.id}.cfg"


# Donkey Kong (US set 1, TKG-04) — MAME ROM_START( dkong )
DKONG_SPEC = GameSpec(
    id="dkong",
    title="Donkey Kong (US set 1)",
    zip_name="dkong.zip",
    rom_dir="rom/dkong",
    legacy_rom_dir="rom",
    extra_entries="games/dkong/extra_entries.txt",
    missing_file="faltantes_dkong.txt",
    state_file="resume_dkong.bin",
    exe_name="games/dkong.exe",
    cfg_path="games/dkong/dkong.cfg",
    display_name="Donkey Kong",
    set_name="dkong",
    year=1981,
    manufacturer="Nintendo",
    hardware="Z80 + I8035",
    directions=4,
    num_buttons=1,
    btn1_label="Jump",
    has_difficulty=False,
    has_overclock=False,
    noreturn_rst=frozenset({0x0028}),
    region_sizes={
        "maincpu": 0x4000,   # 16 KB populated (0x0000-0x3FFF)
        "soundcpu": 0x1800,  # 6 KB (s_3i_b reloaded at 0x0800, s_3j_b at 0x1000)
        "gfx1": 0x1000,      # 4 KB tiles
        "gfx2": 0x2000,      # 8 KB sprites
        "proms": 0x0300,     # 768 B PROMs
    },
    roms={
        "maincpu": [
            RomEntry("c_5et_g.bin", 0x0000, 0x1000, 0xBA70B88B, "d76ebecfea1af098d843ee7e578e480cd658ac1a"),
            RomEntry("c_5ct_g.bin", 0x1000, 0x1000, 0x5EC461EC, "acb11a8fbdbb3ab46068385fe465f681e3c824bd"),
            RomEntry("c_5bt_g.bin", 0x2000, 0x1000, 0x1C97D324, "c7966261f3a1d3296927e0b6ee1c58039fc53c1f"),
            RomEntry("c_5at_g.bin", 0x3000, 0x1000, 0xB9005AC0, "3fe3599f6fa7c496f782053ddf7bacb453d197c4"),
        ],
        "soundcpu": [
            RomEntry("s_3i_b.bin", 0x0000, 0x0800, 0x45A4ED06, "144d24464c1f9f01894eb12f846952290e6e32ef", reload_offset=0x0800),
            RomEntry("s_3j_b.bin", 0x1000, 0x0800, 0x4743FE92, "6c82b57637c0212a580591397e6a5a1718f19fd2"),
        ],
        "gfx1": [
            RomEntry("v_5h_b.bin", 0x0000, 0x0800, 0x12C8C95D, "a57ff5a231c45252a63b354137c920a1379b70a3"),
            RomEntry("v_3pt.bin",  0x0800, 0x0800, 0x15E9C5E9, "976eb1e18c74018193a35aa86cff482ebfc5cc4e"),
        ],
        "gfx2": [
            RomEntry("l_4m_b.bin", 0x0000, 0x0800, 0x59F8054D, "793dba9bf5a5fe76328acdfb90815c243d2a65f1"),
            RomEntry("l_4n_b.bin", 0x0800, 0x0800, 0x672E4714, "92e5d379f4838ac1fa44d448ce7d142dae42102f"),
            RomEntry("l_4r_b.bin", 0x1000, 0x0800, 0xFEAA59EE, "ecf95db5a20098804fc8bd59232c66e2e0ed3db4"),
            RomEntry("l_4s_b.bin", 0x1800, 0x0800, 0x20F2EF7E, "3bc482a38bf579033f50082748ee95205b0f673d"),
        ],
        "proms": [
            RomEntry("c-2k.bpr", 0x0000, 0x0100, 0xE273EDE5, "b50ec9e1837c00c20fb2a4369ec7dd0358321127"),
            RomEntry("c-2j.bpr", 0x0100, 0x0100, 0xD6412358, "f9c872da2fe8e800574ae3bf483fb3ccacc92eb3"),
            RomEntry("v-5e.bpr", 0x0200, 0x0100, 0xB869B8F5, "c2bdccbf2654b64ea55cd589fd21323a9178a660"),
        ],
    },
    c_units=[
        ("games/dkong/hw.c",         ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/dkong/i8035.c",      ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/dkong/discrete.c",   ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/dkong/audio.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/dkong/video.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/dkong/game_dkong.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/dkong"],
)

# Crazy Kong (Kyoei / Falcon, Crazy Climber HW) — MAME ROM_START( ckong )
CKONG_SPEC = GameSpec(
    id="ckong",
    title="Crazy Kong (Kyoei / Falcon)",
    zip_name="ckong.zip",
    rom_dir="rom/ckong",
    extra_entries="games/ckong/extra_entries.txt",
    missing_file="faltantes_ckong.txt",
    state_file="resume_ckong.bin",
    exe_name="games/ckong.exe",
    cfg_path="games/ckong/ckong.cfg",
    display_name="Crazy Kong",
    set_name="ckong",
    year=1981,
    manufacturer="Kyoei / Falcon",
    hardware="Z80 + AY-3-8910",
    directions=4,
    num_buttons=1,
    btn1_label="Jump",
    has_difficulty=False,
    has_overclock=False,
    noreturn_rst=frozenset({0x0028}),
    region_sizes={
        "maincpu": 0x5000,   # 20 KB populated (0x0000-0x4FFF; no ROM at 0x5000)
        "tile": 0x4000,      # 16 KB characters + sprites
        "bigsprite": 0x1000, # 4 KB big sprite tiles
        "proms": 0x0060,     # 96 B color PROMs
        "samples": 0x2000,   # 8 KB 4-bit PCM samples
    },
    roms={
        "maincpu": [
            RomEntry("falcon7",  0x0000, 0x1000, 0x2171CAC3, "7b18bfe44c32fb64b675bbbe2136344522c79b09"),
            RomEntry("falcon8",  0x1000, 0x1000, 0x88B83FF7, "4afc494cc264aaa4614da6aed02ce062d9c20850"),
            RomEntry("falcon9",  0x2000, 0x1000, 0xCFF2AF47, "1757428cefad13855a623162101ec01c04006c94"),
            RomEntry("falcon10", 0x3000, 0x1000, 0x6B2ECF23, "75098de72f9b2966534b5c3d4bfaf4893c22150a"),
            RomEntry("falcon11", 0x4000, 0x1000, 0x327DCADF, "17b2d3b9e2a82b5278a01cc972cb49705d113127"),
        ],
        "tile": [
            RomEntry("falcon6", 0x0000, 0x1000, 0xA8916DC8, "472520aae3837e6026f2a7577d3b2aff371a316c"),
            RomEntry("falcon5", 0x1000, 0x1000, 0xCD3B5DDE, "2319a2be04d70989b01f4fc703756ba6e1c1f388"),
            RomEntry("falcon4", 0x2000, 0x1000, 0xB62A0367, "8c285cbc714d7e6589bd63b3cef7c841ed1c2a4e"),
            RomEntry("falcon3", 0x3000, 0x1000, 0x61122C5E, "978b6dbec35f3adc651fddf332db17625099a92e"),
        ],
        "bigsprite": [
            RomEntry("falcon2", 0x0000, 0x0800, 0xF67C80F1, "d1fbcce1b6242f810e106ff50812636e3168ebc1"),
            RomEntry("falcon1", 0x0800, 0x0800, 0x80EB517D, "fef4111f656c58b28e7eac5aa5b5cc7e07ccb2fd"),
        ],
        "proms": [
            RomEntry("ck6v.bin", 0x0000, 0x0020, 0x751C3325, "edce2bc883996c1d72dc6c1c9f62799b162d415a"),
            RomEntry("ck6u.bin", 0x0020, 0x0020, 0xAB1940FA, "8d98e05cbaa6f55770c12e0a9a8ed9c73cc54423"),
            RomEntry("ck6t.bin", 0x0040, 0x0020, 0xB4E827A5, "31a5a5ad54417a474d22bb16c473415d99a2b6f1"),
        ],
        "samples": [
            RomEntry("falcon13", 0x0000, 0x1000, 0x5F0BCDFB, "7f79bf6de117348f606696ed7ea1937bbf926612"),
            RomEntry("falcon12", 0x1000, 0x1000, 0x9003FFBD, "fd016056aabc23957643f37230f03842294f795e"),
        ],
    },
    c_units=[
        ("games/ckong/ay8910.c",     ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ckong/audio.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ckong/hw.c",         ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/ckong/video.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ckong/game_ckong.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/ckong"],
)

# Crazy Kong Part II (Falcon, Crazy Climber HW) — MAME ROM_START( ckongpt2 )
CKONGPT2_SPEC = GameSpec(
    id="ckongpt2",
    title="Crazy Kong Part II (Falcon)",
    zip_name="ckongpt2.zip",
    rom_dir="rom/ckongpt2",
    extra_entries="games/ckongpt2/extra_entries.txt",
    missing_file="faltantes_ckongpt2.txt",
    state_file="resume_ckongpt2.bin",
    exe_name="games/ckongpt2.exe",
    cfg_path="games/ckongpt2/ckongpt2.cfg",
    display_name="Crazy Kong Part II",
    set_name="ckongpt2",
    year=1981,
    manufacturer="Falcon",
    hardware="Z80 + AY-3-8910",
    directions=4,
    num_buttons=1,
    btn1_label="Jump",
    has_difficulty=False,
    has_overclock=False,
    noreturn_rst=frozenset({0x0028}),
    region_sizes={
        "maincpu": 0x6000,   # 24 KB populated (0x0000-0x5FFF)
        "tile": 0x4000,      # 16 KB characters + sprites
        "bigsprite": 0x1000, # 4 KB big sprite tiles
        "proms": 0x0060,     # 96 B color PROMs
        "samples": 0x2000,   # 8 KB 4-bit PCM samples
    },
    roms={
        "maincpu": [
            RomEntry("7.5d",  0x0000, 0x1000, 0xB27DF032, "57f9be139c610405e3c2fddd7093dfb1277e450e"),
            RomEntry("8.5e",  0x1000, 0x1000, 0x5DC1AABA, "42b9e5946ffce7c156d114bde68f37c2c34853c4"),
            RomEntry("9.5h",  0x2000, 0x1000, 0xC9054C94, "1aa08d2501ee620759fd5c111e12f6d432c25294"),
            RomEntry("10.5k", 0x3000, 0x1000, 0x069C4797, "03be185e6914ec7f3770ce3da4eb49cdb97adc85"),
            RomEntry("11.5l", 0x4000, 0x1000, 0xAE159192, "d467256a3a366e246243e7828ff4a45d4c146e2c"),
            RomEntry("12.5n", 0x5000, 0x1000, 0x966BC9AB, "4434fc620169ffea1b1f227b61674e1daf79b54b"),
        ],
        "tile": [
            RomEntry("6.11n", 0x0000, 0x1000, 0x2DCEDD12, "dfdcfc21bcba7c8e148ee54daae511ca78c58e70"),
            RomEntry("5.11l", 0x1000, 0x1000, 0xFA7CBD91, "0208d2ebc59f3600005476b6987472685bc99d67"),
            RomEntry("4.11k", 0x2000, 0x1000, 0x3375B3BD, "a00b3c31cff123aab6ac0833aabfdd663302971a"),
            RomEntry("3.11h", 0x3000, 0x1000, 0x5655CC11, "5195e9b2a60c54280b48b32ee8248090904dbc51"),
        ],
        "bigsprite": [
            RomEntry("2.11c", 0x0000, 0x0800, 0xD1352C31, "da726a63a8be830d695afeddc1717749af8c9d47"),
            RomEntry("1.11a", 0x0800, 0x0800, 0xA7A2FDBD, "529865f8bbfbdbbf34ac39c70ef17e6d5bd0f845"),
        ],
        "proms": [
            RomEntry("prom.v6", 0x0000, 0x0020, 0xB3FC1505, "5b94adde0428a26b815c7eb9b3f3716470d349c7"),
            RomEntry("prom.u6", 0x0020, 0x0020, 0x26AADA9E, "f59645e606ea4f0dd0fc4ea47dd03f526c534941"),
            RomEntry("prom.t6", 0x0040, 0x0020, 0x676B3166, "29b9434cd34d43ea5664e436e2a24b54f8d88aac"),
        ],
        "samples": [
            RomEntry("14.5s", 0x0000, 0x1000, 0x5F0BCDFB, "7f79bf6de117348f606696ed7ea1937bbf926612"),
            RomEntry("13.5p", 0x1000, 0x1000, 0x9003FFBD, "fd016056aabc23957643f37230f03842294f795e"),
        ],
    },
    c_units=[
        ("games/ckongpt2/ay8910.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ckongpt2/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ckongpt2/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/ckongpt2/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ckongpt2/game_ckongpt2.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/ckongpt2"],
)

# Donkey Kong Jr. (US set F-2) — MAME ROM_START( dkongjr )
DKONGJR_SPEC = GameSpec(
    id="dkongjr",
    title="Donkey Kong Jr. (US set F-2)",
    zip_name="dkongjr.zip",
    rom_dir="rom/dkongjr",
    extra_entries="games/dkongjr/extra_entries.txt",
    missing_file="faltantes_dkongjr.txt",
    state_file="resume_dkongjr.bin",
    exe_name="games/dkongjr.exe",
    cfg_path="games/dkongjr/dkongjr.cfg",
    display_name="Donkey Kong Jr.",
    set_name="dkongjr",
    year=1982,
    manufacturer="Nintendo",
    hardware="Z80 + I8035",
    directions=4,
    num_buttons=1,
    btn1_label="Jump",
    has_difficulty=False,
    has_overclock=False,
    noreturn_rst=frozenset({0x0028}),
    region_sizes={
        "maincpu": 0x6000,   # 24 KB populated (0x0000-0x5FFF, interleaved ROM_CONTINUE)
        "soundcpu": 0x1000,  # 4 KB Intel 8035 program ROM
        "gfx1": 0x2000,      # 8 KB tiles (512 8x8 2bpp, 2 banks)
        "gfx2": 0x2000,      # 8 KB sprites (128 16x16 2bpp)
        "proms": 0x0300,     # 768 B PROMs
    },
    roms={
        "maincpu": [
            RomEntry(
                "djr1-c_5b_f-2.5b", 0x0000, 0x2000, 0xDEA28158,
                "08baf84ae6f9b40a2c743fe1d8c158c74a40e95a",
                chunks=((0x0000, 0x0000, 0x1000), (0x1000, 0x3000, 0x1000)),
            ),
            RomEntry(
                "djr1-c_5c_f-2.5c", 0x2000, 0x2000, 0x6FB5FAF6,
                "ce1cfde71a9e2a8b5896a6301d386f72869a1d2e",
                chunks=((0x0000, 0x2000, 0x0800), (0x0800, 0x4800, 0x0800),
                        (0x1000, 0x1000, 0x0800), (0x1800, 0x5800, 0x0800)),
            ),
            RomEntry(
                "djr1-c_5e_f-2.5e", 0x4000, 0x2000, 0xD042B6A8,
                "57ac237d273496b44220b4437118115ef11dbd9f",
                chunks=((0x0000, 0x4000, 0x0800), (0x0800, 0x2800, 0x0800),
                        (0x1000, 0x5000, 0x0800), (0x1800, 0x1800, 0x0800)),
            ),
        ],
        "soundcpu": [
            RomEntry("djr1-c_3h.3h", 0x0000, 0x1000, 0x715DA5F8, "f708c3fd374da65cbd9fe2e191152f5d865414a0"),
        ],
        "gfx1": [
            RomEntry("djr1-v.3n", 0x0000, 0x1000, 0x8D51ACA9, "64887564b079d98e98aafa53835e398f34fe4e3f"),
            RomEntry("djr1-v.3p", 0x1000, 0x1000, 0x4EF64BA5, "41a7a4005087951f57f62c9751d62a8c495e6bb3"),
        ],
        "gfx2": [
            RomEntry("djr1-v_7c.7c", 0x0000, 0x0800, 0xDC7F4164, "07a6242e95b5c3b8dfdcd4b4950f463dba16dd77"),
            RomEntry("djr1-v_7d.7d", 0x0800, 0x0800, 0x0CE7DCF6, "0654b77526c49f0dfa077ac4f1f69cf5cb2e2f64"),
            RomEntry("djr1-v_7e.7e", 0x1000, 0x0800, 0x24D1FF17, "696854bf3dc5447d33b4815db357e6ce3834d867"),
            RomEntry("djr1-v_7f.7f", 0x1800, 0x0800, 0x0F8C083F, "0b688ae9da296b2447fffa5e135fd6a56ec3e790"),
        ],
        "proms": [
            RomEntry("djr1-c-2e.2e", 0x0000, 0x0100, 0x463DC7AD, "b2c9f22facc8885be2d953b056eb8dcddd4f34cb"),
            RomEntry("djr1-c-2f.2f", 0x0100, 0x0100, 0x47BA0042, "dbec3f4b8013628c5b8f83162e5f8b1f82f6ee5f"),
            RomEntry("djr1-v-2n.2n", 0x0200, 0x0100, 0xDBF185BF, "2697a991a4afdf079dd0b7e732f71c7618f43b70"),
        ],
    },
    c_units=[
        ("games/dkongjr/hw.c",           ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/dkongjr/i8035.c",        ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/dkongjr/discrete.c",     ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/dkongjr/audio.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/dkongjr/video.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/dkongjr/game_dkongjr.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/dkongjr"],
)

# Pengo (Japan, Sega 315-5010 encrypted Z80, rev C) — MAME ROM_START( pengoja )
PENGO_SPEC = GameSpec(
    id="pengo",
    title="Pengo (Japan, 315-5010, rev C)",
    zip_name="pengo.zip",
    rom_dir="rom/pengo",
    extra_entries="games/pengo/extra_entries.txt",
    missing_file="faltantes_pengo.txt",
    state_file="resume_pengo.bin",
    exe_name="games/pengo.exe",
    cfg_path="games/pengo/pengo.cfg",
    display_name="Pengo",
    set_name="pengo",
    year=1982,
    manufacturer="Sega",
    hardware="Z80 (315-5010) + Namco WSG",
    directions=4,
    num_buttons=1,
    btn1_label="Push Block",
    has_difficulty=False,
    has_overclock=False,
    noreturn_rst=frozenset(),
    initial_seeds=(0x0000, 0x0038),
    decrypt="sega_315_5010",
    region_sizes={
        "maincpu": 0x8000, # 32 KB encrypted program ROM (Sega 315-5010)
        "gfx1": 0x4000,    # 16 KB (2 banks of tiles + 2 banks of sprites)
        "proms": 0x0420,   # 32 B palette + 1024 B color lookup table
        "namco": 0x0200,   # 256 B waveform PROM + 256 B timing (unused)
    },
    roms={
        "maincpu": [
            RomEntry("epr-1689c.ic8",  0x0000, 0x1000, 0xF37066A8, "0930de17a763a527057f60783a92662b09554426"),
            RomEntry("epr-1690b.ic7",  0x1000, 0x1000, 0xBAF48143, "4c97529e61eeca5d94938b1dfbeac41bf8cbaf7d"),
            RomEntry("epr-1691b.ic15", 0x2000, 0x1000, 0xADF0EBA0, "c8949fbdbfe5023ee17a789ef60205e834a76c81"),
            RomEntry("epr-1692b.ic14", 0x3000, 0x1000, 0xA086D60F, "7079769d14dfe3873ffe29623ba0a93413706c6d"),
            RomEntry("epr-1693b.ic21", 0x4000, 0x1000, 0xB72084EC, "c0508951c2ad8dc31481be8b3bfee2063e3fb0d7"),
            RomEntry("epr-1694b.ic20", 0x5000, 0x1000, 0x94194A89, "7b47aec61593efd758e2a031f72a854bb0ba8af1"),
            RomEntry("epr-5118b.ic32", 0x6000, 0x1000, 0xAF7B12C4, "207ed466546f40ca60a38031b83aef61446902e2"),
            RomEntry("epr-5119c.ic31", 0x7000, 0x1000, 0x933950FE, "fec7236b3dee2ea6e39c68440a6d2d9e3f72675a"),
        ],
        "gfx1": [
            RomEntry(
                "epr-1640.ic92", 0x0000, 0x2000, 0xD7EEC6CD,
                "e542bcc28f292be9a0a29d949de726e0b55e654a",
                chunks=((0x0000, 0x0000, 0x1000), (0x1000, 0x2000, 0x1000)),
            ),
            RomEntry(
                "epr-1695.ic105", 0x1000, 0x2000, 0x5BFD26E9,
                "bdec535e486b43a8f5550334beff423eeace10b2",
                chunks=((0x0000, 0x1000, 0x1000), (0x1000, 0x3000, 0x1000)),
            ),
        ],
        "proms": [
            RomEntry("pr1633.ic78", 0x0000, 0x0020, 0x3A5844EC, "680eab0e1204c9b74adc11588461651b474021bb"),
            RomEntry("pr1634.ic88", 0x0020, 0x0400, 0x766B139B, "3fcd66610fcaee814953a115bf5e04788923181f"),
        ],
        "namco": [
            RomEntry("pr1635.ic51", 0x0000, 0x0100, 0xC29DEA27, "563c9770028fe39188e62630711589d6ed242a66"),
            RomEntry("pr1636.ic70", 0x0100, 0x0100, 0x77245B66, "0c4d0bee858b97632411c440bea6948a74759746"),
        ],
    },
    c_units=[
        ("games/pengo/hw.c",         ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/pengo/namco_wsg.c",  ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/pengo/audio.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/pengo/video.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/pengo/game_pengo.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/pengo"],
)

# Ghosts'n Goblins (World? set 2, Capcom MC6809 + Z80 sound) — MAME ROM_START( gngb )
GNG_SPEC = GameSpec(
    id="gng",
    title="Ghosts'n Goblins (World? set 2)",
    zip_name="gng.zip",
    rom_dir="rom/gng",
    extra_entries="games/gng/extra_entries.txt",
    missing_file="faltantes_gng.txt",
    state_file="resume_gng.bin",
    exe_name="games/gng.exe",
    cfg_path="games/gng/gng.cfg",
    display_name="Ghosts'n Goblins",
    set_name="gng",
    year=1985,
    manufacturer="Capcom",
    hardware="MC6809 + Z80 + YM2203",
    directions=4,
    num_buttons=2,
    btn1_label="Fire / Weapon",
    btn2_label="Jump",
    has_difficulty=True,
    has_overclock=False,
    cpu="m6809",
    bank_start=0x4000,
    bank_end=0x6000,
    bank_write_addr=0x3E00,
    bank_layout="gng",
    sound_cpu="z80",
    sound_extra_entries="games/gng/sound_extra_entries.txt",
    sound_noreturn_rst=frozenset({0x0030}),
    sound_initial_seeds=(0x0000, 0x0038),
    region_sizes={
        "maincpu":  0x18000,  # gg4 (0x4000-0x7FFF), gg3 (0x8000-0xFFFF), gg5 (banks 0..3)
        "audiocpu": 0x08000,  # gg2 (Z80 sound CPU, 32 KB)
        "chars":    0x04000,  # gg1 (8x8 FG chars, 2bpp)
        "tiles":    0x18000,  # gg11..gg6 (16x16 BG tiles, 3bpp)
        "sprites":  0x20000,  # gg17..gg12 (16x16 sprites, 4bpp, ERASEFF)
    },
    roms={
        "maincpu": [
            RomEntry("gg4.bin", 0x04000, 0x4000, 0x66606BEB, "4c640f49be93c7d2b12d4d4c56c56e74099b6c2f"),
            RomEntry("gg3.bin", 0x08000, 0x8000, 0x9E01C65E, "a87880d87c64a6d61313c3bc69c8d49511e0f9c3"),
            RomEntry("gg5.bin", 0x10000, 0x8000, 0xD6397B2B, "39aa3cb8c229e60ac0ac410ff61e0c09dba78501"),
        ],
        "audiocpu": [
            RomEntry("gg2.bin", 0x00000, 0x8000, 0x615F5B6F, "7ef9ec5c2072e21c787a6bbf700033f50c759c1d"),
        ],
        "chars": [
            RomEntry("gg1.bin", 0x00000, 0x4000, 0xECFCCF07, "0a1518e19a2e0a4cc3dde4b9568202ea911b5ece"),
        ],
        "tiles": [
            RomEntry("gg11.bin", 0x00000, 0x4000, 0xDDD56FA9, "f9d77eee5e2738b7e83ba02fcc55dd480391479f"),
            RomEntry("gg10.bin", 0x04000, 0x4000, 0x7302529D, "8434c994cc55d2586641f3b90b6b15fd65dfb67c"),
            RomEntry("gg9.bin",  0x08000, 0x4000, 0x20035BDA, "bbb1fba0eb19471f66d29526fa8423ccb047bd63"),
            RomEntry("gg8.bin",  0x0C000, 0x4000, 0xF12BA271, "1c42fa02cb27b35d10c3f7f036005e747f9f6b79"),
            RomEntry("gg7.bin",  0x10000, 0x4000, 0xE525207D, "1947f159189b3a53f1251d8653b6e7c65c91fc3c"),
            RomEntry("gg6.bin",  0x14000, 0x4000, 0x2D77E9B2, "944da1ce29a18bf0fc8deff78bceacba0bf23a07"),
        ],
        "sprites": [
            RomEntry("gg17.bin", 0x00000, 0x4000, 0x93E50A8F, "42d367f57bb2fdf60a0445ac1533da99cfeaa617"),
            RomEntry("gg16.bin", 0x04000, 0x4000, 0x06D7E5CA, "9e06012bcd82f98fad43de666ef9a75979d940ab"),
            RomEntry("gg15.bin", 0x08000, 0x4000, 0xBC1FE02D, "e3a1421d465b87148ffa94f5673b2307f0246afe"),
            RomEntry("gg14.bin", 0x10000, 0x4000, 0x6AAF12F9, "207a7407288182a4f3eddaea634c6a6452131182"),
            RomEntry("gg13.bin", 0x14000, 0x4000, 0xE80C3FCA, "cb641c25bb04b970b2cbeca41adb792bbe142fb5"),
            RomEntry("gg12.bin", 0x18000, 0x4000, 0x7780A925, "3f129ca6d695548b659955fe538584bd9ac2ff17"),
        ],
    },
    c_units=[
        ("games/gng/hw.c",       ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/gng/video.c",    ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/gng/ym2203.c",   ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/gng/audio.c",    ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/gng/game_gng.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/gng"],
)

# Xain'd Sleena (World, Technos 1986, dual MC6809 + MC6809 sound + MC68705P5S) — MAME ROM_START( xsleena )
XSLEENA_SPEC = GameSpec(
    id="xsleena",
    title="Xain'd Sleena (World)",
    zip_name="xsleena.zip",
    rom_dir="rom/xsleena",
    extra_entries="games/xsleena/extra_entries.txt",
    missing_file="faltantes_xsleena.txt",
    state_file="resume_xsleena.bin",
    exe_name="games/xsleena.exe",
    cfg_path="games/xsleena/xsleena.cfg",
    display_name="Xain'd Sleena",
    set_name="xsleena",
    year=1986,
    manufacturer="Technos Japan",
    hardware="Dual MC6809 + MC6809 + YM2203",
    directions=4,
    num_buttons=2,
    btn1_label="Fire",
    btn2_label="Jump",
    has_difficulty=True,
    has_overclock=True,
    cpu="m6809_dual",
    bank_start=0x4000,
    bank_end=0x8000,
    bank_write_addr=0x3A0F,
    bank_layout="xsleena",
    bank_shift=3,
    bank_mask=1,
    sub_cpu="m6809",
    sub_extra_entries="games/xsleena/sub_extra_entries.txt",
    sub_missing_file="faltantes_xsleena_sub.txt",
    sub_bank_start=0x4000,
    sub_bank_end=0x8000,
    sub_bank_write_addr=0x3000,
    sub_bank_layout="xsleena",
    sub_bank_shift=0,
    sub_bank_mask=1,
    sound_cpu="m6809",
    sound_extra_entries="games/xsleena/sound_extra_entries.txt",
    region_sizes={
        "maincpu":  0x14000,  # p9-08.ic66 (0x8000-0xFFFF), pa-09.ic65 (banks 0..1 @ 0x4000-0x7FFF)
        "sub":      0x14000,  # p1-0.ic29 (0x8000-0xFFFF), p0-0.ic15 (banks 0..1 @ 0x4000-0x7FFF)
        "audiocpu": 0x10000,  # p2-0.ic49 (0x8000-0xFFFF)
        "mcu":      0x00800,  # pz-0.113 (MC68705P5S)
        "gfx1":     0x08000,  # pb-0.ic24 (chars)
        "gfx2":     0x40000,  # pk..pf (bgtiles 0)
        "gfx3":     0x40000,  # p5..p8 (bgtiles 1, sparse)
        "gfx4":     0x40000,  # po..pj (sprites)
        "proms":    0x00100,  # pt-0.ic59 (unused priority PROM)
    },
    roms={
        "maincpu": [
            RomEntry("p9-08.ic66", 0x08000, 0x8000, 0x5179AE3F, "9e4e2825e56b090aa759b0da39ccb17ccd77ede2"),
            RomEntry(
                "pa-09.ic65", 0x04000, 0x8000, 0x10A7C800,
                "f19201fe1414faed649b8e49416025aae44bcb6c",
                chunks=((0x0000, 0x04000, 0x4000), (0x4000, 0x10000, 0x4000)),
            ),
        ],
        "sub": [
            RomEntry("p1-0.ic29", 0x08000, 0x8000, 0xA1A860E2, "fb2b152bfafc44608039774436ddf3b17eed979c"),
            RomEntry(
                "p0-0.ic15", 0x04000, 0x8000, 0x948B9757,
                "3ea840cc47ae6a66f3e5f6a2f3e88475dcfe1840",
                chunks=((0x0000, 0x04000, 0x4000), (0x4000, 0x10000, 0x4000)),
            ),
        ],
        "audiocpu": [
            RomEntry("p2-0.ic49", 0x08000, 0x8000, 0xA5318CB8, "35fb28c5598e39f22552bb036ae356b78422f080"),
        ],
        "mcu": [
            RomEntry("pz-0.113", 0x00000, 0x0800, 0xA432A907, "4708a40e3a82dec2c5a64bc5da884a37d503cb6b"),
        ],
        "gfx1": [
            RomEntry("pb-0.ic24", 0x00000, 0x8000, 0x83C00DD8, "8e9b19281039b63072270c7a63d9fb30cda570fd"),
        ],
        "gfx2": [
            RomEntry("pk-0.ic136", 0x00000, 0x8000, 0x11EB4247, "5d2f1fa07b8fb1c6bebfdb02c39282d29813791b"),
            RomEntry("pl-0.ic135", 0x08000, 0x8000, 0x422B536E, "d5985c0bd1c840cb6f0da6b177a2caaff6db5a04"),
            RomEntry("pm-0.ic134", 0x10000, 0x8000, 0x828C1B0C, "cb9b64073b0ade3885f61545191db4c445e3066b"),
            RomEntry("pn-0.ic133", 0x18000, 0x8000, 0xD37939E0, "301d9f6720857c64a4e070444a07a38138ddd4ef"),
            RomEntry("pc-0.ic114", 0x20000, 0x8000, 0x8F0AA1A7, "be3fdb6204b77dba28b14c5b880d65d7c1d6a161"),
            RomEntry("pd-0.ic113", 0x28000, 0x8000, 0x45681910, "60c3eb4bc08bf11bf09bcd27549c6427fafbb1fb"),
            RomEntry("pe-0.ic112", 0x30000, 0x8000, 0xA8EEABC8, "e5dc31df0b223b65144af3602be5bcb2ff9eebbd"),
            RomEntry("pf-0.ic111", 0x38000, 0x8000, 0xE59A2F27, "4643cea85f8613c36b416f46f9d1753fa9839237"),
        ],
        "gfx3": [
            RomEntry("p5-0.ic44", 0x00000, 0x8000, 0x5C6C453C, "68c0028d15da8f5e53f09e3d154d18cd9f219601"),
            RomEntry("p4-0.ic45", 0x08000, 0x8000, 0x59D87A9A, "f23cb9a9d6c6249a8a1f8e2acbc235086b008c7b"),
            RomEntry("p3-0.ic46", 0x10000, 0x8000, 0x84884A2E, "5087010a72226e91a084a61b5089c110dba7e933"),
            RomEntry("p6-0.ic43", 0x20000, 0x8000, 0x8D637639, "301a7893de8f1bb526f5075e2af8203b8af4b0d3"),
            RomEntry("p7-0.ic42", 0x28000, 0x8000, 0x71EEC4E6, "3417c52a39a6fc43c51ad707168180f54153177a"),
            RomEntry("p8-0.ic41", 0x30000, 0x8000, 0x7FC9704F, "b6f353fb7fec58f68b9e28be2aa29146ac64ffd4"),
        ],
        "gfx4": [
            RomEntry("po-0.ic131", 0x00000, 0x8000, 0x252976AE, "534c9148d33e453f3541543a8c0eb4afc59c7de8"),
            RomEntry("pp-0.ic130", 0x08000, 0x8000, 0xE6F1E8D5, "2ee0227361d1f1358f5b5964dab7e691243cd9ae"),
            RomEntry("pq-0.ic129", 0x10000, 0x8000, 0x785381ED, "95bf4eb29830c589a9793a4138e645e5b77f0c06"),
            RomEntry("pr-0.ic128", 0x18000, 0x8000, 0x59754E3D, "d1781dbc83965fc84492f7282d6813507ba1e81b"),
            RomEntry("pg-0.ic109", 0x20000, 0x8000, 0x4D977F33, "30b446ddb2f32354334ea780c435f2407d128808"),
            RomEntry("ph-0.ic108", 0x28000, 0x8000, 0x3F3B62A0, "ab7e8f0ff707771401e679b6151ad0ea85cfc792"),
            RomEntry("pi-0.ic107", 0x30000, 0x8000, 0x76641EE3, "8fba0fa6639e7bdfb3f7be5e945a55b64411d242"),
            RomEntry("pj-0.ic106", 0x38000, 0x8000, 0x37671F36, "1494eec4ecde9ae1f1101aa13eb301b3f3d06602"),
        ],
        "proms": [
            RomEntry("pt-0.ic59", 0x00000, 0x0100, 0xFED32888, "4e9330456b20f7198c1e27ca1ae7200f25595599"),
        ],
    },
    c_units=[
        ("games/xsleena/hw.c",               ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/xsleena/video.c",            ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/xsleena/ym2203.c",           ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/xsleena/audio.c",            ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/xsleena/cpu_host_xsleena.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/xsleena/game_xsleena.c",     ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/xsleena"],
)

# Green Beret (Konami GX577, 1985) — MAME ROM_START( gberet )
GBERET_SPEC = GameSpec(
    id="gberet",
    title="Green Beret (Konami GX577)",
    zip_name="gberet.zip",
    rom_dir="rom/gberet",
    extra_entries="games/gberet/extra_entries.txt",
    missing_file="faltantes_gberet.txt",
    state_file="resume_gberet.bin",
    exe_name="games/gberet.exe",
    cfg_path="games/gberet/gberet.cfg",
    display_name="Green Beret",
    set_name="gberet",
    year=1985,
    manufacturer="Konami",
    hardware="Z80 + SN76489",
    directions=4,
    num_buttons=2,
    btn1_label="Knife / Attack",
    btn2_label="Special Weapon",
    has_difficulty=True,
    has_overclock=False,
    noreturn_rst=frozenset({0x0030}),
    initial_seeds=(0x0000, 0x0038, 0x0066),
    region_sizes={
        "maincpu": 0x0C000,  # 48 KB linear Z80 program ROM (0x0000-0xBFFF)
        "tiles":   0x04000,  # 16 KB 8x8 4bpp packed MSB tiles (512 tiles)
        "sprites": 0x10000,  # 64 KB 16x16 4bpp 2x2 packed MSB sprites (512 sprites)
        "proms":   0x00220,  # 32 B palette + 256 B tile LUT + 256 B sprite LUT
    },
    roms={
        "maincpu": [
            RomEntry("577l03.10c", 0x0000, 0x4000, 0xAE29E4FF, "5c66de1403c5df5b6647bb37e26070ffd33590e8"),
            RomEntry("577l02.8c",  0x4000, 0x4000, 0x240836A5, "b76f3789f152198bf8a9a366378d664e683c6c9d"),
            RomEntry("577l01.7c",  0x8000, 0x4000, 0x41FA3E1F, "90d1463e16b0f52c01078be044ce3672d4acebff"),
        ],
        "tiles": [
            RomEntry("577l07.3f",  0x0000, 0x4000, 0x4DA7BD1B, "54adba9ae086852902d78ab36039498aae50d7a9"),
        ],
        "sprites": [
            RomEntry("577l06.5e",  0x0000, 0x4000, 0x0F1CB0CA, "094004e70c05df8cd486d0854c258fa766e2925d"),
            RomEntry("577l05.4e",  0x4000, 0x4000, 0x523A8B66, "5f2bcf2b702fe05f8a022b6284cb2d0a5b5f222f"),
            RomEntry("577l08.4f",  0x8000, 0x4000, 0x883933A4, "b565842edf09feeb2c4ac44ad58331757586b6aa"),
            RomEntry("577l04.3e",  0xC000, 0x4000, 0xCCECDA4C, "cac053cab68cb420edd408ce032143db7abc29f5"),
        ],
        "proms": [
            RomEntry("577h09.2f",  0x0000, 0x0020, 0xC15E7C80, "c0e8a01e63ed8cf20b33456b68890313b387ad23"),
            RomEntry("577h11.6f",  0x0020, 0x0100, 0x2A1A992B, "77cff7c9c8433f999a87776021935864cf9dccb4"),
            RomEntry("577h10.5f",  0x0120, 0x0100, 0xE9DE1E53, "406b8dfe54e6176082005cc5545e79c098672547"),
        ],
    },
    c_units=[
        ("games/gberet/sn76489.c",     ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/gberet/audio.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/gberet/hw.c",          ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/gberet/video.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/gberet/game_gberet.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/gberet"],
)

# Commando (World, Capcom 85605, 1985) — MAME ROM_START( commando )
COMMANDO_SPEC = GameSpec(
    id="commando",
    title="Commando (World, Capcom 1985)",
    zip_name="commando.zip",
    rom_dir="rom/commando",
    extra_entries="games/commando/extra_entries.txt",
    missing_file="faltantes_commando.txt",
    state_file="resume_commando.bin",
    exe_name="games/commando.exe",
    cfg_path="games/commando/commando.cfg",
    display_name="Commando",
    set_name="commando",
    year=1985,
    manufacturer="Capcom",
    hardware="Dual Z80 + 2x YM2203",
    directions=4,
    num_buttons=2,
    btn1_label="Fire / Rifle",
    btn2_label="Grenade",
    has_difficulty=True,
    has_overclock=False,
    cpu="z80",
    decrypt="commando",
    noreturn_rst=frozenset({0x0030}),
    initial_seeds=(0x0000, 0x0008, 0x0010),
    sound_cpu="z80",
    sound_extra_entries="games/commando/sound_extra_entries.txt",
    sound_noreturn_rst=frozenset({0x0030}),
    sound_initial_seeds=(0x0000, 0x0038),
    region_sizes={
        "maincpu":  0x0C000, # 48 KB Z80A program ROM (opcodes bit-swapped)
        "audiocpu": 0x04000, # 16 KB Z80A sound ROM
        "chars":    0x04000, # 16 KB 8x8 2bpp foreground chars
        "tiles":    0x18000, # 96 KB 16x16 3bpp background tiles
        "sprites":  0x18000, # 96 KB 16x16 4bpp sprites
        "irqprom":  0x00100, # 256 B interrupt timing PROM (vtb5.6l)
        "proms":    0x00500, # RGB 4-4-4 PROMs + unused selector/timing PROMs
    },
    roms={
        "maincpu": [
            RomEntry("cm04.9m",  0x0000, 0x8000, 0x8438B694, "e154478d8f1b635355bd777370acabe49cb9d309"),
            RomEntry("cm03.8m",  0x8000, 0x4000, 0x35486542, "531a85c9e03970ce037be84f2240c2df6f6e3ec1"),
        ],
        "audiocpu": [
            RomEntry("cm02.9f",  0x0000, 0x4000, 0xF9CC4A74, "ee8dd73919c6f47f62cc6d999de9510db9f79b8f"),
        ],
        "chars": [
            RomEntry("vt01.5d",  0x0000, 0x4000, 0x505726E0, "2435c87c9c9d78a6e703cf0e1f6a0288207fcd4c"),
        ],
        "tiles": [
            RomEntry("vt11.5a",  0x00000, 0x4000, 0x7B2E1B48, "5d49e1d8146e4ef744445b68f35677302e875a85"),
            RomEntry("vt12.6a",  0x04000, 0x4000, 0x81B417D3, "5ec7e3f0c8069384a5f6eb39232c228b9d7b8c0c"),
            RomEntry("vt13.7a",  0x08000, 0x4000, 0x5612DBD2, "9e4e1a22b6cbf60607b9a81dae34482ae55f7c47"),
            RomEntry("vt14.8a",  0x0C000, 0x4000, 0x2B2DEE36, "8792278464fa3da47176582025f6673a15a581e2"),
            RomEntry("vt15.9a",  0x10000, 0x4000, 0xDE70BABF, "6717e23baf55f84d3143fb432140a7c3e102ac26"),
            RomEntry("vt16.10a", 0x14000, 0x4000, 0x14178237, "f896e71c7004349c9a46155edfd9f0aaa186065d"),
        ],
        "sprites": [
            RomEntry("vt05.7e",  0x00000, 0x4000, 0x79F16E3D, "04e1f03a4d6b4cc2b81bce3a290bbb95de900d35"),
            RomEntry("vt06.8e",  0x04000, 0x4000, 0x26FEE521, "2fbfc73ee860f72a20229a01d4da9f5cc2e858d3"),
            RomEntry("vt07.9e",  0x08000, 0x4000, 0xCA88BDFD, "548b05460bc7983cc81f15c70e87f47d10db2812"),
            RomEntry("vt08.7h",  0x0C000, 0x4000, 0x2019C883, "883c0156ceab99f4849fe36972c4162b4ac8c216"),
            RomEntry("vt09.8h",  0x10000, 0x4000, 0x98703982, "ba9a9b0dcadd4f52502828408c4a19b0bd518351"),
            RomEntry("vt10.9h",  0x14000, 0x4000, 0xF069D2F8, "2c92300a9407470b34965021de882f1f7a84730c"),
        ],
        "irqprom": [
            RomEntry("vtb5.6l",  0x00000, 0x0100, 0x712AC508, "5349d722ab6733afdda65f6e0a98322f0d515e86"),
        ],
        "proms": [
            RomEntry("vtb1.1d",  0x00000, 0x0100, 0x3ABA15A1, "8b057f6e26155dd9e48bde182e680fce4519f600"),
            RomEntry("vtb2.2d",  0x00100, 0x0100, 0x88865754, "ca6dddca98baf00a65b2fb70b69cf4704ef8c831"),
            RomEntry("vtb3.3d",  0x00200, 0x0100, 0x4C14C3F6, "644ac17c7413f094ec9a15cba87bbd421b26321f"),
            RomEntry("vtb4.1h",  0x00300, 0x0100, 0xB388C246, "038f9851699331ad887b6281a9df053dca3db8fd"),
            RomEntry("vtb6.6e",  0x00400, 0x0100, 0x0EAF5158, "bafd4108708f66cd7b280e47152b108f3e254fc9"),
        ],
    },
    c_units=[
        ("games/commando/ym2203.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/commando/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/commando/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/commando/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/commando/game_commando.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/commando"],
)

# Psychic 5 (Japan, Jaleco / NMK 1987) — MAME ROM_START( psychic5j )
PSYCHIC5_SPEC = GameSpec(
    id="psychic5",
    title="Psychic 5 (Japan, Jaleco 1987)",
    zip_name="psychic5.zip",
    rom_dir="rom/psychic5",
    extra_entries="games/psychic5/extra_entries.txt",
    missing_file="faltantes_psychic5.txt",
    state_file="resume_psychic5.bin",
    exe_name="games/psychic5.exe",
    cfg_path="games/psychic5/psychic5.cfg",
    display_name="Psychic 5",
    set_name="psychic5",
    year=1987,
    manufacturer="Jaleco / NMK",
    hardware="Dual Z80 + 2x YM2203",
    directions=4,
    num_buttons=2,
    btn1_label="Attack / Hammer",
    btn2_label="Jump",
    has_difficulty=True,
    has_overclock=False,
    cpu="z80",
    noreturn_rst=frozenset(),
    initial_seeds=(0x0000, 0x0008, 0x0010),
    sound_cpu="z80",
    sound_extra_entries="games/psychic5/sound_extra_entries.txt",
    sound_noreturn_rst=frozenset(),
    sound_initial_seeds=(0x0000, 0x0038),
    region_sizes={
        "maincpu":  0x08000, # 32 KB fixed Z80 code ROM (p5d)
        "bankrom":  0x10000, # 64 KB banked data ROM (p5e, 4 x 16 KB)
        "audiocpu": 0x08000, # 32 KB Z80 sound ROM (p5a)
        "gfx1":     0x20000, # 128 KB 16x16 4bpp sprites
        "gfx2":     0x20000, # 128 KB 16x16 4bpp BG tiles
        "gfx3":     0x08000, # 32 KB 8x8 4bpp FG chars
        "proms":    0x00600, # my10.7l + my09.3t
    },
    roms={
        "maincpu": [
            RomEntry("p5d",     0x00000, 0x08000, 0x90259249, "ac2d8dd95f6c04b6ad726136931e37dcd537e977"),
        ],
        "bankrom": [
            RomEntry("p5e",     0x00000, 0x10000, 0x72298F34, "725be2fbf5f3622f646c0fb8e6677cbddf0b1fc2"),
        ],
        "audiocpu": [
            RomEntry("p5a",     0x00000, 0x08000, 0x50060ECD, "e6051fb4a1fa9429cfb6084e8a5dfe994a08280b"),
        ],
        "gfx1": [
            RomEntry("p5b",     0x00000, 0x10000, 0x7E3F87D4, "b8e7fa3f96d2e3937e4cb530f105bb84d5743b43"),
            RomEntry("p5c",     0x10000, 0x10000, 0x8710FEDB, "c7e8dc6b733e4ecce37d56fc429c00ade8736ff3"),
        ],
        "gfx2": [
            RomEntry("p5g",     0x00000, 0x10000, 0xF9262F32, "bae2dc77be7024bd85f213e4da746c5903db6ea5"),
            RomEntry("p5h",     0x10000, 0x10000, 0xC411171A, "d5893563715ba231e42b084b88f5176bb94a4da9"),
        ],
        "gfx3": [
            RomEntry("p5f",     0x00000, 0x08000, 0x04D7E21C, "6046c506bdedc233e3730f90c7897e847bec8758"),
        ],
        "proms": [
            RomEntry("my10.7l", 0x00000, 0x00200, 0x6A7D13C0, "2a835a4ac1acb7663d0b915d0339af9800284da6"),
            RomEntry("my09.3t", 0x00200, 0x00400, 0x59E44236, "f53d99694fa5acd7cc51dd78e09f0d2ef730e7a4"),
        ],
    },
    c_units=[
        ("games/psychic5/ym2203.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/psychic5/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/psychic5/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/psychic5/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/psychic5/game_psychic5.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/psychic5"],
)

# Kung-Fu Master (World, Irem M62 1984, Z80 + M6803 sound + 2x AY-3-8910 + 2x MSM5205) — MAME ROM_START( kungfum )
KUNGFUM_SPEC = GameSpec(
    id="kungfum",
    title="Kung-Fu Master (World)",
    zip_name="kungfum.zip",
    rom_dir="rom/kungfum",
    extra_entries="games/kungfum/extra_entries.txt",
    missing_file="faltantes_kungfum.txt",
    state_file="resume_kungfum.bin",
    exe_name="games/kungfum.exe",
    cfg_path="games/kungfum/kungfum.cfg",
    display_name="Kung-Fu Master",
    set_name="kungfum",
    year=1984,
    manufacturer="Irem",
    hardware="Z80 + M6803 + AY + MSM5205",
    directions=4,
    num_buttons=2,
    btn1_label="Punch",
    btn2_label="Kick",
    has_difficulty=True,
    has_overclock=False,
    cpu="z80",
    sound_cpu="m6803",
    sound_extra_entries="games/kungfum/sound_extra_entries.txt",
    sound_rom_base=0xE000,
    noreturn_rst=frozenset(),
    initial_seeds=(0x0000, 0x0038, 0x0066),
    region_sizes={
        "maincpu":         0x08000,  # a-4e-c.bin + a-4d-c.bin (32 KB flat)
        "audiocpu":        0x10000,  # a-3e-.bin @ A000, a-3f-.bin @ C000, a-3h-.bin @ E000
        "gfx1":            0x06000,  # characters (8x8x3 planar)
        "gfx2":            0x18000,  # sprites (16x16x3 planar)
        "spr_height_prom": 0x00020,  # b-5f-.bin
        "spr_color_proms": 0x00300,  # b-1m/1n/1l
        "chr_color_proms": 0x00300,  # g-1j/1f/1h
        "timing":          0x00100,  # b-6f-.bin
    },
    roms={
        "maincpu": [
            RomEntry("a-4e-c.bin", 0x00000, 0x4000, 0xB6E2D083, "17e2cfe2b9d6121239803aba7132918e54ae02bf"),
            RomEntry("a-4d-c.bin", 0x04000, 0x4000, 0x7532918E, "9d513d5a3b99cc54c4491371cd44af048ef0fb33"),
        ],
        "audiocpu": [
            RomEntry("a-3e-.bin",  0x0A000, 0x2000, 0x58E87AB0, "3b03c101fec58eac13fc309a78df9a2cd44f7604"),
            RomEntry("a-3f-.bin",  0x0C000, 0x2000, 0xC81E31EA, "f0fc58b929188c8802cd85549bdf9f4566e6a677"),
            RomEntry("a-3h-.bin",  0x0E000, 0x2000, 0xD99FB995, "caa6acdbc3b02d248fd123be95ea6fdcb4f35b59"),
        ],
        "gfx1": [
            RomEntry("g-4c-a.bin", 0x00000, 0x2000, 0x6B2CC9C8, "ba7c902d08c21a1e33f450406bfbfa35abde3b3f"),
            RomEntry("g-4d-a.bin", 0x02000, 0x2000, 0xC648F558, "7cc085d8dc4a770d2828e39859b7b18e80148a00"),
            RomEntry("g-4e-a.bin", 0x04000, 0x2000, 0xFBE9276E, "84181c8da79e2c92af04aef3ab5d23f70969dad8"),
        ],
        "gfx2": [
            RomEntry("b-4k-.bin",  0x00000, 0x2000, 0x16FB5150, "a49faf617f948d3ccec2bc6ef97bd399f0958f65"),
            RomEntry("b-4f-.bin",  0x02000, 0x2000, 0x67745A33, "fcc642fb1b932676c84c1a0901b989673c57c0e5"),
            RomEntry("b-4l-.bin",  0x04000, 0x2000, 0xBD1C2261, "7155789a01801a9e1a55d4e68c94a3a3ee7d1b2e"),
            RomEntry("b-4h-.bin",  0x06000, 0x2000, 0x8AC5ED3A, "9c88e8c82420428b43923cdee7eb4504882bec69"),
            RomEntry("b-3n-.bin",  0x08000, 0x2000, 0x28A213AA, "0d6d668490bdf4394bc9fed2f3cdc72f2fea46f9"),
            RomEntry("b-4n-.bin",  0x0A000, 0x2000, 0xD5228DF3, "836c4f95f873fbf07f9bec63a72c20a14651117c"),
            RomEntry("b-4m-.bin",  0x0C000, 0x2000, 0xB16DE4F2, "512260e76c9cd21b8add771de53fbd27c2719213"),
            RomEntry("b-3m-.bin",  0x0E000, 0x2000, 0xEBA0D66B, "028f82fc1853b86a3201b24871f41091c3e0b542"),
            RomEntry("b-4c-.bin",  0x10000, 0x2000, 0x01298885, "d4edf5fe707c5b7231ba72b731b96120064a7ecd"),
            RomEntry("b-4e-.bin",  0x12000, 0x2000, 0xC77B87D4, "c0f66f0130f6a290a58a3d77bba1d06f16016901"),
            RomEntry("b-4d-.bin",  0x14000, 0x2000, 0x6A70615F, "f4683dc0a566567e95e85268612bcf0e6297d955"),
            RomEntry("b-4a-.bin",  0x16000, 0x2000, 0x6189D626, "ce8e5e95c2684c685481e9c8d921380b20ac0460"),
        ],
        "spr_height_prom": [
            RomEntry("b-5f-.bin",  0x00000, 0x0020, 0x7A601C3D, "5c5cdf51b2c9fdb2b05402d9c260208ae73fe245"),
        ],
        "spr_color_proms": [
            RomEntry("b-1m-.bin",  0x00000, 0x0100, 0x76C05A9C, "1f46f436a17f8c883bdd6d9804b828a81a76f880"),
            RomEntry("b-1n-.bin",  0x00100, 0x0100, 0x23F06B99, "6b3d6349f019aeab33838ae392bc3f3f89906326"),
            RomEntry("b-1l-.bin",  0x00200, 0x0100, 0x35E45021, "511b94507f41b377f38184ed9a85f34949b28d26"),
        ],
        "chr_color_proms": [
            RomEntry("g-1j-.bin",  0x00000, 0x0100, 0x668E6BCA, "cd5262b1310821ba7b12873e4db35f081d6b9df4"),
            RomEntry("g-1f-.bin",  0x00100, 0x0100, 0x964B6495, "76f30a65a0ded14babad2006221aa40621fb7ea1"),
            RomEntry("g-1h-.bin",  0x00200, 0x0100, 0x550563E1, "11edb45acba8b28a462c49956ebb1ba0a8b2ff26"),
        ],
        "timing": [
            RomEntry("b-6f-.bin",  0x00000, 0x0100, 0x82C20D12, "268903f7d9be58a70d030b02bf31a2d6b5b6e249"),
        ],
    },
    c_units=[
        ("games/kungfum/ay8910.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/kungfum/msm5205.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/kungfum/audio.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/kungfum/hw.c",           ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/kungfum/video.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/kungfum/game_kungfum.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/kungfum"],
)

# Black Tiger (US, Capcom 1987) — MAME ROM_START( blktiger )
BLKTIGER_SPEC = GameSpec(
    id="blktiger",
    title="Black Tiger (US, Capcom 1987)",
    zip_name="blktiger.zip",
    rom_dir="rom/blktiger",
    extra_entries="games/blktiger/extra_entries.txt",
    missing_file="faltantes_blktiger.txt",
    state_file="resume_blktiger.bin",
    exe_name="games/blktiger.exe",
    cfg_path="games/blktiger/blktiger.cfg",
    display_name="Black Tiger",
    set_name="blktiger",
    year=1987,
    manufacturer="Capcom",
    hardware="Dual Z80 + 2x YM2203",
    directions=4,
    num_buttons=2,
    btn1_label="Attack",
    btn2_label="Jump",
    has_difficulty=True,
    has_overclock=False,
    cpu="z80",
    bank_start=0x8000,
    bank_end=0xC000,
    bank_write_port=0x01,
    bank_layout="blktiger",
    bank_mask=0x0F,
    noreturn_rst=frozenset(),
    initial_seeds=(0x0000, 0x0038, 0x0845),
    sound_cpu="z80",
    sound_extra_entries="games/blktiger/sound_extra_entries.txt",
    sound_noreturn_rst=frozenset({0x0030}),
    sound_initial_seeds=(0x0000, 0x0038),
    region_sizes={
        "maincpu":  0x50000,  # 32 KB fixed + 16 x 16 KB banked ROMs
        "audiocpu": 0x08000,  # bd-06.1l (32 KB sound Z80)
        "mcu":      0x01000,  # bd.6k (4 KB Intel D8751H)
        "chars":    0x08000,  # bd-15.2n (2-bpp 8x8 chars)
        "tiles":    0x40000,  # bd-11..14 (4-bpp 16x16 BG tiles)
        "sprites":  0x40000,  # bd-07..10 (4-bpp 16x16 sprites)
        "proms":    0x00400,  # bd01..04 (bipolar PROMs)
    },
    roms={
        "maincpu": [
            RomEntry("bdu-01a.5e", 0x00000, 0x08000, 0xA8F98F22, "f77c0d0ebf3e52a21d2c0c5004350a408b8e6d24"),
            RomEntry("bdu-02a.6e", 0x10000, 0x10000, 0x7BEF96E8, "6d05a73d8400dead78c561b904bf6ef8311e7b91"),
            RomEntry("bdu-03a.8e", 0x20000, 0x10000, 0x4089E157, "7972b1c745057802d4fd66d88b0101eb3c03e701"),
            RomEntry("bd-04.9e",   0x30000, 0x10000, 0xED6AF6EC, "bed303c51bcddf233ad0701306d557a60ce9f5a5"),
            RomEntry("bd-05.10e",  0x40000, 0x10000, 0xAE59B72E, "6e72214b71f2f337af236c8be891a18570cb6fbb"),
        ],
        "audiocpu": [
            RomEntry("bd-06.1l",   0x00000, 0x08000, 0x2CF54274, "87df100c65999ba1e9d358ffd0fe4bba23ae0efb"),
        ],
        "mcu": [
            RomEntry("bd.6k",      0x00000, 0x01000, 0xAC7D14F1, "46fd6b43f10312e3e8d3c9e0c0fd616af98fdbad"),
        ],
        "chars": [
            RomEntry("bd-15.2n",   0x00000, 0x08000, 0x70175D78, "2f02be2785d1824002145ea20db79821d0393929"),
        ],
        "tiles": [
            RomEntry("bd-12.5b",   0x00000, 0x10000, 0xC4524993, "9aa6c58004ca1117e5ac44ba8fc51e9128b921b8"),
            RomEntry("bd-11.4b",   0x10000, 0x10000, 0x7932C86F, "b3b1bc1e2b0db5c2eb8772f8a2c35129cc80d511"),
            RomEntry("bd-14.9b",   0x20000, 0x10000, 0xDC49593A, "e4ef42ba9f238fd43c8217657c92896f31d3912c"),
            RomEntry("bd-13.8b",   0x30000, 0x10000, 0x7ED7A122, "3acc6d4c9731db0609c2e26e3bd255847149ca33"),
        ],
        "sprites": [
            RomEntry("bd-08.5a",   0x00000, 0x10000, 0xE2F17438, "3e5fdae07d40febedc59c7c7c4d9c6f0d72b58b5"),
            RomEntry("bd-07.4a",   0x10000, 0x10000, 0x5FCCBD27, "33c55aa9c12b3121ca5c3b4c39a9b152b6946461"),
            RomEntry("bd-10.9a",   0x20000, 0x10000, 0xFC33CCC6, "d492626a88565c2626f98ecb1d74535f1ad68e4c"),
            RomEntry("bd-09.8a",   0x30000, 0x10000, 0xF449DE01, "f6b40e9eb2471b89c42ab84f4214295d284db0c3"),
        ],
        "proms": [
            RomEntry("bd01.8j",    0x00000, 0x00100, 0x29B459E5, "0034734a533df3dea16b7b48e072485d7f26f850"),
            RomEntry("bd02.9j",    0x00100, 0x00100, 0x8B741E66, "6c1fda59936a7217b05949f5c54b1f91f4b49dbe"),
            RomEntry("bd03.11k",   0x00200, 0x00100, 0x27201C75, "c54d87f06bfe0b0908389c005014d97156e272c2"),
            RomEntry("bd04.11l",   0x00300, 0x00100, 0xE5490B68, "40f9f92efe7dd97b49144aec02eb509834056915"),
        ],
    },
    c_units=[
        ("games/blktiger/ym2203.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/blktiger/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/blktiger/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/blktiger/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/blktiger/game_blktiger.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/blktiger"],
)

# Trojan (US set 1, Capcom 1986) — MAME ROM_START( trojan ) in capcom/lwings.cpp:1602-1647
TROJAN_SPEC = GameSpec(
    id="trojan",
    title="Trojan (US set 1, Capcom 1986)",
    zip_name="trojan.zip",
    rom_dir="rom/trojan",
    extra_entries="games/trojan/extra_entries.txt",
    missing_file="faltantes_trojan.txt",
    state_file="resume_trojan.bin",
    exe_name="games/trojan.exe",
    cfg_path="games/trojan/trojan.cfg",
    display_name="Trojan",
    set_name="trojan",
    year=1986,
    manufacturer="Capcom",
    hardware="Triple Z80 + YM2203 + MSM5205",
    directions=4,
    num_buttons=2,
    btn1_label="Sword",
    btn2_label="Shield",
    has_difficulty=False,
    has_overclock=False,
    cpu="z80",
    bank_start=0x8000,
    bank_end=0xC000,
    bank_write_addr=0xF80E,
    bank_layout="fixed32k_banks16k",
    bank_shift=1,
    bank_mask=0x03,
    noreturn_rst=frozenset({0x0030}),
    initial_seeds=(0x0000, 0x0038, 0x0066, 0x00A000),
    sound_cpu="z80",
    sound_extra_entries="games/trojan/sound_extra_entries.txt",
    sound_noreturn_rst=frozenset({0x0030}),
    sound_initial_seeds=(0x0000, 0x0038),
    adpcm_cpu="z80",
    region_sizes={
        "maincpu":  0x20000,  # 32 KB fixed + 4 x 16 KB banked ROMs
        "audiocpu": 0x08000,  # tb_02.15h (32 KB sound Z80 #1)
        "adpcmcpu": 0x04000,  # tb_01.6d  (16 KB ADPCM Z80 #2)
        "gfx1":     0x04000,  # tb_03.8k  (8x8 2-bpp chars)
        "gfx2":     0x40000,  # tb_07..14 (16x16 4-bpp BG1 tiles)
        "gfx3":     0x40000,  # tb_15..22 (16x16 4-bpp sprites)
        "gfx4":     0x10000,  # tb_24..25 (16x16 4-bpp BG2 tiles)
        "gfx5":     0x08000,  # tb_23.9n  (BG2 ROM tilemap)
        "proms":    0x00200,  # tbb-2.7j, tbb-1.1e
    },
    roms={
        "maincpu": [
            RomEntry("tb_04.10n", 0x00000, 0x8000, 0xC1BBEB4E, "248ae4184d25b642b282ef44ac729c0f7952834d"),
            RomEntry("tb_06.13n", 0x10000, 0x8000, 0xD49592EF, "b538bac3c73f35474cc6745a4e4dc3ab6217eaac"),
            RomEntry("tb_05.12n", 0x18000, 0x8000, 0x9273B264, "ab23b16bf53b5baf106ea0cac50754aa967300cf"),
        ],
        "audiocpu": [
            RomEntry("tb_02.15h", 0x00000, 0x8000, 0x21154797, "e1a3006746cc2d692ecd4369cc0a77c596abd60b"),
        ],
        "adpcmcpu": [
            RomEntry("tb_01.6d",  0x00000, 0x4000, 0x1C0F91B2, "163bf6aa1936994659661653eabdc368199b0070"),
        ],
        "gfx1": [
            RomEntry("tb_03.8k",  0x00000, 0x4000, 0x581A2B4C, "705b499da5d01a946f06234a4bab72a291c79034"),
        ],
        "gfx2": [
            RomEntry("tb_13.6b",  0x00000, 0x8000, 0x285A052B, "8ce055c7ac9ce1560552fc7f857f60e7a5af0779"),
            RomEntry("tb_09.6a",  0x08000, 0x8000, 0xAEB693F7, "a811ea67abdd4adfc68224257973802e2a36fc36"),
            RomEntry("tb_12.4b",  0x10000, 0x8000, 0xDFB0FE5C, "82542692ab71b9126e6c301ed0803db58734273c"),
            RomEntry("tb_08.4a",  0x18000, 0x8000, 0xD3A4C9D1, "3d787f6a4583b80f2d254947890f676cda17b242"),
            RomEntry("tb_11.3b",  0x20000, 0x8000, 0x00F0F4FD, "3a862360a26ae1c3a945949d6d47f88aa4b728a4"),
            RomEntry("tb_07.3a",  0x28000, 0x8000, 0xDFF2EE02, "4877c52f2a0e24a95bcda1d8636ea993c2c3c240"),
            RomEntry("tb_14.8b",  0x30000, 0x8000, 0x14BFAC18, "84266140e9679912dbbb185fd3b9b497297dcb16"),
            RomEntry("tb_10.8a",  0x38000, 0x8000, 0x71BA8A6D, "53ff6850f9f8a19c57c19ef56fd45975f0ec133e"),
        ],
        "gfx3": [
            RomEntry("tb_18.7l",  0x00000, 0x8000, 0x862C4713, "a3707d950f4f5de5208e64207016ef2256eb8c5b"),
            RomEntry("tb_16.3l",  0x08000, 0x8000, 0xD86F8CBD, "8a16130632e20ad3cae8e817da7b661c3ac60f30"),
            RomEntry("tb_17.5l",  0x10000, 0x8000, 0x12A73B3F, "6bb54d4fdf01fd2cdd76a0b47be4d8cae8a1e19b"),
            RomEntry("tb_15.2l",  0x18000, 0x8000, 0xBB1A2769, "9884dceb00e6d88908a1c107b83cc1711b0cf1f7"),
            RomEntry("tb_22.7n",  0x20000, 0x8000, 0x39DAAFD4, "1e49a273f51cccec3141d540032fd9a3041a3cbd"),
            RomEntry("tb_20.3n",  0x28000, 0x8000, 0x94615D2A, "112a299ff1bb878cf7e24c2ad337440c3df0a6d5"),
            RomEntry("tb_21.5n",  0x30000, 0x8000, 0x66C642BD, "b57f0f8d8e21c9f94ffc0e9f9304b5ab5d4ed3fc"),
            RomEntry("tb_19.2n",  0x38000, 0x8000, 0x81D5AB36, "31103759676a8d1badaf7bde79e7f28d69486106"),
        ],
        "gfx4": [
            RomEntry("tb_25.15n", 0x00000, 0x8000, 0x6E38C6FA, "c51228d5d063dcf4361c76fa49dbe18db80c50a0"),
            RomEntry("tb_24.13n", 0x08000, 0x8000, 0x14FC6CF2, "080a2d845cb36c637f76d8e062725bd13dd1aed0"),
        ],
        "gfx5": [
            RomEntry("tb_23.9n",  0x00000, 0x8000, 0xEDA13C0E, "806f0819af8b25c2b46de3d1fd95bc9c0e883bd9"),
        ],
        "proms": [
            RomEntry("tbb-2.7j",  0x00000, 0x0100, 0xD96BCC98, "99e69a624d5586e5eedacd2083fa68b36e7b5e40"),
            RomEntry("tbb-1.1e",  0x00100, 0x0100, 0x5052FA9D, "8cd240f4795a7ae76499573c09069dba37182be2"),
        ],
    },
    c_units=[
        ("games/trojan/ym2203.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/trojan/msm5205.c",     ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/trojan/audio.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/trojan/hw.c",          ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/trojan/video.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/trojan/game_trojan.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/trojan"],
)

# Double Dragon (World set 1, Technos Japan 1987) — MAME ROM_START( ddragon )
DDRAGON_SPEC = GameSpec(
    id="ddragon",
    title="Double Dragon (World set 1)",
    zip_name="ddragon.zip",
    rom_dir="rom/ddragon",
    extra_entries="games/ddragon/extra_entries.txt",
    missing_file="faltantes_ddragon.txt",
    state_file="resume_ddragon.bin",
    exe_name="games/ddragon.exe",
    cfg_path="games/ddragon/ddragon.cfg",
    display_name="Double Dragon",
    set_name="ddragon",
    year=1987,
    manufacturer="Technos Japan",
    hardware="Dual MC6809 + M6803 + YM2151",
    directions=4,
    num_buttons=3,
    btn1_label="Punch",
    btn2_label="Jump",
    btn3_label="Kick",
    has_difficulty=True,
    has_overclock=True,
    cpu="m6809",
    bank_start=0x4000,
    bank_end=0x8000,
    bank_write_addr=0x3808,
    bank_layout="ddragon",
    bank_shift=5,
    bank_mask=0x07,
    sub_cpu="m6803",
    sound_cpu="m6809",
    sound_extra_entries="games/ddragon/sound_extra_entries.txt",
    region_sizes={
        "maincpu":  0x30000,
        "sub":      0x04000,
        "audiocpu": 0x10000,
        "chars":    0x08000,
        "sprites":  0x80000,
        "tiles":    0x40000,
        "adpcm1":   0x10000,
        "adpcm2":   0x10000,
        "proms":    0x00300,
    },
    roms={
        "maincpu": [
            RomEntry("21j-1.26",   0x08000, 0x08000, 0xAE714964, "072522b97ca4edd099c6b48d7634354dc7088c53"),
            RomEntry("21j-2-3.25", 0x10000, 0x08000, 0x5779705E, "4b8f22225d10f5414253ce0383bbebd6f720f3af"),
            RomEntry("21a-3.24",   0x18000, 0x08000, 0xDBF24897, "1504faaf07c541330cd43b72dc6846911dfd85a3"),
            RomEntry("21j-4.23",   0x20000, 0x08000, 0x6C9F46FA, "df251a4aea69b2328f7a543bf085b9c35933e2c1"),
        ],
        "sub": [
            RomEntry("21jm-0.ic55", 0x0000, 0x04000, 0xF5232D03, "e2a194e38633592fd6587690b3cb2669d93985c7"),
        ],
        "audiocpu": [
            RomEntry("21j-0-1",     0x8000, 0x08000, 0x9EFA95BB, "da997d9cc7b9e7b2c70a4b6d30db693086a6f7d8"),
        ],
        "chars": [
            RomEntry("21j-5",       0x0000, 0x08000, 0x7A8B8DB4, "8368182234f9d4d763d4714fd7567a9e31b7ebeb"),
        ],
        "sprites": [
            RomEntry("21j-a", 0x00000, 0x10000, 0x574FACE3, "481fe574cb79d0159a65ff7486cbc945d50538c5"),
            RomEntry("21j-b", 0x10000, 0x10000, 0x40507A76, "74581a4b6f48100bddf20f319903af2fe36f39fa"),
            RomEntry("21j-c", 0x20000, 0x10000, 0xBB0BC76F, "37b2225e0593335f636c1e5fded9b21fdeab2f5a"),
            RomEntry("21j-d", 0x30000, 0x10000, 0xCB4F231B, "9f2270f9ceedfe51c5e9a9bbb00d6f43dbc4a3ea"),
            RomEntry("21j-e", 0x40000, 0x10000, 0xA0A0C261, "25c534d82bd237386d447d72feee8d9541a5ded4"),
            RomEntry("21j-f", 0x50000, 0x10000, 0x6BA152F6, "a301ff809be0e1471f4ff8305b30c2fa4aa57fae"),
            RomEntry("21j-g", 0x60000, 0x10000, 0x3220A0B6, "24a16ea509e9aff82b9ddd14935d61bb71acff84"),
            RomEntry("21j-h", 0x70000, 0x10000, 0x65C7517D, "f177ba9c1c7cc75ff04d5591b9865ee364788f94"),
        ],
        "tiles": [
            RomEntry("21j-8", 0x00000, 0x10000, 0x7C435887, "ecb76f2148fa9773426f05aac208eb3ac02747db"),
            RomEntry("21j-9", 0x10000, 0x10000, 0xC6640AED, "f156c337f48dfe4f7e9caee9a72c7ea3d53e3098"),
            RomEntry("21j-i", 0x20000, 0x10000, 0x5EFFB0A0, "1f21acb15dad824e831ed9a42b3fde096bb31141"),
            RomEntry("21j-j", 0x30000, 0x10000, 0x5FB42E7C, "7953316712c56c6f8ca6bba127319e24b618b646"),
        ],
        "adpcm1": [
            RomEntry("21j-6", 0x00000, 0x10000, 0x34755DE3, "57c06d6ce9497901072fa50a92b6ed0d2d4d6528"),
        ],
        "adpcm2": [
            RomEntry("21j-7", 0x00000, 0x10000, 0x904DE6F8, "3623e5ea05fd7c455992b7ed87e605b87c3850aa"),
        ],
        "proms": [
            RomEntry("21j-k-0.101", 0x0000, 0x0100, 0xFDB130A9, "4c4f214229b9fab2b5d69c745ec5428787b89e1f"),
            RomEntry("21j-l-0.16",  0x0100, 0x0200, 0x46339529, "64f4c42a826d67b7cbaa8a23a45ebc4eb6248891"),
        ],
    },
    c_units=[
        ("games/ddragon/ym2151.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ddragon/msm5205.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ddragon/audio.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ddragon/hw.c",           ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/ddragon/video.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ddragon/game_ddragon.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/ddragon"],
)

# Double Dragon II: The Revenge (World, Technos Japan 1988) — MAME ROM_START( ddragon2 )
DDRAGON2_SPEC = GameSpec(
    id="ddragon2",
    title="Double Dragon II: The Revenge (World)",
    zip_name="ddragon2.zip",
    rom_dir="rom/ddragon2",
    extra_entries="games/ddragon2/extra_entries.txt",
    missing_file="faltantes_ddragon2.txt",
    state_file="resume_ddragon2.bin",
    exe_name="games/ddragon2.exe",
    cfg_path="games/ddragon2/ddragon2.cfg",
    display_name="Double Dragon II: The Revenge",
    set_name="ddragon2",
    year=1988,
    manufacturer="Technos Japan",
    hardware="MC6809 + Dual Z80 + YM2151",
    directions=4,
    num_buttons=3,
    btn1_label="Left Attack",
    btn2_label="Jump",
    btn3_label="Right Attack",
    has_difficulty=True,
    has_overclock=True,
    cpu="m6809",
    bank_start=0x4000,
    bank_end=0x8000,
    bank_write_addr=0x3808,
    bank_layout="ddragon",
    bank_shift=5,
    bank_mask=0x07,
    sub_cpu="z80",
    sound_cpu="z80",
    sound_extra_entries="games/ddragon2/sound_extra_entries.txt",
    sound_initial_seeds=(0x0000, 0x0038, 0x0066),
    region_sizes={
        "maincpu":  0x30000,
        "sub":      0x10000,
        "audiocpu": 0x10000,
        "chars":    0x10000,
        "sprites":  0xC0000,
        "tiles":    0x40000,
        "oki":      0x40000,
        "proms":    0x00300,
    },
    roms={
        "maincpu": [
            RomEntry("26a9-04.bin", 0x08000, 0x8000, 0xF2CFC649, "d3f1e0bae02472914a940222e4f600170a91736d"),
            RomEntry("26aa-03.bin", 0x10000, 0x8000, 0x44DD5D4B, "427c4e419668b41545928cfc96435c010ecdc88b"),
            RomEntry("26ab-0.bin",  0x18000, 0x8000, 0x49DDDDCD, "91dc53718d04718b313f23d86e241027c89d1a03"),
            RomEntry("26ac-0e.63",  0x20000, 0x8000, 0x57ACAD2C, "938e2a78af38ecd7e9e08fb10acc1940f7585f5e"),
        ],
        "sub": [
            RomEntry("26ae-0.bin",  0x00000, 0x10000, 0xEA437867, "cd910203af0565f981b9bdef51ea6e9c33ee82d3"),
        ],
        "audiocpu": [
            RomEntry("26ad-0.bin",  0x00000, 0x8000, 0x75E36CD6, "f24805f4f6925b3ac508e66a6fc25c275b05f3b9"),
        ],
        "chars": [
            RomEntry("26a8-0e.19",  0x00000, 0x10000, 0x4E80CD36, "dcae0709f27f32effb359f6b943f61b102749f2a"),
        ],
        "sprites": [
            RomEntry("26j0-0.bin",  0x00000, 0x20000, 0xDB309C84, "ee095e4a3bc86737539784945decb1f63da47b9b"),
            RomEntry("26j1-0.bin",  0x20000, 0x20000, 0xC3081E0C, "c4a9ae151aae21073a2c79c5ac088c72d4f3d9db"),
            RomEntry("26af-0.bin",  0x40000, 0x20000, 0x3A615AAD, "ec90a35224a177d00327de6fd1a299df38abd790"),
            RomEntry("26j2-0.bin",  0x60000, 0x20000, 0x589564AE, "1e6e0ef623545615e8409b6d3ba586a71e2612b6"),
            RomEntry("26j3-0.bin",  0x80000, 0x20000, 0xDAF040D6, "ab0fd5482625dbe64f0f0b0baff5dcde05309b81"),
            RomEntry("26a10-0.bin", 0xA0000, 0x20000, 0x6D16D889, "3bc62b3e7f4ddc3200a9cf8469239662da80c854"),
        ],
        "tiles": [
            RomEntry("26j4-0.bin",  0x00000, 0x20000, 0xA8C93E76, "54d64f052971e7fa0d21c5ce12f87b0fa2b648d6"),
            RomEntry("26j5-0.bin",  0x20000, 0x20000, 0xEE555237, "f9698f3e57f933a43e508f60667c860dee034d05"),
        ],
        "oki": [
            RomEntry("26j6-0.bin",  0x00000, 0x20000, 0xA84B2A29, "9cb529e4939c16a0a42f45dd5547c76c2f86f07b"),
            RomEntry("26j7-0.bin",  0x20000, 0x20000, 0xBC6A48D5, "04c434f8cd42a8f82a263548183569396f9b684d"),
        ],
        "proms": [
            RomEntry("21j-k-0",     0x00000, 0x0100, 0xFDB130A9, "4c4f214229b9fab2b5d69c745ec5428787b89e1f"),
            RomEntry("prom.16",     0x00100, 0x0200, 0x46339529, "64f4c42a826d67b7cbaa8a23a45ebc4eb6248891"),
        ],
    },
    c_units=[
        ("games/ddragon2/ym2151.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ddragon2/okim6295.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ddragon2/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ddragon2/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/ddragon2/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ddragon2/game_ddragon2.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/ddragon2"],
)

# Bagman (Valadon Automation, 1982) — MAME ROM_START( bagman )
BAGMAN_SPEC = GameSpec(
    id="bagman",
    title="Bagman (Valadon Automation)",
    zip_name="bagman.zip",
    rom_dir="rom/bagman",
    extra_entries="games/bagman/extra_entries.txt",
    missing_file="faltantes_bagman.txt",
    state_file="resume_bagman.bin",
    exe_name="games/bagman.exe",
    cfg_path="games/bagman/bagman.cfg",
    display_name="Bagman",
    set_name="bagman",
    year=1982,
    manufacturer="Valadon Automation",
    hardware="Z80 + AY-3-8910 + TMS5110",
    directions=4,
    num_buttons=1,
    btn1_label="Pick up / Drop / Cart",
    has_difficulty=True,
    has_overclock=False,
    region_sizes={
        "maincpu":  0x6000,  # 24 KB Z80 ROM (0x0000-0x5FFF)
        "gfx1":     0x2000,  # 8 KB chars bank 0 + sprites
        "gfx2":     0x2000,  # 8 KB chars bank 1
        "proms":    0x0040,  # 64 B resistor-network palette PROMs
        "5110ctrl": 0x0020,  # 32 B TMSPROM state-machine PROM
        "tmsprom":  0x2000,  # 8 KB TMS5110A speech ROMs
    },
    roms={
        "maincpu": [
            RomEntry("e9_b05.bin",  0x0000, 0x1000, 0xE0156191, "bb5f16d49fbe48f3bac118acd1fea51ec4bc5355"),
            RomEntry("f9_b06.bin",  0x1000, 0x1000, 0x7B758982, "c8460023b43fed4aca9c6b987faea334832c5e30"),
            RomEntry("f9_b07.bin",  0x2000, 0x1000, 0x302A077B, "916c4a6ea1e631cc72bdb91ff9d263dcbaf08bb2"),
            RomEntry("k9_b08.bin",  0x3000, 0x1000, 0xF04293CB, "ce6b0ae4088ce28c75d414f506fad2cf2b6920c2"),
            RomEntry("m9_b09s.bin", 0x4000, 0x1000, 0x68E83E4F, "9454564885a1003cee7107db18bedb387b85e9ab"),
            RomEntry("n9_b10.bin",  0x5000, 0x1000, 0x1D6579F7, "3ab54329f516156b1c9f68efbe59c95d5240bc8c"),
        ],
        "gfx1": [
            RomEntry("e1_b02.bin",  0x0000, 0x1000, 0x4A0A6B55, "955f8bd4bd9b0fc3c6c359c25ba543ba26c04cbd"),
            RomEntry("j1_b04.bin",  0x1000, 0x1000, 0xC680EF04, "79406bc786374abfcd9f548268c445b5c8d8858d"),
        ],
        "gfx2": [
            RomEntry("c1_b01.bin",  0x0000, 0x1000, 0x705193B2, "ca9cfd05f9195c2a38e8854012de51b6ee6bb403"),
            RomEntry("f1_b03s.bin", 0x1000, 0x1000, 0xDBA1EDA7, "26d877028b3a31dd671f9e667316c8a14780ca73"),
        ],
        "proms": [
            RomEntry("p3.bin",      0x0000, 0x0020, 0x2A855523, "91e032233fee397c90b7c1662934aca9e0671482"),
            RomEntry("r3.bin",      0x0020, 0x0020, 0xAE6F1019, "fd711882b670380cb4bd909c840ba06277b8fbe3"),
        ],
        "5110ctrl": [
            RomEntry("r6.bin",      0x0000, 0x0020, 0xC58A4F6A, "35ef244b3e94032df2610aa594ea5670b91e1449"),
        ],
        "tmsprom": [
            RomEntry("r9_b11.bin",  0x0000, 0x1000, 0x2E0057FF, "33e3ffa6418f86864eb81e5e9bda4bf540c143a6"),
            RomEntry("t9_b12.bin",  0x1000, 0x1000, 0xB2120EDD, "52b89dbcc749b084331fa82b13d0876e911fce52"),
        ],
    },
    c_units=[
        ("games/bagman/ay8910.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/bagman/tms5110.c",     ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/bagman/audio.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/bagman/hw.c",          ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/bagman/video.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/bagman/game_bagman.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/bagman"],
)

# Do! Run Run (Universal, 1984) — MAME ROM_START( dorunrun )
DORUNRUN_SPEC = GameSpec(
    id="dorunrun",
    title="Do! Run Run (Universal)",
    zip_name="dorunrun.zip",
    rom_dir="rom/dorunrun",
    extra_entries="games/dorunrun/extra_entries.txt",
    missing_file="faltantes_dorunrun.txt",
    state_file="resume_dorunrun.bin",
    exe_name="games/dorunrun.exe",
    cfg_path="games/dorunrun/dorunrun.cfg",
    display_name="Do! Run Run",
    set_name="dorunrun",
    year=1984,
    manufacturer="Universal",
    hardware="Dual Z80 + 2x SN76489",
    directions=4,
    num_buttons=1,
    btn1_label="Throw Ball",
    has_difficulty=True,
    has_overclock=False,
    sub_cpu="z80",
    region_sizes={
        "maincpu":   0xA000,  # 0x0000-0x1FFF (p1), gap 0x2000-0x3FFF, 0x4000-0x9FFF (l1,k1,n1)
        "sub":       0x4000,  # 16 KB sub Z80 ROM (sound + TMS1025 inputs)
        "spritecpu": 0x0200,  # 512 B protection CPU PROM (verified, bypassed)
        "gfx1":      0x4000,  # 16 KB 8x8 4bpp tiles
        "gfx2":      0x8000,  # 32 KB 16x16 4bpp sprites
        "proms":     0x0100,  # 256 B palette PROM
    },
    roms={
        "maincpu": [
            RomEntry("2764.p1",      0x0000, 0x2000, 0x95C86F8E, "9fe44911e0aa8d4c7299472a31c401e064d63d17"),
            RomEntry("2764.l1",      0x4000, 0x2000, 0xE9A65BA7, "fbee57d68352fd4062aac55cd1070f001714d0a3"),
            RomEntry("2764.k1",      0x6000, 0x2000, 0xB1195D3D, "095ad2ee1f53be3203830263cb0c9efbe4710c56"),
            RomEntry("2764.n1",      0x8000, 0x2000, 0x6A8160D1, "12101c351bf800319172c459b5e7c69cb5603806"),
        ],
        "sub": [
            RomEntry("27128.p7",     0x0000, 0x4000, 0x8B06D461, "2434478810c6301197997be76505f5fc6beba5d3"),
        ],
        "spritecpu": [
            RomEntry("bprom2.bin",   0x0000, 0x0200, 0x2747CA77, "abc0ca05925974c4b852827605ee2f1caefb8524"),
        ],
        "gfx1": [
            RomEntry("27128.a3",     0x0000, 0x4000, 0x4BE96DCF, "f9b45e6297cbbc4d1ee2df7ac377c5daf5181b0f"),
        ],
        "gfx2": [
            RomEntry("2764.m4",      0x0000, 0x2000, 0x4BB231A0, "350423a1e602e23b229095021942d4b14a4736a7"),
            RomEntry("2764.l4",      0x2000, 0x2000, 0x0C08508A, "1e235a0f44207c53af2c8da631e5a8e08b231258"),
            RomEntry("2764.j4",      0x4000, 0x2000, 0x79287039, "e2e3c056f35a22e48115557e10fcd172ad2f91f1"),
            RomEntry("2764.h4",      0x6000, 0x2000, 0x523AA999, "1d4aa0af79a2ed7b935d4ce92d978bf738f08eb3"),
        ],
        "proms": [
            RomEntry("dorunrun.clr", 0x0000, 0x0100, 0xD5BAB5D5, "7a465fe30b6008793d33f6e07086c89111e1e407"),
        ],
    },
    c_units=[
        ("games/dorunrun/sn76489.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/dorunrun/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/dorunrun/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/dorunrun/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/dorunrun/game_dorunrun.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/dorunrun"],
)

# Iron Horse (Konami GX560, 1986, MC6809E + Z80 sound + YM2203 + discrete RC) — MAME ROM_START( ironhorsh )
IRONHORS_SPEC = GameSpec(
    id="ironhors",
    title="Iron Horse (Konami, version H)",
    zip_name="ironhors.zip",
    rom_dir="rom/ironhors",
    extra_entries="games/ironhors/extra_entries.txt",
    missing_file="faltantes_ironhors.txt",
    state_file="resume_ironhors.bin",
    exe_name="games/ironhors.exe",
    cfg_path="games/ironhors/ironhors.cfg",
    display_name="Iron Horse",
    set_name="ironhors",
    year=1986,
    manufacturer="Konami",
    hardware="MC6809E + Z80 + YM2203",
    directions=4,
    num_buttons=3,
    btn1_label="Punch / Attack",
    btn2_label="Jump / Power",
    btn3_label="Squat / Whip",
    has_difficulty=True,
    has_overclock=False,
    cpu="m6809",
    bank_start=0,
    bank_end=0,
    bank_layout="fixed_4000",
    sound_cpu="z80",
    sound_extra_entries="games/ironhors/sound_extra_entries.txt",
    sound_initial_seeds=(0x0000, 0x0038),
    region_sizes={
        "maincpu":  0x10000,  # 48 KB flat ROM at 0x4000-0xFFFF
        "audiocpu": 0x04000,  # 16 KB Z80 sound ROM at 0x0000-0x3FFF
        "gfx":      0x20000,  # 128 KB packed 4bpp GFX (interleaved in video.c)
        "proms":    0x00500,  # 3x256B RGB + 256B char LUT + 256B sprite LUT
    },
    roms={
        "maincpu": [
            RomEntry("13c_h03.bin", 0x04000, 0x8000, 0x24539AF1, "1eb96a2cb03007665587d6ec114894ab4cafdb23"),
            RomEntry("12c_h02.bin", 0x0C000, 0x4000, 0xFAB07F86, "9f599d32d473d873113b89f2b24a54a435dbcbe5"),
        ],
        "audiocpu": [
            RomEntry("10c_h01.bin", 0x00000, 0x4000, 0x2B17930F, "be7b21f050f6b74c75a33c9284455bbed5b03c63"),
        ],
        "gfx": [
            RomEntry("08f_h06.bin", 0x00000, 0x8000, 0xF21D8C93, "4245fff5360e10441e11d0d207d510e5c317bb0e"),
            RomEntry("07f_h05.bin", 0x08000, 0x8000, 0x60107859, "ab59b6be155d36811a37dc873abbd97cd0a4120d"),
            RomEntry("09f_h07.bin", 0x10000, 0x8000, 0xC761EC73, "78266c9ff3ea74a59fd3ce84afb4f8a1164c8bba"),
            RomEntry("06f_h04.bin", 0x18000, 0x8000, 0xC1486F61, "4b96aebe5d35fd1d73bde8576689addbb1ff66ed"),
        ],
        "proms": [
            RomEntry("03f_h08.bin", 0x00000, 0x0100, 0x9F6DDF83, "08a37182a974c5448156637f10fe60bfe5f225ad"),
            RomEntry("04f_h09.bin", 0x00100, 0x0100, 0xE6773825, "7523e7fa090d850fe79ff0069d3260c76645d65a"),
            RomEntry("05f_h10.bin", 0x00200, 0x0100, 0x30A57860, "3ec7535286c8bc65e203320f47e4ed6f1d3d61c9"),
            RomEntry("10f_h12.bin", 0x00300, 0x0100, 0x5EB33E73, "f34916dc4617b0c48e0a7ac6ace97b35dfcf1c40"),
            RomEntry("10f_h11.bin", 0x00400, 0x0100, 0xA63E37D8, "1a0a76ecd14310125bdf41a8431d562ed498eb27"),
        ],
    },
    c_units=[
        ("games/ironhors/ym2203.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ironhors/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ironhors/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/ironhors/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ironhors/game_ironhors.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/ironhors"],
)

# Mario Bros. (US, revision G, Nintendo TMA1 1983) — MAME ROM_START( mariog )
MARIO_SPEC = GameSpec(
    id="mario",
    title="Mario Bros. (US, revision G)",
    zip_name="mario.zip",
    rom_dir="rom/mario",
    extra_entries="games/mario/extra_entries.txt",
    missing_file="faltantes_mario.txt",
    state_file="resume_mario.bin",
    exe_name="games/mario.exe",
    cfg_path="games/mario/mario.cfg",
    display_name="Mario Bros.",
    set_name="mario",
    year=1983,
    manufacturer="Nintendo",
    hardware="Z80 + I8039 + Discrete",
    directions=2,
    num_buttons=1,
    btn1_label="Jump",
    has_difficulty=True,
    has_overclock=False,
    noreturn_rst=frozenset({0x0028}),
    initial_seeds=(0x0000, 0x0066),
    rom_ranges=((0x0000, 0x6000), (0xF000, 0x10000)),
    region_sizes={
        "maincpu":  0x10000,  # 28 KB populated: 0x0000-0x5FFF + 0xF000-0xFFFF
        "soundrom": 0x01000,  # 4 KB external ROM for M58715 / I8039 sound MCU
        "gfx1":     0x02000,  # 8 KB tiles (512 8x8 2bpp)
        "gfx2":     0x06000,  # 24 KB sprites (256 16x16 3bpp)
        "proms":    0x00220,  # 512 B palette PROM + 32 B decoder PROM
    },
    roms={
        "maincpu": [
            RomEntry("tma1-c-7f_g.7f", 0x0000, 0x2000, 0xC0C6E014, "36a04f9ca1c2a583477cb8a6f2ef94e044e08296"),
            RomEntry("tma1-c-7e_g.7e", 0x2000, 0x2000, 0x116B3856, "e372f846d0e5a2b9b47ebd0330293fcc8a12363f"),
            RomEntry("tma1-c-7d_g.7d", 0x4000, 0x2000, 0xDCCEB6C1, "b19804e69ce2c98cf276c6055c3a250316b96b45"),
            RomEntry("tma1-c-7c_g.7c", 0xF000, 0x1000, 0x4A63D96B, "b09060b2c84ab77cc540a27b8f932cb60ec8d442"),
        ],
        "soundrom": [
            RomEntry("tma1-c-6k_e.6k", 0x0000, 0x1000, 0x06B9FF85, "111a29bcb9cda0d935675fa26eca6b099a88427f"),
        ],
        "gfx1": [
            RomEntry("tma1-v-3f.3f",   0x0000, 0x1000, 0x28B0C42C, "46749568aff88a28c3b6a1ac423abd1b90742a4d"),
            RomEntry("tma1-v-3j.3j",   0x1000, 0x1000, 0x0C8CC04D, "15fae47d701dc1ef15c943cee6aa991776ecffdf"),
        ],
        "gfx2": [
            RomEntry("tma1-v-7m.7m",   0x0000, 0x1000, 0x22B7372E, "4a1c1e239cb6d483e76f50d7a3b941025963c6a3"),
            RomEntry("tma1-v-7n.7n",   0x1000, 0x1000, 0x4F3A1F47, "0747d693b9482f6dd28b0bc484fd1d3e29d35654"),
            RomEntry("tma1-v-7p.7p",   0x2000, 0x1000, 0x56BE6CCD, "15a6e16c189d45f72761ebcbe9db5001bdecd659"),
            RomEntry("tma1-v-7s.7s",   0x3000, 0x1000, 0x56F1D613, "9af6844dbaa3615433d0595e9e85e72493e31a54"),
            RomEntry("tma1-v-7t.7t",   0x4000, 0x1000, 0x641F0008, "589fe108c7c11278fd897f2ded8f0498bc149cfd"),
            RomEntry("tma1-v-7u.7u",   0x5000, 0x1000, 0x7BAF5309, "d9194ff7b89a18273d37b47228fc7fb7e2a0ed1f"),
        ],
        "proms": [
            RomEntry("tma1-c-4p.4p",   0x0000, 0x0200, 0xAFC9BD41, "90b739c4c7f24a88b6ac5ca29b06c032906a2801"),
            RomEntry("tma1-c-5p.5p",   0x0200, 0x0020, 0x58D86098, "d654995004b9052b12d3b682a2b39530e70030fc"),
        ],
    },
    c_units=[
        ("games/mario/hw.c",         ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/mario/i8039.c",      ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/mario/discrete.c",   ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/mario/audio.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/mario/video.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/mario/game_mario.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/mario"],
)

# Mikie (Konami GX469, 1984, MC6809E + Z80 sound + 2x SN76489A) — MAME ROM_START( mikie )
MIKIE_SPEC = GameSpec(
    id="mikie",
    title="Mikie (Konami)",
    zip_name="mikie.zip",
    rom_dir="rom/mikie",
    extra_entries="games/mikie/extra_entries.txt",
    missing_file="faltantes_mikie.txt",
    state_file="resume_mikie.bin",
    exe_name="games/mikie.exe",
    cfg_path="games/mikie/mikie.cfg",
    display_name="Mikie",
    set_name="mikie",
    year=1984,
    manufacturer="Konami",
    hardware="MC6809E + Z80 + 2x SN76489A",
    directions=4,
    num_buttons=2,
    btn1_label="Headbutt",
    btn2_label="Shout",
    has_difficulty=True,
    has_overclock=False,
    cpu="m6809",
    bank_start=0,
    bank_end=0,
    bank_layout="fixed_6000",
    sound_cpu="z80",
    sound_extra_entries="games/mikie/sound_extra_entries.txt",
    sound_initial_seeds=(0x0000, 0x0038, 0x0066),
    sound_noreturn_rst=frozenset(),
    region_sizes={
        "maincpu":  0x10000,  # 40 KB flat ROM at 0x6000-0xFFFF
        "audiocpu": 0x02000,  # 8 KB Z80 sound ROM at 0x0000-0x1FFF
        "tiles":    0x04000,  # 16 KB 8x8 4bpp tiles
        "sprites":  0x10000,  # 64 KB 16x16 4bpp interleaved sprites
        "proms":    0x00500,  # 3x256B RGB + 256B char LUT + 256B sprite LUT
    },
    roms={
        "maincpu": [
            RomEntry("11c_n14.bin", 0x6000, 0x2000, 0xF698E6DD, "99220eeee4e7b88caa26f2d08502689e1f1fcdf8"),
            RomEntry("12a_o13.bin", 0x8000, 0x4000, 0x826E7035, "bd62783cb1ba4e7f0196f337280461bb7627f70f"),
            RomEntry("12d_o17.bin", 0xC000, 0x4000, 0x161C25C8, "373a92b8412676ad9870cb562c73e47db7b40bea"),
        ],
        "audiocpu": [
            RomEntry("06e_n10.bin", 0x0000, 0x2000, 0x2CF9D670, "b324b92aff70d7878160128611dd5fdec6949659"),
        ],
        "tiles": [
            RomEntry("o11",         0x0000, 0x4000, 0x3C82AAF3, "c84256ac5fd5e40b197651c56e303c69aae72950"),
        ],
        "sprites": [
            RomEntry("001",         0x0000, 0x4000, 0xA2BA0DF5, "873d49c1c2efbb222d1bf63396729d4b7d9477c3"),
            RomEntry("003",         0x4000, 0x4000, 0x9775AB32, "0271567c5f5a6bb2eaffb9d5dc2af6b8142dc8a9"),
            RomEntry("005",         0x8000, 0x4000, 0xBA44AEEF, "410bfd9146242254a920092e280af87586709527"),
            RomEntry("007",         0xC000, 0x4000, 0x31AFC153, "31ca33f585fddb86131ef61de73e3563fa027455"),
        ],
        "proms": [
            RomEntry("01i_d19.bin", 0x0000, 0x0100, 0x8B83E7CF, "4fce779947f9f318023c7c54a71a4751f6bb8eb1"),  # R
            RomEntry("03i_d21.bin", 0x0100, 0x0100, 0x3556304A, "6f4fc3ef6b1b44278e7c8c1034ee4fbef90cf85a"),  # G
            RomEntry("02i_d20.bin", 0x0200, 0x0100, 0x676A0669, "14236a831204d52cdf8c2ef318a565d6c5587ce0"),  # B
            RomEntry("12h_d22.bin", 0x0300, 0x0100, 0x872BE05C, "1525303589d7ed909bc6e2827fbaa2c16ad4030b"),  # char LUT
            RomEntry("f09_d18.bin", 0x0400, 0x0100, 0x7396B374, "fedcc421a61d6623dc9c41b0a3e164efeb50ec7c"),  # sprite LUT
        ],
    },
    c_units=[
        ("games/mikie/sn76489.c",    ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/mikie/audio.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/mikie/hw.c",         ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/mikie/video.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/mikie/game_mikie.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/mikie"],
)

# Rally-X (Namco 1980, Z80 @ 3.072 MHz + Namco 3-voice WSG + discrete BANG) — MAME ROM_START( rallyx )
RALLYX_SPEC = GameSpec(
    id="rallyx",
    title="Rally-X (Namco)",
    zip_name="rallyx.zip",
    rom_dir="rom/rallyx",
    extra_entries="games/rallyx/extra_entries.txt",
    missing_file="faltantes_rallyx.txt",
    state_file="resume_rallyx.bin",
    exe_name="games/rallyx.exe",
    cfg_path="games/rallyx/rallyx.cfg",
    display_name="Rally-X",
    set_name="rallyx",
    year=1980,
    manufacturer="Namco",
    hardware="Z80 + Namco WSG",
    directions=4,
    num_buttons=1,
    btn1_label="Smoke Screen",
    has_difficulty=True,
    has_overclock=False,
    cpu="z80",
    noreturn_rst=frozenset(),
    initial_seeds=(0x0000, 0x0003, 0x0008, 0x0030, 0x0038, 0x003A, 0x3804),
    region_sizes={
        "maincpu": 0x4000,  # 16 KB Z80 ROM at 0x0000-0x3FFF
        "gfx1":    0x1000,  # 4 KB 2-bpp tiles & sprites
        "gfx2":    0x0100,  # 256 B radar dot shapes PROM
        "proms":   0x0120,  # 32 B palette PROM + 256 B color LUT PROM
        "namco":   0x0200,  # 256 B WSG waveform PROM + 256 B unused sound PROM
    },
    roms={
        "maincpu": [
            RomEntry("1b",          0x0000, 0x1000, 0x5882700D, "b6029e9730f1694894fe8b729ac0ba8d6712dea9"),
            RomEntry("rallyxn.1e",  0x1000, 0x1000, 0xED1EBA2B, "82d3a4b34b0ff5cfdb8ca7c18ad5c63d943b8484"),
            RomEntry("rallyxn.1h",  0x2000, 0x1000, 0x4F98DD1C, "8a20fadcea76802d1c412ba62086abb846ad54a8"),
            RomEntry("rallyxn.1k",  0x3000, 0x1000, 0x9AACCCF0, "9b22079972c0f9970d62d62751db4783a87796d5"),
        ],
        "gfx1": [
            RomEntry("8e",          0x0000, 0x1000, 0x277C1DE5, "30bc57263e8dad870c501c76bce6f42d69ab9e00"),
        ],
        "gfx2": [
            RomEntry("im5623.8m",   0x0000, 0x0100, 0x3C16F62C, "7a3800be410e306cf85753b9953ffc5575afbcd6"),
        ],
        "proms": [
            RomEntry("m3-7603.11n", 0x0000, 0x0020, 0xC7865434, "70c1c9610ba6f1ead77f347e7132958958bccb31"),
            RomEntry("im5623.8p",   0x0020, 0x0100, 0x834D4FDA, "617864d3df0917a513e8255ad8d96ae7a04da5a1"),
        ],
        "namco": [
            RomEntry("im5623.3p",   0x0000, 0x0100, 0x4BAD7017, "3e6da9d798f5e07fa18d6ce7d0b148be98c766d5"),
            RomEntry("im5623.2m",   0x0100, 0x0100, 0x77245B66, "0c4d0bee858b97632411c440bea6948a74759746"),
        ],
    },
    c_units=[
        ("games/rallyx/namco_wsg.c",   ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/rallyx/audio.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/rallyx/hw.c",          ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/rallyx/video.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/rallyx/game_rallyx.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/rallyx"],
)

# Phoenix (Amstar 1980, I8085A/8080-subset @ 2.75 MHz + MN6221AA + discrete noise/tone) — MAME ROM_START( phoenix )
PHOENIX_SPEC = GameSpec(
    id="phoenix",
    title="Phoenix (Amstar)",
    zip_name="phoenix.zip",
    rom_dir="rom/phoenix",
    extra_entries="games/phoenix/extra_entries.txt",
    missing_file="faltantes_phoenix.txt",
    state_file="resume_phoenix.bin",
    exe_name="games/phoenix.exe",
    cfg_path="games/phoenix/phoenix.cfg",
    display_name="Phoenix",
    set_name="phoenix",
    year=1980,
    manufacturer="Amstar",
    hardware="I8085A + MN6221AA",
    directions=2,
    num_buttons=2,
    btn1_label="Fire",
    btn2_label="Shield",
    has_difficulty=False,
    has_overclock=False,
    cpu="z80",
    noreturn_rst=frozenset(),
    initial_seeds=(0x0000,),
    region_sizes={
        "maincpu": 0x4000,  # 16 KB 8085A/8080 ROM at 0x0000-0x3FFF
        "bgtiles": 0x1000,  # 4 KB 2-bpp BG tiles
        "fgtiles": 0x1000,  # 4 KB 2-bpp FG tiles
        "proms":   0x0200,  # 256 B low + 256 B high color PROMs
    },
    roms={
        "maincpu": [
            RomEntry("ic45",         0x0000, 0x0800, 0x9F68086B, "fc3cef299bf03bf0586c4047c6b96ca666846220"),
            RomEntry("ic46",         0x0800, 0x0800, 0x273A4A82, "6f3019a074e73ff50ceb92f655fcf15659f34919"),
            RomEntry("ic47",         0x1000, 0x0800, 0x3D4284B9, "6e69f8f0d537fe89140cd95d2398531d7e93d102"),
            RomEntry("ic48",         0x1800, 0x0800, 0xCB5D9915, "49bcf55a5721cfcc02c3b811a4b601e35ea576db"),
            RomEntry("h5-ic49.5a",   0x2000, 0x0800, 0xA105E4E7, "b35142a91b6b7fdf7535202671793393c9f4685f"),
            RomEntry("h6-ic50.6a",   0x2800, 0x0800, 0xAC5E9EC1, "0402e5241d99759d804291998efd43f37ce99917"),
            RomEntry("h7-ic51.7a",   0x3000, 0x0800, 0x2EAB35B4, "849bf8273317cc869bdd67e50c68399ee8ece81d"),
            RomEntry("h8-ic52.8a",   0x3800, 0x0800, 0xAFF8E9C5, "e4164f85ec12d4d9bcbffba27ab1f51b3599f6d0"),
        ],
        "bgtiles": [
            RomEntry("ic23.3d",      0x0000, 0x0800, 0x3C7E623F, "e7ff5fc371664af44785c079e92eeb2d8530187b"),
            RomEntry("ic24.4d",      0x0800, 0x0800, 0x59916D3B, "71aec70a8e096ed1f0c2297b3ae7dca1b8ecc38d"),
        ],
        "fgtiles": [
            RomEntry("b1-ic39.3b",   0x0000, 0x0800, 0x53413E8F, "d772358505b973b10da840d204afb210c0c746ec"),
            RomEntry("b2-ic40.4b",   0x0800, 0x0800, 0x0BE2BA91, "af9243ee23377b632b9b7d0b84d341d06bf22480"),
        ],
        "proms": [
            RomEntry("mmi6301.ic40", 0x0000, 0x0100, 0x79350B25, "57411be4c1d89677f7919ae295446da90612c8a8"),
            RomEntry("mmi6301.ic41", 0x0100, 0x0100, 0xE176B768, "e2184dd495ed579f10b6da0b78379e02d7a6229f"),
        ],
    },
    c_units=[
        ("games/phoenix/audio.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/phoenix/hw.c",           ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/phoenix/video.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/phoenix/game_phoenix.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/phoenix"],
)

# Contra (US / Asia, set 1, Konami GX633 1987) — MAME ROM_START( contra )
CONTRA_SPEC = GameSpec(
    id="contra",
    title="Contra (US / Asia, set 1)",
    zip_name="contra.zip",
    rom_dir="rom/contra",
    extra_entries="games/contra/extra_entries.txt",
    missing_file="faltantes_contra.txt",
    state_file="resume_contra.bin",
    exe_name="games/contra.exe",
    cfg_path="games/contra/contra.cfg",
    display_name="Contra",
    set_name="contra",
    year=1987,
    manufacturer="Konami",
    hardware="Dual MC6809 + YM2151",
    directions=4,
    num_buttons=2,
    btn1_label="Shoot",
    btn2_label="Jump",
    has_difficulty=True,
    has_overclock=False,
    cpu="m6809",
    bank_start=0x6000,
    bank_end=0x8000,
    bank_write_addr=0x7000,
    bank_layout="contra",
    bank_shift=0,
    bank_mask=0x0F,
    sound_cpu="m6809",
    sound_extra_entries="games/contra/sound_extra_entries.txt",
    region_sizes={
        "maincpu":   0x20000,  # 633i02.17a + 633m03.18a (32KB fixed @ 0x8000 + 16x8KB banks @ 0x6000)
        "audiocpu":  0x10000,  # 633e01.12a loaded at 0x8000..0xFFFF (fixed_high layout)
        "k007121_1": 0x80000,  # 633e04.7d + 633e05.7f (K007121 #1, 16-bit interleaved)
        "k007121_2": 0x80000,  # 633e06.16d + 633e07.16f (K007121 #2, 16-bit interleaved)
        "proms":     0x00400,  # 4x 256B lookup PROMs
    },
    roms={
        "maincpu": [
            RomEntry("633i02.17a", 0x00000, 0x10000, 0xB2F7BD9A, "6c29568419bc49f0be3995b0c34edd9038f6f8d9"),
            RomEntry("633m03.18a", 0x10000, 0x10000, 0xD045E1DA, "ec781e98a6efb14861223250c6239b06ec98ed0b"),
        ],
        "audiocpu": [
            RomEntry("633e01.12a", 0x08000, 0x08000, 0xD1549255, "d700c7de36746ba247e3a5d0410b7aa036aa4073"),
        ],
        "k007121_1": [
            RomEntry("633e04.7d",  0x00000, 0x40000, 0x14DDC542, "c7d8592672a6e50c2fe6b0670001c340022f16f9"),
            RomEntry("633e05.7f",  0x40000, 0x40000, 0x42185044, "a6e2598d766e6995c1a912e4a04987e6f4d547ff"),
        ],
        "k007121_2": [
            RomEntry("633e06.16d", 0x00000, 0x40000, 0x9CF6FAAE, "9ab79c06cb541ce6fdac322886b8a14a2f3f5cf7"),
            RomEntry("633e07.16f", 0x40000, 0x40000, 0xF2D06638, "0fa0fbfc53ab5c31b9de22f90153d9af37ff22ce"),
        ],
        "proms": [
            RomEntry("633e08.10g", 0x0000, 0x0100, 0x9F0949FA, "7c8fefdcae4523d008a7d39062194c7a80aa3500"),
            RomEntry("633e09.12g", 0x0100, 0x0100, 0x14CA5E19, "eeee2f8b3d1e4acf47de1e74c4e507ff924591e7"),
            RomEntry("633f10.18g", 0x0200, 0x0100, 0x2B244D84, "c3bde7afb501bae58d07721c637dc06938c22150"),
            RomEntry("633f11.20g", 0x0300, 0x0100, 0x14CA5E19, "eeee2f8b3d1e4acf47de1e74c4e507ff924591e7"),
        ],
    },
    c_units=[
        ("games/contra/ym2151.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/contra/audio.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/contra/hw.c",          ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/contra/video.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/contra/game_contra.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/contra"],
)

# Vs. Super Mario Bros. (Nintendo VS. UniSystem, RP2A03 + RP2C04-0004) — MAME ROM_START( suprmrioa )
SUPRMRIO_SPEC = GameSpec(
    id="suprmrio",
    title="Vs. Super Mario Bros.",
    zip_name="suprmrio.zip",
    rom_dir="rom/suprmrio",
    extra_entries="games/suprmrio/extra_entries.txt",
    missing_file="faltantes_suprmrio.txt",
    state_file="resume_suprmrio.bin",
    exe_name="games/suprmrio.exe",
    cfg_path="games/suprmrio/suprmrio.cfg",
    display_name="Vs. Super Mario Bros.",
    set_name="suprmrio",
    year=1986,
    manufacturer="Nintendo",
    hardware="RP2A03 (6502) + RP2C04",
    directions=4,
    num_buttons=2,
    btn1_label="Jump (A)",
    btn2_label="Run / Fire (B)",
    has_difficulty=True,
    has_overclock=False,
    cpu="m6502",
    rom_base=0x8000,
    noreturn_calls=frozenset({0x90BB}),
    region_sizes={
        "maincpu": 0x8000,  # 32 KB PRG ROM @ $8000-$FFFF
        "gfx1":    0x4000,  # 16 KB CHR ROM (2x 8 KB banks)
    },
    roms={
        "maincpu": [
            RomEntry("1d", 0x0000, 0x2000, 0xBE4D5436, "08162a7c987f1939d09bebdb676f596c86abf465"),
            RomEntry("1c", 0x2000, 0x2000, 0x0011FC5A, "5c2c49938a12affc03e64e5bdab307998be20020"),
            RomEntry("1b", 0x4000, 0x2000, 0xB1B87893, "8563ceaca664cf4495ef1020c07179ca7e4af9f3"),
            RomEntry("1a", 0x6000, 0x2000, 0x1ABF053C, "f17db88ce0c9bf1ed88dc16b9650f11d10835cec"),
        ],
        "gfx1": [
            RomEntry("2b", 0x0000, 0x2000, 0x42418D40, "22ab61589742cfa4cc6856f7205d7b4b8310bc4d"),
            RomEntry("2a", 0x2000, 0x2000, 0x15506B86, "69ecf7a3cc8bf719c1581ec7c0d68798817d416f"),
        ],
    },
    c_units=[
        ("games/suprmrio/ppu.c",           ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/suprmrio/apu.c",           ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/suprmrio/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/suprmrio/game_suprmrio.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/suprmrio"],
)

# Wonder Boy (set 1, 315-5177, Sega System 1) — MAME ROM_START( wboy )
WBOY_SPEC = GameSpec(
    id="wboy",
    title="Wonder Boy (set 1, 315-5177)",
    zip_name="wboy.zip",
    rom_dir="rom/wboy",
    extra_entries="games/wboy/extra_entries.txt",
    missing_file="faltantes_wboy.txt",
    state_file="resume_wboy.bin",
    exe_name="games/wboy.exe",
    cfg_path="games/wboy/wboy.cfg",
    display_name="Wonder Boy",
    set_name="wboy",
    year=1986,
    manufacturer="Sega / Escape",
    hardware="Dual Z80 (315-5177) + 2x SN76489",
    directions=2,
    num_buttons=2,
    btn1_label="Fire / Run",
    btn2_label="Jump",
    has_difficulty=True,
    has_overclock=False,
    cpu="z80",
    decrypt="sega_315_5177",
    noreturn_rst=frozenset(),
    noreturn_calls=frozenset({0x0ACB}),
    initial_seeds=(0x0000, 0x0038),
    sound_cpu="z80",
    sound_extra_entries="games/wboy/sound_extra_entries.txt",
    sound_noreturn_rst=frozenset(),
    sound_initial_seeds=(0x0000, 0x0038, 0x0066),
    region_sizes={
        "maincpu":  0xC000,   # 48 KB (0x0000-0x7FFF encrypted, 0x8000-0xBFFF raw)
        "audiocpu": 0x2000,   # 8 KB sound Z80 ROM
        "tiles":    0xC000,   # 48 KB (3 planes x 16 KB = 2,048 8x8 3-bpp tiles)
        "sprites":  0x10000,  # 64 KB (2 banks x 32 KB, 4-bpp variable-width)
        "proms":    0x0100,   # 256 B priority/collision lookup PROM
    },
    roms={
        "maincpu": [
            RomEntry("epr-7489.116", 0x0000, 0x4000, 0x130F4B70, "4a2ea5bc06f3a240c68813be3a9f9bef2bcf4e9c"),
            RomEntry("epr-7490.109", 0x4000, 0x4000, 0x9E656733, "2233beb874b7cb48899afe603fef567932951a88"),
            RomEntry("epr-7491.96",  0x8000, 0x4000, 0x1F7D0EFE, "a1b4f8faf1614f4808df1292209c340f1490adbd"),
        ],
        "audiocpu": [
            RomEntry("epr-7498.120", 0x0000, 0x2000, 0x78AE1E7B, "86032f443359b0bb2766e33024ed2e320aa9bc84"),
        ],
        "tiles": [
            RomEntry("epr-7497.62",  0x0000, 0x2000, 0x08D609CA, "11799e9ef7e6942b304f132b404bff3ed44d524b"),
            RomEntry("epr-7496.61",  0x2000, 0x2000, 0x6F61FDF1, "21826aebf5835b9f3d9c467c8647809c1bc0d01f"),
            RomEntry("epr-7495.64",  0x4000, 0x2000, 0x6A0D2C2D, "8c21d7f0768e8dda2b7185f3c510cae4229a4a2e"),
            RomEntry("epr-7494.63",  0x6000, 0x2000, 0xA8E281C7, "a88b80a7b94ab1401bbf28d7707fdf28a5505127"),
            RomEntry("epr-7493.66",  0x8000, 0x2000, 0x89305DF4, "7a5098624769a31e7512f56831e818bce6a18871"),
            RomEntry("epr-7492.65",  0xA000, 0x2000, 0x60F806B1, "f91e5868a455dff2bce3c2891a7cfd648957cd73"),
        ],
        "sprites": [
            RomEntry("epr-7485.117", 0x0000, 0x4000, 0xC2891722, "e4e11c0e9bd0dc121c25349493f2b13d2ff8c807"),
            RomEntry("epr-7487.04",  0x4000, 0x4000, 0x2D3A421B, "d70440a8703ccface3212cd9544c950b36263e8c"),
            RomEntry("epr-7486.110", 0x8000, 0x4000, 0x8D622C50, "9a76a50204c618347d3e8eee6cda841becd906eb"),
            RomEntry("epr-7488.05",  0xC000, 0x4000, 0x007C2F1B, "c2f1376144a49d20cb35384648e06d06978474c1"),
        ],
        "proms": [
            RomEntry("pr-5317.76",   0x0000, 0x0100, 0x648350B8, "c7986aa9127ef5b50b845434cb4e81dff9861cd2"),
        ],
    },
    c_units=[
        ("games/wboy/sn76489.c",   ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/wboy/audio.c",     ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/wboy/video.c",     ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/wboy/hw.c",        ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/wboy/game_wboy.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/wboy"],
)

# Splatterhouse (World, new version SH3, Namco System 1 1988) — MAME ROM_START( splatter )
SPLATTER_SPEC = GameSpec(
    id="splatter",
    title="Splatterhouse (World, SH3)",
    zip_name="splatter.zip",
    rom_dir="rom/splatter",
    extra_entries="games/splatter/extra_entries.txt",
    missing_file="faltantes_splatter.txt",
    state_file="resume_splatter.bin",
    exe_name="games/splatter.exe",
    cfg_path="games/splatter/splatter.cfg",
    display_name="Splatterhouse",
    set_name="splatter",
    year=1988,
    manufacturer="Namco",
    hardware="3x MC6809E + HD63701V0 + YM2151 + CUS30 + 2x DAC",
    directions=4,
    num_buttons=2,
    btn1_label="Attack",
    btn2_label="Jump",
    has_difficulty=False,
    has_overclock=False,
    cpu="m6809_namcos1",
    bank_layout="namcos1_main",
    sub_cpu="m6809",
    sub_extra_entries="games/splatter/sub_extra_entries.txt",
    sub_missing_file="faltantes_splatter_sub.txt",
    sub_bank_layout="namcos1_sub",
    sound_cpu="m6809",
    sound_extra_entries="games/splatter/sound_extra_entries.txt",
    sound_missing_file="faltantes_splatter_snd.txt",
    sound_bank_layout="fixed_c000",
    mcu_cpu="hd63701",
    mcu_extra_entries="games/splatter/mcu_extra_entries.txt",
    mcu_missing_file="faltantes_splatter_mcu.txt",
    mcu_rom_base=0xF000,
    region_sizes={
        "audiocpu":  0x20000,   # sh1_snd0b.bin + sh1_snd1.bin (128 KB)
        "mainrom":   0x80000,   # sh1_prg0..4 + sh3_prg5..7 (8 x 64 KB = 512 KB, 64 x 8 KB pages)
        "mcu":       0x01000,   # cus64-64a1.mcu (4 KB internal HD63701V0 ROM @ 0xF000-0xFFFF)
        "voice":     0x80000,   # sh_voi-0..3.bin (4 x 128 KB = 512 KB PCM samples)
        "tmap_mask": 0x20000,   # sh_chr-8.bin (128 KB 1-bpp tile masks)
        "tmap_chr":  0xC0000,   # sh_chr-0..5.bin (6 x 128 KB = 768 KB 8-bpp raw tiles)
        "sprite":    0x100000,  # sh_obj-0..7.bin (8 x 128 KB = 1 MB 4-bpp 32x32 sprites)
    },
    roms={
        "audiocpu": [
            RomEntry("sh1_snd0b.bin", 0x00000, 0x10000, 0x03B47A5C, "6fc1cb95347880d0fcadac4d5c2a46734211afc4"),
            RomEntry("sh1_snd1.bin",  0x10000, 0x10000, 0x8ECE9E0A, "578da932a7684c6f633dde1d6412011c727c2380"),
        ],
        "mainrom": [
            RomEntry("sh1_prg0.bin",  0x00000, 0x10000, 0x4E07E6D9, "9bca8aca0041c311c403cf3b9a2365d704b39769"),
            RomEntry("sh1_prg1.bin",  0x10000, 0x10000, 0x7A3EFE09, "2271356be580e29cf70dbb70f797fb3c49666ada"),
            RomEntry("sh1_prg2.bin",  0x20000, 0x10000, 0x434DBE7D, "40bb1d4ed8e6563f98732501e212d7324c714af2"),
            RomEntry("sh1_prg3.bin",  0x30000, 0x10000, 0x955CE93F, "5ba493769595bc9ebf5404a50435aaf0918d7dd3"),
            RomEntry("sh1_prg4.bin",  0x40000, 0x10000, 0x350DEE5B, "8928a7453ff52b3c7abbf28b2ab08b2e63b16d28"),
            RomEntry("sh3_prg5.bin",  0x50000, 0x10000, 0x3AF893D9, "b7b6080d8d7769155d0ba8d193c2876ada9c5dc6"),
            RomEntry("sh3_prg6.bin",  0x60000, 0x10000, 0x0579E90E, "7ca32e370adce00d4f5152cfa1b691a1685e8dd1"),
            RomEntry("sh3_prg7.bin",  0x70000, 0x10000, 0x653B4509, "59fc84654acc88a1f748e5b632cbef8a78f4288e"),
        ],
        "mcu": [
            RomEntry("cus64-64a1.mcu", 0x00000, 0x01000, 0xFFB5C0BD, "7a38c0cc2553c627f4ec507fb6e807cf7d537c02"),
        ],
        "voice": [
            RomEntry("sh_voi-0.bin",  0x00000, 0x20000, 0x2199CB66, "f1c4e3fb0e7c6eae50c698cded8c85a3cbd36672"),
            RomEntry("sh_voi-1.bin",  0x20000, 0x20000, 0x9B6472AF, "b7cde805a4d25f9c332c2c13ffa474e683ec76d5"),
            RomEntry("sh_voi-2.bin",  0x40000, 0x20000, 0x25EA75B6, "aafebbdddf4a2924d9e5a850ffb6861cb5c4a769"),
            RomEntry("sh_voi-3.bin",  0x60000, 0x20000, 0x5EEBCDB4, "973e95a49cb1dda14e4c61580501c997fc7bc015"),
        ],
        "tmap_mask": [
            RomEntry("sh_chr-8.bin",  0x00000, 0x20000, 0x321F483B, "84d75367d2e3ae210ecd17c163b336f609628a91"),
        ],
        "tmap_chr": [
            RomEntry("sh_chr-0.bin",  0x00000, 0x20000, 0x4DD2EF05, "c756c0986db9e61cf44379fafb00295f0d434667"),
            RomEntry("sh_chr-1.bin",  0x20000, 0x20000, 0x7A764999, "836aee2c9abe2a8e3806b53e051f76dcf4266212"),
            RomEntry("sh_chr-2.bin",  0x40000, 0x20000, 0x6E6526EE, "f96a672b4293657398cfc6c1cf4ab4e4b223f7f9"),
            RomEntry("sh_chr-3.bin",  0x60000, 0x20000, 0x8D05ABDB, "cdf6ae9edc880a1d750a4c36b9dc7150aab8e249"),
            RomEntry("sh_chr-4.bin",  0x80000, 0x20000, 0x1E1F8488, "3649564746516260b8b2df404e0ccf874d3441f9"),
            RomEntry("sh_chr-5.bin",  0xA0000, 0x20000, 0x684CF554, "77d3b6f03c8a96bd6e8bb7d2264fbfeb43bcde3d"),
        ],
        "sprite": [
            RomEntry("sh_obj-0.bin",  0x00000, 0x20000, 0x1CEDBBAE, "22811a9376195794f18ee8d377b2548d27fc868e"),
            RomEntry("sh_obj-1.bin",  0x20000, 0x20000, 0xE56E91EE, "12b823ca92fb518d84c0432925ae8a4b33a1354d"),
            RomEntry("sh_obj-2.bin",  0x40000, 0x20000, 0x3DFB0230, "bf68a20544931b9673ce1f9e81b5f82e99f50bd0"),
            RomEntry("sh_obj-3.bin",  0x60000, 0x20000, 0xE4E5A581, "e6cebef3dafbcdfd8e9e25b0796af47c8673473f"),
            RomEntry("sh_obj-4.bin",  0x80000, 0x20000, 0xB2422182, "84cba3b7552756a206793f4c7b90fc6b8821963d"),
            RomEntry("sh_obj-5.bin",  0xA0000, 0x20000, 0x24D0266F, "5c768343554209a7d7858afe41489a58809dd5f1"),
            RomEntry("sh_obj-6.bin",  0xC0000, 0x20000, 0x80830B0E, "f9d69ece0827f5ec46473142d24f3191d40a0d57"),
            RomEntry("sh_obj-7.bin",  0xE0000, 0x20000, 0x08B1953A, "f84f97e8e14ed6fcf99565d2603651831101ed2f"),
        ],
    },
    c_units=[
        ("games/splatter/ym2151.c",            ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/splatter/cus30.c",             ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/splatter/audio.c",             ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/splatter/video.c",             ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/splatter/hw.c",                ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/splatter/cpu_host_splatter.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/splatter/game_splatter.c",     ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/splatter"],
)

GAMES: Dict[str, GameSpec] = {
    DKONG_SPEC.id: DKONG_SPEC,
    CKONG_SPEC.id: CKONG_SPEC,
    CKONGPT2_SPEC.id: CKONGPT2_SPEC,
    DKONGJR_SPEC.id: DKONGJR_SPEC,
    PENGO_SPEC.id: PENGO_SPEC,
    GNG_SPEC.id: GNG_SPEC,
    XSLEENA_SPEC.id: XSLEENA_SPEC,
    GBERET_SPEC.id: GBERET_SPEC,
    COMMANDO_SPEC.id: COMMANDO_SPEC,
    PSYCHIC5_SPEC.id: PSYCHIC5_SPEC,
    KUNGFUM_SPEC.id: KUNGFUM_SPEC,
    BLKTIGER_SPEC.id: BLKTIGER_SPEC,
    TROJAN_SPEC.id: TROJAN_SPEC,
    DDRAGON_SPEC.id: DDRAGON_SPEC,
    DDRAGON2_SPEC.id: DDRAGON2_SPEC,
    BAGMAN_SPEC.id: BAGMAN_SPEC,
    DORUNRUN_SPEC.id: DORUNRUN_SPEC,
    IRONHORS_SPEC.id: IRONHORS_SPEC,
    MARIO_SPEC.id: MARIO_SPEC,
    MIKIE_SPEC.id: MIKIE_SPEC,
    RALLYX_SPEC.id: RALLYX_SPEC,
    PHOENIX_SPEC.id: PHOENIX_SPEC,
    CONTRA_SPEC.id: CONTRA_SPEC,
    SUPRMRIO_SPEC.id: SUPRMRIO_SPEC,
    WBOY_SPEC.id: WBOY_SPEC,
    SPLATTER_SPEC.id: SPLATTER_SPEC,
}

# Pitfall II (not encrypted, Sega System 1 sys1pio) — MAME ROM_START( pitfall2u )
PITFALLU_SPEC = GameSpec(
    id="pitfallu",
    title="Pitfall II (not encrypted)",
    zip_name="pitfallu.zip",
    rom_dir="rom/pitfallu",
    extra_entries="games/pitfallu/extra_entries.txt",
    missing_file="faltantes_pitfallu.txt",
    state_file="resume_pitfallu.bin",
    exe_name="games/pitfallu.exe",
    cfg_path="games/pitfallu/pitfallu.cfg",
    display_name="Pitfall II",
    set_name="pitfallu",
    year=1985,
    manufacturer="Sega",
    hardware="Dual Z80 + 2x SN76489",
    directions=4,
    num_buttons=1,
    btn1_label="Jump",
    has_difficulty=False,
    has_overclock=False,
    cpu="z80",
    decrypt="",
    noreturn_rst=frozenset(),
    noreturn_calls=frozenset(),
    initial_seeds=(0x0000, 0x0038),
    sound_cpu="z80",
    sound_extra_entries="games/pitfallu/sound_extra_entries.txt",
    sound_noreturn_rst=frozenset(),
    sound_initial_seeds=(0x0000, 0x0038, 0x0066),
    region_sizes={
        "maincpu":  0xC000,   # 48 KB (unencrypted Z80 ROM)
        "audiocpu": 0x2000,   # 8 KB sound Z80 ROM
        "tiles":    0xC000,   # 48 KB (3 planes x 16 KB = 2,048 8x8 3-bpp tiles)
        "sprites":  0x8000,   # 32 KB (1 bank, 4-bpp variable-width)
        "proms":    0x0100,   # 256 B priority/collision lookup PROM
    },
    roms={
        "maincpu": [
            RomEntry("epr-6623.116",  0x0000, 0x4000, 0xBCB47ED6, "d33421999f899c0a4dc0d4553614c1f5c7027257"),
            RomEntry("epr-6624a.109", 0x4000, 0x4000, 0x6E8B09C1, "4869ca4d3f0b08cd3df4c82be9cfc774ddeb3010"),
            RomEntry("epr-6625.96",   0x8000, 0x4000, 0xDC5484BA, "62fffff7d935c104def5f09e9dc4a26fa4ce4f94"),
        ],
        "audiocpu": [
            RomEntry("epr-6462.120",  0x0000, 0x2000, 0x86BB9185, "89add2e3784e8f5a20b895fb2c4466bdd6c34b0c"),
        ],
        "tiles": [
            RomEntry("epr-6474a.62",  0x0000, 0x2000, 0x9F1711B9, "c652010a8b19828f81fd101aa1ea781e250c4ec2"),
            RomEntry("epr-6473a.61",  0x2000, 0x2000, 0x8E53B8DD, "23e04589f2b523d6b8e46d16f40e59685e27f522"),
            RomEntry("epr-6472a.64",  0x4000, 0x2000, 0xE0F34A11, "b7a96a1867f8bd3cc1251b5fd12991c406e62a37"),
            RomEntry("epr-6471a.63",  0x6000, 0x2000, 0xD5BC805C, "520afa7617e8dfd09bf469c01ac606a4a3acdc5e"),
            RomEntry("epr-6470a.66",  0x8000, 0x2000, 0x1439729F, "54ea6ef54be6dcc2a5d00f7f817fd8836a02b3b9"),
            RomEntry("epr-6469a.65",  0xA000, 0x2000, 0xE4AC6921, "f95e3b368c2c6dbf8265fb314d73019fe7dcce22"),
        ],
        "sprites": [
            RomEntry("epr-6454a.117", 0x0000, 0x4000, 0xA5D96780, "e0571f6fd031bbe2d971c3be7b96a017b0ea4be9"),
            RomEntry("epr-6455.05",   0x4000, 0x4000, 0x32EE64A1, "21743f78735fc9105fbbfac420bdaa2965b4b56f"),
        ],
        "proms": [
            RomEntry("pr-5317.76",    0x0000, 0x0100, 0x648350B8, "c7986aa9127ef5b50b845434cb4e81dff9861cd2"),
        ],
    },
    c_units=[
        ("games/pitfallu/sn76489.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/pitfallu/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/pitfallu/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/pitfallu/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/pitfallu/game_pitfallu.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/pitfallu"],
)

GAMES[PITFALLU_SPEC.id] = PITFALLU_SPEC

# Crazy Climber (US set 1, Nichibutsu 1980) — MAME ROM_START( cclimber )
CCLIMBER_SPEC = GameSpec(
    id="cclimber",
    title="Crazy Climber (US set 1)",
    zip_name="cclimber.zip",
    rom_dir="rom/cclimber",
    extra_entries="games/cclimber/extra_entries.txt",
    missing_file="faltantes_cclimber.txt",
    state_file="resume_cclimber.bin",
    exe_name="games/cclimber.exe",
    cfg_path="games/cclimber/cclimber.cfg",
    display_name="Crazy Climber",
    set_name="cclimber",
    year=1980,
    manufacturer="Nichibutsu",
    hardware="Z80 + AY-3-8910 + 4-bit DAC",
    directions=4,
    twin_stick=True,
    num_buttons=0,
    btn1_label="",
    has_difficulty=False,
    has_overclock=False,
    cpu="z80",
    decrypt="cclimber",
    noreturn_rst=frozenset(),
    initial_seeds=(0x0000, 0x0066),
    region_sizes={
        "maincpu":   0x5000,  # 20 KB (opcode-encrypted Z80 ROM)
        "tile":      0x4000,  # 16 KB (4x2 KB with 2 KB gaps at 0x0800/0x1800/0x2800/0x3800)
        "bigsprite": 0x1000,  # 4 KB (2x2 KB 2-bpp 8x8 bigsprite tiles)
        "proms":     0x0060,  # 96 B (3x32 B resistor-weighted RGB PROMs)
        "samples":   0x2000,  # 8 KB (4-bit R-2R DAC PCM voice samples)
    },
    roms={
        "maincpu": [
            RomEntry("cc11", 0x0000, 0x1000, 0x217EC4FF, "334604c3a051d57440a9d0bfc34b809418ef1d2d"),
            RomEntry("cc10", 0x1000, 0x1000, 0xB3C26CEF, "f52cb5482c12a9c5fb56e2e2aec7cab0ed23e5a5"),
            RomEntry("cc09", 0x2000, 0x1000, 0x6DB0879C, "c0ba1976c1dcd6edadd78073173a26851ae8dd4f"),
            RomEntry("cc08", 0x3000, 0x1000, 0xF48C5FE3, "79072bbbf37387998ffd031afe8eb569a16fa9bd"),
            RomEntry("cc07", 0x4000, 0x1000, 0x3E873BAF, "8870dc5948cdd3c8d2fe9e54a20cf6c311c94e53"),
        ],
        "tile": [
            RomEntry("cc06", 0x0000, 0x0800, 0x481B64CC, "3f35c545fc784ed4f969aba2d7be6e13a5ae32b7"),
            RomEntry("cc05", 0x1000, 0x0800, 0x2C33B760, "2edea8fe13376fbd51a5586d97aba3b30d78e94b"),
            RomEntry("cc04", 0x2000, 0x0800, 0x332347CB, "4115ca32af73f1791635b7d9e093bf77088a8222"),
            RomEntry("cc03", 0x3000, 0x0800, 0x4E4B3658, "0d39a8cb5cd6cf06008be60707f9b277a8a32a2d"),
        ],
        "bigsprite": [
            RomEntry("cc02", 0x0000, 0x0800, 0x14F3ECC9, "a1b5121abfbe8f07580eb3fa6384352d239a3d75"),
            RomEntry("cc01", 0x0800, 0x0800, 0x21C0F9FB, "44fad56d302a439257216ddac9fd62b3666589f1"),
        ],
        "proms": [
            RomEntry("cclimber.pr1", 0x0000, 0x0020, 0x751C3325, "edce2bc883996c1d72dc6c1c9f62799b162d415a"),
            RomEntry("cclimber.pr2", 0x0020, 0x0020, 0xAB1940FA, "8d98e05cbaa6f55770c12e0a9a8ed9c73cc54423"),
            RomEntry("cclimber.pr3", 0x0040, 0x0020, 0x71317756, "1195f0a037e379cc1a3c0314cb746f5cd2bffe50"),
        ],
        "samples": [
            RomEntry("cc13", 0x0000, 0x1000, 0xE0042F75, "86cb31b110742a0f7ae33052c88f42d00deb5468"),
            RomEntry("cc12", 0x1000, 0x1000, 0x5DA13AAA, "b2d41e69435d09c456648a10e33f5e1fbb0bc64c"),
        ],
    },
    c_units=[
        ("games/cclimber/ay8910.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/cclimber/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/cclimber/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/cclimber/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/cclimber/game_cclimber.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/cclimber"],
)

GAMES[CCLIMBER_SPEC.id] = CCLIMBER_SPEC

# Choplifter (unprotected, Sega System 2 sys2row, 1985) — MAME ROM_START( chopliftu )
CHPLFTB_SPEC = GameSpec(
    id="chplftb",
    title="Choplifter (unprotected)",
    zip_name="chplftb.zip",
    rom_dir="rom/chplftb",
    extra_entries="games/chplftb/extra_entries.txt",
    missing_file="faltantes_chplftb.txt",
    state_file="resume_chplftb.bin",
    exe_name="games/chplftb.exe",
    cfg_path="games/chplftb/chplftb.cfg",
    display_name="Choplifter",
    set_name="chplftb",
    year=1985,
    manufacturer="Sega",
    hardware="Dual Z80 + 2x SN76489A (System 2)",
    directions=8,
    num_buttons=2,
    btn1_label="Fire",
    btn2_label="Turn",
    has_difficulty=True,
    has_overclock=False,
    cpu="z80",
    bank_start=0x8000,
    bank_end=0xC000,
    bank_write_port=0x15,
    bank_layout="fixed32k_banks16k",
    bank_shift=2,
    bank_mask=0x03,
    noreturn_rst=frozenset(),
    initial_seeds=(0x0000, 0x0013, 0x0038, 0x038000, 0x0380A8, 0x038400, 0x038622, 0x039400, 0x03A000),
    sound_cpu="z80",
    sound_extra_entries="games/chplftb/sound_extra_entries.txt",
    sound_noreturn_rst=frozenset(),
    sound_initial_seeds=(0x0000, 0x0038, 0x0066),
    region_sizes={
        "maincpu":     0x20000,  # 32 KB fixed + 4 x 16 KB banked Z80 ROM
        "audiocpu":    0x08000,  # 32 KB flat sound Z80 ROM
        "tiles":       0x18000,  # 96 KB 8x8 3-bpp tiles (4,096 tiles)
        "sprites":     0x20000,  # 128 KB 4-bpp sprites (4 banks x 32 KB)
        "color_proms": 0x00300,  # 3 x 256 B RGB palette PROMs
        "proms":       0x00100,  # 256 B priority/collision lookup PROM
    },
    roms={
        "maincpu": [
            RomEntry("epr-7152.90",  0x00000, 0x8000, 0xFE49D83E, "307be38dd73ed37b275c1b464d266a752cb06132"),
            RomEntry("epr-7153.91",  0x10000, 0x8000, 0x48697666, "0f4c6db9558272f5ceb347e742b284474f18b707"),
            RomEntry("epr-7154.92",  0x18000, 0x8000, 0x56D6222A, "ad8ccf15fe7f1d6716f78490892da0167d79f678"),
        ],
        "audiocpu": [
            RomEntry("epr-7130.126", 0x00000, 0x8000, 0x346AF118, "ef579818a45b8ebb276d5832092b26e232d5a737"),
        ],
        "tiles": [
            RomEntry("epr-7127.4",   0x00000, 0x8000, 0x1E708F6D, "b975e13bdc44105e7a15c2694e3ec53b60e23e5e"),
            RomEntry("epr-7128.5",   0x08000, 0x8000, 0xB922E787, "16087671ec7de25f749b5fd66409d48ef7b35820"),
            RomEntry("epr-7129.6",   0x10000, 0x8000, 0xBD3B6E6E, "c66f21b98cb8fc61a9318041ac1812c13099d974"),
        ],
        "sprites": [
            RomEntry("epr-7121.87",  0x00000, 0x8000, 0xF2B88F73, "2b06da1beabbea82d502fbe12f6ec3ef26056edd"),
            RomEntry("epr-7120.86",  0x08000, 0x8000, 0x517D7FD3, "3fb5c00224920c3f62fb86e82caf0fee2293e1e2"),
            RomEntry("epr-7123.89",  0x10000, 0x8000, 0x8F16A303, "5f2465505f001dc052e9de4cf66bc1d53fc8c7da"),
            RomEntry("epr-7122.88",  0x18000, 0x8000, 0x7C93F160, "6ab156cad7556808496070f8b02a708ce405c492"),
        ],
        "color_proms": [
            RomEntry("pr7119.20",    0x00000, 0x0100, 0xB2A8260F, "36c1debb4b3f2f190a25b18d533319d7380416de"),
            RomEntry("pr7118.14",    0x00100, 0x0100, 0x693E20C7, "9ebf4bd2c30ddd9648bc4b41c7739cfdf80100da"),
            RomEntry("pr7117.8",     0x00200, 0x0100, 0x4124307E, "cee28d891e6ce732c43a61acb5beeafd2200cf37"),
        ],
        "proms": [
            RomEntry("pr5317.28",    0x00000, 0x0100, 0x648350B8, "c7986aa9127ef5b50b845434cb4e81dff9861cd2"),
        ],
    },
    c_units=[
        ("games/chplftb/sn76489.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/chplftb/audio.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/chplftb/video.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/chplftb/hw.c",           ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/chplftb/game_chplftb.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/chplftb"],
)

GAMES[CHPLFTB_SPEC.id] = CHPLFTB_SPEC

# Bomb Jack (Tehkan 1984, dual Z80 + 3x AY-3-8910) — MAME ROM_START( bombjack )
BOMBJACK_SPEC = GameSpec(
    id="bombjack",
    title="Bomb Jack (Tehkan 1984)",
    zip_name="bombjack.zip",
    rom_dir="rom/bombjack",
    extra_entries="games/bombjack/extra_entries.txt",
    missing_file="faltantes_bombjack.txt",
    state_file="resume_bombjack.bin",
    exe_name="games/bombjack.exe",
    cfg_path="games/bombjack/bombjack.cfg",
    display_name="Bomb Jack",
    set_name="bombjack",
    year=1984,
    manufacturer="Tehkan",
    hardware="Dual Z80 + 3x AY-3-8910",
    directions=8,
    num_buttons=1,
    btn1_label="Jump",
    has_difficulty=True,
    has_overclock=False,
    cpu="z80",
    noreturn_rst=frozenset(),
    initial_seeds=(0x0000, 0x0066, 0x1000, 0x2000, 0x3000, 0x4000, 0x5000),
    sound_cpu="z80",
    sound_extra_entries="games/bombjack/sound_extra_entries.txt",
    sound_noreturn_rst=frozenset({0x0020}),
    sound_initial_seeds=(0x0000, 0x0038, 0x0066),
    region_sizes={
        "maincpu":  0x8000,  # 32 KB flat Z80 code ROM at 0x0000-0x7FFF
        "maindata": 0x2000,  # 8 KB read-only data ROM (13.1r) mapped at 0xC000-0xDFFF
        "audiocpu": 0x2000,  # 8 KB Z80 sound ROM (01_h03t.bin) at 0x0000-0x1FFF
        "fgtiles":  0x3000,  # 12 KB 8x8 3-bpp foreground tiles (512 tiles)
        "bgtiles":  0x6000,  # 24 KB 16x16 3-bpp background tiles (256 tiles)
        "sprites":  0x6000,  # 24 KB 16x16/32x32 3-bpp sprites
        "bgmaps":   0x2000,  # 8 KB background tilemap ROM (4 KB reloaded at 0x1000)
    },
    roms={
        "maincpu": [
            RomEntry("09_j01b.bin", 0x0000, 0x2000, 0xC668DC30, "51dd6a2688b42e9f28f0882bd76f75be7ec3222a"),
            RomEntry("10_l01b.bin", 0x2000, 0x2000, 0x52A1E5FB, "e1cdc4b4efbc6c7a1e4fa65019486617f2acba1b"),
            RomEntry("11_m01b.bin", 0x4000, 0x2000, 0xB68A062A, "43bae56494ac0202aaa8f1ed5c1ed1bff775b2b8"),
            RomEntry("12_n01b.bin", 0x6000, 0x2000, 0x1D3ECEE5, "8b3c49e21ea4952cae7042890d1be2115f7d6fda"),
        ],
        "maindata": [
            RomEntry("13.1r",       0x0000, 0x2000, 0x70E0244D, "67654155e42821ea78a655f869fb81c8d6387f63"),
        ],
        "audiocpu": [
            RomEntry("01_h03t.bin", 0x0000, 0x2000, 0x8407917D, "318face9f7a7ab6c7eeac773995040425e780aaf"),
        ],
        "fgtiles": [
            RomEntry("03_e08t.bin", 0x0000, 0x1000, 0x9F0470D5, "94ef52ef47b4399a03528fe3efeac9c1d6983446"),
            RomEntry("04_h08t.bin", 0x1000, 0x1000, 0x81EC12E6, "e29ba193f21aa898499187603b25d2e226a07c7b"),
            RomEntry("05_k08t.bin", 0x2000, 0x1000, 0xE87EC8B1, "a66808ef2d62fca2854396898b86bac9be5f17a3"),
        ],
        "bgtiles": [
            RomEntry("06_l08t.bin", 0x0000, 0x2000, 0x51EEBD89, "515128a3971fcb97b60c5b6bdd2b03026aec1921"),
            RomEntry("07_n08t.bin", 0x2000, 0x2000, 0x9DD98E9D, "6db6006a6e20ff7c243d88293ca53681c4703ea5"),
            RomEntry("08_r08t.bin", 0x4000, 0x2000, 0x3155EE7D, "e7897dca4c145f10b7d975b8ef0e4d8aa9354c25"),
        ],
        "sprites": [
            RomEntry("16_m07b.bin", 0x0000, 0x2000, 0x94694097, "de71bcd67f97d05527f2504fc8430be333fb9ec2"),
            RomEntry("15_l07b.bin", 0x2000, 0x2000, 0x013F58F2, "20c64593ab9fcb04cefbce0cd5d17ce3ff26441b"),
            RomEntry("14_j07b.bin", 0x4000, 0x2000, 0x101C858D, "ed1746c15cdb04fae888601d940183d5c7702282"),
        ],
        "bgmaps": [
            RomEntry("02_p04t.bin", 0x0000, 0x1000, 0x398D4A02, "ac18a8219f99ba9178b96c9564de3978e39c59fd", reload_offset=0x1000),
        ],
    },
    c_units=[
        ("games/bombjack/ay8910.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/bombjack/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/bombjack/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/bombjack/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/bombjack/game_bombjack.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/bombjack"],
)

GAMES[BOMBJACK_SPEC.id] = BOMBJACK_SPEC

# Hunchback (set 1, Century CVS, 1983) — MAME ROM_START( hunchbak )
def _cvs_staggered(base: int) -> Tuple[Tuple[int, int, int], ...]:
    return (
        (0x0000, 0x0000 + base, 0x0400),
        (0x0400, 0x2000 + base, 0x0400),
        (0x0800, 0x4000 + base, 0x0400),
        (0x0C00, 0x6000 + base, 0x0400),
    )


HUNCHBAK_SPEC = GameSpec(
    id="hunchbak",
    title="Hunchback (set 1)",
    zip_name="hunchbak.zip",
    rom_dir="rom/hunchbak",
    extra_entries="games/hunchbak/extra_entries.txt",
    missing_file="faltantes_hunchbak.txt",
    state_file="resume_hunchbak.bin",
    exe_name="games/hunchbak.exe",
    cfg_path="games/hunchbak/hunchbak.cfg",
    display_name="Hunchback",
    set_name="hunchbak",
    year=1983,
    manufacturer="Century Electronics",
    hardware="3x S2650 + 3x S2636 + TMS5100",
    cpu="s2650",
    sound_cpu="s2650",
    sound_extra_entries="games/hunchbak/sound_extra_entries.txt",
    sound_missing_file="faltantes_hunchbak_snd.txt",
    sound_initial_seeds=(0x0000, 0x0003),
    sub_cpu="s2650",
    sub_extra_entries="games/hunchbak/sub_extra_entries.txt",
    sub_missing_file="faltantes_hunchbak_sub.txt",
    initial_seeds=(0x0000, 0x0003),
    rom_ranges=((0x0000, 0x1400), (0x2000, 0x3400), (0x4000, 0x5400), (0x6000, 0x7400)),
    directions=2,
    num_buttons=1,
    btn1_label="Jump",
    has_difficulty=False,
    has_overclock=False,
    region_sizes={
        "maincpu": 0x8000,
        "audiocpu": 0x1000,
        "speechcpu": 0x0800,
        "speechdata": 0x0800,
        "tiles": 0x1800,
        "proms": 0x0820,
    },
    roms={
        "maincpu": [
            RomEntry("hb-gp1.bin", 0x0000, 0x1000, 0xAF801D54, "68e31561e98f7e2caa337dd764941d08f075b559", chunks=_cvs_staggered(0x0000)),
            RomEntry("hb-gp2.bin", 0x0400, 0x1000, 0xB448CC8E, "ed94f662c0e08a3a0aca073fbec29ae1fbd0328e", chunks=_cvs_staggered(0x0400)),
            RomEntry("hb-gp3.bin", 0x0800, 0x1000, 0x57C6EA7B, "8c3ba01ab1917a8c24180ed1c0011dbfed36d406", chunks=_cvs_staggered(0x0800)),
            RomEntry("hb-gp4.bin", 0x0C00, 0x1000, 0x7F91287B, "9383d885c142417de73879905cbce272ba9514c7", chunks=_cvs_staggered(0x0C00)),
            RomEntry("hb-gp5.bin", 0x1000, 0x1000, 0x1DD5755C, "b1e158d52bd9a238e3e32ed3024e495df2292dcb", chunks=_cvs_staggered(0x1000)),
        ],
        "audiocpu": [
            RomEntry("6c.sdp1", 0x0000, 0x1000, 0xF9BA2854, "d041198e2e8b8c3e668bd1610310f8d25c5b1119"),
        ],
        "speechcpu": [
            RomEntry("5b.bin", 0x0000, 0x0800, 0xF055A624, "5dfe89d7271092e665cdd5cd59d15a2b70f92f43"),
        ],
        "speechdata": [
            RomEntry("8a.sp1", 0x0000, 0x0800, 0xED1CD201, "6cc3842dda1bfddc06ffb436c55d14276286bd67"),
        ],
        "tiles": [
            RomEntry("11a.cp1", 0x0000, 0x0800, 0xF256B047, "02d79882bad37ffdd58ef478e2658a1369c32ebc"),
            RomEntry("10a.cp2", 0x0800, 0x0800, 0xB870C64F, "ce4f8de87568782ce02bba754edff85df7f5c393"),
            RomEntry("9a.cp3",  0x1000, 0x0800, 0x9A7DAB88, "cd39a9d4f982a7f49c478db1408d7e07335f2ddc"),
        ],
        "proms": [
            RomEntry("82s185.10h", 0x0000, 0x0800, 0xC205BCA6, "ec9bd220e75f7b067ede6139763ef8aca0fb7a29"),
            RomEntry("82s123.10k", 0x0800, 0x0020, 0xB5221CEC, "71d9830b33b1a8140b0fe1a2ba8024ba8e6e48e0"),
        ],
    },
    c_units=[
        ("games/hunchbak/s2636.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/hunchbak/tms5100.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/hunchbak/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/hunchbak/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/hunchbak/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/hunchbak/game_hunchbak.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/hunchbak"],
)

GAMES[HUNCHBAK_SPEC.id] = HUNCHBAK_SPEC

# My Hero (US, not encrypted, Coreland / Sega System 1 sys1pio) — MAME ROM_START( myhero )
MYHERO_SPEC = GameSpec(
    id="myhero",
    title="My Hero (US, not encrypted)",
    zip_name="myhero.zip",
    rom_dir="rom/myhero",
    extra_entries="games/myhero/extra_entries.txt",
    missing_file="faltantes_myhero.txt",
    state_file="resume_myhero.bin",
    exe_name="games/myhero.exe",
    cfg_path="games/myhero/myhero.cfg",
    display_name="My Hero",
    set_name="myhero",
    year=1985,
    manufacturer="Coreland / Sega",
    hardware="Dual Z80 + 2x SN76489",
    directions=4,
    num_buttons=2,
    btn1_label="Attack",
    btn2_label="Jump",
    has_difficulty=True,
    has_overclock=False,
    cpu="z80",
    decrypt="",
    noreturn_rst=frozenset(),
    noreturn_calls=frozenset(),
    initial_seeds=(0x0000, 0x0038),
    sound_cpu="z80",
    sound_extra_entries="games/myhero/sound_extra_entries.txt",
    sound_noreturn_rst=frozenset(),
    sound_initial_seeds=(0x0000, 0x0038, 0x0066),
    region_sizes={
        "maincpu":  0xC000,   # 48 KB (unencrypted Z80 ROM)
        "audiocpu": 0x2000,   # 8 KB sound Z80 ROM
        "tiles":    0xC000,   # 48 KB (3 planes x 16 KB = 2,048 8x8 3-bpp tiles)
        "sprites":  0x10000,  # 64 KB (2 banks x 32 KB, 4-bpp variable-width)
        "proms":    0x0100,   # 256 B priority/collision lookup PROM
    },
    roms={
        "maincpu": [
            RomEntry("epr-6963b.116", 0x0000, 0x4000, 0x4DAF89D4, "6fd69964d4e0dcd5637920711361f1879fcf330e"),
            RomEntry("epr-6964a.109", 0x4000, 0x4000, 0xC26188E5, "48d7871a9c63de774c48f1bd9dcaf84b4188f84f"),
            RomEntry("epr-6927.96",   0x8000, 0x4000, 0x3CBBAF64, "fdb5f2ca38010729afa4ed24c087119cf398f27d"),
        ],
        "audiocpu": [
            RomEntry("epr-69xx.120",  0x0000, 0x2000, 0x0039E1E9, "ead2e8a8a518da5ac6ccd5cd6db4cf167ea47c76"),
        ],
        "tiles": [
            RomEntry("epr-6966.62",   0x0000, 0x2000, 0x157F0401, "f07eb40de95054d6a2c2ebec0b251685e8931b37"),
            RomEntry("epr-6961.61",   0x2000, 0x2000, 0xBE53CE47, "de6073e7a00cba7e13aca0248c55126b16595d50"),
            RomEntry("epr-6960.64",   0x4000, 0x2000, 0xBD381BAA, "e160db821422232fb8f6b4f1c4ce0b61f7bed463"),
            RomEntry("epr-6959.63",   0x6000, 0x2000, 0xBC04E79A, "df93f96aabde981fe9ecf32ef1f99dfebe968835"),
            RomEntry("epr-6958.66",   0x8000, 0x2000, 0x714F2C26, "4696c9322d7b9b27f56309312fe498f14cb32827"),
            RomEntry("epr-6957.65",   0xA000, 0x2000, 0x80920112, "745d029f99b6878efcca535885b9bf98bf8702f2"),
        ],
        "sprites": [
            RomEntry("epr-6921.117",  0x0000, 0x4000, 0xF19E05A1, "98288ba2e96c03a4ab9c8235faa7e01bb376d021"),
            RomEntry("epr-6923.04",   0x4000, 0x4000, 0x7988ADC3, "4ee9e964c24234366660af4981566e8c45f46db9"),
            RomEntry("epr-6922.110",  0x8000, 0x4000, 0x37F77A78, "01d8bd41303bd5e3a6f1cdafa4a1d682e4c659a2"),
            RomEntry("epr-6924.05",   0xC000, 0x4000, 0x42BDC8F6, "f31d82641187a7cc77a4a19189b5a15d5168cbd7"),
        ],
        "proms": [
            RomEntry("pr-5317.76",    0x0000, 0x0100, 0x648350B8, "c7986aa9127ef5b50b845434cb4e81dff9861cd2"),
        ],
    },
    c_units=[
        ("games/myhero/sn76489.c",     ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/myhero/audio.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/myhero/video.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/myhero/hw.c",          ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/myhero/game_myhero.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/myhero"],
)

GAMES[MYHERO_SPEC.id] = MYHERO_SPEC

# Shoot Out (US, Data East USA 1985, DE-0219) — MAME ROM_START( shootout )
SHOOTOUT_SPEC = GameSpec(
    id="shootout",
    title="Shoot Out (US)",
    zip_name="shootout.zip",
    rom_dir="rom/shootout",
    extra_entries="games/shootout/extra_entries.txt",
    missing_file="faltantes_shootout.txt",
    state_file="resume_shootout.bin",
    exe_name="games/shootout.exe",
    cfg_path="games/shootout/shootout.cfg",
    display_name="Shoot Out",
    set_name="shootout",
    year=1985,
    manufacturer="Data East USA",
    hardware="DECO 222 (6502) + 6502 + YM2203",
    directions=8,
    num_buttons=2,
    btn1_label="Shoot",
    btn2_label="Dodge",
    has_difficulty=True,
    has_overclock=False,
    cpu="m6502",
    decrypt="deco_222",
    rom_base=0x4000,
    noreturn_rst=frozenset(),
    noreturn_calls=frozenset(),
    initial_seeds=(),
    sound_cpu="m6502",
    sound_rom_base=0xC000,
    sound_extra_entries="games/shootout/sound_extra_entries.txt",
    sound_noreturn_rst=frozenset(),
    sound_initial_seeds=(),
    region_sizes={
        "maincpu":   0xC000,   # 48 KB flat code space: bank 0 (0x4000..0x7FFF) + fixed (0x8000..0xFFFF)
        "mainbanks": 0xC000,   # 3 x 16 KB (cu02.c3 + cu01.c1)
        "audiocpu":  0x4000,   # 16 KB unencrypted 6502 sound ROM (0xC000..0xFFFF)
        "chars":     0x4000,   # 16 KB 8x8 2-bpp foreground chars
        "tiles":     0x8000,   # 32 KB 8x8 2-bpp background tiles (ROM_CONTINUE)
        "sprites":   0x30000,  # 192 KB 16x16 3-bpp sprites
        "proms":     0x0200,   # 2 x 256 B PROMs (gb08.k10 palette, gb09.k6 unused)
    },
    roms={
        "maincpu": [
            RomEntry("cu02.c3", 0x0000, 0x8000, 0x2A913730, "584488278d58c4d34a2eebeaf39518f87cf5eecd",
                     chunks=[(0x0000, 0x0000, 0x4000)]),
            RomEntry("cu00.b1", 0x4000, 0x8000, 0x090EDEB6, "ab849d123dacf3947b1ebd29b70a20e066911a60"),
        ],
        "mainbanks": [
            RomEntry("cu02.c3", 0x0000, 0x8000, 0x2A913730, "584488278d58c4d34a2eebeaf39518f87cf5eecd"),
            RomEntry("cu01.c1", 0x8000, 0x4000, 0x8843C3AE, "c58ed4acac566f890cadf62bcbcced07a59243fc"),
        ],
        "audiocpu": [
            RomEntry("cu09.j1", 0x0000, 0x4000, 0xC4CBD558, "0e940ae99febc1161e5f35550aa75afca88cb5e9"),
        ],
        "chars": [
            RomEntry("cu11.h19", 0x0000, 0x4000, 0xEFF00460, "15daaa3d3125a981a26f31d43283faa5be26e96b"),
        ],
        "tiles": [
            RomEntry("cu10.h17", 0x0000, 0x8000, 0x3854C877, "2c8fe4591553ce798c907849e3dbd410e4fe424c",
                     chunks=[
                         (0x0000, 0x0000, 0x2000),
                         (0x2000, 0x4000, 0x2000),
                         (0x4000, 0x2000, 0x2000),
                         (0x6000, 0x6000, 0x2000),
                     ]),
        ],
        "sprites": [
            RomEntry("cu04.c7",  0x00000, 0x8000, 0xCEEA6B20, "9fe363668db2e2759b3c531b4d7f23c65f2e8035"),
            RomEntry("cu03.c5",  0x08000, 0x8000, 0xB786BB3E, "5a209f01914ca4b206138d738a34640e0bcb3185"),
            RomEntry("cu06.c10", 0x10000, 0x8000, 0x2EC1D17F, "74f0579a5ab3daf5d1290d3c15459f0f9b67bf79"),
            RomEntry("cu05.c9",  0x18000, 0x8000, 0xDD038B85, "b1c3c1ab17c36a1c77726b5e485fc01581a4d97d"),
            RomEntry("cu08.c13", 0x20000, 0x8000, 0x91290933, "60487f4eaf2e6c50b24c0f8fbd7abf92c04a342a"),
            RomEntry("cu07.c12", 0x28000, 0x8000, 0x19B6B94F, "292264811206916af41d133f81dfd93c44f59a96"),
        ],
        "proms": [
            RomEntry("gb08.k10", 0x0000, 0x0100, 0x509C65B6, "4cec37065a799ced4e7b6552f267aacc7f54ffe3"),
            RomEntry("gb09.k6",  0x0100, 0x0100, 0xAA090565, "e289e77ec3402e86d93b873c0fa064f3e6277a62"),
        ],
    },
    c_units=[
        ("games/shootout/ym2203.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/shootout/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/shootout/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/shootout/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/shootout/game_shootout.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/shootout"],
)

GAMES[SHOOTOUT_SPEC.id] = SHOOTOUT_SPEC

# Tetris (set 1, Atari Games 1988) — MAME ROM_START( atetris )
ATETRIS_SPEC = GameSpec(
    id="atetris",
    title="Tetris (set 1)",
    zip_name="atetris.zip",
    rom_dir="rom/atetris",
    extra_entries="games/atetris/extra_entries.txt",
    missing_file="faltantes_atetris.txt",
    state_file="resume_atetris.bin",
    exe_name="games/atetris.exe",
    cfg_path="games/atetris/atetris.cfg",
    display_name="Tetris",
    set_name="atetris",
    year=1988,
    manufacturer="Atari Games",
    hardware="MOS 6502 + Slapstic + 2x POKEY",
    directions=4,
    num_buttons=1,
    btn1_label="Rotate",
    has_difficulty=False,
    has_overclock=False,
    cpu="m6502",
    decrypt="",
    rom_base=0x4000,
    noreturn_rst=frozenset(),
    noreturn_calls=frozenset(),
    initial_seeds=(),
    region_sizes={
        "maincpu": 0xC000,   # 48 KB flat code space: Bank 1 (0x4000..0x7FFF) + Fixed (0x8000..0xFFFF)
        "tiles":   0x10000,  # 64 KB 8x8 4-bpp packed MSB tiles
    },
    roms={
        "maincpu": [
            RomEntry("136066-1100.45f", 0x0000, 0x10000, 0x2ACBDB09, "5e1189227f26563fd3e5372121ea5c915620f892",
                     chunks=[(0x4000, 0x0000, 0xC000)]),
        ],
        "tiles": [
            RomEntry("136066-1101.35a", 0x0000, 0x10000, 0x84A1939F, "d8577985fc8ed4e74f74c68b7c00c4855b7c3270"),
        ],
    },
    c_units=[
        ("games/atetris/slapstic.c",     ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/atetris/pokey.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/atetris/audio.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/atetris/video.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/atetris/hw.c",           ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/atetris/game_atetris.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/atetris"],
)

GAMES[ATETRIS_SPEC.id] = ATETRIS_SPEC

# Crime Fighters (World 2 players, Konami GX821 1989) — MAME ROM_START( crimfght )
CRIMFGHT_SPEC = GameSpec(
    id="crimfght",
    title="Crime Fighters (World 2 players)",
    zip_name="crimfght.zip",
    rom_dir="rom/crimfght",
    extra_entries="games/crimfght/extra_entries.txt",
    missing_file="faltantes_crimfght.txt",
    state_file="resume_crimfght.bin",
    exe_name="games/crimfght.exe",
    cfg_path="games/crimfght/crimfght.cfg",
    display_name="Crime Fighters",
    set_name="crimfght",
    year=1989,
    manufacturer="Konami",
    hardware="Konami 052001 + Z80 + YM2151 + K007232",
    directions=8,
    num_buttons=3,
    btn1_label="Punch",
    btn2_label="Kick",
    btn3_label="Jump",
    has_difficulty=True,
    has_overclock=False,
    cpu="konami",
    bank_start=0x6000,
    bank_end=0x8000,
    bank_layout="contra",
    bank_shift=0,
    bank_mask=0x0F,
    sound_cpu="z80",
    sound_extra_entries="games/crimfght/sound_extra_entries.txt",
    sound_missing_file="faltantes_crimfght_sound.txt",
    sound_noreturn_rst=frozenset(),
    sound_initial_seeds=(0x0000, 0x0038),
    region_sizes={
        "maincpu":  0x20000,   # 128 KB (16 x 8 KB banks; 0x18000..0x1FFFF fixed at 0x8000..0xFFFF)
        "audiocpu": 0x08000,   # 32 KB Z80 sound ROM
        "k052109":  0x80000,   # 512 KB 8x8 4-bpp tiles (ROM_LOAD32_WORD)
        "k051960":  0x100000,  # 1 MB 16x16 4-bpp sprites (ROM_LOAD32_WORD)
        "k007232":  0x40000,   # 256 KB 7-bit PCM samples
        "proms":    0x00100,   # 256 B priority encoder (unused)
    },
    roms={
        "maincpu": [
            RomEntry("821r02.f24", 0x00000, 0x20000, 0x4ECDD923, "78e5260c4bb9b18d7818fb6300d7e1d3a577fb63"),
        ],
        "audiocpu": [
            RomEntry("821l01.h4",  0x00000, 0x08000, 0x0FACA89E, "21c9c6d736b398a29e8709e1187c5bf3cacdc99d"),
        ],
        "k052109": [
            RomEntry("821k06.k13", 0x00000, 0x40000, 0xA1EADB24, "ca305b904b34e03918ad07281fda86ad63caa44f"),
            RomEntry("821k07.k19", 0x00002, 0x40000, 0x060019FA, "c3bca007aaa5f1c534d2a75fe4f96d01a740dd58"),
        ],
        "k051960": [
            RomEntry("821k04.k2",  0x00000, 0x80000, 0x00E0291B, "39d5db6cf36826e47cdf5308eff9bfa8afc82050"),
            RomEntry("821k05.k8",  0x00002, 0x80000, 0xE09EA05D, "50ac9a2117ce63fe774c48d769ec445a83f1269e"),
        ],
        "k007232": [
            RomEntry("821k03.e5",  0x00000, 0x40000, 0xFEF8505A, "5c5121609f69001838963e961cb227d6b64e4f5f"),
        ],
        "proms": [
            RomEntry("821a08.i15", 0x00000, 0x00100, 0x7DA55800, "3826f73569c8ae0431510a355bdfa082152b74a5"),
        ],
    },
    c_units=[
        ("games/crimfght/ym2151.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/crimfght/k007232.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/crimfght/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/crimfght/k052109.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/crimfght/k051960.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/crimfght/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/crimfght/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/crimfght/game_crimfght.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/crimfght"],
)

GAMES[CRIMFGHT_SPEC.id] = CRIMFGHT_SPEC

# Pac-Man (Midway, 1980) — MAME ROM_START( pacman )
PACMAN_SPEC = GameSpec(
    id="pacman",
    title="Pac-Man (Midway)",
    zip_name="pacman.zip",
    rom_dir="rom/pacman",
    extra_entries="games/pacman/extra_entries.txt",
    missing_file="faltantes_pacman.txt",
    state_file="resume_pacman.bin",
    exe_name="games/pacman.exe",
    cfg_path="games/pacman/pacman.cfg",
    display_name="Pac-Man",
    set_name="pacman",
    year=1980,
    manufacturer="Midway / Namco",
    hardware="Z80 (IM 2) + Namco WSG",
    directions=4,
    num_buttons=0,
    has_difficulty=True,
    cpu="z80",
    noreturn_rst=frozenset({0x0020}),
    rst_skip_bytes=((0x0028, 2), (0x0030, 3)),
    initial_seeds=(0x0000, 0x0008, 0x0010, 0x0018, 0x0020, 0x0028, 0x0030, 0x0038),
    region_sizes={
        "maincpu": 0x4000, # 16 KB unencrypted Z80 program ROM
        "gfx1":    0x2000, # 4 KB tiles + 4 KB sprites
        "proms":   0x0120, # 32 B palette PROM + 256 B CLUT PROM
        "namco":   0x0200, # 256 B waveform PROM + 256 B timing PROM (unused)
    },
    roms={
        "maincpu": [
            RomEntry("pacman.6e", 0x0000, 0x1000, 0xC1E6AB10, "e87e059c5be45753f7e9f33dff851f16d6751181"),
            RomEntry("pacman.6f", 0x1000, 0x1000, 0x1A6FB2D4, "674d3a7f00d8be5e38b1fdc208ebef5a92d38329"),
            RomEntry("pacman.6h", 0x2000, 0x1000, 0xBCDD1BEB, "8e47e8c2c4d6117d174cdac150392042d3e0a881"),
            RomEntry("pacman.6j", 0x3000, 0x1000, 0x817D94E3, "d4a70d56bb01d27d094d73db8667ffb00ca69cb9"),
        ],
        "gfx1": [
            RomEntry("pacman.5e", 0x0000, 0x1000, 0x0C944964, "06ef227747a440831c9a3a613b76693d52a2f0a9"),
            RomEntry("pacman.5f", 0x1000, 0x1000, 0x958FEDF9, "4a937ac02216ea8c96477d4a15522070507fb599"),
        ],
        "proms": [
            RomEntry("82s123.7f", 0x0000, 0x0020, 0x2FC650BD, "8d0268dee78e47c712202b0ec4f1f51109b1f2a5"),
            RomEntry("82s126.4a", 0x0020, 0x0100, 0x3EB3A8E4, "19097b5f60d1030f8b82d9f1d3a241f93e5c75d6"),
        ],
        "namco": [
            RomEntry("82s126.1m", 0x0000, 0x0100, 0xA9CC86BF, "bbcec0570aeceb582ff8238a4bc8546a23430081"),
            RomEntry("82s126.3m", 0x0100, 0x0100, 0x77245B66, "0c4d0bee858b97632411c440bea6948a74759746"),
        ],
    },
    c_units=[
        ("games/pacman/namco_wsg.c",   ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/pacman/audio.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/pacman/video.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/pacman/hw.c",          ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/pacman/game_pacman.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/pacman"],
)

GAMES[PACMAN_SPEC.id] = PACMAN_SPEC

# Hunchback (Scramble hardware, Century Electronics 1983) — MAME ROM_START( hunchbks )
HUNCHBKS_SPEC = GameSpec(
    id="hunchbks",
    title="Hunchback (Scramble hardware)",
    zip_name="hunchbks.zip",
    rom_dir="rom/hunchbks",
    extra_entries="games/hunchbks/extra_entries.txt",
    missing_file="faltantes_hunchbks.txt",
    state_file="resume_hunchbks.bin",
    exe_name="games/hunchbks.exe",
    cfg_path="games/hunchbks/hunchbks.cfg",
    display_name="Hunchback (Scramble)",
    set_name="hunchbks",
    year=1983,
    manufacturer="Century Electronics",
    hardware="S2650 + Z80 + 2x AY-3-8910",
    cpu="s2650",
    initial_seeds=(0x0000, 0x0003),
    rom_ranges=((0x0000, 0x1000), (0x2000, 0x3000), (0x4000, 0x5000), (0x6000, 0x7000)),
    sound_cpu="z80",
    sound_extra_entries="games/hunchbks/sound_extra_entries.txt",
    sound_missing_file="faltantes_hunchbks_snd.txt",
    sound_initial_seeds=(0x0000, 0x0038, 0x0066),
    directions=4,
    num_buttons=1,
    btn1_label="Jump",
    has_difficulty=False,
    has_overclock=False,
    region_sizes={
        "maincpu":  0x8000,
        "audiocpu": 0x0800,
        "gfx1":     0x1000,
        "proms":    0x0020,
    },
    roms={
        "maincpu": [
            RomEntry("2c_hb01.bin", 0x0000, 0x0800, 0x8BEBD834, "08f2ce732d2d8754bf559260e1f656a33e2a06a5"),
            RomEntry("2e_hb02.bin", 0x0800, 0x0800, 0x07DE4229, "9f333509ae3d6c579f6d96caa172a0abe9eefb30"),
            RomEntry("2f_hb03.bin", 0x2000, 0x0800, 0xB75A0DFC, "c60c833f28c6de027d46f5a2a54ad5646ec58453"),
            RomEntry("2h_hb04.bin", 0x2800, 0x0800, 0xF3206264, "36a614db3fda4f97cc085d84bd13ea44969de95b"),
            RomEntry("2j_hb05.bin", 0x4000, 0x0800, 0x1BB78728, "aebfca355d937825217d069689f9b4d7a113b10a"),
            RomEntry("2l_hb06.bin", 0x4800, 0x0800, 0xF25ED680, "7854e4975a4f75916f60749ac24147c335927394"),
            RomEntry("2m_hb07.bin", 0x6000, 0x0800, 0xC72E0E17, "90da1e375733873bc592e11980bdaf8168bd5aea"),
            RomEntry("2p_hb08.bin", 0x6800, 0x0800, 0x412087B0, "4d6f343577ae73031f32cda8903c74e5a840e71d"),
        ],
        "audiocpu": [
            RomEntry("11d_snd.bin", 0x0000, 0x0800, 0x88226086, "fe2da172313063e5b056fc8c8d8b2a5c64db5179"),
        ],
        "gfx1": [
            RomEntry("5f_hb09.bin", 0x0000, 0x0800, 0xDB489C3D, "df08607ad07222c1c1c4b3589b50b785bdeefbf2"),
            RomEntry("5h_hb10.bin", 0x0800, 0x0800, 0x3977650E, "1de05d6ceed3f2ed0925caa8235b63a93f03f61e"),
        ],
        "proms": [
            RomEntry("6e_prom.bin", 0x0000, 0x0020, 0x01004D3F, "e53cbc54ea96e846481a67bbcccf6b1726e70f9c"),
        ],
    },
    c_units=[
        ("games/hunchbks/ay8910.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/hunchbks/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/hunchbks/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/hunchbks/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/hunchbks/game_hunchbks.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/hunchbks"],
)

GAMES[HUNCHBKS_SPEC.id] = HUNCHBKS_SPEC

# Renegade (US, Technos Japan / Taito 1986) — MAME ROM_START( renegade )
RENEGADE_SPEC = GameSpec(
    id="renegade",
    title="Renegade (US)",
    zip_name="renegade.zip",
    rom_dir="rom/renegade",
    extra_entries="games/renegade/extra_entries.txt",
    missing_file="faltantes_renegade.txt",
    state_file="resume_renegade.bin",
    exe_name="games/renegade.exe",
    cfg_path="games/renegade/renegade.cfg",
    display_name="Renegade",
    set_name="renegade",
    year=1986,
    manufacturer="Technos Japan / Taito",
    hardware="6502 + 6809 + 68705P5 + YM3526 + MSM5205",
    cpu="m6502",
    rom_base=0x4000,
    directions=8,
    num_buttons=3,
    btn1_label="Left Attack",
    btn2_label="Jump",
    btn3_label="Right Attack",
    has_difficulty=True,
    has_overclock=False,
    sound_cpu="m6809",
    sound_bank_layout="fixed_8000",
    sound_extra_entries="games/renegade/sound_extra_entries.txt",
    sound_missing_file="faltantes_renegade_snd.txt",
    sound_initial_seeds=(0x8000, 0x8009, 0x8010, 0xCB5F),
    region_sizes={
        "maincpu":   0xC000,  # 48 KB flat code space: Bank 0 (0x4000..0x7FFF) + Fixed (0x8000..0xFFFF)
        "mainbanks": 0x8000,  # 2 x 16 KB (na-5.ic52; Bank 1 is data-only)
        "audiocpu":  0x8000,  # 32 KB MC6809 sound ROM (0x8000..0xFFFF)
        "mcu":       0x0800,  # 2 KB MC68705P5 protection MCU
        "chars":     0x8000,  # 32 KB 8x8 3-bpp chars
        "tiles":     0x30000, # 192 KB 16x16 3-bpp background tiles
        "sprites":   0x60000, # 384 KB 16x16/16x32 3-bpp sprites
        "adpcm":     0x18000, # 96 KB OKI MSM5205 ADPCM samples
    },
    roms={
        "maincpu": [
            RomEntry("na-5.ic52", 0x0000, 0x8000, 0xDE7E7DF4, "7d26ac29e0b5858d9a0c0cdc86c864e464145260",
                     chunks=[(0x0000, 0x0000, 0x4000)]),
            RomEntry("nb-5.ic51", 0x4000, 0x8000, 0xBA683DDF, "7516fac1c4fd14cbf43481e94c0c26c662c4cd28"),
        ],
        "mainbanks": [
            RomEntry("na-5.ic52", 0x0000, 0x8000, 0xDE7E7DF4, "7d26ac29e0b5858d9a0c0cdc86c864e464145260"),
        ],
        "audiocpu": [
            RomEntry("n0-5.ic13", 0x0000, 0x8000, 0x3587DE3B, "f82e758254b21eb0c5a02469c72adb86d9577065"),
        ],
        "mcu": [
            RomEntry("nz-5.ic97", 0x0000, 0x0800, 0x32E47560, "93a386b3f3c8eb35a53487612147a877dc7453ff"),
        ],
        "chars": [
            RomEntry("nc-5.bin",  0x0000, 0x8000, 0x9ADFAA5D, "7bdb7bd4387b49e0489f9539161e1ed9d8f9f6a0"),
        ],
        "tiles": [
            RomEntry("n1-5.ic1",  0x00000, 0x8000, 0x4A9F47F3, "01c94bc4c85314f1e0caa3afe91705875d118c13"),
            RomEntry("n6-5.ic28", 0x08000, 0x8000, 0xD62A0AA8, "a0b55cd3eee352fb91d9bb8c6c4f4f55b2df83e9"),
            RomEntry("n7-5.ic27", 0x10000, 0x8000, 0x7CA5A532, "1110aa1c7562805dd4b298ab2860c66a6cc2685b"),
            RomEntry("n2-5.ic14", 0x18000, 0x8000, 0x8D2E7982, "72fc85ff7b54be10501a2a24303dadd5f33e5650"),
            RomEntry("n8-5.ic26", 0x20000, 0x8000, 0x0DBA31D3, "8fe250787debe07e4f6c0002a9f799869b13a5fd"),
            RomEntry("n9-5.ic25", 0x28000, 0x8000, 0x5B621B6A, "45c6a688a5b4e9da71133c43cc48eea568557be3"),
        ],
        "sprites": [
            RomEntry("nh-5.bin",  0x00000, 0x8000, 0xDCD7857C, "eb530ccc939f2fa42b3c743605d5398f4afe7d7a"),
            RomEntry("nd-5.bin",  0x08000, 0x8000, 0x2DE1717C, "af5a994348301fa888092ae65d08cfb6ad124407"),
            RomEntry("nj-5.bin",  0x10000, 0x8000, 0x0F96A18E, "1f7e11e11d5031b4942d9d05161bcb9466514af8"),
            RomEntry("nn-5.bin",  0x18000, 0x8000, 0x1BF15787, "b3371bf33f8b76a4a9887a7a43dba1f26353e978"),
            RomEntry("ne-5.bin",  0x20000, 0x8000, 0x924C7388, "2f3ee2f28d8b04df6258a3949b7b0f60a3ae358f"),
            RomEntry("nk-5.bin",  0x28000, 0x8000, 0x69499A94, "2e92931ef4e8948e3985f0a242db4137016d8eea"),
            RomEntry("ni-5.bin",  0x30000, 0x8000, 0x6F597ED2, "54d34c13cda1b41ef354f9e6f3ce34673ef6c020"),
            RomEntry("nf-5.bin",  0x38000, 0x8000, 0x0EFC8D45, "4fea3165fd279539bfd424f1dc355cbd741bc48d"),
            RomEntry("nl-5.bin",  0x40000, 0x8000, 0x14778336, "17b4048942b5fa8167a7f2b471dbc5a5d3f017ee"),
            RomEntry("no-5.bin",  0x48000, 0x8000, 0x147DD23B, "fa4f9b774845d0333909d876590cda38d19b72d8"),
            RomEntry("ng-5.bin",  0x50000, 0x8000, 0xA8EE3720, "df3d40015b16fa7a9bf05f0ed5741c22f7f152c7"),
            RomEntry("nm-5.bin",  0x58000, 0x8000, 0xC100258E, "0e2124e642b9742a9a0045f460974025048bc2dd"),
        ],
        "adpcm": [
            RomEntry("n3-5.ic33", 0x00000, 0x8000, 0x78FD6190, "995df0e88f5c34946e0634b50bda8c1cc621afaa"),
            RomEntry("n4-5.ic32", 0x08000, 0x8000, 0x6557564C, "b3142be9d48eacb43786079a7ae012010f6afabb"),
            RomEntry("n5-5.ic31", 0x10000, 0x8000, 0x7EE43A3C, "36b14b886096177cdd0bd0c99cbcfcc362b2bc30"),
        ],
    },
    c_units=[
        ("common/m68705.c",                ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("common/taito68705.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/renegade/ym3526.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/renegade/msm5205.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/renegade/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/renegade/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/renegade/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/renegade/game_renegade.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/renegade"],
)

GAMES[RENEGADE_SPEC.id] = RENEGADE_SPEC

# Galaxian (Namco set 1, 1979) — MAME ROM_START( galaxian )
GALAXIAN_SPEC = GameSpec(
    id="galaxian",
    title="Galaxian (Namco set 1)",
    zip_name="galaxian.zip",
    rom_dir="rom/galaxian",
    extra_entries="games/galaxian/extra_entries.txt",
    missing_file="faltantes_galaxian.txt",
    state_file="resume_galaxian.bin",
    exe_name="games/galaxian.exe",
    cfg_path="games/galaxian/galaxian.cfg",
    display_name="Galaxian",
    set_name="galaxian",
    year=1979,
    manufacturer="Namco",
    hardware="Z80 + Discrete Custom Audio",
    cpu="z80",
    noreturn_rst=frozenset({0x0028}),
    initial_seeds=(0x0000, 0x0008, 0x0010, 0x0018, 0x0020, 0x0028, 0x0030, 0x0038, 0x0066),
    directions=2,
    num_buttons=1,
    btn1_label="Fire",
    has_difficulty=False,
    has_overclock=False,
    region_sizes={
        "maincpu": 0x2800, # 10 KB Z80 ROM
        "gfx1":    0x1000, # 4 KB 2-bpp tiles/sprites
        "proms":   0x0020, # 32 B palette PROM
    },
    roms={
        "maincpu": [
            RomEntry("galmidw.u", 0x0000, 0x0800, 0x745E2D61, "e65f74e35b1bfaccd407e168ea55678ae9b68edf"),
            RomEntry("galmidw.v", 0x0800, 0x0800, 0x9C999A40, "02fdcd95d8511e64c0d2b007b874112d53e41045"),
            RomEntry("galmidw.w", 0x1000, 0x0800, 0xB5894925, "0046b9ed697a34d088de1aead8bd7cbe526a2396"),
            RomEntry("galmidw.y", 0x1800, 0x0800, 0x6B3CA10B, "18d8714e5ef52f63ba8888ecc5a25b17b3bf17d1"),
            RomEntry("7l",        0x2000, 0x0800, 0x1B933207, "8b44b0f74420871454e27894d0f004859f9e59a9"),
        ],
        "gfx1": [
            RomEntry("1h.bin",    0x0000, 0x0800, 0x39FB43A4, "4755609bd974976f04855d51e08ec0d62ab4bc07"),
            RomEntry("1k.bin",    0x0800, 0x0800, 0x7E3F56A2, "a9795d8b7388f404f3b0e2c6ce15d713a4c5bafa"),
        ],
        "proms": [
            RomEntry("6l.bpr",    0x0000, 0x0020, 0xC3AC9467, "f382ad5a34d282056c78a5ec00c30ec43772bae2"),
        ],
    },
    c_units=[
        ("games/galaxian/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/galaxian/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/galaxian/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/galaxian/game_galaxian.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/galaxian"],
)

GAMES[GALAXIAN_SPEC.id] = GALAXIAN_SPEC

# Moon Cresta (Nichibutsu, 1980) — MAME ROM_START( mooncrst )
MOONCRST_SPEC = GameSpec(
    id="mooncrst",
    title="Moon Cresta (Nichibutsu)",
    zip_name="mooncrst.zip",
    rom_dir="rom/mooncrst",
    extra_entries="games/mooncrst/extra_entries.txt",
    missing_file="faltantes_mooncrst.txt",
    state_file="resume_mooncrst.bin",
    exe_name="games/mooncrst.exe",
    cfg_path="games/mooncrst/mooncrst.cfg",
    display_name="Moon Cresta",
    set_name="mooncrst",
    year=1980,
    manufacturer="Nichibutsu",
    hardware="Encrypted Z80 + Discrete Custom Audio",
    cpu="z80",
    decrypt="mooncrst",
    initial_seeds=(0x0000, 0x0066),
    directions=2,
    num_buttons=1,
    btn1_label="Fire",
    has_difficulty=False,
    has_overclock=False,
    region_sizes={
        "maincpu": 0x4000, # 16 KB encrypted Z80 ROM
        "gfx1":    0x2000, # 8 KB 2-bpp banked tiles/sprites
        "proms":   0x0020, # 32 B palette PROM
    },
    roms={
        "maincpu": [
            RomEntry("mc1",    0x0000, 0x0800, 0x7D954A7A, "a93ee403cfd7887538ad12d33f6dd6c71bea2a32"),
            RomEntry("mc2",    0x0800, 0x0800, 0x44BB7CFA, "349c2e23a9fce73f95bb8168d369082fa129fe3d"),
            RomEntry("mc3",    0x1000, 0x0800, 0x9C412104, "1b40054ebb1ace965a8522119bb23f09797bc5f6"),
            RomEntry("mc4",    0x1800, 0x0800, 0x7E9B1AB5, "435f603c0c3e788a509dd144a7916a34e791ae44"),
            RomEntry("mc5.7r", 0x2000, 0x0800, 0x16C759AF, "3b48050411f65f9d3fb41ff22901e22d82bf1cf6"),
            RomEntry("mc6.8d", 0x2800, 0x0800, 0x69BCAFDB, "939c8c6ed1cd4660a3d99b8f17ed99cbd7e1352a"),
            RomEntry("mc7.8e", 0x3000, 0x0800, 0xB50DBC46, "4fa084fd1ba5f78e7703e684c57af15ca7a844e4"),
            RomEntry("mc8",    0x3800, 0x0800, 0x18CA312B, "39219059003b949e38305553fea2d33071062c64"),
        ],
        "gfx1": [
            RomEntry("mcs_b",  0x0000, 0x0800, 0xFB0F1F81, "38a6679a8b69bc1870a0e67e692131c42f9535c8"),
            RomEntry("mcs_d",  0x0800, 0x0800, 0x13932A15, "b8885c555c6ad7021be55c6925a0a0872c1b6abd"),
            RomEntry("mcs_a",  0x1000, 0x0800, 0x631EBB5A, "5bc9493afa76c55858b8c8849524cbc77dc838fc"),
            RomEntry("mcs_c",  0x1800, 0x0800, 0x24CFD145, "08c6599db170dd6ee364c44f70a0f5c0f881b6ef"),
        ],
        "proms": [
            RomEntry("l06_prom.bin", 0x0000, 0x0020, 0x6A0C7D87, "140335d85c67c75b65689d4e76d29863c209cf32"),
        ],
    },
    c_units=[
        ("games/mooncrst/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/mooncrst/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/mooncrst/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/mooncrst/game_mooncrst.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/mooncrst"],
)

GAMES[MOONCRST_SPEC.id] = MOONCRST_SPEC

# Hyper Dyne Side Arms (World, 861129, Capcom 1986) — MAME ROM_START( sidearms )
SIDEARMS_SPEC = GameSpec(
    id="sidearms",
    title="Hyper Dyne Side Arms (World, 861129)",
    zip_name="sidearms.zip",
    rom_dir="rom/sidearms",
    extra_entries="games/sidearms/extra_entries.txt",
    missing_file="faltantes_sidearms.txt",
    state_file="resume_sidearms.bin",
    exe_name="games/sidearms.exe",
    cfg_path="games/sidearms/sidearms.cfg",
    display_name="Side Arms",
    set_name="sidearms",
    year=1986,
    manufacturer="Capcom",
    hardware="Dual Z80 + 2x YM2203",
    directions=8,
    num_buttons=3,
    btn1_label="Shoot Left",
    btn2_label="Shoot Right",
    btn3_label="Weapon",
    has_difficulty=True,
    has_overclock=False,
    cpu="z80",
    bank_start=0x8000,
    bank_end=0xC000,
    bank_write_port=None,
    bank_layout="fixed32k_banks16k",
    bank_mask=0x07,
    noreturn_rst=frozenset(),
    initial_seeds=(0x0000, 0x0038),
    sound_cpu="z80",
    sound_extra_entries="games/sidearms/sound_extra_entries.txt",
    sound_noreturn_rst=frozenset({0x0030}),
    sound_initial_seeds=(0x0000, 0x0038),
    region_sizes={
        "maincpu":   0x20000,  # 32 KB fixed (0x00000) + 4 x 16 KB banked (0x10000..0x1FFFF)
        "audiocpu":  0x08000,  # a_04k.rom (32 KB sound Z80)
        "starfield": 0x08000,  # b_11j.rom (32 KB starfield ROM)
        "fgtiles":   0x04000,  # a_10j.rom (16 KB 2-bpp 8x8 chars)
        "bgtiles":   0x40000,  # b_13d..g, b_14d..g (256 KB 4-bpp 32x32 BG tiles)
        "sprites":   0x40000,  # b_11b..b_14a (256 KB 4-bpp 16x16 sprites)
        "bgtiles2":  0x08000,  # b_03d.rom (32 KB BG tilemap ROM)
        "proms":     0x00320,  # 63s141.{16h,11h,15h} + 63s081.3j
    },
    roms={
        "maincpu": [
            RomEntry("sa03.bin",  0x00000, 0x08000, 0xE10FE6A0, "ae59461768d044f14b9aac3e4e491c76cec7adac"),
            RomEntry("a_14e.rom", 0x10000, 0x08000, 0x4925ED03, "b11dbd9889db89cff008ca21beb6b1b70d983e16"),
            RomEntry("a_12e.rom", 0x18000, 0x08000, 0x81D0ECE7, "5c1d154f9c1de6b5f5d7abf5d413e9c493461e6f"),
        ],
        "audiocpu": [
            RomEntry("a_04k.rom", 0x00000, 0x08000, 0x34EFE2D2, "e1d8895c113e4dee1a132e2471d75dfa6c36b620"),
        ],
        "starfield": [
            RomEntry("b_11j.rom", 0x00000, 0x08000, 0x134DC35B, "6360c1efa7c4e1d6d817a97ca43dd4af8ed6afe5"),
        ],
        "fgtiles": [
            RomEntry("a_10j.rom", 0x00000, 0x04000, 0x651FEF75, "9c821a2ee30c222987f0d4192133776490d6a4e0"),
        ],
        "bgtiles": [
            RomEntry("b_13d.rom", 0x00000, 0x08000, 0x3C59AFE1, "5459a5795cf13012674993aa55bbd39e9a5c2f1b"),
            RomEntry("b_13e.rom", 0x08000, 0x08000, 0x64BC3B77, "54fe6f258fda509a92eb0f5aa238102efce729e0"),
            RomEntry("b_13f.rom", 0x10000, 0x08000, 0xE6BCEA6F, "19477e284967beafc4e7cd0d0da3534eb6dec388"),
            RomEntry("b_13g.rom", 0x18000, 0x08000, 0xC71A3053, "963e105aa0b0174e8aa5e1f7676c5c604ca72d1c"),
            RomEntry("b_14d.rom", 0x20000, 0x08000, 0x826E8A97, "ad5ed9a81805dde54fb2703345b2ab7b56853ec6"),
            RomEntry("b_14e.rom", 0x28000, 0x08000, 0x6CFC02A4, "491e880e85d5256fa2eea6d0fb402f0a1176b675"),
            RomEntry("b_14f.rom", 0x30000, 0x08000, 0x9B9F6730, "0f8fe5dc32ee50ebb2051c0c0c4d635582416317"),
            RomEntry("b_14g.rom", 0x38000, 0x08000, 0xEF6AF630, "499b17eeb5e7256ede477510b0547df520316996"),
        ],
        "sprites": [
            RomEntry("b_11b.rom", 0x00000, 0x08000, 0xEB6F278C, "15e250aa98ee69ac3983d4511976c35833b37cab"),
            RomEntry("b_13b.rom", 0x08000, 0x08000, 0xE91B4014, "6557344ce8bc05309ab8ebe846871ed554b256b8"),
            RomEntry("b_11a.rom", 0x10000, 0x08000, 0x2822C522, "00b3cab899e5ac1af6300f2ec2a54303df9ab014"),
            RomEntry("b_13a.rom", 0x18000, 0x08000, 0x3E8A9F75, "b1bfb7604791950aa0454b68b24f6ad3b9131be8"),
            RomEntry("b_12b.rom", 0x20000, 0x08000, 0x86E43EDA, "c33b0ab6f7f0f886410a3943988b737d175635be"),
            RomEntry("b_14b.rom", 0x28000, 0x08000, 0x076E92D1, "27144834b5b2849be8c46e97aaaeaa8b304ea810"),
            RomEntry("b_12a.rom", 0x30000, 0x08000, 0xCE107F3C, "2235281449247cb2446b008b36077788c5b15026"),
            RomEntry("b_14a.rom", 0x38000, 0x08000, 0xDBA06076, "87b3b3437bc4bd727ce7e34dd914e6fe23bcac3d"),
        ],
        "bgtiles2": [
            RomEntry("b_03d.rom", 0x00000, 0x08000, 0x6F348008, "b500bc32ba47e9cc9dcf2254b9455ac4d61992db"),
        ],
        "proms": [
            RomEntry("63s141.16h", 0x00000, 0x00100, 0x75AF3553, "14da009592877a6097b34ea844fa897ceda7465e"),
            RomEntry("63s141.11h", 0x00100, 0x00100, 0xA6E4D68F, "b9367e0c959cdf0397d33a49d778a66a407572b7"),
            RomEntry("63s141.15h", 0x00200, 0x00100, 0xC47C182A, "47d6139256e6838f633a04084bd0a7a84912f7fb"),
            RomEntry("63s081.3j",  0x00300, 0x00020, 0xC5817816, "cc642daafa0bcb160ee04e74e2d168fd44087608"),
        ],
    },
    c_units=[
        ("games/sidearms/ym2203.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/sidearms/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/sidearms/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/sidearms/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/sidearms/game_sidearms.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/sidearms"],
)

GAMES[SIDEARMS_SPEC.id] = SIDEARMS_SPEC

# Shao-lin's Road (set 1, Konami GX477, 1985) — MAME ROM_START( shaolins )
SHAOLINS_SPEC = GameSpec(
    id="shaolins",
    title="Shao-lin's Road (Konami)",
    zip_name="shaolins.zip",
    rom_dir="rom/shaolins",
    extra_entries="games/shaolins/extra_entries.txt",
    missing_file="faltantes_shaolins.txt",
    state_file="resume_shaolins.bin",
    exe_name="games/shaolins.exe",
    cfg_path="games/shaolins/shaolins.cfg",
    display_name="Shao-lin's Road",
    set_name="shaolins",
    year=1985,
    manufacturer="Konami",
    hardware="MC6809E + 2x SN76489A",
    directions=4,
    num_buttons=2,
    btn1_label="Kick",
    btn2_label="Jump",
    has_difficulty=True,
    has_overclock=False,
    cpu="m6809",
    bank_layout="fixed_6000",
    bank_start=0,
    bank_end=0,
    sound_cpu=None,
    region_sizes={
        "maincpu": 0x10000,  # 40 KB MC6809E ROM at 0x6000..0xFFFF
        "tiles":   0x04000,  # 16 KB 4-bpp 8x8 chars (512 tiles)
        "sprites": 0x08000,  # 32 KB 4-bpp 16x16 sprites (256 sprites)
        "proms":   0x00500,  # R/G/B + tile LUT + sprite LUT
    },
    roms={
        "maincpu": [
            RomEntry("kikrd8.bin",  0x6000, 0x2000, 0x2598DFDD, "70a9d81b73bbd4ff6b627a3e4102d5328a946d20"),
            RomEntry("kikrd9.bin",  0x8000, 0x4000, 0x0CF0351A, "a9da783b29a63a46912a29715e8d11dc4cd22265"),
            RomEntry("kikrd11.bin", 0xC000, 0x4000, 0x654037F8, "52d098386fe87ae97d4dfefab0bd3a902f66d70b"),
        ],
        "tiles": [
            RomEntry("shaolins.6",  0x0000, 0x2000, 0xFF18A7ED, "f28bfeff84bb6a08a8bee999a0b7a19e09a8dfc3"),
            RomEntry("shaolins.7",  0x2000, 0x2000, 0x5F53AE61, "ad29e2255855c503295c6b63eb4cd6700a1e3f0e"),
        ],
        "sprites": [
            RomEntry("kikrh14.bin", 0x0000, 0x4000, 0xB94E645B, "65ae48134a0fe1e910a787714f7ae721734ded5b"),
            RomEntry("kikrh13.bin", 0x4000, 0x4000, 0x61BBF797, "97d276099172975499f646f381a6fc587c022435"),
        ],
        "proms": [
            RomEntry("kicker.a12",  0x0000, 0x0100, 0xB09DB4B4, "d21176cdc7def760da109083eb52e5b6a515021f"),
            RomEntry("kicker.a13",  0x0100, 0x0100, 0x270A2BF3, "c0aec04bd3bceccddf5f5a814a560a893b29ef6b"),
            RomEntry("kicker.a14",  0x0200, 0x0100, 0x83E95EA8, "e0bfa20600488f5c66233e13ea6ad857f62acb7c"),
            RomEntry("kicker.b8",   0x0300, 0x0100, 0xAA900724, "c5343273d0a7101b8ba6876c4f22e43d77610c75"),
            RomEntry("kicker.f16",  0x0400, 0x0100, 0x80009CF5, "a367f3f55d75a9d5bf4d43f9d77272eb910a1344"),
        ],
    },
    c_units=[
        ("games/shaolins/sn76489.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/shaolins/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/shaolins/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/shaolins/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/shaolins/game_shaolins.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/shaolins"],
)

GAMES[SHAOLINS_SPEC.id] = SHAOLINS_SPEC

# Space Panic (version E, Universal 1980) — MAME ROM_START( panic )
PANIC_SPEC = GameSpec(
    id="panic",
    title="Space Panic (version E)",
    zip_name="panic.zip",
    rom_dir="rom/panic",
    extra_entries="games/panic/extra_entries.txt",
    missing_file="faltantes_panic.txt",
    state_file="resume_panic.bin",
    exe_name="games/panic.exe",
    cfg_path="games/panic/panic.cfg",
    display_name="Space Panic",
    set_name="panic",
    year=1980,
    manufacturer="Universal",
    hardware="Z80 + 1-bit DAC & discrete",
    cpu="z80",
    noreturn_rst=frozenset(),
    initial_seeds=(0x0000, 0x0008, 0x0010),
    directions=4,
    num_buttons=2,
    btn1_label="Dig",
    btn2_label="Fill",
    has_difficulty=False,
    has_overclock=False,
    region_sizes={
        "maincpu": 0x3800,  # 14 KB Z80 ROM (0x0000..0x37FF)
        "gfx1":    0x2000,  # 8 KB 2-bpp 16x16 & 32x32 sprites
        "proms":   0x0020,  # 32 B sprite color LUT PROM
        "user1":   0x0800,  # 2 KB background color map ROM
    },
    roms={
        "maincpu": [
            RomEntry("spe1",       0x0000, 0x0800, 0x70AC0888, "bdc6dfb74b4643df36cae60923f9759751340c86"),
            RomEntry("spe2",       0x0800, 0x0800, 0x2B910C48, "9ebb15694e068a4d8769ec5d312af1148818d472"),
            RomEntry("spe3",       0x1000, 0x0800, 0x03810148, "768418bc0a3a5bc9f7ec07b8edd4099da69efac6"),
            RomEntry("spe4",       0x1800, 0x0800, 0x119BBBFD, "2b3722300b1eebe1bffa4a4e39fceb45aefde24f"),
            RomEntry("spcpanic.5", 0x2000, 0x0800, 0x5B80F277, "b060e57c88679f547153aed041a5554dc26a83aa"),
            RomEntry("spcpanic.6", 0x2800, 0x0800, 0xB73BABF0, "229944a6b3653601bc20afea5a9aec787fd95ce0"),
            RomEntry("spe7",       0x3000, 0x0800, 0x2894106E, "625896225b0ec03ac12f3e8b97e801cb743f37e7"),
        ],
        "gfx1": [
            RomEntry("spcpanic.11", 0x0000, 0x0800, 0xACEA9DF4, "7de2a82da8160ad1a01c32a516d10c19dc306051"),
            RomEntry("spcpanic.12", 0x0800, 0x0800, 0xE83423D0, "eba1129537869f1ecb5afeeae19db19b134865f6"),
            RomEntry("spcpanic.10", 0x1000, 0x0800, 0xC9631C2D, "e5ab95e19c1b22a798a70a1a6599bc1f5e853c60"),
            RomEntry("spcpanic.9",  0x1800, 0x0800, 0xEEC78B4C, "efd21d0a26b988a490c45315a7a121607f74d147"),
        ],
        "proms": [
            RomEntry("82s123.sp",   0x0000, 0x0020, 0x35D43D2F, "2ce164c92ed7ba3ee26a907f0c5969ec3decca01"),
        ],
        "user1": [
            RomEntry("spcpanic.8",  0x0000, 0x0800, 0x7DA0B321, "b450cc02de9cc27e3f336c626221c90c6961b51e"),
        ],
    },
    c_units=[
        ("games/panic/audio.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/panic/hw.c",         ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/panic/video.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/panic/game_panic.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/panic"],
)

GAMES[PANIC_SPEC.id] = PANIC_SPEC

# Rygar (US set 1, Tecmo 1986) — MAME ROM_START( rygar )
RYGAR_SPEC = GameSpec(
    id="rygar",
    title="Rygar (US set 1)",
    zip_name="rygar.zip",
    rom_dir="rom/rygar",
    extra_entries="games/rygar/extra_entries.txt",
    missing_file="faltantes_rygar.txt",
    state_file="resume_rygar.bin",
    exe_name="games/rygar.exe",
    cfg_path="games/rygar/rygar.cfg",
    display_name="Rygar",
    set_name="rygar",
    year=1986,
    manufacturer="Tecmo",
    hardware="Dual Z80 + YM3526 + MSM5205",
    directions=8,
    num_buttons=2,
    btn1_label="Attack / Diskarmor",
    btn2_label="Jump",
    has_difficulty=True,
    has_overclock=False,
    cpu="z80",
    bank_start=0xF000,
    bank_end=0xF800,
    bank_write_addr=0xF808,
    bank_layout="fixed48k_banks2k",
    bank_shift=3,
    bank_mask=0x0F,
    noreturn_rst=frozenset(),
    initial_seeds=(0x0000, 0x0038),
    sound_cpu="z80",
    sound_extra_entries="games/rygar/sound_extra_entries.txt",
    sound_noreturn_rst=frozenset(),
    sound_initial_seeds=(0x0000, 0x0038, 0x0066),
    region_sizes={
        "maincpu":  0x18000,  # 48 KB fixed (0x00000..0x0BFFF) + 32 KB banked (0x10000..0x17FFF, 16x2KB)
        "audiocpu": 0x02000,  # cpu_4h.bin (8 KB sound Z80)
        "txtiles":  0x08000,  # cpu_8k.bin (32 KB 8x8 4bpp chars)
        "sprites":  0x20000,  # vid_6k/6j/6h/6g (128 KB 8x8 4bpp chained sprites)
        "fgtiles":  0x20000,  # vid_6p/6o/6n/6l (128 KB 16x16 4bpp FG tiles)
        "bgtiles":  0x20000,  # vid_6f/6e/6c/6b (128 KB 16x16 4bpp BG tiles)
        "adpcm":    0x04000,  # cpu_1f.bin (16 KB OKI MSM5205 ADPCM)
    },
    roms={
        "maincpu": [
            RomEntry("5.5p",       0x00000, 0x08000, 0x062CD55D, "656e29c890f5de964920b7841b3e11469cd20051"),
            RomEntry("cpu_5m.bin", 0x08000, 0x04000, 0x7AC5191B, "305f39d974f906f9bc24e9fe2ca58e647925ab63"),
            RomEntry("cpu_5j.bin", 0x10000, 0x08000, 0xED76D606, "39c8a07e9a1f218ad088d00a2c9dfc993efafb6b"),
        ],
        "audiocpu": [
            RomEntry("cpu_4h.bin", 0x00000, 0x02000, 0xE4A2FA87, "ed58187dbbcf59358496a98ffd6c227a87d6c433"),
        ],
        "txtiles": [
            RomEntry("cpu_8k.bin", 0x00000, 0x08000, 0x4D482FB6, "57ad838b6d30b49dbd2d0ec425f33cfb15a67918"),
        ],
        "sprites": [
            RomEntry("vid_6k.bin", 0x00000, 0x08000, 0xABA6DB9E, "43eb6f4f92afb5fbc11adc7e2ab04878ab56cb17"),
            RomEntry("vid_6j.bin", 0x08000, 0x08000, 0xAE1F2ED6, "6e6a33e665ba0884b7f57e9ad69d3f51e41d9e7b"),
            RomEntry("vid_6h.bin", 0x10000, 0x08000, 0x46D9E7DF, "a24e0bea310a03636af704a0ad3f1a9cc4aafe12"),
            RomEntry("vid_6g.bin", 0x18000, 0x08000, 0x45839C9A, "eaee5767d8b0b62b991c089ef51b922e89850b79"),
        ],
        "fgtiles": [
            RomEntry("vid_6p.bin", 0x00000, 0x08000, 0x9EAE5F8E, "ed83b608ca57b9bf69fa866d9b8f55d16b7cff63"),
            RomEntry("vid_6o.bin", 0x08000, 0x08000, 0x5A10A396, "12ebed3952ff35a2c275cb27c915f82183048cd4"),
            RomEntry("vid_6n.bin", 0x10000, 0x08000, 0x7B12CF3F, "6b9d8cad6e15317df01bab0591fab09199ca6d40"),
            RomEntry("vid_6l.bin", 0x18000, 0x08000, 0x3CEA7EAA, "1dd194d5672dfe71c2b27d2d7b76f5a611cff76f"),
        ],
        "bgtiles": [
            RomEntry("vid_6f.bin", 0x00000, 0x08000, 0x9840EDD8, "f19a1a1d932214037144c533ad07ed81256c34e7"),
            RomEntry("vid_6e.bin", 0x08000, 0x08000, 0xFF65E074, "513c1bad336ef5d871f15d6ba8943020f98d1f4a"),
            RomEntry("vid_6c.bin", 0x10000, 0x08000, 0x89868C85, "f21550f40e7a177e95c40f2726c651f85ca8edce"),
            RomEntry("vid_6b.bin", 0x18000, 0x08000, 0x35389A7B, "a887a89f9bbb5979bb589468d80efba1f243690b"),
        ],
        "adpcm": [
            RomEntry("cpu_1f.bin", 0x00000, 0x04000, 0x3CC98C5A, "ea1035be939ed1a994f3273b33412c85dda0973e"),
        ],
    },
    c_units=[
        ("games/rygar/ym3526.c",     ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/rygar/msm5205.c",    ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/rygar/audio.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/rygar/hw.c",         ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/rygar/video.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/rygar/game_rygar.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/rygar"],
)

GAMES[RYGAR_SPEC.id] = RYGAR_SPEC

# Gun.Smoke (World, 1985-11-15, Capcom) — MAME ROM_START( gunsmoke )
GUNSMOKE_SPEC = GameSpec(
    id="gunsmoke",
    title="Gun.Smoke (World, 1985-11-15)",
    zip_name="gunsmoke.zip",
    rom_dir="rom/gunsmoke",
    extra_entries="games/gunsmoke/extra_entries.txt",
    missing_file="faltantes_gunsmoke.txt",
    state_file="resume_gunsmoke.bin",
    exe_name="games/gunsmoke.exe",
    cfg_path="games/gunsmoke/gunsmoke.cfg",
    display_name="Gun.Smoke",
    set_name="gunsmoke",
    year=1985,
    manufacturer="Capcom",
    hardware="Dual Z80 + 2x YM2203",
    directions=8,
    num_buttons=3,
    btn1_label="Shoot Left",
    btn2_label="Shoot Center",
    btn3_label="Shoot Right",
    has_difficulty=True,
    has_overclock=False,
    cpu="z80",
    bank_start=0x8000,
    bank_end=0xC000,
    bank_write_addr=0xC804,
    bank_write_port=None,
    bank_layout="fixed32k_banks16k",
    bank_shift=2,
    bank_mask=0x03,
    noreturn_rst=frozenset(),
    initial_seeds=(0x0000, 0x0038),
    sound_cpu="z80",
    sound_extra_entries="games/gunsmoke/sound_extra_entries.txt",
    sound_noreturn_rst=frozenset({0x0030}),
    sound_initial_seeds=(0x0000, 0x0038),
    region_sizes={
        "maincpu":  0x20000,  # 32 KB fixed (0x00000) + 4 x 16 KB banks (0x10000..0x1FFFF)
        "audiocpu": 0x08000,  # gs02.14h (32 KB sound Z80)
        "chars":    0x04000,  # gs01.11f (16 KB 2-bpp 8x8 chars)
        "tiles":    0x40000,  # gs13..gs06 (256 KB 4-bpp 32x32 BG tiles)
        "sprites":  0x40000,  # gs22..gs15 (256 KB 4-bpp 16x16 sprites)
        "bgtiles":  0x08000,  # gs14.11c (32 KB BG tilemap ROM)
        "proms":    0x00A00,  # 10 x 256B palette/LUT PROMs
    },
    roms={
        "maincpu": [
            RomEntry("gs03.09n", 0x00000, 0x08000, 0x40A06CEF, "3e2a52d476298b7252f0adaefdb42090351e921c"),
            RomEntry("gs04.10n", 0x10000, 0x08000, 0x8D4B423F, "149274c2ed1526ca1f419fdf8a24059ff138f7f2"),
            RomEntry("gs05.12n", 0x18000, 0x08000, 0x2B5667FB, "5b689bca1e76d803b4cae22feaa7744fa528e93f"),
        ],
        "audiocpu": [
            RomEntry("gs02.14h", 0x00000, 0x08000, 0xCD7A2C38, "c76c471f694b76015370f0eacf5350e652f526ff"),
        ],
        "chars": [
            RomEntry("gs01.11f", 0x00000, 0x04000, 0xB61ECE9B, "eb3fc62644cc5b5a2b9cbe67c393d4a0e2a59ca9"),
        ],
        "tiles": [
            RomEntry("gs13.06c", 0x00000, 0x08000, 0xF6769FC5, "d192ec176425327ca4b7e25fc8432fc47837ba29"),
            RomEntry("gs12.05c", 0x08000, 0x08000, 0xD997B78C, "3b4a9b6f9e57ecfb4ab9734379bd0ee765fd6daa"),
            RomEntry("gs11.04c", 0x10000, 0x08000, 0x125BA58E, "cf6931653cebd051564bed8121ab8713a55095c5"),
            RomEntry("gs10.02c", 0x18000, 0x08000, 0xF469C13C, "54eda52d6fce58771c0adfe2c88292a41d5a9b99"),
            RomEntry("gs09.06a", 0x20000, 0x08000, 0x539F182D, "4190c0adbecc57b92f4d002e121acb77e8c5d8d8"),
            RomEntry("gs08.05a", 0x28000, 0x08000, 0xE87E526D, "d10068addf30322424a85bbc6382cb762ae3fbe2"),
            RomEntry("gs07.04a", 0x30000, 0x08000, 0x4382C0D2, "8615e62bc57b40d082f6ca211d64f22185bed1fd"),
            RomEntry("gs06.02a", 0x38000, 0x08000, 0x4CAFE7A6, "fe501f3a5e9ce9e82e9708f1cd297f4c94ef0f81"),
        ],
        "sprites": [
            RomEntry("gs22.06n", 0x00000, 0x08000, 0xDC9C508C, "920505dd4c63b177918feb4e54cca8a7948ec9d9"),
            RomEntry("gs21.04n", 0x08000, 0x08000, 0x68883749, "c7bf2bf49c53feddf8f30b4001dc2d59b52b1c28"),
            RomEntry("gs20.03n", 0x10000, 0x08000, 0x0BE932ED, "1c5af5884a23112dbc36579515d1cb497992da2f"),
            RomEntry("gs19.01n", 0x18000, 0x08000, 0x63072F93, "cb3a2729782cf2855558d081fe92d28366228b8e"),
            RomEntry("gs18.06l", 0x20000, 0x08000, 0xF69A3C7C, "e9eb9dfa7d53aa7b728150f91d05bfc3bf6f1e75"),
            RomEntry("gs17.04l", 0x28000, 0x08000, 0x4E98562A, "0341b8a79be1d71a57d0d76ed890e15f9f92259e"),
            RomEntry("gs16.03l", 0x30000, 0x08000, 0x0D99C3B3, "436c566b76f632242448671e3b6319f7d9f65322"),
            RomEntry("gs15.01l", 0x38000, 0x08000, 0x7F14270E, "dd06c333c2ea097e25185a1423cd61e1b7afc42b"),
        ],
        "bgtiles": [
            RomEntry("gs14.11c", 0x00000, 0x08000, 0x0AF4F7EB, "24a98fdeedeeaf1035b4af52d5a8dd5e47a5e62d"),
        ],
        "proms": [
            RomEntry("g-01.03b", 0x00000, 0x00100, 0x02F55589, "8a3f98304aedf3aba1c08b615bf457752a480edc"),
            RomEntry("g-02.04b", 0x00100, 0x00100, 0xE1E36DD9, "5bd88a35898a2d973045bdde8311aac3a12826de"),
            RomEntry("g-03.05b", 0x00200, 0x00100, 0x989399C0, "e408e391f49ed0c7b9e16479fea44b809440fefc"),
            RomEntry("g-04.09d", 0x00300, 0x00100, 0x906612B5, "7b727a6200c088538180758320ede84aa7e5b96d"),
            RomEntry("g-06.14a", 0x00400, 0x00100, 0x4A9DA18B, "fed3b81b56aab2ed0a21ed1fcebe3f1ae095a13b"),
            RomEntry("g-07.15a", 0x00500, 0x00100, 0xCB9394FC, "8ad0fde6a8ef8326d2da4b6dbf3b51f5f6c668c8"),
            RomEntry("g-09.09f", 0x00600, 0x00100, 0x3CEE181E, "3f95bdb12391cb9b3673191bda8d09c84b36b4d3"),
            RomEntry("g-08.08f", 0x00700, 0x00100, 0xEF91CDD2, "90b9191c9f10a153d64055a4238eb6e15b8c12bc"),
            RomEntry("g-10.02j", 0x00800, 0x00100, 0x0EAF5158, "bafd4108708f66cd7b280e47152b108f3e254fc9"),
            RomEntry("g-05.01f", 0x00900, 0x00100, 0x25C90C2A, "42893572bab757ec01e181fc418cb911638d37e0"),
        ],
    },
    c_units=[
        ("games/gunsmoke/ym2203.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/gunsmoke/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/gunsmoke/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/gunsmoke/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/gunsmoke/game_gunsmoke.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/gunsmoke"],
)

GAMES[GUNSMOKE_SPEC.id] = GUNSMOKE_SPEC

# Lode Runner (set 1, Irem M62, 1984) — MAME ROM_START( ldrun )
LDRUN_SPEC = GameSpec(
    id="ldrun",
    title="Lode Runner (set 1)",
    zip_name="ldrun.zip",
    rom_dir="rom/ldrun",
    extra_entries="games/ldrun/extra_entries.txt",
    missing_file="faltantes_ldrun.txt",
    state_file="resume_ldrun.bin",
    exe_name="games/ldrun.exe",
    cfg_path="games/ldrun/ldrun.cfg",
    display_name="Lode Runner",
    set_name="ldrun",
    year=1984,
    manufacturer="Irem",
    hardware="Z80 + M6803 + 2x AY + 2x MSM5205",
    directions=4,
    num_buttons=2,
    btn1_label="Dig Left",
    btn2_label="Dig Right",
    has_difficulty=True,
    has_overclock=False,
    cpu="z80",
    noreturn_rst=frozenset(),
    initial_seeds=(0x0000, 0x0038, 0x0066),
    sound_cpu="m6803",
    sound_extra_entries="games/ldrun/sound_extra_entries.txt",
    sound_rom_base=0xE000,
    region_sizes={
        "maincpu":         0x08000,  # lr-a-4e..4a (32 KB flat)
        "audiocpu":        0x10000,  # lr-a-3f @ C000, lr-a-3h @ E000
        "gfx1":            0x06000,  # characters (8x8x3 planar)
        "gfx2":            0x06000,  # sprites (16x16x3 planar, 256 sprites)
        "spr_height_prom": 0x00020,  # lr-b-5p
        "spr_color_proms": 0x00300,  # lr-b-1m/1n/1l
        "chr_color_proms": 0x00300,  # lr-e-3m/3l/3n
        "timing":          0x00100,  # lr-b-6f
    },
    roms={
        "maincpu": [
            RomEntry("lr-a-4e", 0x0000, 0x2000, 0x5D7E2A4D, "fe8aeff360f6c3a8606d67a8b95148c3c2ef7267"),
            RomEntry("lr-a-4d", 0x2000, 0x2000, 0x96F20473, "e400c43f3f32e12f68ca204c60bcebdb2b3da55d"),
            RomEntry("lr-a-4b", 0x4000, 0x2000, 0xB041C4A9, "77768b03ea2497e25c3e47b68a0eb2fe3e9aea35"),
            RomEntry("lr-a-4a", 0x6000, 0x2000, 0x645E42AA, "c806ffce7ece418bad86854c987f78c70c13e492"),
        ],
        "audiocpu": [
            RomEntry("lr-a-3f", 0xC000, 0x2000, 0x7A96ACCD, "e94815dbfaabbb562df8f3298060aa6bd7825904"),
            RomEntry("lr-a-3h", 0xE000, 0x2000, 0x3F7F3939, "7ee25a21e74995bfb36ac11b45d384b33a6d8515"),
        ],
        "gfx1": [
            RomEntry("lr-e-2d", 0x0000, 0x2000, 0x24F9B58D, "e33224b910d37aaa85713b954c8dd50996245a8c"),
            RomEntry("lr-e-2j", 0x2000, 0x2000, 0x43175E08, "9dbafb27d46cf7df35f343a8753e8d91ea706993"),
            RomEntry("lr-e-2f", 0x4000, 0x2000, 0xE0317124, "b766bd21e2da1673d2054148f62d61c33c95d38e"),
        ],
        "gfx2": [
            RomEntry("lr-b-4k", 0x0000, 0x2000, 0x8141403E, "65fa6bc872fb07c71aacbbcc35cee766b2877896"),
            RomEntry("lr-b-3n", 0x2000, 0x2000, 0x55154154, "35304676e1ab55adccdabdc766a4e0e0901d3cd0"),
            RomEntry("lr-b-4c", 0x4000, 0x2000, 0x924E34D0, "6a841419797a129235fc7d0405a5be55e8d703da"),
        ],
        "spr_height_prom": [
            RomEntry("lr-b-5p", 0x0000, 0x0020, 0xE01F69E2, "0d00ef348025ea4a9c274a7e3dbb006217d8449d"),
        ],
        "spr_color_proms": [
            RomEntry("lr-b-1m", 0x0000, 0x0100, 0x4BAE1C25, "17a9e2567d9d648dca69510bb201f8af0738b068"),
            RomEntry("lr-b-1n", 0x0100, 0x0100, 0x9CD3DB94, "bff95965f946df0e4af1f99db5b2468bf1d4403f"),
            RomEntry("lr-b-1l", 0x0200, 0x0100, 0x08D8CF9A, "a46213e0dc04e44b0544401eb341fd49eef331dd"),
        ],
        "chr_color_proms": [
            RomEntry("lr-e-3m", 0x0000, 0x0100, 0x53040416, "2c6915164d1c31afc60a21b557abdf023d5b3f46"),
            RomEntry("lr-e-3l", 0x0100, 0x0100, 0x67786037, "cd40dfd94295afe57139733752643cf48b8566b1"),
            RomEntry("lr-e-3n", 0x0200, 0x0100, 0x5B716837, "e3ea250891fec43a97e92ac1c3a4fbb5ee2d4a4d"),
        ],
        "timing": [
            RomEntry("lr-b-6f", 0x0000, 0x0100, 0x34D88D3C, "727f4c5cfff33538886fa0a29fd119aa085d7008"),
        ],
    },
    c_units=[
        ("games/ldrun/ay8910.c",     ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ldrun/msm5205.c",    ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ldrun/audio.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ldrun/hw.c",         ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/ldrun/video.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/ldrun/game_ldrun.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/ldrun"],
)

GAMES[LDRUN_SPEC.id] = LDRUN_SPEC

# Popeye (revision D, Nintendo TPP2, 1982) — MAME ROM_START( popeye )
POPEYE_SPEC = GameSpec(
    id="popeye",
    title="Popeye (revision D)",
    zip_name="popeye.zip",
    rom_dir="rom/popeye",
    extra_entries="games/popeye/extra_entries.txt",
    missing_file="faltantes_popeye.txt",
    state_file="resume_popeye.bin",
    exe_name="games/popeye.exe",
    cfg_path="games/popeye/popeye.cfg",
    display_name="Popeye",
    set_name="popeye",
    year=1982,
    manufacturer="Nintendo",
    hardware="Z80 + AY-3-8910A",
    directions=4,
    num_buttons=1,
    btn1_label="Punch",
    has_difficulty=True,
    has_overclock=False,
    cpu="z80",
    decrypt="popeye_tpp2",
    noreturn_rst=frozenset(),
    initial_seeds=(0x0000, 0x0066),
    region_sizes={
        "maincpu": 0x8000,  # 32 KB encrypted Z80 program ROM
        "gfx1":    0x0800,  # 2 KB (second half of tpp2-v.5n) 8x8 1bpp chars
        "gfx2":    0x8000,  # 32 KB 16x16 2bpp sprites (512 sprites)
        "proms":   0x0040,  # 32 B BG pal + 32 B char pal
        "sprpal":  0x0200,  # raw 256 B low-nibble + 256 B high-nibble sprite pal
        "timing":  0x0100,  # 256 B video timing PROM
    },
    roms={
        "maincpu": [
            RomEntry("tpp2-c.7a", 0x0000, 0x2000, 0x9AF7C821, "592acfe221b5c3bd9b920f639b141f37a56d6997"),
            RomEntry("tpp2-c.7b", 0x2000, 0x2000, 0xC3704958, "af96d10fa9bdb86b00c89d10f67cb5ca5586f446"),
            RomEntry("tpp2-c.7c", 0x4000, 0x2000, 0x5882EBF9, "5531229b37f9ba0ede7fdc24909e3c3efbc8ade4"),
            RomEntry("tpp2-c.7e", 0x6000, 0x2000, 0xEF8649CA, "a0157f91600e56e2a953dadbd76da4330652e5c8"),
        ],
        "gfx1": [
            RomEntry("tpp2-v.5n", 0x0000, 0x1000, 0xCCA61DDD, "239f87947c3cc8c6693c295ebf5ea0b7638b781c",
                     chunks=((0x0800, 0x0000, 0x0800),)),
        ],
        "gfx2": [
            RomEntry("tpp2-v.1e", 0x0000, 0x2000, 0x0F2CD853, "426c9b4f6579bfcebe72b976bfe4f05147d53f96"),
            RomEntry("tpp2-v.1f", 0x2000, 0x2000, 0x888F3474, "ddee56b2b49bd50aaf9c98d8ef6e905e3f6ab859"),
            RomEntry("tpp2-v.1j", 0x4000, 0x2000, 0x7E864668, "8e275dbb1c586f4ebca7548db05246ef0f56d7b1"),
            RomEntry("tpp2-v.1k", 0x6000, 0x2000, 0x49E1D170, "bd51a4e34ce8109f26954760156e3cf05fb9db57"),
        ],
        "proms": [
            RomEntry("tpp2-c.4a", 0x0000, 0x0020, 0x375E1602, "d84159a0af5db577821c43712bc733329a43af80"),
            RomEntry("tpp2-c.3a", 0x0020, 0x0020, 0xE950BEA1, "0b48082fe79d9fcdca7e80caff1725713d0c3163"),
        ],
        "sprpal": [
            RomEntry("tpp2-c.5b", 0x0000, 0x0100, 0xC5826883, "f2c4d3473b3bfa55bffad003dc1fd79540e7e0d1"),
            RomEntry("tpp2-c.5a", 0x0100, 0x0100, 0xC576AFBA, "013c8e8db08a03c7ba156cfefa671d26155fe835"),
        ],
        "timing": [
            RomEntry("tpp2-v.7j", 0x0000, 0x0100, 0xA4655E2E, "2a620932fccb763c6c667278c0914f31b9f00ddf"),
        ],
    },
    c_units=[
        ("games/popeye/ay8910.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/popeye/audio.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/popeye/video.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/popeye/hw.c",          ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/popeye/game_popeye.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/popeye"],
)

GAMES[POPEYE_SPEC.id] = POPEYE_SPEC

# Vigilante (bootleg, Irem M75 hardware, 1988) — MAME ROM_START( vigilantbl )
VIGILANT_SPEC = GameSpec(
    id="vigilant",
    title="Vigilante (bootleg)",
    zip_name="vigilant.zip",
    rom_dir="rom/vigilant",
    extra_entries="games/vigilant/extra_entries.txt",
    missing_file="faltantes_vigilant.txt",
    state_file="resume_vigilant.bin",
    exe_name="games/vigilant.exe",
    cfg_path="games/vigilant/vigilant.cfg",
    display_name="Vigilante",
    set_name="vigilantbl",
    year=1988,
    manufacturer="Irem (bootleg)",
    hardware="Dual Z80 + YM2151 + 8-bit DAC",
    directions=4,
    num_buttons=2,
    btn1_label="Punch",
    btn2_label="Kick",
    has_difficulty=True,
    has_overclock=False,
    cpu="z80",
    noreturn_rst=frozenset(),
    initial_seeds=(0x0000, 0x0038),
    sound_cpu="z80",
    sound_extra_entries="games/vigilant/sound_extra_entries.txt",
    sound_missing_file="faltantes_vigilant_snd.txt",
    sound_noreturn_rst=frozenset(),
    sound_initial_seeds=(0x0000, 0x0008, 0x0018, 0x0028, 0x0066),
    region_sizes={
        "maincpu":  0x08000,  # g07_c03.bin (32 KB flat code/data)
        "maindata": 0x10000,  # j07_c04.bin (4 x 16 KB data banks at 0x8000..0xBFFF)
        "audiocpu": 0x0F000,  # g05_c02.bin (first 60 KB; 0xF000..0xFFFF is RAM)
        "chars":    0x20000,  # 8x8x4 planar chars
        "sprites":  0x80000,  # 16x16x4 planar sprites
        "bgtiles":  0x40000,  # 3 x 64 KB panoramic rear BG ROMs (page 3 zero)
        "m72":      0x10000,  # 64 KB 8-bit PCM sample ROM
    },
    roms={
        "maincpu": [
            RomEntry("g07_c03.bin", 0x00000, 0x08000, 0x9DCCA081, "6d086b70e6bf1fbafa746ef5c82334645f199be9"),
        ],
        "maindata": [
            RomEntry("j07_c04.bin", 0x00000, 0x10000, 0xE0159105, "da6d74ec075863c67c0ce21b07a54029d138f688"),
        ],
        "audiocpu": [
            RomEntry("g05_c02.bin", 0x00000, 0x10000, 0x10582B2D, "6e7e5f07c49b347b427572efeb180c89f49bf2c7",
                     chunks=((0x0000, 0x0000, 0xF000),)),
        ],
        "chars": [
            RomEntry("f05_c08.bin", 0x00000, 0x10000, 0x01579D20, "e58d8ca0ea0ac9d77225bf55faa499d1565924f9"),
            RomEntry("h05_c09.bin", 0x10000, 0x10000, 0x4F5872F0, "6af21ba1c94097eecce30585983b4b07528c8635"),
        ],
        "sprites": [
            RomEntry("n07_c12.bin", 0x00000, 0x10000, 0x10AF8EB2, "664b178b248babc43a9af0fe140fe57bc7367762"),
            RomEntry("k07_c10.bin", 0x10000, 0x10000, 0x9576F304, "0ec2a7d3d82208e2a9a4ef9ab2824e6fe26ebbe5"),
            RomEntry("o07_c13.bin", 0x20000, 0x10000, 0xB1D9D4DC, "1aacf6b0ff8d102880d3dce3b55cd1488edb90cf"),
            RomEntry("l07_c11.bin", 0x30000, 0x10000, 0x4598BE4A, "6b68ec94bdee0e58133a8d3891054ef44a8ff0e5"),
            RomEntry("t07_c16.bin", 0x40000, 0x10000, 0xF5425E42, "c401263b6a266d3e9cd23133f1d823fb4b095e3d"),
            RomEntry("p07_c14.bin", 0x50000, 0x10000, 0xCB50A17C, "eb15704f715b6475ae7096f8d82f1b20f8277c71"),
            RomEntry("v07_c17.bin", 0x60000, 0x10000, 0x959BA3C7, "dcd2a885ae7b61210cbd55a38ccbe91c73d071b0"),
            RomEntry("s07_c15.bin", 0x70000, 0x10000, 0x7F2E91C5, "27dcc9b696834897c36c0b7a1c6202d93f41ad8d"),
        ],
        "bgtiles": [
            RomEntry("d01_c05.bin", 0x00000, 0x10000, 0x81B1EE5C, "2014165ec71f089fecb5a3e60b939cc0f565d7f1"),
            RomEntry("e01_c06.bin", 0x10000, 0x10000, 0xD0D33673, "39761d97a71deaf7f17233d5bd5a55dbb1e6b30e"),
            RomEntry("f01_c07.bin", 0x20000, 0x10000, 0xAAE81695, "ca8e136eca3543b27f3a61b105d4a280711cd6ea"),
        ],
        "m72": [
            RomEntry("d04_c01.bin", 0x00000, 0x10000, 0x9B85101D, "6b8a0f33b9b66bb968f7b61e49d19a6afad8db95"),
        ],
    },
    c_units=[
        ("games/vigilant/ym2151.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/vigilant/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/vigilant/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/vigilant/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/vigilant/game_vigilant.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/vigilant"],
)

GAMES[VIGILANT_SPEC.id] = VIGILANT_SPEC

# Amidar (older, Konami turtles hardware, 1981) — MAME ROM_START( amidar1 )
AMIDAR_SPEC = GameSpec(
    id="amidar",
    title="Amidar (older)",
    zip_name="amidar.zip",
    rom_dir="rom/amidar",
    extra_entries="games/amidar/extra_entries.txt",
    missing_file="faltantes_amidar.txt",
    state_file="resume_amidar.bin",
    exe_name="games/amidar.exe",
    cfg_path="games/amidar/amidar.cfg",
    display_name="Amidar",
    set_name="amidar1",
    year=1981,
    manufacturer="Konami",
    hardware="Dual Z80 + 2x AY-3-8910A",
    directions=4,
    num_buttons=1,
    btn1_label="Jump",
    has_difficulty=False,
    has_overclock=False,
    cpu="z80",
    noreturn_rst=frozenset({0x0028}),
    initial_seeds=(0x0000, 0x0066),
    sound_cpu="z80",
    sound_extra_entries="games/amidar/sound_extra_entries.txt",
    sound_missing_file="faltantes_amidar_snd.txt",
    sound_noreturn_rst=frozenset(),
    sound_initial_seeds=(0x0000, 0x0038),
    region_sizes={
        "maincpu":  0x4000,  # 16 KB unencrypted Z80 program ROM
        "audiocpu": 0x2000,  # 8 KB unencrypted Z80 sound ROM
        "gfx1":     0x1000,  # 4 KB 2bpp chars + sprites
        "proms":    0x0020,  # 32 B color PROM
    },
    roms={
        "maincpu": [
            RomEntry("amidar.2c", 0x0000, 0x1000, 0xC294BF27, "399325bf1559e8cdbddf7cfbf0dc739f9ed72ef0"),
            RomEntry("amidar.2e", 0x1000, 0x1000, 0xE6E96826, "e9c4f8c594640424b456505e676352a98b758c03"),
            RomEntry("amidar.2f", 0x2000, 0x1000, 0x3656BE6F, "9d652f66bedcf17a6453c0e0ead30bfd7ea0bd0a"),
            RomEntry("amidar.2h", 0x3000, 0x1000, 0x1BE170BD, "c047bc393b297c0d47668a5f6f4870e3fac937ef"),
        ],
        "audiocpu": [
            RomEntry("amidar.5c", 0x0000, 0x1000, 0xC4B66AE4, "9d09dbde4019f7be3abe0815b0e06d542c01c255"),
            RomEntry("amidar.5d", 0x1000, 0x1000, 0x806785AF, "c8c85e3a6a204feccd7859b4527bd649e96134b4"),
        ],
        "gfx1": [
            RomEntry("amidar.5f", 0x0000, 0x0800, 0x5E51E84D, "dfe84db7e2b1a45a1d484fcf37291f536bc5324c"),
            RomEntry("amidar.5h", 0x0800, 0x0800, 0x2F7F1C30, "83c330eca20dfcc6a4099001943b9ed7a7c3db5b"),
        ],
        "proms": [
            RomEntry("amidar.clr", 0x0000, 0x0020, 0xF940DCC3, "1015e56f37c244a850a8f4bf0e36668f047fd46d"),
        ],
    },
    c_units=[
        ("games/amidar/ay8910.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/amidar/audio.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/amidar/video.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/amidar/hw.c",          ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/amidar/game_amidar.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/amidar"],
)

GAMES[AMIDAR_SPEC.id] = AMIDAR_SPEC

# Bubble Bobble (Japan, Ver 0.1, Taito 1986) — MAME ROM_START( bublbobl )
BUBLBOBL_SPEC = GameSpec(
    id="bublbobl",
    title="Bubble Bobble (Japan, Ver 0.1)",
    zip_name="bublbobl.zip",
    rom_dir="rom/bublbobl",
    extra_entries="games/bublbobl/extra_entries.txt",
    missing_file="faltantes_bublbobl.txt",
    state_file="resume_bublbobl.bin",
    exe_name="games/bublbobl.exe",
    cfg_path="games/bublbobl/bublbobl.cfg",
    display_name="Bubble Bobble",
    set_name="bublbobl",
    year=1986,
    manufacturer="Taito",
    hardware="Triple Z80 + MC6801U4 + YM2203 + YM3526",
    directions=2,
    num_buttons=2,
    btn1_label="Bubble",
    btn2_label="Jump",
    has_difficulty=True,
    has_overclock=False,
    cpu="z80",
    bank_start=0x8000,
    bank_end=0xC000,
    bank_write_addr=0xFB40,
    bank_layout="fixed32k_banks16k",
    bank_mask=0x03,
    initial_seeds=(0x0000, 0x0008, 0x0010, 0x0018, 0x0020, 0x0028, 0x0030, 0x0038, 0x044D),
    sub_cpu="z80",
    sub_extra_entries="games/bublbobl/sub_extra_entries.txt",
    sub_missing_file="faltantes_bublbobl_sub.txt",
    sound_cpu="z80",
    sound_extra_entries="games/bublbobl/sound_extra_entries.txt",
    sound_missing_file="faltantes_bublbobl_snd.txt",
    sound_initial_seeds=(0x0000, 0x0038, 0x0066),
    mcu_cpu="m6801",
    mcu_extra_entries="games/bublbobl/mcu_extra_entries.txt",
    mcu_missing_file="faltantes_bublbobl_mcu.txt",
    mcu_rom_base=0xF000,
    region_sizes={
        "maincpu":  0x20000,  # 32 KB fixed (0x0000..0x7FFF) + 4x16 KB banks (0x10000..0x1FFFF)
        "sub":      0x08000,  # 32 KB sub Z80 ROM (a78-08.37)
        "audiocpu": 0x08000,  # 32 KB audio Z80 ROM (a78-07.46)
        "mcu":      0x01000,  # 4 KB MC6801U4 MCU ROM (a78-01.17 @ 0xF000..0xFFFF)
        "gfx1":     0x80000,  # 12x32 KB 4bpp inverted gfx (gaps at 0x30000, 0x70000)
        "proms":    0x00100,  # 256 B video timing PROM (a71-25.41)
    },
    roms={
        "maincpu": [
            RomEntry("a78-06-1.51", 0x00000, 0x08000, 0x567934B6, "b0c4d49fd551f465d148c25c3e80b278835e2f0d"),
            RomEntry("a78-05-1.52", 0x10000, 0x10000, 0x9F8EE242, "924150d4e7e087a9b2b0a294c2d0e9903a266c6c"),
        ],
        "sub": [
            RomEntry("a78-08.37",   0x00000, 0x08000, 0xAE11A07B, "af7a335c8da637103103cc274e077f123908ebb7"),
        ],
        "audiocpu": [
            RomEntry("a78-07.46",   0x00000, 0x08000, 0x4F9A26E8, "3105b34b88a7134493c2b3f584729f8b0407a011"),
        ],
        "mcu": [
            RomEntry("a78-01.17",   0x00000, 0x01000, 0xB1BFB53D, "31b8f31acd3aa394acd80db362774749842e1285"),
        ],
        "gfx1": [
            RomEntry("a78-09.12",   0x00000, 0x08000, 0x20358C22, "2297af6c53d5807bf90a8e081075b8c72a994fc5"),
            RomEntry("a78-10.13",   0x08000, 0x08000, 0x930168A9, "fd358c3c3b424bca285f67a1589eb98a345ff670"),
            RomEntry("a78-11.14",   0x10000, 0x08000, 0x9773E512, "33c1687ee575d66bf0e98add45d06da827813765"),
            RomEntry("a78-12.15",   0x18000, 0x08000, 0xD045549B, "0c12077d3ddc2ce6aa45a0224ad5540f3f218446"),
            RomEntry("a78-13.16",   0x20000, 0x08000, 0xD0AF35C5, "c5a89f4d73acc0db86654540b3abfd77b3757db5"),
            RomEntry("a78-14.17",   0x28000, 0x08000, 0x7B5369A8, "1307b26d80e6f36ebe6c442bebec41d20066eaf9"),
            RomEntry("a78-15.30",   0x40000, 0x08000, 0x6B61A413, "44eddf12fb46fceca2addbe6da929aaea7636b13"),
            RomEntry("a78-16.31",   0x48000, 0x08000, 0xB5492D97, "d5b045e3ebaa44809757a4220cefb3c6815470da"),
            RomEntry("a78-17.32",   0x50000, 0x08000, 0xD69762D5, "3326fef4e0bd86681a3047dc11886bb171ecb609"),
            RomEntry("a78-18.33",   0x58000, 0x08000, 0x9F243B68, "32dce8d311a4be003693182a999e4053baa6bb0a"),
            RomEntry("a78-19.34",   0x60000, 0x08000, 0x66E9438C, "b94e62b6fbe7f4e08086d0365afc5cff6e0ccafd"),
            RomEntry("a78-20.35",   0x68000, 0x08000, 0x9EF863AD, "29f91b5a3765e4d6e6c3382db1d8d8297b6e56c8"),
        ],
        "proms": [
            RomEntry("a71-25.41",   0x00000, 0x00100, 0x2D0F8545, "089c31e2f614145ef2743164f7b52ae35bc06808"),
        ],
    },
    c_units=[
        ("games/bublbobl/ym2203.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/bublbobl/ym3526.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/bublbobl/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/bublbobl/mcu.c",           ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/bublbobl/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/bublbobl/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/bublbobl/game_bublbobl.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/bublbobl"],
)

GAMES[BUBLBOBL_SPEC.id] = BUBLBOBL_SPEC

# Pang (World, Mitchell / Capcom 1989) — MAME ROM_START( pang )
PANG_SPEC = GameSpec(
    id="pang",
    title="Pang (World)",
    zip_name="pang.zip",
    rom_dir="rom/pang",
    extra_entries="games/pang/extra_entries.txt",
    missing_file="faltantes_pang.txt",
    state_file="resume_pang.bin",
    exe_name="games/pang.exe",
    cfg_path="games/pang/pang.cfg",
    display_name="Pang",
    set_name="pang",
    year=1989,
    manufacturer="Mitchell",
    hardware="Kabuki Z80 @ 8 MHz + YM2413 + OKI MSM6295",
    directions=4,
    num_buttons=1,
    btn1_label="Shoot",
    has_difficulty=False,
    has_overclock=False,
    cpu="z80",
    decrypt="kabuki_pang",
    bank_start=0x8000,
    bank_end=0xC000,
    bank_write_port=0x02,
    bank_layout="fixed32k_banks16k",
    bank_mask=0x0F,
    noreturn_rst=frozenset({0x0018}),
    noreturn_calls=frozenset({0x781C}),
    initial_seeds=(0x0000, 0x0038, 0x008000),
    region_sizes={
        "maincpu": 0x30000,   # 32 KB fixed (0x0000..0x7FFF) + 8x16 KB banks (0x10000..0x2FFFF)
        "chars":   0x100000,  # 32,768 8x8 4bpp tiles (gaps erased to 0xFF)
        "sprites": 0x040000,  # 2,048 16x16 4bpp sprites
        "oki":     0x020000,  # 128 KB OKI MSM6295 ADPCM ROM
    },
    roms={
        "maincpu": [
            RomEntry("pwe_06.11h", 0x00000, 0x08000, 0x68BE52CD, "67b9ac15f4cbd3959c417f979beae36ae17334c1"),
            RomEntry("pwe_07.13h", 0x10000, 0x20000, 0x4A2E70F6, "039db1b51374e5637b5c2ba8e18ccd08816613a7"),
        ],
        "chars": [
            RomEntry("pwe_02.1e", 0x000000, 0x20000, 0x3A5883F5, "a8a33071e10f5992e80afdb782c334829f9ae27f"),
            RomEntry("pw_03.2e",  0x020000, 0x20000, 0x79A8ED08, "c1e43889e29b80c7fe2c09b11eecde24450a1ff5"),
            RomEntry("pwe_04.1g", 0x080000, 0x20000, 0x166A16AE, "7f907c78b7ac8c99e3d79761a6ae689c77e3a1f5"),
            RomEntry("pw_05.2g",  0x0A0000, 0x20000, 0x2FB3DB6C, "328814d28569fec763975a8ae4c2767517a680af"),
        ],
        "sprites": [
            RomEntry("pw_10.2k",  0x000000, 0x20000, 0xFDBA4F6E, "9a2412a97682bbd25b8942520a0c02616bd59353"),
            RomEntry("pw_9.1k",   0x020000, 0x20000, 0x39F47A63, "05675ad45909a7d723acaf4d53b4e588d4e048b9"),
        ],
        "oki": [
            RomEntry("pw_01.1d",  0x00000,  0x20000, 0xC52E5B8E, "933b954bfdd2d67e28b032ffabde192531249c1f"),
        ],
    },
    c_units=[
        ("games/pang/okim6295.c",    ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/pang/ym2413.c",      ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/pang/eeprom93c46.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/pang/audio.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/pang/video.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/pang/hw.c",          ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/pang/game_pang.c",   ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/pang"],
)

GAMES[PANG_SPEC.id] = PANG_SPEC

# Frogger (Konami 1981) — MAME ROM_START( frogger )
FROGGER_SPEC = GameSpec(
    id="frogger",
    title="Frogger",
    zip_name="frogger.zip",
    rom_dir="rom/frogger",
    extra_entries="games/frogger/extra_entries.txt",
    missing_file="faltantes_frogger.txt",
    state_file="resume_frogger.bin",
    exe_name="games/frogger.exe",
    cfg_path="games/frogger/frogger.cfg",
    display_name="Frogger",
    set_name="frogger",
    year=1981,
    manufacturer="Konami",
    hardware="Dual Z80 + AY-3-8910A",
    directions=4,
    num_buttons=0,
    has_difficulty=False,
    has_overclock=False,
    cpu="z80",
    decrypt="frogger_sound",
    noreturn_rst=frozenset(),
    initial_seeds=(0x0000, 0x0066),
    sound_cpu="z80",
    sound_extra_entries="games/frogger/sound_extra_entries.txt",
    sound_missing_file="faltantes_frogger_snd.txt",
    sound_noreturn_rst=frozenset(),
    sound_initial_seeds=(0x0000, 0x0038),
    region_sizes={
        "maincpu":  0x3000,  # 12 KB unencrypted Z80 program ROM
        "audiocpu": 0x1800,  # 6 KB Z80 sound ROM (frogger.608 has D0<->D1 swapped)
        "gfx1":     0x1000,  # 4 KB 2bpp chars + sprites (frogger.606 has D0<->D1 swapped)
        "proms":    0x0020,  # 32 B color PROM
    },
    roms={
        "maincpu": [
            RomEntry("frogger.26",  0x0000, 0x1000, 0x597696D6, "e7e021776cad00f095a1ebbef407b7c0a8f5d835"),
            RomEntry("frogger.27",  0x1000, 0x1000, 0xB6E6FCC3, "5e8692f2b0c7f4b3642b3ee6670e1c3b20029cdc"),
            RomEntry("frsm3.7",     0x2000, 0x1000, 0xACA22AE0, "5a99060ea2506a3ac7d61ca5876ce5cb3e493565"),
        ],
        "audiocpu": [
            RomEntry("frogger.608", 0x0000, 0x0800, 0xE8AB0256, "f090afcfacf5f13cdfa0dfda8e3feb868c6ce8bc"),
            RomEntry("frogger.609", 0x0800, 0x0800, 0x7380A48F, "75582a94b696062cbdb66a4c5cf0bc0bb94f81ee"),
            RomEntry("frogger.610", 0x1000, 0x0800, 0x31D7EB27, "2e1d34ae4da385fd7cac94707d25eeddf4604e1a"),
        ],
        "gfx1": [
            RomEntry("frogger.607", 0x0000, 0x0800, 0x05F7D883, "78831fd287da18928651a8adb7e578d291493eff"),
            RomEntry("frogger.606", 0x0800, 0x0800, 0xF524EE30, "dd768967add61467baa08d5929001f157d6cd911"),
        ],
        "proms": [
            RomEntry("pr-91.6l",    0x0000, 0x0020, 0x413703BF, "66648b2b28d3dcbda5bdb2605d1977428939dd3c"),
        ],
    },
    c_units=[
        ("games/frogger/ay8910.c",       ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/frogger/audio.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/frogger/video.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/frogger/hw.c",           ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/frogger/game_frogger.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/frogger"],
)

GAMES[FROGGER_SPEC.id] = FROGGER_SPEC

# Scramble (Konami 1981) — MAME ROM_START( scramble )
SCRAMBLE_SPEC = GameSpec(
    id="scramble",
    title="Scramble",
    zip_name="scramble.zip",
    rom_dir="rom/scramble",
    extra_entries="games/scramble/extra_entries.txt",
    missing_file="faltantes_scramble.txt",
    state_file="resume_scramble.bin",
    exe_name="games/scramble.exe",
    cfg_path="games/scramble/scramble.cfg",
    display_name="Scramble",
    set_name="scramble",
    year=1981,
    manufacturer="Konami",
    hardware="Dual Z80 + 2x AY-3-8910A",
    directions=8,
    num_buttons=2,
    btn1_label="Fire",
    btn2_label="Bomb",
    has_difficulty=False,
    has_overclock=False,
    cpu="z80",
    noreturn_rst=frozenset({0x0028}),
    initial_seeds=(0x0000, 0x0066),
    sound_cpu="z80",
    sound_extra_entries="games/scramble/sound_extra_entries.txt",
    sound_missing_file="faltantes_scramble_snd.txt",
    sound_noreturn_rst=frozenset(),
    sound_initial_seeds=(0x0000, 0x0038),
    region_sizes={
        "maincpu":  0x4000,  # 16 KB unencrypted Z80 program ROM
        "audiocpu": 0x1800,  # 6 KB unencrypted Z80 sound ROM
        "gfx1":     0x1000,  # 4 KB 2bpp chars + sprites
        "proms":    0x0020,  # 32 B color PROM
    },
    roms={
        "maincpu": [
            RomEntry("s1.2d", 0x0000, 0x0800, 0xEA35CCAA, "1dcb375987fe21e0483c27d485c405de53848d61"),
            RomEntry("s2.2e", 0x0800, 0x0800, 0xE7BBA1B3, "240877576045fddcc9ff01d97dc78139454ac4f1"),
            RomEntry("s3.2f", 0x1000, 0x0800, 0x12D7FC3E, "a84d191c7be8700f630a83ddad798be9e83b5d55"),
            RomEntry("s4.2h", 0x1800, 0x0800, 0xB59360EB, "5d155808c19dcf2e14aa8e29c0ee41a6d3d3c43a"),
            RomEntry("s5.2j", 0x2000, 0x0800, 0x4919A91C, "9cb5861c61e4783e5fbaa3869d51195f127b1129"),
            RomEntry("s6.2l", 0x2800, 0x0800, 0x26A4547B, "67c0fa81729370631647b5d78bb5a61433facd7f"),
            RomEntry("s7.2m", 0x3000, 0x0800, 0x0BB49470, "05a6fe3010c2136284ca76352dac147797c79778"),
            RomEntry("s8.2p", 0x3800, 0x0800, 0x6A5740E5, "e3b09141cee26857d626412e9d1a0e759469b97a"),
        ],
        "audiocpu": [
            RomEntry("ot1.5c", 0x0000, 0x0800, 0xBCD297F0, "8ed78487d76fd0a917ab7b258937a46e2cd9800c"),
            RomEntry("ot2.5d", 0x0800, 0x0800, 0xDE7912DA, "8558b4eff5d7e63029b325edef9914feda5834c3"),
            RomEntry("ot3.5e", 0x1000, 0x0800, 0xBA2FA933, "1f976d8595706730e29f93027e7ab4620075c078"),
        ],
        "gfx1": [
            RomEntry("c2.5f", 0x0000, 0x0800, 0x4708845B, "a8b1ad19a95a9d35050a2ab7194cc96fc5afcdc9"),
            RomEntry("c1.5h", 0x0800, 0x0800, 0x11FD2887, "69844e48bb4d372cac7ae83c953df573c7ecbb7f"),
        ],
        "proms": [
            RomEntry("c01s.6e", 0x0000, 0x0020, 0x4E3CAEAB, "a25083c3e36d28afdefe4af6e6d4f3155e303625"),
        ],
    },
    c_units=[
        ("games/scramble/ay8910.c",        ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/scramble/audio.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/scramble/video.c",         ["-std=c11", "-O3", "-Wall", "-Wextra"]),
        ("games/scramble/hw.c",            ["-std=c11", "-O2", "-Wall", "-Wextra"]),
        ("games/scramble/game_scramble.c", ["-std=c11", "-O2", "-Wall", "-Wextra"]),
    ],
    include_dirs=["common", "games/scramble"],
)

GAMES[SCRAMBLE_SPEC.id] = SCRAMBLE_SPEC

GAME_ORDER: List[GameSpec] = [DKONG_SPEC, CKONG_SPEC, CKONGPT2_SPEC, DKONGJR_SPEC, PENGO_SPEC, GNG_SPEC, HUNCHBAK_SPEC, XSLEENA_SPEC, GBERET_SPEC, COMMANDO_SPEC, PSYCHIC5_SPEC, KUNGFUM_SPEC, BLKTIGER_SPEC, TROJAN_SPEC, DDRAGON_SPEC, DDRAGON2_SPEC, BAGMAN_SPEC, DORUNRUN_SPEC, IRONHORS_SPEC, MARIO_SPEC, MIKIE_SPEC, MYHERO_SPEC, RALLYX_SPEC, PHOENIX_SPEC, SHOOTOUT_SPEC, CONTRA_SPEC, SUPRMRIO_SPEC, WBOY_SPEC, SPLATTER_SPEC, PITFALLU_SPEC, CCLIMBER_SPEC, CHPLFTB_SPEC, BOMBJACK_SPEC, ATETRIS_SPEC, CRIMFGHT_SPEC, PACMAN_SPEC, HUNCHBKS_SPEC, RENEGADE_SPEC, GALAXIAN_SPEC, MOONCRST_SPEC, SIDEARMS_SPEC, SHAOLINS_SPEC, PANIC_SPEC, RYGAR_SPEC, GUNSMOKE_SPEC, LDRUN_SPEC, POPEYE_SPEC, VIGILANT_SPEC, AMIDAR_SPEC, BUBLBOBL_SPEC, PANG_SPEC, FROGGER_SPEC, SCRAMBLE_SPEC]


def get_game_spec(game_id: str) -> GameSpec:
    spec = GAMES.get(game_id.lower())
    if spec is None:
        valid = ", ".join(GAMES.keys())
        raise KeyError(f"Unknown game '{game_id}'. Valid games: {valid}")
    return spec
