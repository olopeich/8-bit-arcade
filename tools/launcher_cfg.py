"""Configuration and input-binding helpers shared by launcher.py.

Token formats match common/config.c verbatim so launcher-written .cfg files
are parsed identically by every recompiled game executable.
"""

from __future__ import annotations

from dataclasses import dataclass, field
from pathlib import Path
import shutil
from typing import Dict, List, Tuple

from tools.games import GameSpec

# Binding kinds (match BindKind in common/config.h)
BIND_NONE = 0
BIND_KEY = 1
BIND_XPAD = 2
BIND_JOY = 3

MAX_BINDS = 2

# XInput abstract codes (match common/config.h)
XPAD_UP = 0x0001
XPAD_DOWN = 0x0002
XPAD_LEFT = 0x0004
XPAD_RIGHT = 0x0008
XPAD_START = 0x0010
XPAD_BACK = 0x0020
XPAD_LS = 0x0040
XPAD_RS = 0x0080
XPAD_LB = 0x0100
XPAD_RB = 0x0200
XPAD_A = 0x1000
XPAD_B = 0x2000
XPAD_X = 0x4000
XPAD_Y = 0x8000
XPAD_RS_UP = 0x00010000
XPAD_RS_DOWN = 0x00020000
XPAD_RS_LEFT = 0x00040000
XPAD_RS_RIGHT = 0x00080000

# WinMM joystick directional bits (match common/config.h)
JOY_DIR_UP = 1 << 16
JOY_DIR_DOWN = 1 << 17
JOY_DIR_LEFT = 1 << 18
JOY_DIR_RIGHT = 1 << 19

# Virtual-Key constants
VK_BACK = 0x08
VK_TAB = 0x09
VK_RETURN = 0x0D
VK_SHIFT = 0x10
VK_CONTROL = 0x11
VK_MENU = 0x12
VK_ESCAPE = 0x1B
VK_SPACE = 0x20
VK_PRIOR = 0x21
VK_NEXT = 0x22
VK_END = 0x23
VK_HOME = 0x24
VK_LEFT = 0x25
VK_UP = 0x26
VK_RIGHT = 0x27
VK_DOWN = 0x28
VK_INSERT = 0x2D
VK_DELETE = 0x2E
VK_NUMPAD0 = 0x60
VK_NUMPAD9 = 0x69
VK_F1 = 0x70
VK_F12 = 0x7B

# Non-rebindable game hotkeys (match dkong_is_reserved_vk in common/config.c)
RESERVED_GAME_VKS = frozenset({
    VK_ESCAPE,
    ord("P"),
    ord("M"),
    0x71,  # F2
    0x74,  # F5
    0x75,  # F6
    0x78,  # F9
    0x7A,  # F11
    0x7B,  # F12
})
RESERVED_QUIT_VKS = RESERVED_GAME_VKS - {VK_ESCAPE}

RESERVED_HOTKEY_INFO: Tuple[Tuple[int, str, str], ...] = (
    (ord("P"), "P", "Pause / Resume"),
    (ord("M"), "M", "Mute / Unmute Audio"),
    (0x71, "F2", "Hard Reset"),
    (0x74, "F5", "Quicksave"),
    (0x75, "F6", "Cycle CRT Filter"),
    (0x78, "F9", "Quickload"),
    (0x7A, "F11", "Toggle Fullscreen"),
    (0x7B, "F12", "Screenshot (PPM)"),
    (VK_ESCAPE, "Esc", "Quit (only assignable to Quit to Launcher)"),
)

_RESERVED_REASON_MAP: Dict[int, str] = {vk: meaning for vk, _, meaning in RESERVED_HOTKEY_INFO}


def reserved_hotkey_reason(vk: int, allow_escape: bool = False) -> str | None:
    """Return the meaning string if `vk` is a reserved game hotkey, else None."""
    if allow_escape and vk == VK_ESCAPE:
        return None
    return _RESERVED_REASON_MAP.get(vk)

COINAGE_NAMES: Tuple[str, ...] = (
    "1C_1C", "2C_1C", "3C_1C", "4C_1C",
    "5C_1C", "1C_2C", "1C_3C", "1C_4C",
)

DIFFICULTY_NAMES: Tuple[str, ...] = ("easy", "normal", "hard", "very_hard")
DIFFICULTY_LABELS: Tuple[str, ...] = ("Easy", "Normal", "Hard", "Very Hard")
LIVES_VALUES: Tuple[int, ...] = (3, 4, 5, 6)
BONUS_VALUES: Tuple[int, ...] = (7000, 10000, 15000, 20000)
CRT_LABELS: Dict[int, str] = {0: "Off", 1: "Curved", 2: "Flat"}
VSYNC_LABELS: Dict[int, str] = {0: "Off", 1: "60 Hz Sync", 2: "Native Aligned"}
OVERCLOCK_VALUES: Tuple[int, ...] = (1, 2, 3, 4)

# Action keys in common/config.c order
ALL_GAME_ACTION_KEYS: Tuple[str, ...] = (
    "ctrl_right",
    "ctrl_left",
    "ctrl_up",
    "ctrl_down",
    "ctrl_jump",
    "ctrl_coin",
    "ctrl_start1",
    "ctrl_start2",
    "ctrl_button2",
    "ctrl_button3",
    "ctrl_r_up",
    "ctrl_r_down",
    "ctrl_r_left",
    "ctrl_r_right",
    "ctrl_quit",
)

_ACTION_COMMENTS: Dict[str, str] = {
    "ctrl_right": "Move right",
    "ctrl_left": "Move left",
    "ctrl_up": "Move up",
    "ctrl_down": "Move down",
    "ctrl_jump": "Jump / action",
    "ctrl_coin": "Insert coin",
    "ctrl_start1": "Start 1-player game",
    "ctrl_start2": "Start 2-player game",
    "ctrl_button2": "Secondary action (button 2)",
    "ctrl_button3": "Tertiary action (button 3)",
    "ctrl_r_up": "Right stick up (twin-stick)",
    "ctrl_r_down": "Right stick down (twin-stick)",
    "ctrl_r_left": "Right stick left (twin-stick)",
    "ctrl_r_right": "Right stick right (twin-stick)",
    "ctrl_quit": "Quit game / return to launcher",
}

# Named keyboard tokens (matches k_named_keys in common/config.c)
_NAMED_KEYS: Tuple[Tuple[str, int], ...] = (
    ("KEY_UP", VK_UP),
    ("KEY_DOWN", VK_DOWN),
    ("KEY_LEFT", VK_LEFT),
    ("KEY_RIGHT", VK_RIGHT),
    ("KEY_SPACE", VK_SPACE),
    ("KEY_ENTER", VK_RETURN),
    ("KEY_SHIFT", VK_SHIFT),
    ("KEY_CTRL", VK_CONTROL),
    ("KEY_ALT", VK_MENU),
    ("KEY_TAB", VK_TAB),
    ("KEY_BACKSPACE", VK_BACK),
    ("KEY_INSERT", VK_INSERT),
    ("KEY_DELETE", VK_DELETE),
    ("KEY_HOME", VK_HOME),
    ("KEY_END", VK_END),
    ("KEY_PGUP", VK_PRIOR),
    ("KEY_PGDN", VK_NEXT),
    ("KEY_ESC", VK_ESCAPE),
)

_KEY_TO_TOKEN: Dict[int, str] = {code: name for name, code in _NAMED_KEYS}
_TOKEN_TO_KEY: Dict[str, int] = {name: code for name, code in _NAMED_KEYS}
# Accepted aliases matching common/config.c
_TOKEN_TO_KEY["KEY_RETURN"] = VK_RETURN
_TOKEN_TO_KEY["KEY_CONTROL"] = VK_CONTROL
_TOKEN_TO_KEY["KEY_ESCAPE"] = VK_ESCAPE

_NAMED_XPAD: Tuple[Tuple[str, int], ...] = (
    ("PAD_UP", XPAD_UP),
    ("PAD_DOWN", XPAD_DOWN),
    ("PAD_LEFT", XPAD_LEFT),
    ("PAD_RIGHT", XPAD_RIGHT),
    ("PAD_A", XPAD_A),
    ("PAD_B", XPAD_B),
    ("PAD_X", XPAD_X),
    ("PAD_Y", XPAD_Y),
    ("PAD_LB", XPAD_LB),
    ("PAD_RB", XPAD_RB),
    ("PAD_BACK", XPAD_BACK),
    ("PAD_START", XPAD_START),
    ("PAD_LS", XPAD_LS),
    ("PAD_RS", XPAD_RS),
    ("PAD_RS_UP", XPAD_RS_UP),
    ("PAD_RS_DOWN", XPAD_RS_DOWN),
    ("PAD_RS_LEFT", XPAD_RS_LEFT),
    ("PAD_RS_RIGHT", XPAD_RS_RIGHT),
)

_XPAD_TO_TOKEN: Dict[int, str] = {code: name for name, code in _NAMED_XPAD}
_TOKEN_TO_XPAD: Dict[str, int] = {name: code for name, code in _NAMED_XPAD}

_DISPLAY_NAMES: Dict[str, str] = {
    "KEY_UP": "Up",
    "KEY_DOWN": "Down",
    "KEY_LEFT": "Left",
    "KEY_RIGHT": "Right",
    "KEY_SPACE": "Space",
    "KEY_ENTER": "Enter",
    "KEY_SHIFT": "Shift",
    "KEY_CTRL": "Ctrl",
    "KEY_ALT": "Alt",
    "KEY_TAB": "Tab",
    "KEY_BACKSPACE": "Bksp",
    "KEY_INSERT": "Ins",
    "KEY_DELETE": "Del",
    "KEY_HOME": "Home",
    "KEY_END": "End",
    "KEY_PGUP": "PgUp",
    "KEY_PGDN": "PgDn",
    "KEY_ESC": "Esc",
    "PAD_UP": "Pad Up",
    "PAD_DOWN": "Pad Down",
    "PAD_LEFT": "Pad Left",
    "PAD_RIGHT": "Pad Right",
    "PAD_A": "Pad A",
    "PAD_B": "Pad B",
    "PAD_X": "Pad X",
    "PAD_Y": "Pad Y",
    "PAD_LB": "Pad LB",
    "PAD_RB": "Pad RB",
    "PAD_BACK": "Pad Back",
    "PAD_START": "Pad Start",
    "PAD_LS": "Pad LS",
    "PAD_RS": "Pad RS",
    "PAD_RS_UP": "Pad R-Up",
    "PAD_RS_DOWN": "Pad R-Down",
    "PAD_RS_LEFT": "Pad R-Left",
    "PAD_RS_RIGHT": "Pad R-Right",
    "JOY_UP": "Joy Up",
    "JOY_DOWN": "Joy Down",
    "JOY_LEFT": "Joy Left",
    "JOY_RIGHT": "Joy Right",
}


@dataclass(frozen=True)
class Binding:
    kind: int = BIND_NONE
    code: int = 0

    def is_none(self) -> bool:
        return self.kind == BIND_NONE or self.code == 0

    def to_token(self) -> str:
        return bind_to_token(self)

    def to_display(self) -> str:
        return bind_to_display(self)


def bind_to_token(b: Binding) -> str:
    if b.kind == BIND_NONE or b.code == 0:
        return "NONE"
    if b.kind == BIND_KEY:
        vk = b.code & 0xFF
        if ord("A") <= vk <= ord("Z"):
            return f"KEY_{chr(vk)}"
        if ord("0") <= vk <= ord("9"):
            return f"KEY_{chr(vk)}"
        if VK_F1 <= vk <= VK_F12:
            return f"KEY_F{vk - VK_F1 + 1}"
        if VK_NUMPAD0 <= vk <= VK_NUMPAD9:
            return f"KEY_NUM{vk - VK_NUMPAD0}"
        if vk in _KEY_TO_TOKEN:
            return _KEY_TO_TOKEN[vk]
        return f"KEY_VK_{vk:02X}"
    if b.kind == BIND_XPAD:
        return _XPAD_TO_TOKEN.get(b.code, f"PAD_0x{b.code:04X}")
    if b.kind == BIND_JOY:
        if b.code == JOY_DIR_UP:
            return "JOY_UP"
        if b.code == JOY_DIR_DOWN:
            return "JOY_DOWN"
        if b.code == JOY_DIR_LEFT:
            return "JOY_LEFT"
        if b.code == JOY_DIR_RIGHT:
            return "JOY_RIGHT"
        for bit in range(16):
            if b.code == (1 << bit):
                return f"JOY_BTN{bit + 1}"
        return f"JOY_0x{b.code:08X}"
    return "NONE"


def bind_to_display(b: Binding) -> str:
    tok = bind_to_token(b)
    if tok == "NONE":
        return "—"
    if tok in _DISPLAY_NAMES:
        return _DISPLAY_NAMES[tok]
    if tok.startswith("KEY_NUM"):
        return f"Num {tok[7:]}"
    if tok.startswith("KEY_VK_"):
        return f"VK {tok[7:]}"
    if tok.startswith("KEY_"):
        return tok[4:]
    if tok.startswith("JOY_BTN"):
        return f"Joy {tok[7:]}"
    return tok


def token_to_bind(raw: str) -> Binding | None:
    s = raw.strip().upper()
    if not s or s == "NONE":
        return Binding(BIND_NONE, 0)
    if s in _TOKEN_TO_KEY:
        return Binding(BIND_KEY, _TOKEN_TO_KEY[s])
    if s in _TOKEN_TO_XPAD:
        return Binding(BIND_XPAD, _TOKEN_TO_XPAD[s])
    if len(s) == 5 and s.startswith("KEY_"):
        c = s[4]
        if ("A" <= c <= "Z") or ("0" <= c <= "9"):
            return Binding(BIND_KEY, ord(c))
    if s.startswith("KEY_F") and s[5:].isdigit():
        n = int(s[5:])
        if 1 <= n <= 12:
            return Binding(BIND_KEY, VK_F1 + n - 1)
    if len(s) == 8 and s.startswith("KEY_NUM") and s[7].isdigit():
        return Binding(BIND_KEY, VK_NUMPAD0 + int(s[7]))
    if len(s) == 9 and s.startswith("KEY_VK_"):
        try:
            vk = int(s[7:], 16)
            if 0 < vk < 256:
                return Binding(BIND_KEY, vk)
        except ValueError:
            return None
    if s == "JOY_UP":
        return Binding(BIND_JOY, JOY_DIR_UP)
    if s == "JOY_DOWN":
        return Binding(BIND_JOY, JOY_DIR_DOWN)
    if s == "JOY_LEFT":
        return Binding(BIND_JOY, JOY_DIR_LEFT)
    if s == "JOY_RIGHT":
        return Binding(BIND_JOY, JOY_DIR_RIGHT)
    if s.startswith("JOY_BTN") and s[7:].isdigit():
        n = int(s[7:])
        if 1 <= n <= 16:
            return Binding(BIND_JOY, 1 << (n - 1))
    return None


def default_game_actions(spec: GameSpec | None = None) -> Dict[str, List[Binding]]:
    """Return default gameplay bindings matching dkong_config_defaults()."""
    if spec is not None and spec.twin_stick:
        return {
            "ctrl_right": [Binding(BIND_KEY, ord("D")), Binding(BIND_XPAD, XPAD_RIGHT)],
            "ctrl_left": [Binding(BIND_KEY, ord("A")), Binding(BIND_XPAD, XPAD_LEFT)],
            "ctrl_up": [Binding(BIND_KEY, ord("W")), Binding(BIND_XPAD, XPAD_UP)],
            "ctrl_down": [Binding(BIND_KEY, ord("S")), Binding(BIND_XPAD, XPAD_DOWN)],
            "ctrl_jump": [Binding(BIND_KEY, VK_SPACE), Binding(BIND_XPAD, XPAD_A)],
            "ctrl_coin": [Binding(BIND_KEY, ord("5")), Binding(BIND_XPAD, XPAD_BACK)],
            "ctrl_start1": [Binding(BIND_KEY, ord("1")), Binding(BIND_XPAD, XPAD_START)],
            "ctrl_start2": [Binding(BIND_KEY, ord("2"))],
            "ctrl_button2": [Binding(BIND_KEY, ord("X")), Binding(BIND_XPAD, XPAD_B)],
            "ctrl_button3": [Binding(BIND_KEY, ord("C")), Binding(BIND_XPAD, XPAD_X)],
            "ctrl_r_up": [Binding(BIND_KEY, VK_UP), Binding(BIND_XPAD, XPAD_RS_UP)],
            "ctrl_r_down": [Binding(BIND_KEY, VK_DOWN), Binding(BIND_XPAD, XPAD_RS_DOWN)],
            "ctrl_r_left": [Binding(BIND_KEY, VK_LEFT), Binding(BIND_XPAD, XPAD_RS_LEFT)],
            "ctrl_r_right": [Binding(BIND_KEY, VK_RIGHT), Binding(BIND_XPAD, XPAD_RS_RIGHT)],
            "ctrl_quit": [Binding(BIND_KEY, VK_ESCAPE)],
        }
    return {
        "ctrl_right": [Binding(BIND_KEY, VK_RIGHT), Binding(BIND_XPAD, XPAD_RIGHT)],
        "ctrl_left": [Binding(BIND_KEY, VK_LEFT), Binding(BIND_XPAD, XPAD_LEFT)],
        "ctrl_up": [Binding(BIND_KEY, VK_UP), Binding(BIND_XPAD, XPAD_UP)],
        "ctrl_down": [Binding(BIND_KEY, VK_DOWN), Binding(BIND_XPAD, XPAD_DOWN)],
        "ctrl_jump": [Binding(BIND_KEY, VK_SPACE), Binding(BIND_XPAD, XPAD_A)],
        "ctrl_coin": [Binding(BIND_KEY, ord("5")), Binding(BIND_XPAD, XPAD_BACK)],
        "ctrl_start1": [Binding(BIND_KEY, ord("1")), Binding(BIND_XPAD, XPAD_START)],
        "ctrl_start2": [Binding(BIND_KEY, ord("2"))],
        "ctrl_button2": [Binding(BIND_KEY, ord("X")), Binding(BIND_XPAD, XPAD_B)],
        "ctrl_button3": [Binding(BIND_KEY, ord("C")), Binding(BIND_XPAD, XPAD_X)],
        "ctrl_r_up": [Binding(BIND_KEY, VK_UP), Binding(BIND_XPAD, XPAD_RS_UP)],
        "ctrl_r_down": [Binding(BIND_KEY, VK_DOWN), Binding(BIND_XPAD, XPAD_RS_DOWN)],
        "ctrl_r_left": [Binding(BIND_KEY, VK_LEFT), Binding(BIND_XPAD, XPAD_RS_LEFT)],
        "ctrl_r_right": [Binding(BIND_KEY, VK_RIGHT), Binding(BIND_XPAD, XPAD_RS_RIGHT)],
        "ctrl_quit": [Binding(BIND_KEY, VK_ESCAPE)],
    }


def game_actions_for_spec(spec: GameSpec) -> List[Tuple[str, str]]:
    """Return ordered (cfg_key, ui_label) tuples for controls used by `spec`."""
    if spec.twin_stick:
        out: List[Tuple[str, str]] = [
            ("ctrl_up", "Left Stick Up"),
            ("ctrl_down", "Left Stick Down"),
            ("ctrl_left", "Left Stick Left"),
            ("ctrl_right", "Left Stick Right"),
            ("ctrl_r_up", "Right Stick Up"),
            ("ctrl_r_down", "Right Stick Down"),
            ("ctrl_r_left", "Right Stick Left"),
            ("ctrl_r_right", "Right Stick Right"),
        ]
        if spec.num_buttons >= 1:
            out.append(("ctrl_jump", spec.btn1_label or "Button 1"))
        if spec.num_buttons >= 2:
            out.append(("ctrl_button2", spec.btn2_label or "Button 2"))
        if spec.num_buttons >= 3:
            out.append(("ctrl_button3", spec.btn3_label or "Button 3"))
        out.extend([
            ("ctrl_coin", "Insert Coin"),
            ("ctrl_start1", "Start 1P"),
            ("ctrl_start2", "Start 2P"),
            ("ctrl_quit", "Quit to Launcher"),
        ])
        return out
    out = []
    if spec.directions >= 4:
        out.extend([
            ("ctrl_up", "Move Up"),
            ("ctrl_down", "Move Down"),
        ])
    out.extend([
        ("ctrl_left", "Move Left"),
        ("ctrl_right", "Move Right"),
    ])
    if spec.num_buttons >= 1:
        out.append(("ctrl_jump", spec.btn1_label or "Button 1"))
    if spec.num_buttons >= 2:
        out.append(("ctrl_button2", spec.btn2_label or "Button 2"))
    if spec.num_buttons >= 3:
        out.append(("ctrl_button3", spec.btn3_label or "Button 3"))
    out.extend([
        ("ctrl_coin", "Insert Coin"),
        ("ctrl_start1", "Start 1P"),
        ("ctrl_start2", "Start 2P"),
        ("ctrl_quit", "Quit to Launcher"),
    ])
    return out


def format_binds_summary(binds: List[Binding]) -> str:
    active = [b for b in binds if not b.is_none()]
    if not active:
        return "None"
    return " / ".join(b.to_display() for b in active)


@dataclass
class GameConfig:
    lives: int = 3
    bonus: int = 7000
    coinage: int = 0
    cabinet: int = 1
    difficulty: int = 1
    fullscreen: int = 1
    crt: int = 1
    vsync: int = 1
    low_latency: int = 1
    scale: int = 3
    audio: int = 1
    overclock: int = 1
    actions: Dict[str, List[Binding]] = field(default_factory=default_game_actions)


def _parse_bool(val: str) -> int | None:
    v = val.strip().lower()
    if v in ("1", "true", "on", "yes", "si"):
        return 1
    if v in ("0", "false", "off", "no"):
        return 0
    return None


def _parse_bind_list(val: str, reserved_vks: frozenset[int] = RESERVED_GAME_VKS) -> List[Binding]:
    result: List[Binding] = []
    for part in val.split(","):
        if len(result) >= MAX_BINDS:
            break
        b = token_to_bind(part)
        if b is None or b.is_none():
            continue
        if reserved_vks and b.kind == BIND_KEY and b.code in reserved_vks:
            continue
        result.append(b)
    return result


def _strip_comment(line: str) -> str:
    for ch in ("#", ";"):
        idx = line.find(ch)
        if idx >= 0:
            line = line[:idx]
    return line.strip()


def load_game_config(spec: GameSpec) -> GameConfig:
    """Load per-game .cfg from games/<id>/<id>.cfg (migrating legacy cfg/<id>.cfg if needed)."""
    cfg = GameConfig(actions=default_game_actions(spec))
    primary = Path(spec.effective_cfg_path)
    legacy = Path("cfg") / f"{spec.id}.cfg"

    if not primary.exists() and legacy.exists():
        primary.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(legacy, primary)

    src = primary if primary.exists() else None
    if src is None:
        return cfg

    try:
        text = src.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return cfg

    for raw_line in text.splitlines():
        line = _strip_comment(raw_line)
        if not line or "=" not in line:
            continue
        key, val = line.split("=", 1)
        k = key.strip().lower()
        v = val.strip()

        if k == "lives" and v.isdigit() and 3 <= int(v) <= 6:
            cfg.lives = int(v)
        elif k == "bonus" and v.isdigit() and int(v) in BONUS_VALUES:
            cfg.bonus = int(v)
        elif k == "coinage":
            vu = v.upper()
            if vu in COINAGE_NAMES:
                cfg.coinage = COINAGE_NAMES.index(vu)
        elif k == "cabinet":
            vl = v.lower()
            if vl == "upright":
                cfg.cabinet = 1
            elif vl == "cocktail":
                cfg.cabinet = 0
        elif k == "difficulty":
            vl = v.lower()
            if vl in ("easy", "0"):
                cfg.difficulty = 0
            elif vl in ("normal", "1"):
                cfg.difficulty = 1
            elif vl in ("hard", "difficult", "2"):
                cfg.difficulty = 2
            elif vl in ("very_hard", "very_difficult", "3"):
                cfg.difficulty = 3
        elif k == "fullscreen":
            b = _parse_bool(v)
            if b is not None:
                cfg.fullscreen = b
        elif k == "crt":
            vl = v.lower()
            if vl in ("0", "off", "none"):
                cfg.crt = 0
            elif vl in ("1", "crt", "curved", "curvo"):
                cfg.crt = 1
            elif vl in ("2", "flat", "plano"):
                cfg.crt = 2
        elif k == "vsync":
            vl = v.lower()
            if vl in ("0", "off", "false", "no"):
                cfg.vsync = 0
            elif vl in ("1", "on", "true", "yes", "60", "sync"):
                cfg.vsync = 1
            elif vl in ("2", "native", "align"):
                cfg.vsync = 2
        elif k == "low_latency":
            b = _parse_bool(v)
            if b is not None:
                cfg.low_latency = b
        elif k == "scale" and v.isdigit() and 1 <= int(v) <= 6:
            cfg.scale = int(v)
        elif k == "audio" and v in ("0", "1"):
            cfg.audio = int(v)
        elif k == "overclock" and v.isdigit() and 1 <= int(v) <= 4:
            cfg.overclock = int(v)
        elif k in ALL_GAME_ACTION_KEYS:
            res = RESERVED_QUIT_VKS if k == "ctrl_quit" else RESERVED_GAME_VKS
            parsed = _parse_bind_list(v, reserved_vks=res)
            if parsed:
                cfg.actions[k] = parsed

    return cfg


def save_game_config(spec: GameSpec, cfg: GameConfig, path: Path | None = None) -> Path:
    """Write per-game .cfg compatible with common/config.c."""
    dst = path if path is not None else Path(spec.effective_cfg_path)
    dst.parent.mkdir(parents=True, exist_ok=True)

    coin_str = COINAGE_NAMES[cfg.coinage] if 0 <= cfg.coinage < len(COINAGE_NAMES) else "1C_1C"
    diff_str = DIFFICULTY_NAMES[cfg.difficulty] if 0 <= cfg.difficulty < len(DIFFICULTY_NAMES) else "normal"
    lines: List[str] = [
        "# ===================================================================",
        f"# {spec.title} Configuration",
    ]
    if not spec.has_difficulty:
        lines.extend([
            "# Note: Original hardware has NO difficulty DIP switch;",
            "# difficulty scales automatically with each stage loop.",
        ])
    lines.extend([
        "# Managed by launcher.py (or edit manually)",
        "# ===================================================================",
        "",
        "# --- DIP Switches ---",
        "# Starting lives. Valid values: 3, 4, 5, 6",
        f"lives = {cfg.lives}",
        "",
        "# Extra life score threshold (bonus). Valid values: 7000, 10000, 15000, 20000",
        f"bonus = {cfg.bonus}",
        "",
        "# Coins/credits ratio. Valid values:",
        "#   1C_1C, 2C_1C, 3C_1C, 4C_1C, 5C_1C, 1C_2C, 1C_3C, 1C_4C",
        f"coinage = {coin_str}",
        "",
        "# Cabinet type. Valid values: upright, cocktail",
        f"cabinet = {'upright' if cfg.cabinet else 'cocktail'}",
        "",
    ])
    if spec.has_difficulty:
        lines.extend([
            "# Game difficulty. Valid values: easy, normal, hard, very_hard",
            f"difficulty = {diff_str}",
            "",
        ])

    lines.extend([
        "# --- Video & Audio ---",
        "# Start in fullscreen mode. Valid values: 1 (fullscreen), 0 (windowed)",
        f"fullscreen = {1 if cfg.fullscreen else 0}",
        "",
        "# MAME-style CRT filter: 1 = curved, 2 = flat, 0 = off",
        f"crt = {cfg.crt if cfg.crt in (0, 1, 2) else 1}",
        "",
        "# Vertical Sync: 1 = 60 Hz sync, 2 = native aligned, 0 = off",
        f"vsync = {cfg.vsync if cfg.vsync in (0, 1, 2) else 1}",
        "",
        "# Low-latency input mode (Hard GPU Sync + Adaptive Frame Delay): 1 = on, 0 = off",
        f"low_latency = {1 if cfg.low_latency else 0}",
        "",
        "# Initial window scale. Valid values: 1..6",
        f"scale = {cfg.scale if 1 <= cfg.scale <= 6 else 3}",
        "",
        "# Audio enabled at startup. Valid values: 1 (on), 0 (off)",
        f"audio = {1 if cfg.audio else 0}",
        "",
    ])
    if spec.has_overclock:
        oc = cfg.overclock if 1 <= cfg.overclock <= 4 else 1
        lines.extend([
            "# CPU overclock multiplier (1 = original speed, 2..4 = faster).",
            f"overclock = {oc}",
            "",
        ])

    lines.extend([
        "# --- Gameplay Controls (Keyboard and/or Gamepad) ---",
        "# Specify 1 or 2 comma-separated bindings (e.g., KEY_SPACE, PAD_A)",
        "",
    ])

    for key in ALL_GAME_ACTION_KEYS:
        if key == "ctrl_jump" and spec.num_buttons < 1:
            continue
        if key == "ctrl_button2" and spec.num_buttons < 2:
            continue
        if key == "ctrl_button3" and spec.num_buttons < 3:
            continue
        if key in ("ctrl_r_up", "ctrl_r_down", "ctrl_r_left", "ctrl_r_right") and not spec.twin_stick:
            continue
        comment = _ACTION_COMMENTS.get(key, key)
        if spec.twin_stick:
            if key == "ctrl_up":
                comment = "Left stick up"
            elif key == "ctrl_down":
                comment = "Left stick down"
            elif key == "ctrl_left":
                comment = "Left stick left"
            elif key == "ctrl_right":
                comment = "Left stick right"
        if key == "ctrl_jump" and spec.btn1_label:
            comment = spec.btn1_label
        elif key == "ctrl_button2" and spec.btn2_label:
            comment = spec.btn2_label
        elif key == "ctrl_button3" and spec.btn3_label:
            comment = spec.btn3_label
        binds = [b for b in cfg.actions.get(key, []) if not b.is_none()][:MAX_BINDS]
        val_str = ", ".join(b.to_token() for b in binds) if binds else "NONE"
        lines.append(f"# {comment}")
        lines.append(f"{key} = {val_str}")

    lines.extend([
        "",
        "# --- Fixed Application Hotkeys (NON-redefinable) ---",
        "# (Quit is configurable above via ctrl_quit; default: KEY_ESC)",
        "# P            : Pause / resume",
        "# M            : Mute / unmute audio",
        "# F2           : Hard reset",
        "# F5 / F9      : Quicksave / quickload (quicksave.bin)",
        "# F6           : Cycle CRT filter (curved / flat / off)",
        "# F11/Alt+Ent  : Toggle fullscreen",
        "# F12          : Save screenshot PPM",
        "",
    ])
    dst.write_text("\n".join(lines), encoding="utf-8")
    return dst


# ---------------------------------------------------------------------------
# Launcher UI Controls (persisted to tools/launcher.cfg)
# ---------------------------------------------------------------------------

LAUNCHER_CFG_PATH = Path("tools") / "launcher.cfg"

LAUNCHER_ACTIONS: Tuple[Tuple[str, str], ...] = (
    ("nav_up", "Move Up"),
    ("nav_down", "Move Down"),
    ("nav_left", "Move Left"),
    ("nav_right", "Move Right"),
    ("nav_select", "Select / Confirm"),
    ("nav_back", "Back / Cancel"),
    ("nav_next_page", "Next Page"),
    ("nav_prev_page", "Previous Page"),
)


def default_launcher_actions() -> Dict[str, List[Binding]]:
    """Default launcher navigation bindings (keyboard-only as requested)."""
    return {
        "nav_up": [Binding(BIND_KEY, VK_UP)],
        "nav_down": [Binding(BIND_KEY, VK_DOWN)],
        "nav_left": [Binding(BIND_KEY, VK_LEFT)],
        "nav_right": [Binding(BIND_KEY, VK_RIGHT)],
        "nav_select": [Binding(BIND_KEY, VK_RETURN), Binding(BIND_KEY, VK_SPACE)],
        "nav_back": [Binding(BIND_KEY, VK_ESCAPE), Binding(BIND_KEY, VK_BACK)],
        "nav_next_page": [Binding(BIND_KEY, VK_NEXT)],
        "nav_prev_page": [Binding(BIND_KEY, VK_PRIOR)],
    }


@dataclass
class LauncherConfig:
    actions: Dict[str, List[Binding]] = field(default_factory=default_launcher_actions)


def load_launcher_config(path: Path = LAUNCHER_CFG_PATH) -> LauncherConfig:
    cfg = LauncherConfig()
    if not path.exists():
        return cfg
    try:
        text = path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return cfg

    valid_keys = {k for k, _ in LAUNCHER_ACTIONS}
    for raw_line in text.splitlines():
        line = _strip_comment(raw_line)
        if not line or "=" not in line:
            continue
        key, val = line.split("=", 1)
        k = key.strip().lower()
        if k not in valid_keys:
            continue
        parsed = _parse_bind_list(val, reserved_vks=frozenset())
        if parsed:
            cfg.actions[k] = parsed
    return cfg


def save_launcher_config(cfg: LauncherConfig, path: Path = LAUNCHER_CFG_PATH) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    lines: List[str] = [
        "# ===================================================================",
        "# 8-bit Arcade Recomp Launcher Controls",
        "# Supports keyboard (KEY_*) and gamepads (PAD_* / JOY_*)",
        "# ===================================================================",
        "",
    ]
    for key, label in LAUNCHER_ACTIONS:
        binds = [b for b in cfg.actions.get(key, []) if not b.is_none()][:MAX_BINDS]
        val_str = ", ".join(b.to_token() for b in binds) if binds else "NONE"
        lines.append(f"# {label}")
        lines.append(f"{key} = {val_str}")
    lines.append("")
    path.write_text("\n".join(lines), encoding="utf-8")
    return path
