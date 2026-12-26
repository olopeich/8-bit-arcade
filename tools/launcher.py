"""Fullscreen Win32 arcade launcher for 8-bit Arcade Recomp.

Zero external dependencies: pure Python 3.12 stdlib + ctypes Win32/GDI/XInput/WinMM.
Usage:
    python tools/launcher.py [--windowed] [--smoke-test]
"""

from __future__ import annotations

import argparse
import ctypes
from ctypes import wintypes
from dataclasses import dataclass
from pathlib import Path
import queue
import subprocess
import sys
import tempfile
import threading
import time
from typing import Callable, Dict, List, Optional, Tuple

_REPO_ROOT = str(Path(__file__).resolve().parent.parent)
if _REPO_ROOT not in sys.path:
    sys.path.insert(0, _REPO_ROOT)

from tools import build as build_mod
from tools.games import GAME_ORDER, GameSpec
from tools.launcher_cfg import (
    BIND_KEY,
    BIND_NONE,
    BONUS_VALUES,
    COINAGE_NAMES,
    CRT_LABELS,
    DIFFICULTY_LABELS,
    LAUNCHER_ACTIONS,
    LAUNCHER_CFG_PATH,
    LIVES_VALUES,
    MAX_BINDS,
    OVERCLOCK_VALUES,
    RESERVED_GAME_VKS,
    RESERVED_HOTKEY_INFO,
    RESERVED_QUIT_VKS,
    VK_DELETE,
    VK_ESCAPE,
    VSYNC_LABELS,
    Binding,
    GameConfig,
    LauncherConfig,
    default_game_actions,
    default_launcher_actions,
    format_binds_summary,
    game_actions_for_spec,
    load_game_config,
    load_launcher_config,
    reserved_hotkey_reason,
    save_game_config,
    save_launcher_config,
)
from tools.launcher_input import InputPoller

# ---------------------------------------------------------------------------
# 64-bit safe Win32 ctypes bindings
# ---------------------------------------------------------------------------

LRESULT = ctypes.c_ssize_t
WPARAM = ctypes.c_size_t
LPARAM = ctypes.c_ssize_t
HANDLE = ctypes.c_void_p
HWND = ctypes.c_void_p
HDC = ctypes.c_void_p
HINSTANCE = ctypes.c_void_p
HICON = ctypes.c_void_p
HCURSOR = ctypes.c_void_p
HBRUSH = ctypes.c_void_p
HPEN = ctypes.c_void_p
HFONT = ctypes.c_void_p
HBITMAP = ctypes.c_void_p
HGDIOBJ = ctypes.c_void_p
HMENU = ctypes.c_void_p

WNDPROC = ctypes.WINFUNCTYPE(LRESULT, HWND, wintypes.UINT, WPARAM, LPARAM)

user32 = ctypes.windll.user32
gdi32 = ctypes.windll.gdi32
kernel32 = ctypes.windll.kernel32


class WNDCLASSW(ctypes.Structure):
    _fields_ = [
        ("style", wintypes.UINT),
        ("lpfnWndProc", WNDPROC),
        ("cbClsExtra", ctypes.c_int),
        ("cbWndExtra", ctypes.c_int),
        ("hInstance", HINSTANCE),
        ("hIcon", HICON),
        ("hCursor", HCURSOR),
        ("hbrBackground", HBRUSH),
        ("lpszMenuName", wintypes.LPCWSTR),
        ("lpszClassName", wintypes.LPCWSTR),
    ]


class POINT(ctypes.Structure):
    _fields_ = [("x", ctypes.c_long), ("y", ctypes.c_long)]


class RECT(ctypes.Structure):
    _fields_ = [
        ("left", ctypes.c_long),
        ("top", ctypes.c_long),
        ("right", ctypes.c_long),
        ("bottom", ctypes.c_long),
    ]


class MSG(ctypes.Structure):
    _fields_ = [
        ("hwnd", HWND),
        ("message", wintypes.UINT),
        ("wParam", WPARAM),
        ("lParam", LPARAM),
        ("time", wintypes.DWORD),
        ("pt", POINT),
    ]


class PAINTSTRUCT(ctypes.Structure):
    _fields_ = [
        ("hdc", HDC),
        ("fErase", wintypes.BOOL),
        ("rcPaint", RECT),
        ("fRestore", wintypes.BOOL),
        ("fIncUpdate", wintypes.BOOL),
        ("rgbReserved", ctypes.c_byte * 32),
    ]


# Function prototypes (64-bit safe)
kernel32.GetModuleHandleW.argtypes = [wintypes.LPCWSTR]
kernel32.GetModuleHandleW.restype = HINSTANCE

user32.SetProcessDPIAware.argtypes = []
user32.SetProcessDPIAware.restype = wintypes.BOOL
user32.RegisterClassW.argtypes = [ctypes.POINTER(WNDCLASSW)]
user32.RegisterClassW.restype = wintypes.ATOM
user32.UnregisterClassW.argtypes = [wintypes.LPCWSTR, HINSTANCE]
user32.UnregisterClassW.restype = wintypes.BOOL
user32.CreateWindowExW.argtypes = [
    wintypes.DWORD, wintypes.LPCWSTR, wintypes.LPCWSTR, wintypes.DWORD,
    ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int,
    HWND, HMENU, HINSTANCE, ctypes.c_void_p,
]
user32.CreateWindowExW.restype = HWND
user32.DestroyWindow.argtypes = [HWND]
user32.DestroyWindow.restype = wintypes.BOOL
user32.ShowWindow.argtypes = [HWND, ctypes.c_int]
user32.ShowWindow.restype = wintypes.BOOL
user32.UpdateWindow.argtypes = [HWND]
user32.UpdateWindow.restype = wintypes.BOOL
user32.SetForegroundWindow.argtypes = [HWND]
user32.SetForegroundWindow.restype = wintypes.BOOL
user32.GetForegroundWindow.argtypes = []
user32.GetForegroundWindow.restype = HWND
user32.GetSystemMetrics.argtypes = [ctypes.c_int]
user32.GetSystemMetrics.restype = ctypes.c_int
user32.GetClientRect.argtypes = [HWND, ctypes.POINTER(RECT)]
user32.GetClientRect.restype = wintypes.BOOL
user32.InvalidateRect.argtypes = [HWND, ctypes.POINTER(RECT), wintypes.BOOL]
user32.InvalidateRect.restype = wintypes.BOOL
user32.BeginPaint.argtypes = [HWND, ctypes.POINTER(PAINTSTRUCT)]
user32.BeginPaint.restype = HDC
user32.EndPaint.argtypes = [HWND, ctypes.POINTER(PAINTSTRUCT)]
user32.EndPaint.restype = wintypes.BOOL
user32.PeekMessageW.argtypes = [ctypes.POINTER(MSG), HWND, wintypes.UINT, wintypes.UINT, wintypes.UINT]
user32.PeekMessageW.restype = wintypes.BOOL
user32.TranslateMessage.argtypes = [ctypes.POINTER(MSG)]
user32.TranslateMessage.restype = wintypes.BOOL
user32.DispatchMessageW.argtypes = [ctypes.POINTER(MSG)]
user32.DispatchMessageW.restype = LRESULT
user32.DefWindowProcW.argtypes = [HWND, wintypes.UINT, WPARAM, LPARAM]
user32.DefWindowProcW.restype = LRESULT
user32.PostQuitMessage.argtypes = [ctypes.c_int]
user32.PostQuitMessage.restype = None
user32.LoadCursorW.argtypes = [HINSTANCE, ctypes.c_void_p]
user32.LoadCursorW.restype = HCURSOR
user32.FillRect.argtypes = [HDC, ctypes.POINTER(RECT), HBRUSH]
user32.FillRect.restype = ctypes.c_int
user32.DrawTextW.argtypes = [HDC, wintypes.LPCWSTR, ctypes.c_int, ctypes.POINTER(RECT), wintypes.UINT]
user32.DrawTextW.restype = ctypes.c_int
user32.GetAsyncKeyState.argtypes = [ctypes.c_int]
user32.GetAsyncKeyState.restype = ctypes.c_short
user32.AdjustWindowRect.argtypes = [ctypes.POINTER(RECT), wintypes.DWORD, wintypes.BOOL]
user32.AdjustWindowRect.restype = wintypes.BOOL
user32.SetTimer.argtypes = [HWND, ctypes.c_size_t, wintypes.UINT, ctypes.c_void_p]
user32.SetTimer.restype = ctypes.c_size_t
user32.KillTimer.argtypes = [HWND, ctypes.c_size_t]
user32.KillTimer.restype = wintypes.BOOL

gdi32.CreateCompatibleDC.argtypes = [HDC]
gdi32.CreateCompatibleDC.restype = HDC
gdi32.CreateCompatibleBitmap.argtypes = [HDC, ctypes.c_int, ctypes.c_int]
gdi32.CreateCompatibleBitmap.restype = HBITMAP
gdi32.DeleteDC.argtypes = [HDC]
gdi32.DeleteDC.restype = wintypes.BOOL
gdi32.DeleteObject.argtypes = [HGDIOBJ]
gdi32.DeleteObject.restype = wintypes.BOOL
gdi32.SelectObject.argtypes = [HDC, HGDIOBJ]
gdi32.SelectObject.restype = HGDIOBJ
gdi32.BitBlt.argtypes = [
    HDC, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int,
    HDC, ctypes.c_int, ctypes.c_int, wintypes.DWORD,
]
gdi32.BitBlt.restype = wintypes.BOOL
gdi32.CreateSolidBrush.argtypes = [wintypes.COLORREF]
gdi32.CreateSolidBrush.restype = HBRUSH
gdi32.CreatePen.argtypes = [ctypes.c_int, ctypes.c_int, wintypes.COLORREF]
gdi32.CreatePen.restype = HPEN
gdi32.RoundRect.argtypes = [
    HDC, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int,
    ctypes.c_int, ctypes.c_int,
]
gdi32.RoundRect.restype = wintypes.BOOL
gdi32.SetBkMode.argtypes = [HDC, ctypes.c_int]
gdi32.SetBkMode.restype = ctypes.c_int
gdi32.SetTextColor.argtypes = [HDC, wintypes.COLORREF]
gdi32.SetTextColor.restype = wintypes.COLORREF
gdi32.CreateFontW.argtypes = [
    ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int,
    wintypes.DWORD, wintypes.DWORD, wintypes.DWORD, wintypes.DWORD,
    wintypes.DWORD, wintypes.DWORD, wintypes.DWORD, wintypes.DWORD,
    wintypes.LPCWSTR,
]
gdi32.CreateFontW.restype = HFONT

# Win32 constants
CS_HREDRAW = 0x0002
CS_VREDRAW = 0x0001
WS_POPUP = 0x80000000
WS_VISIBLE = 0x10000000
WS_OVERLAPPEDWINDOW = 0x00CF0000
SW_HIDE = 0
SW_SHOW = 5
SM_CXSCREEN = 0
SM_CYSCREEN = 1
WM_DESTROY = 0x0002
WM_CLOSE = 0x0010
WM_PAINT = 0x000F
WM_ERASEBKGND = 0x0014
WM_SIZE = 0x0005
WM_TIMER = 0x0113
WM_MOUSEMOVE = 0x0200
WM_LBUTTONDOWN = 0x0201
WM_DEVICECHANGE = 0x0219
WM_KEYDOWN = 0x0100
WM_SYSKEYDOWN = 0x0104
PM_REMOVE = 0x0001
SRCCOPY = 0x00CC0020
TRANSPARENT = 1
PS_SOLID = 0
IDC_ARROW = ctypes.c_void_p(32512)
FW_NORMAL = 400
FW_SEMIBOLD = 600
FW_BOLD = 700
DEFAULT_CHARSET = 1
CLEARTYPE_QUALITY = 5
DT_LEFT = 0x0000
DT_CENTER = 0x0001
DT_RIGHT = 0x0002
DT_VCENTER = 0x0004
DT_WORDBREAK = 0x0010
DT_SINGLELINE = 0x0020
DT_NOPREFIX = 0x0800
DT_END_ELLIPSIS = 0x8000
CREATE_NO_WINDOW = 0x08000000

# ---------------------------------------------------------------------------
# Color palette (COLORREF = 0x00BBGGRR)
# ---------------------------------------------------------------------------

def _rgb(r: int, g: int, b: int) -> int:
    return (b << 16) | (g << 8) | r


COL_BG = _rgb(11, 15, 25)            # #0B0F19 deep arcade navy
COL_HEADER = _rgb(15, 22, 36)        # #0F1624 header/footer bar
COL_CARD = _rgb(17, 24, 39)          # #111827 tile / card base
COL_CARD_SEL = _rgb(24, 37, 61)      # #18253D focused tile
COL_PANEL = _rgb(21, 30, 48)         # #151E30 inner panel
COL_BORDER = _rgb(42, 56, 82)        # #2A3852 subtle border
COL_BORDER_SEL = _rgb(56, 189, 248)  # #38BDF8 cyan focus ring
COL_BORDER_AMB = _rgb(251, 191, 36)  # #FBBF24 amber accent
COL_TEXT = _rgb(241, 245, 249)       # #F1F5F9 primary text
COL_TEXT_DIM = _rgb(148, 163, 184)   # #94A3B8 secondary text
COL_TEXT_MUTED = _rgb(100, 116, 139) # #64748B muted text
COL_CYAN = _rgb(56, 189, 248)        # #38BDF8
COL_AMBER = _rgb(251, 191, 36)       # #FBBF24
COL_EMERALD = _rgb(52, 211, 153)     # #34D399
COL_EMERALD_BG = _rgb(12, 56, 44)    # #0C382C
COL_AMBER_BG = _rgb(66, 46, 12)      # #422E0C
COL_RED = _rgb(248, 113, 113)        # #F87171
COL_RED_BG = _rgb(69, 20, 20)
COL_BTN = _rgb(28, 39, 60)
COL_BTN_SEL = _rgb(14, 116, 144)     # deep cyan button highlight
COL_BTN_PLAY = _rgb(16, 122, 87)     # emerald play button
COL_BTN_DISABLED = _rgb(22, 29, 44)
COL_OVERLAY = _rgb(8, 12, 20)

GRID_COLS = 4
GRID_ROWS = 3
TILES_PER_PAGE = GRID_COLS * GRID_ROWS

SCREEN_INDEX = "index"
SCREEN_DETAIL = "detail"
SCREEN_GAME_CFG = "game_cfg"
SCREEN_LAUNCHER_CFG = "launcher_cfg"


# ---------------------------------------------------------------------------
# GDI Resource Cache
# ---------------------------------------------------------------------------

class GdiResources:
    def __init__(self) -> None:
        self._brushes: Dict[int, HBRUSH] = {}
        self._pens: Dict[Tuple[int, int], HPEN] = {}
        self._fonts: Dict[Tuple[int, int, str], HFONT] = {}
        self._back_dc: HDC = None
        self._back_bmp: HBITMAP = None
        self._back_w = 0
        self._back_h = 0

    def brush(self, color: int) -> HBRUSH:
        b = self._brushes.get(color)
        if b is None:
            b = gdi32.CreateSolidBrush(color)
            self._brushes[color] = b
        return b

    def pen(self, color: int, width: int = 1) -> HPEN:
        key = (color, width)
        p = self._pens.get(key)
        if p is None:
            p = gdi32.CreatePen(PS_SOLID, width, color)
            self._pens[key] = p
        return p

    def font(self, px: int, weight: int = FW_NORMAL, face: str = "Segoe UI") -> HFONT:
        key = (px, weight, face)
        f = self._fonts.get(key)
        if f is None:
            f = gdi32.CreateFontW(
                -max(8, px), 0, 0, 0, weight, 0, 0, 0,
                DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, face,
            )
            self._fonts[key] = f
        return f

    def ensure_backbuffer(self, screen_dc: HDC, w: int, h: int) -> HDC:
        if self._back_dc is None or w != self._back_w or h != self._back_h:
            self.release_backbuffer()
            self._back_dc = gdi32.CreateCompatibleDC(screen_dc)
            self._back_bmp = gdi32.CreateCompatibleBitmap(screen_dc, max(1, w), max(1, h))
            gdi32.SelectObject(self._back_dc, self._back_bmp)
            self._back_w = w
            self._back_h = h
        return self._back_dc

    def release_backbuffer(self) -> None:
        if self._back_bmp is not None:
            gdi32.DeleteObject(self._back_bmp)
            self._back_bmp = None
        if self._back_dc is not None:
            gdi32.DeleteDC(self._back_dc)
            self._back_dc = None
        self._back_w = 0
        self._back_h = 0

    def dispose(self) -> None:
        self.release_backbuffer()
        for f in self._fonts.values():
            gdi32.DeleteObject(f)
        self._fonts.clear()
        for p in self._pens.values():
            gdi32.DeleteObject(p)
        self._pens.clear()
        for b in self._brushes.values():
            gdi32.DeleteObject(b)
        self._brushes.clear()


# ---------------------------------------------------------------------------
# Game library helper
# ---------------------------------------------------------------------------

@dataclass
class GameEntry:
    spec: GameSpec
    rom_source: Optional[Path]
    rom_status: str

    @property
    def exe_path(self) -> Path:
        return Path(self.spec.exe_name)

    @property
    def is_compiled(self) -> bool:
        return self.exe_path.is_file()


def discover_available_games() -> List[GameEntry]:
    """Return games whose ROM is available, sorted alphabetically by display name."""
    available: List[GameEntry] = []
    for spec in GAME_ORDER:
        src, status = build_mod.locate_rom_source(spec)
        if src is not None:
            available.append(GameEntry(spec=spec, rom_source=src, rom_status=status))
    available.sort(key=lambda e: (e.spec.display_name or e.spec.title).lower())
    return available


# ---------------------------------------------------------------------------
# Background compile state
# ---------------------------------------------------------------------------

class CompileJob:
    def __init__(self, spec: GameSpec, launch_after: bool = False) -> None:
        self.spec = spec
        self.launch_after = launch_after
        self.running = True
        self.success = False
        self.returncode: Optional[int] = None
        self.start_time = time.monotonic()
        self.end_time: Optional[float] = None
        self.logs: List[str] = [f"Starting build for {spec.display_name or spec.title} ({spec.id})..."]
        self._lock = threading.Lock()
        self._proc: Optional[subprocess.Popen[str]] = None
        self._thread = threading.Thread(target=self._run, daemon=True)
        self._thread.start()

    def _append(self, line: str) -> None:
        clean = line.rstrip("\r\n")
        if not clean:
            return
        with self._lock:
            self.logs.append(clean)
            if len(self.logs) > 200:
                self.logs = self.logs[-200:]

    def _run(self) -> None:
        cmd = [sys.executable, "tools/build.py", "--game", self.spec.id, "--no-auto-toolchain"]
        try:
            self._proc = subprocess.Popen(
                cmd,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                bufsize=1,
                creationflags=CREATE_NO_WINDOW,
            )
            assert self._proc.stdout is not None
            for line in self._proc.stdout:
                self._append(line)
            rc = self._proc.wait()
            with self._lock:
                self.returncode = rc
                self.success = (rc == 0)
                self.running = False
                self.end_time = time.monotonic()
            if rc == 0:
                self._append(f"[OK] Build finished in {self.elapsed():.1f} s.")
            else:
                self._append(f"[ERROR] Build failed with exit code {rc}.")
        except Exception as exc:
            with self._lock:
                self.returncode = -1
                self.success = False
                self.running = False
                self.end_time = time.monotonic()
            self._append(f"[ERROR] {exc}")

    def elapsed(self) -> float:
        end = self.end_time if self.end_time is not None else time.monotonic()
        return max(0.0, end - self.start_time)

    def snapshot(self) -> Tuple[bool, bool, Optional[int], float, List[str]]:
        with self._lock:
            return self.running, self.success, self.returncode, self.elapsed(), list(self.logs[-14:])


# ---------------------------------------------------------------------------
# Hitbox descriptor for mouse support
# ---------------------------------------------------------------------------

@dataclass
class HitBox:
    x1: int
    y1: int
    x2: int
    y2: int
    callback: Callable[[], None]

    def contains(self, x: int, y: int) -> bool:
        return self.x1 <= x < self.x2 and self.y1 <= y < self.y2


# ---------------------------------------------------------------------------
# Main Launcher Application
# ---------------------------------------------------------------------------

class ArcadeLauncher:
    def __init__(self, windowed: bool = False) -> None:
        self.windowed = windowed
        self.gdi = GdiResources()
        self.poller = InputPoller()
        self.launcher_cfg: LauncherConfig = load_launcher_config()
        self.games: List[GameEntry] = discover_available_games()

        # Global UI state
        self.screen = SCREEN_INDEX
        self.running = True
        self.hwnd: HWND = None
        self.width = 1280
        self.height = 720
        self.hitboxes: List[HitBox] = []
        self.toast_text = ""
        self.toast_color = COL_CYAN
        self.toast_until = 0.0
        self._dirty = True
        self._last_capture_deadline = 0.0

        # Index screen state
        self.page = 0
        self.index_zone = "grid"  # "grid" or "bar"
        self.grid_sel = 0         # index within current page (0..11)
        self.bar_sel = 0          # 0=First,1=Prev,2=Next,3=Last,4=LauncherControls,5=Exit

        # Detail screen state
        self.active_entry: Optional[GameEntry] = None
        self.active_game_cfg: Optional[GameConfig] = None
        self.detail_btn = 0       # 0=Play, 1=Compile, 2=Configure, 3=Back
        self.compile_job: Optional[CompileJob] = None

        # Game Config screen state
        self.cfg_draft: Optional[GameConfig] = None
        self.cfg_rows: List[Tuple[str, str, str]] = []  # (kind, key, label) kind in ("seq_hdr","bind","set")
        self.cfg_row_idx = 0
        self.cfg_col_idx = 0      # 0=slot1, 1=slot2 for bind/seq_hdr rows; 0..2 for bottom buttons
        self.cfg_scroll = 0
        self.cfg_capturing = False
        self.cfg_capture_key = ""
        self.cfg_capture_slot = 0
        self.cfg_capture_deadline = 0.0
        self.cfg_warning = ""
        self.cfg_seq_active = False
        self.cfg_seq_slot = 0
        self.cfg_seq_keys: List[str] = []
        self.cfg_seq_idx = 0
        self.cfg_seq_backup: Dict[str, List[Binding]] = {}

        # Launcher Controls screen state
        self.lcfg_draft: Optional[LauncherConfig] = None
        self.lcfg_row_idx = 0     # 0..len(LAUNCHER_ACTIONS)-1, or len = bottom bar
        self.lcfg_col_idx = 0     # 0=slot1,1=slot2 or 0=Save,1=Reset,2=Cancel
        self.lcfg_capturing = False
        self.lcfg_capture_key = ""
        self.lcfg_capture_slot = 0
        self.lcfg_capture_deadline = 0.0

        # Keep WNDPROC reference alive
        self._wndproc_ref = WNDPROC(self._wnd_proc)
        self._class_name = "ArcadeRecompLauncherWnd"

    # ---- Notifications ----

    def show_toast(self, text: str, color: int = COL_CYAN, duration: float = 2.6) -> None:
        self.toast_text = text
        self.toast_color = color
        self.toast_until = time.monotonic() + duration
        self._dirty = True

    def total_pages(self) -> int:
        if not self.games:
            return 1
        return (len(self.games) + TILES_PER_PAGE - 1) // TILES_PER_PAGE

    def page_slice(self) -> List[GameEntry]:
        start = self.page * TILES_PER_PAGE
        return self.games[start:start + TILES_PER_PAGE]

    # ---- Window creation & loop ----

    def create_window(self) -> None:
        try:
            user32.SetProcessDPIAware()
        except Exception:
            pass

        hinst = kernel32.GetModuleHandleW(None)
        wc = WNDCLASSW()
        wc.style = CS_HREDRAW | CS_VREDRAW
        wc.lpfnWndProc = self._wndproc_ref
        wc.hInstance = hinst
        wc.hCursor = user32.LoadCursorW(None, IDC_ARROW)
        wc.hbrBackground = None
        wc.lpszClassName = self._class_name
        user32.RegisterClassW(ctypes.byref(wc))

        sw = user32.GetSystemMetrics(SM_CXSCREEN)
        sh = user32.GetSystemMetrics(SM_CYSCREEN)

        if self.windowed:
            style = WS_OVERLAPPEDWINDOW | WS_VISIBLE
            rect = RECT(0, 0, min(1280, sw - 80), min(720, sh - 80))
            user32.AdjustWindowRect(ctypes.byref(rect), style, False)
            ww = rect.right - rect.left
            wh = rect.bottom - rect.top
            wx = max(0, (sw - ww) // 2)
            wy = max(0, (sh - wh) // 2)
        else:
            style = WS_POPUP | WS_VISIBLE
            wx, wy, ww, wh = 0, 0, sw, sh

        self.hwnd = user32.CreateWindowExW(
            0, self._class_name, "8-bit Arcade Recomp Launcher",
            style, wx, wy, ww, wh, None, None, hinst, None,
        )
        if not self.hwnd:
            raise RuntimeError("Failed to create launcher window")

        crect = RECT()
        user32.GetClientRect(self.hwnd, ctypes.byref(crect))
        self.width = max(320, crect.right - crect.left)
        self.height = max(240, crect.bottom - crect.top)

        user32.ShowWindow(self.hwnd, SW_SHOW)
        user32.SetForegroundWindow(self.hwnd)
        user32.UpdateWindow(self.hwnd)
        self.poller.sync_baseline(True)

    def destroy_window(self) -> None:
        if self.hwnd:
            user32.DestroyWindow(self.hwnd)
            self.hwnd = None
        try:
            user32.UnregisterClassW(self._class_name, kernel32.GetModuleHandleW(None))
        except Exception:
            pass
        self.gdi.dispose()

    def run(self) -> int:
        self.create_window()
        msg = MSG()
        try:
            while self.running:
                while user32.PeekMessageW(ctypes.byref(msg), None, 0, 0, PM_REMOVE):
                    if msg.message == 0x0012:  # WM_QUIT
                        self.running = False
                        break
                    user32.TranslateMessage(ctypes.byref(msg))
                    user32.DispatchMessageW(ctypes.byref(msg))

                if not self.running:
                    break

                self._tick()
                if self._dirty and self.hwnd:
                    user32.InvalidateRect(self.hwnd, None, False)
                    self._dirty = False

                time.sleep(0.016)
        finally:
            self.destroy_window()
        return 0

    def _wnd_proc(self, hwnd: HWND, msg: int, wparam: WPARAM, lparam: LPARAM) -> LRESULT:
        if msg == WM_ERASEBKGND:
            return 1
        if msg == WM_SIZE:
            self.width = max(320, lparam & 0xFFFF)
            self.height = max(240, (lparam >> 16) & 0xFFFF)
            self._dirty = True
            return 0
        if msg == WM_PAINT:
            ps = PAINTSTRUCT()
            hdc = user32.BeginPaint(hwnd, ctypes.byref(ps))
            mem_dc = self.gdi.ensure_backbuffer(hdc, self.width, self.height)
            self._render(mem_dc)
            gdi32.BitBlt(hdc, 0, 0, self.width, self.height, mem_dc, 0, 0, SRCCOPY)
            user32.EndPaint(hwnd, ctypes.byref(ps))
            return 0
        if msg == WM_DEVICECHANGE:
            self.poller.on_device_change()
            return 0
        if msg == WM_LBUTTONDOWN:
            mx = lparam & 0xFFFF
            my = (lparam >> 16) & 0xFFFF
            self._handle_click(mx, my)
            return 0
        if msg == WM_KEYDOWN or msg == WM_SYSKEYDOWN:
            vk = int(wparam) & 0xFF
            if vk == VK_DELETE:
                self._handle_delete_key()
            return 0
        if msg == WM_CLOSE:
            self.running = False
            return 0
        if msg == WM_DESTROY:
            user32.PostQuitMessage(0)
            return 0
        return user32.DefWindowProcW(hwnd, msg, wparam, lparam)

    def _is_focused(self) -> bool:
        return bool(self.hwnd) and user32.GetForegroundWindow() == self.hwnd

    # ---- Tick & input routing ----

    def _tick(self) -> None:
        now = time.monotonic()
        if self.toast_text and now >= self.toast_until:
            self.toast_text = ""
            self._dirty = True

        # Active background build handling
        if self.compile_job is not None:
            running, success, rc, _, _ = self.compile_job.snapshot()
            self._dirty = True
            if not running:
                job = self.compile_job
                if job.launch_after and success:
                    self.compile_job = None
                    self._launch_game(job.spec)
                    return
                # Wait for user confirm/back on failure or manual compile done
                actions = self.poller.poll_actions(self.launcher_cfg, self._is_focused())
                if "nav_select" in actions or "nav_back" in actions:
                    self.compile_job = None
                    self.games = discover_available_games()
                    self._refresh_active_entry()
                    if success:
                        self.show_toast("Build complete.", COL_EMERALD)
                    else:
                        self.show_toast(f"Build failed (exit {rc}).", COL_RED)
            return

        focused = self._is_focused()

        # Key/pad capture mode on Game Config screen
        if self.screen == SCREEN_GAME_CFG and self.cfg_capturing:
            if self.cfg_capture_key == "ctrl_quit":
                if now >= self.cfg_capture_deadline:
                    if self.cfg_seq_active:
                        assert self.cfg_draft is not None
                        bak = self.cfg_seq_backup.get("ctrl_quit", [])
                        prev_b = bak[self.cfg_seq_slot] if self.cfg_seq_slot < len(bak) else Binding(BIND_NONE, 0)
                        self._pad_action_slot("ctrl_quit")
                        self.cfg_draft.actions["ctrl_quit"][self.cfg_seq_slot] = prev_b
                        self.cfg_seq_active = False
                        self.cfg_capturing = False
                        self.cfg_warning = ""
                        self.poller.cancel_capture()
                        self.poller.sync_baseline(focused)
                        self.show_toast("Quit key skipped (kept previous). Sequential setup complete!", COL_EMERALD)
                        return
                    self.cfg_capturing = False
                    self.poller.cancel_capture()
                    self.poller.sync_baseline(focused)
                    self.show_toast("Capture timed out (cancelled).", COL_AMBER)
                    return
                self._dirty = True
            b = self.poller.poll_capture(focused)
            if b is not None:
                self._finish_game_capture(b)
                self._dirty = True
            return

        # Key/pad capture mode on Launcher Controls screen
        if self.screen == SCREEN_LAUNCHER_CFG and self.lcfg_capturing:
            if now >= self.lcfg_capture_deadline:
                self.lcfg_capturing = False
                self.poller.cancel_capture()
                self.poller.sync_baseline(focused)
                self.show_toast("Capture timed out (cancelled).", COL_AMBER)
                return
            b = self.poller.poll_capture(focused)
            if b is not None:
                self._finish_launcher_capture(b)
            self._dirty = True
            return

        actions = self.poller.poll_actions(self.launcher_cfg, focused)
        if not actions:
            return

        if self.screen == SCREEN_INDEX:
            self._handle_index_actions(actions)
        elif self.screen == SCREEN_DETAIL:
            self._handle_detail_actions(actions)
        elif self.screen == SCREEN_GAME_CFG:
            self._handle_game_cfg_actions(actions)
        elif self.screen == SCREEN_LAUNCHER_CFG:
            self._handle_launcher_cfg_actions(actions)
        self._dirty = True

    def _handle_click(self, x: int, y: int) -> None:
        if self.cfg_capturing:
            if self.cfg_seq_active:
                self._cancel_sequential_capture()
            else:
                self.cfg_capturing = False
                self.poller.cancel_capture()
                self.poller.sync_baseline(True)
            self._dirty = True
            return
        if self.lcfg_capturing:
            self.lcfg_capturing = False
            self.poller.cancel_capture()
            self.poller.sync_baseline(True)
            self._dirty = True
            return
        if self.compile_job is not None:
            running, success, _, _, _ = self.compile_job.snapshot()
            if not running:
                self.compile_job = None
                self.games = discover_available_games()
                self._refresh_active_entry()
                self.show_toast("Build complete." if success else "Build failed.", COL_EMERALD if success else COL_RED)
            return
        for hb in reversed(self.hitboxes):
            if hb.contains(x, y):
                hb.callback()
                self._dirty = True
                break

    def _handle_delete_key(self) -> None:
        if self.screen == SCREEN_GAME_CFG and not self.cfg_capturing and self.cfg_draft is not None:
            if 0 <= self.cfg_row_idx < len(self.cfg_rows):
                kind, key, _ = self.cfg_rows[self.cfg_row_idx]
                if kind == "bind":
                    self._pad_action_slot(key)
                    slot = self.cfg_col_idx
                    if 0 <= slot < MAX_BINDS:
                        self.cfg_draft.actions[key][slot] = Binding(BIND_NONE, 0)
                        self._dirty = True
        elif self.screen == SCREEN_LAUNCHER_CFG and not self.lcfg_capturing and self.lcfg_draft is not None:
            if 0 <= self.lcfg_row_idx < len(LAUNCHER_ACTIONS):
                key = LAUNCHER_ACTIONS[self.lcfg_row_idx][0]
                binds = list(self.lcfg_draft.actions.get(key, []))
                slot = self.lcfg_col_idx
                if slot < len(binds) and len(binds) > 1:
                    binds.pop(slot)
                    self.lcfg_draft.actions[key] = binds
                    self._dirty = True

    def _refresh_active_entry(self) -> None:
        if self.active_entry is None:
            return
        gid = self.active_entry.spec.id
        for e in self.games:
            if e.spec.id == gid:
                self.active_entry = e
                self.active_game_cfg = load_game_config(e.spec)
                return

    # ---- Screen 1: Index ----

    def _goto_page(self, new_page: int) -> None:
        tp = self.total_pages()
        self.page = max(0, min(tp - 1, new_page))
        count = len(self.page_slice())
        if count == 0:
            self.grid_sel = 0
        elif self.grid_sel >= count:
            self.grid_sel = count - 1
        self._dirty = True

    def _open_detail(self, entry: GameEntry) -> None:
        self.active_entry = entry
        self.active_game_cfg = load_game_config(entry.spec)
        self.detail_btn = 0
        self.screen = SCREEN_DETAIL
        self._dirty = True

    def _open_launcher_controls(self) -> None:
        self.lcfg_draft = LauncherConfig(
            actions={k: list(v) for k, v in self.launcher_cfg.actions.items()}
        )
        self.lcfg_row_idx = 0
        self.lcfg_col_idx = 0
        self.lcfg_capturing = False
        self.screen = SCREEN_LAUNCHER_CFG
        self._dirty = True

    def _handle_index_actions(self, actions: set[str]) -> None:
        if "nav_prev_page" in actions:
            self._goto_page(self.page - 1)
            return
        if "nav_next_page" in actions:
            self._goto_page(self.page + 1)
            return
        if "nav_back" in actions:
            self.running = False
            return

        items = self.page_slice()
        n = len(items)

        if not items:
            self.index_zone = "bar"

        if self.index_zone == "grid" and n > 0:
            col = self.grid_sel % GRID_COLS
            row = self.grid_sel // GRID_COLS
            if "nav_left" in actions:
                if col > 0:
                    self.grid_sel -= 1
                elif self.page > 0:
                    self._goto_page(self.page - 1)
                    prev_n = len(self.page_slice())
                    target = row * GRID_COLS + (GRID_COLS - 1)
                    self.grid_sel = min(prev_n - 1, target)
            if "nav_right" in actions:
                if col < GRID_COLS - 1 and self.grid_sel + 1 < n:
                    self.grid_sel += 1
                elif self.page + 1 < self.total_pages():
                    self._goto_page(self.page + 1)
                    next_n = len(self.page_slice())
                    self.grid_sel = min(next_n - 1, row * GRID_COLS)
            if "nav_up" in actions:
                if row > 0:
                    self.grid_sel -= GRID_COLS
            if "nav_down" in actions:
                if self.grid_sel + GRID_COLS < n:
                    self.grid_sel += GRID_COLS
                else:
                    self.index_zone = "bar"
            if "nav_select" in actions:
                self._open_detail(items[self.grid_sel])
        else:
            # Bottom bar: 0=First, 1=Prev, 2=Next, 3=Last, 4=Launcher Controls, 5=Exit
            if "nav_left" in actions:
                self.bar_sel = (self.bar_sel - 1) % 6
            if "nav_right" in actions:
                self.bar_sel = (self.bar_sel + 1) % 6
            if "nav_up" in actions and n > 0:
                self.index_zone = "grid"
                last_row = (n - 1) // GRID_COLS
                col = min(self.grid_sel % GRID_COLS, (n - 1) - last_row * GRID_COLS)
                self.grid_sel = last_row * GRID_COLS + col
            if "nav_select" in actions:
                self._activate_bar_button(self.bar_sel)

    def _activate_bar_button(self, idx: int) -> None:
        if idx == 0:
            self._goto_page(0)
        elif idx == 1:
            self._goto_page(self.page - 1)
        elif idx == 2:
            self._goto_page(self.page + 1)
        elif idx == 3:
            self._goto_page(self.total_pages() - 1)
        elif idx == 4:
            self._open_launcher_controls()
        elif idx == 5:
            self.running = False

    # ---- Screen 2: Game Detail ----

    def _handle_detail_actions(self, actions: set[str]) -> None:
        if "nav_back" in actions:
            self.screen = SCREEN_INDEX
            return
        if "nav_left" in actions:
            self.detail_btn = (self.detail_btn - 1) % 4
        if "nav_right" in actions:
            self.detail_btn = (self.detail_btn + 1) % 4
        if "nav_select" in actions:
            self._activate_detail_button(self.detail_btn)

    def _activate_detail_button(self, idx: int) -> None:
        if self.active_entry is None:
            return
        entry = self.active_entry
        if idx == 0:  # Play
            if not entry.is_compiled:
                self.compile_job = CompileJob(entry.spec, launch_after=True)
            else:
                self._launch_game(entry.spec)
        elif idx == 1:  # Compile / Recompile
            self.compile_job = CompileJob(entry.spec, launch_after=False)
        elif idx == 2:  # Configure
            self._open_game_cfg(entry)
        elif idx == 3:  # Back
            self.screen = SCREEN_INDEX

    def _launch_game(self, spec: GameSpec) -> None:
        exe_path = Path(spec.exe_name).resolve()
        if not exe_path.is_file():
            self.show_toast(f"{spec.exe_name} not found.", COL_RED)
            return

        # Ensure ROMs are extracted to spec.rom_dir
        try:
            runtime_rom_dir, regions = build_mod.prepare_roms(spec, extract_dir=Path(spec.rom_dir))
        except Exception as exc:
            self.show_toast(f"ROM error: {exc}", COL_RED, 4.0)
            return

        cfg_path = Path(spec.effective_cfg_path)
        if not cfg_path.exists():
            save_game_config(spec, load_game_config(spec), cfg_path)

        missing_path = Path(spec.missing_file)
        state_path = Path(spec.state_file)
        extra_path = Path(spec.extra_entries)
        out_dir = Path("gen") / spec.id
        obj_dir = Path("obj") / spec.id
        sub_missing_path = Path(spec.sub_missing_file) if spec.sub_missing_file else None
        snd_missing_path = Path(spec.sound_missing_file) if spec.sound_missing_file else None
        mcu_missing_path = Path(spec.mcu_missing_file) if spec.mcu_missing_file else None
        main_rom = regions["maincpu"] if "maincpu" in regions else regions["mainrom"]

        if self.hwnd:
            user32.ShowWindow(self.hwnd, SW_HIDE)

        resume_pending: Optional[Path] = None
        final_rc = 0
        try:
            while True:
                cmd = [
                    str(exe_path),
                    "--rom-dir", str(runtime_rom_dir),
                    "--config", str(cfg_path),
                    "--no-wizard",
                    "--missing", str(missing_path),
                    "--save-on-missing", str(state_path),
                ]
                if resume_pending is not None and resume_pending.exists():
                    cmd.extend(["--resume", str(resume_pending)])
                resume_pending = None

                proc = subprocess.run(cmd)
                final_rc = proc.returncode
                has_missing = (
                    missing_path.exists()
                    or (sub_missing_path is not None and sub_missing_path.exists())
                    or (snd_missing_path is not None and snd_missing_path.exists())
                    or (mcu_missing_path is not None and mcu_missing_path.exists())
                )
                if final_rc == 2 and has_missing:
                    gcc = build_mod.find_gcc()
                    if gcc is None:
                        self.show_toast("Compiler missing during auto-rebuild.", COL_RED, 4.0)
                        break
                    _, _, added = build_mod.build_exe(
                        spec, gcc, main_rom, extra_path, missing_path,
                        out_dir, obj_dir, Path(spec.exe_name), gui=True,
                        main_opcodes=regions.get("maincpu_opcodes"),
                        regions=regions,
                        auto_harvest=True,
                    )
                    if added == 0:
                        self.show_toast("Auto-rebuild added no new addresses.", COL_RED, 4.0)
                        break
                    if state_path.exists():
                        resume_pending = state_path
                    continue

                if state_path.exists():
                    try:
                        state_path.unlink()
                    except OSError:
                        pass
                break
        except Exception as exc:
            self.show_toast(f"Launch error: {exc}", COL_RED, 4.0)
        finally:
            if self.hwnd:
                user32.ShowWindow(self.hwnd, SW_SHOW)
                user32.SetForegroundWindow(self.hwnd)
            self.poller.sync_baseline(True)
            self.games = discover_available_games()
            self._refresh_active_entry()
            self._dirty = True
            if final_rc not in (0, 2):
                self.show_toast(f"Game exited with code {final_rc}.", COL_AMBER)

    # ---- Screen 3: Game Configuration ----

    def _pad_action_slot(self, key: str) -> None:
        assert self.cfg_draft is not None
        binds = list(self.cfg_draft.actions.get(key, []))
        while len(binds) < MAX_BINDS:
            binds.append(Binding(BIND_NONE, 0))
        self.cfg_draft.actions[key] = binds[:MAX_BINDS]

    def _pad_all_game_actions(self) -> None:
        assert self.cfg_draft is not None
        for k in list(self.cfg_draft.actions.keys()):
            self._pad_action_slot(k)
        for kind, key, _ in self.cfg_rows:
            if kind == "bind":
                self._pad_action_slot(key)

    def _find_duplicate_binding(self, b: Binding, target_key: str, target_slot: int) -> Optional[str]:
        if self.cfg_draft is None or b.is_none():
            return None
        for kind, key, label in self.cfg_rows:
            if kind != "bind":
                continue
            binds = self.cfg_draft.actions.get(key, [])
            for sl in range(min(MAX_BINDS, len(binds))):
                if key == target_key and sl == target_slot:
                    continue
                if not binds[sl].is_none() and binds[sl] == b:
                    return label
        return None

    def _build_game_cfg_rows(self, spec: GameSpec) -> List[Tuple[str, str, str]]:
        rows: List[Tuple[str, str, str]] = [("seq_hdr", "seq", "Sequential Control Setup")]
        for key, label in game_actions_for_spec(spec):
            rows.append(("bind", key, label))
        rows.append(("set", "fullscreen", "Start Fullscreen"))
        rows.append(("set", "crt", "CRT Filter"))
        rows.append(("set", "vsync", "Vertical Sync"))
        rows.append(("set", "low_latency", "Low-Latency Mode"))
        rows.append(("set", "audio", "Audio Enabled"))
        rows.append(("set", "scale", "Window Scale"))
        rows.append(("set", "lives", "Lives"))
        rows.append(("set", "bonus", "Bonus Life Score"))
        rows.append(("set", "coinage", "Coinage"))
        rows.append(("set", "cabinet", "Cabinet Type"))
        if spec.has_difficulty:
            rows.append(("set", "difficulty", "Difficulty"))
        if spec.has_overclock:
            rows.append(("set", "overclock", "CPU Overclock"))
        return rows

    def _open_game_cfg(self, entry: GameEntry) -> None:
        base = load_game_config(entry.spec)
        self.cfg_draft = GameConfig(
            lives=base.lives,
            bonus=base.bonus,
            coinage=base.coinage,
            cabinet=base.cabinet,
            difficulty=base.difficulty,
            fullscreen=base.fullscreen,
            crt=base.crt,
            vsync=base.vsync,
            low_latency=base.low_latency,
            scale=base.scale,
            audio=base.audio,
            overclock=base.overclock,
            actions={k: list(v) for k, v in base.actions.items()},
        )
        self.cfg_rows = self._build_game_cfg_rows(entry.spec)
        self._pad_all_game_actions()
        self.cfg_row_idx = 0
        self.cfg_col_idx = 0
        self.cfg_scroll = 0
        self.cfg_capturing = False
        self.cfg_seq_active = False
        self.cfg_seq_keys = []
        self.cfg_seq_idx = 0
        self.cfg_seq_backup = {}
        self.cfg_warning = ""
        self.screen = SCREEN_GAME_CFG
        self._dirty = True

    def _setting_value_label(self, key: str, cfg: GameConfig) -> str:
        if key == "fullscreen":
            return "On" if cfg.fullscreen else "Off"
        if key == "crt":
            return CRT_LABELS.get(cfg.crt, "Curved")
        if key == "vsync":
            return VSYNC_LABELS.get(cfg.vsync, "60 Hz Sync")
        if key == "low_latency":
            return "On" if cfg.low_latency else "Off"
        if key == "audio":
            return "On" if cfg.audio else "Off"
        if key == "scale":
            return f"{cfg.scale}x"
        if key == "lives":
            return str(cfg.lives)
        if key == "bonus":
            return f"{cfg.bonus:,}"
        if key == "coinage":
            return COINAGE_NAMES[cfg.coinage] if 0 <= cfg.coinage < len(COINAGE_NAMES) else "1C_1C"
        if key == "cabinet":
            return "Upright" if cfg.cabinet else "Cocktail"
        if key == "difficulty":
            return DIFFICULTY_LABELS[cfg.difficulty] if 0 <= cfg.difficulty < len(DIFFICULTY_LABELS) else "Normal"
        if key == "overclock":
            return f"{cfg.overclock}x"
        return ""

    def _cycle_setting(self, key: str, delta: int) -> None:
        assert self.cfg_draft is not None
        c = self.cfg_draft
        if key == "fullscreen":
            c.fullscreen = 0 if c.fullscreen else 1
        elif key == "crt":
            c.crt = (c.crt + delta) % 3
        elif key == "vsync":
            c.vsync = (c.vsync + delta) % 3
        elif key == "low_latency":
            c.low_latency = 0 if c.low_latency else 1
        elif key == "audio":
            c.audio = 0 if c.audio else 1
        elif key == "scale":
            c.scale = ((c.scale - 1 + delta) % 6) + 1
        elif key == "lives":
            idx = LIVES_VALUES.index(c.lives) if c.lives in LIVES_VALUES else 0
            c.lives = LIVES_VALUES[(idx + delta) % len(LIVES_VALUES)]
        elif key == "bonus":
            idx = BONUS_VALUES.index(c.bonus) if c.bonus in BONUS_VALUES else 0
            c.bonus = BONUS_VALUES[(idx + delta) % len(BONUS_VALUES)]
        elif key == "coinage":
            c.coinage = (c.coinage + delta) % len(COINAGE_NAMES)
        elif key == "cabinet":
            c.cabinet = 0 if c.cabinet else 1
        elif key == "difficulty":
            c.difficulty = (c.difficulty + delta) % len(DIFFICULTY_LABELS)
        elif key == "overclock":
            idx = OVERCLOCK_VALUES.index(c.overclock) if c.overclock in OVERCLOCK_VALUES else 0
            c.overclock = OVERCLOCK_VALUES[(idx + delta) % len(OVERCLOCK_VALUES)]

    def _start_game_capture(self, key: str, slot: int, clear_warning: bool = True) -> None:
        self.cfg_capturing = True
        self.cfg_capture_key = key
        self.cfg_capture_slot = slot
        if key == "ctrl_quit":
            self.cfg_capture_deadline = time.monotonic() + 5.0
        if clear_warning:
            self.cfg_warning = ""
        self.poller.arm_capture()
        self._dirty = True

    def _start_sequential_capture(self, slot: int) -> None:
        if self.cfg_draft is None:
            return
        self._pad_all_game_actions()
        keys = [k for kind, k, _ in self.cfg_rows if kind == "bind"]
        if not keys:
            return
        self.cfg_seq_backup = {k: list(v) for k, v in self.cfg_draft.actions.items()}
        self.cfg_seq_keys = keys
        self.cfg_seq_slot = slot
        self.cfg_seq_idx = 0
        self.cfg_seq_active = True
        # Clear target column across all bind rows so later old keys never trigger false duplicates.
        for k in keys:
            self._pad_action_slot(k)
            self.cfg_draft.actions[k][slot] = Binding(BIND_NONE, 0)
        self.cfg_row_idx = 1
        self.cfg_col_idx = slot
        self._start_game_capture(keys[0], slot, clear_warning=True)

    def _cancel_sequential_capture(self, reason: str = "Sequential setup cancelled.") -> None:
        if self.cfg_draft is not None and self.cfg_seq_backup:
            self.cfg_draft.actions = {k: list(v) for k, v in self.cfg_seq_backup.items()}
            self._pad_all_game_actions()
        self.cfg_seq_active = False
        self.cfg_seq_keys = []
        self.cfg_seq_idx = 0
        self.cfg_seq_backup = {}
        self.cfg_capturing = False
        self.cfg_warning = ""
        self.poller.cancel_capture()
        self.poller.sync_baseline(True)
        self.show_toast(reason, COL_AMBER)
        self._dirty = True

    def _finish_game_capture(self, b: Binding) -> None:
        self.cfg_capturing = False
        self.poller.sync_baseline(True)
        allow_esc = (self.cfg_capture_key == "ctrl_quit")
        if not allow_esc and b.kind == BIND_KEY and b.code == VK_ESCAPE:
            if self.cfg_seq_active:
                self._cancel_sequential_capture()
            return
        if b.kind == BIND_KEY:
            reason = reserved_hotkey_reason(b.code, allow_escape=allow_esc)
            if reason is not None:
                self.cfg_warning = f"Key '{b.to_display()}' is reserved ({reason}) and cannot be assigned."
                if self.cfg_seq_active:
                    self._start_game_capture(self.cfg_capture_key, self.cfg_capture_slot, clear_warning=False)
                return
        dup_lbl = self._find_duplicate_binding(b, self.cfg_capture_key, self.cfg_capture_slot)
        if dup_lbl is not None:
            self.cfg_warning = f"'{b.to_display()}' is already assigned to '{dup_lbl}'. Choose a different input."
            if self.cfg_seq_active:
                self._start_game_capture(self.cfg_capture_key, self.cfg_capture_slot, clear_warning=False)
            return

        assert self.cfg_draft is not None
        self._pad_action_slot(self.cfg_capture_key)
        self.cfg_draft.actions[self.cfg_capture_key][self.cfg_capture_slot] = b
        self.cfg_warning = ""

        if self.cfg_seq_active:
            self.cfg_seq_idx += 1
            if self.cfg_seq_idx < len(self.cfg_seq_keys):
                self.cfg_row_idx = 1 + self.cfg_seq_idx
                self.cfg_col_idx = self.cfg_seq_slot
                self._start_game_capture(self.cfg_seq_keys[self.cfg_seq_idx], self.cfg_seq_slot, clear_warning=True)
            else:
                slot_num = self.cfg_seq_slot + 1
                self.cfg_seq_active = False
                self.cfg_seq_keys = []
                self.cfg_seq_idx = 0
                self.cfg_seq_backup = {}
                self.show_toast(f"Slot {slot_num} sequential setup complete! Save to apply.", COL_EMERALD)

    def _handle_game_cfg_actions(self, actions: set[str]) -> None:
        if "nav_back" in actions:
            self.screen = SCREEN_DETAIL
            return
        total = len(self.cfg_rows)
        if "nav_up" in actions:
            self.cfg_row_idx = (self.cfg_row_idx - 1) % (total + 1)
            if self.cfg_row_idx == total:
                self.cfg_col_idx = min(self.cfg_col_idx, 2)
            else:
                self.cfg_col_idx = min(self.cfg_col_idx, 1)
        if "nav_down" in actions:
            self.cfg_row_idx = (self.cfg_row_idx + 1) % (total + 1)
            if self.cfg_row_idx == total:
                self.cfg_col_idx = min(self.cfg_col_idx, 2)
            else:
                self.cfg_col_idx = min(self.cfg_col_idx, 1)

        if self.cfg_row_idx == total:
            if "nav_left" in actions:
                self.cfg_col_idx = (self.cfg_col_idx - 1) % 3
            if "nav_right" in actions:
                self.cfg_col_idx = (self.cfg_col_idx + 1) % 3
            if "nav_select" in actions:
                self._activate_game_cfg_footer(self.cfg_col_idx)
            return

        kind, key, _ = self.cfg_rows[self.cfg_row_idx]
        if kind == "seq_hdr":
            if "nav_left" in actions or "nav_right" in actions:
                self.cfg_col_idx = 1 - self.cfg_col_idx
            if "nav_select" in actions:
                self._start_sequential_capture(self.cfg_col_idx)
        elif kind == "bind":
            if "nav_left" in actions or "nav_right" in actions:
                self.cfg_col_idx = 1 - self.cfg_col_idx
            if "nav_select" in actions:
                self._start_game_capture(key, self.cfg_col_idx)
        else:
            if "nav_left" in actions:
                self._cycle_setting(key, -1)
            if "nav_right" in actions or "nav_select" in actions:
                self._cycle_setting(key, 1)

    def _activate_game_cfg_footer(self, idx: int) -> None:
        if self.active_entry is None or self.cfg_draft is None:
            return
        if idx == 0:  # Save & Back
            save_game_config(self.active_entry.spec, self.cfg_draft)
            self.active_game_cfg = self.cfg_draft
            self.show_toast(f"Saved {self.active_entry.spec.effective_cfg_path}", COL_EMERALD)
            self.screen = SCREEN_DETAIL
        elif idx == 1:  # Reset Defaults
            self.cfg_draft = GameConfig(actions=default_game_actions(self.active_entry.spec))
            self._pad_all_game_actions()
            self.cfg_warning = ""
            self.show_toast("Reset to defaults (save to apply).", COL_AMBER)
        elif idx == 2:  # Cancel
            self.screen = SCREEN_DETAIL

    # ---- Screen 4: Launcher Controls ----

    def _start_launcher_capture(self, key: str, slot: int) -> None:
        self.lcfg_capturing = True
        self.lcfg_capture_key = key
        self.lcfg_capture_slot = slot
        self.lcfg_capture_deadline = time.monotonic() + 5.0
        self.poller.arm_capture()
        self._dirty = True

    def _finish_launcher_capture(self, b: Binding) -> None:
        self.lcfg_capturing = False
        self.poller.sync_baseline(True)
        assert self.lcfg_draft is not None
        binds = list(self.lcfg_draft.actions.get(self.lcfg_capture_key, []))
        while len(binds) < self.lcfg_capture_slot + 1:
            binds.append(Binding(BIND_NONE, 0))
        binds[self.lcfg_capture_slot] = b
        cleaned: List[Binding] = []
        for x in binds:
            if not x.is_none() and x not in cleaned:
                cleaned.append(x)
        self.lcfg_draft.actions[self.lcfg_capture_key] = cleaned[:MAX_BINDS]
        self._dirty = True

    def _handle_launcher_cfg_actions(self, actions: set[str]) -> None:
        if "nav_back" in actions:
            self.screen = SCREEN_INDEX
            return
        total = len(LAUNCHER_ACTIONS)
        if "nav_up" in actions:
            self.lcfg_row_idx = (self.lcfg_row_idx - 1) % (total + 1)
            self.lcfg_col_idx = min(self.lcfg_col_idx, 2 if self.lcfg_row_idx == total else 1)
        if "nav_down" in actions:
            self.lcfg_row_idx = (self.lcfg_row_idx + 1) % (total + 1)
            self.lcfg_col_idx = min(self.lcfg_col_idx, 2 if self.lcfg_row_idx == total else 1)
        if self.lcfg_row_idx == total:
            if "nav_left" in actions:
                self.lcfg_col_idx = (self.lcfg_col_idx - 1) % 3
            if "nav_right" in actions:
                self.lcfg_col_idx = (self.lcfg_col_idx + 1) % 3
            if "nav_select" in actions:
                self._activate_launcher_cfg_footer(self.lcfg_col_idx)
        else:
            if "nav_left" in actions or "nav_right" in actions:
                self.lcfg_col_idx = 1 - self.lcfg_col_idx
            if "nav_select" in actions:
                self._start_launcher_capture(LAUNCHER_ACTIONS[self.lcfg_row_idx][0], self.lcfg_col_idx)

    def _activate_launcher_cfg_footer(self, idx: int) -> None:
        if self.lcfg_draft is None:
            return
        if idx == 0:  # Save & Back
            self.launcher_cfg = self.lcfg_draft
            save_launcher_config(self.launcher_cfg)
            self.show_toast(f"Saved {LAUNCHER_CFG_PATH.as_posix()}", COL_EMERALD)
            self.screen = SCREEN_INDEX
        elif idx == 1:  # Reset Defaults
            self.lcfg_draft = LauncherConfig(actions=default_launcher_actions())
            self.show_toast("Reset launcher controls (save to apply).", COL_AMBER)
        elif idx == 2:  # Cancel
            self.screen = SCREEN_INDEX

    # -----------------------------------------------------------------------
    # GDI Drawing Helpers
    # -----------------------------------------------------------------------

    def _fill_rect(self, hdc: HDC, x1: int, y1: int, x2: int, y2: int, color: int) -> None:
        r = RECT(int(x1), int(y1), int(x2), int(y2))
        user32.FillRect(hdc, ctypes.byref(r), self.gdi.brush(color))

    def _round_box(
        self, hdc: HDC, x1: int, y1: int, x2: int, y2: int,
        fill: int, border: int, radius: int = 12, border_w: int = 1,
    ) -> None:
        gdi32.SelectObject(hdc, self.gdi.brush(fill))
        gdi32.SelectObject(hdc, self.gdi.pen(border, border_w))
        gdi32.RoundRect(hdc, int(x1), int(y1), int(x2), int(y2), radius, radius)

    def _text(
        self, hdc: HDC, text: str, x1: int, y1: int, x2: int, y2: int,
        color: int, px: int, weight: int = FW_NORMAL,
        flags: int = DT_LEFT | DT_VCENTER | DT_SINGLELINE,
        face: str = "Segoe UI",
    ) -> None:
        gdi32.SetBkMode(hdc, TRANSPARENT)
        gdi32.SetTextColor(hdc, color)
        gdi32.SelectObject(hdc, self.gdi.font(px, weight, face))
        r = RECT(int(x1), int(y1), int(x2), int(y2))
        user32.DrawTextW(hdc, text, -1, ctypes.byref(r), flags | DT_NOPREFIX)

    def _draw_button(
        self, hdc: HDC, x1: int, y1: int, x2: int, y2: int,
        label: str, selected: bool, cb: Callable[[], None],
        base_color: int = COL_BTN, sel_color: int = COL_BTN_SEL,
        text_color: int = COL_TEXT, px: int = 16, enabled: bool = True,
    ) -> None:
        if not enabled:
            fill = COL_BTN_DISABLED
            border = COL_BORDER
            tcol = COL_TEXT_MUTED
        elif selected:
            fill = sel_color
            border = COL_BORDER_SEL
            tcol = COL_TEXT
        else:
            fill = base_color
            border = COL_BORDER
            tcol = text_color
        self._round_box(hdc, x1, y1, x2, y2, fill, border, radius=10, border_w=2 if selected else 1)
        self._text(hdc, label, x1 + 6, y1, x2 - 6, y2, tcol, px, FW_SEMIBOLD, DT_CENTER | DT_VCENTER | DT_SINGLELINE)
        if enabled:
            self.hitboxes.append(HitBox(int(x1), int(y1), int(x2), int(y2), cb))

    def _draw_pill(
        self, hdc: HDC, x1: int, y1: int, x2: int, y2: int,
        label: str, fill: int, border: int, text_color: int, px: int = 12,
    ) -> None:
        self._round_box(hdc, x1, y1, x2, y2, fill, border, radius=12, border_w=1)
        self._text(hdc, label, x1 + 4, y1, x2 - 4, y2, text_color, px, FW_BOLD, DT_CENTER | DT_VCENTER | DT_SINGLELINE)

    # ---- Root renderer ----

    def _render(self, hdc: HDC) -> None:
        self.hitboxes.clear()
        w, h = self.width, self.height
        self._fill_rect(hdc, 0, 0, w, h, COL_BG)

        if self.screen == SCREEN_INDEX:
            self._render_index(hdc, w, h)
        elif self.screen == SCREEN_DETAIL:
            self._render_detail(hdc, w, h)
        elif self.screen == SCREEN_GAME_CFG:
            self._render_game_cfg(hdc, w, h)
        elif self.screen == SCREEN_LAUNCHER_CFG:
            self._render_launcher_cfg(hdc, w, h)

        if self.compile_job is not None:
            self._render_compile_overlay(hdc, w, h)

        if self.toast_text:
            tw = min(w - 80, max(280, len(self.toast_text) * 10 + 48))
            tx1 = (w - tw) // 2
            ty1 = 18
            self._round_box(hdc, tx1, ty1, tx1 + tw, ty1 + 42, COL_PANEL, self.toast_color, radius=10, border_w=2)
            self._text(hdc, self.toast_text, tx1 + 12, ty1, tx1 + tw - 12, ty1 + 42, self.toast_color, 15, FW_SEMIBOLD, DT_CENTER | DT_VCENTER | DT_SINGLELINE)

    # ---- Render Screen 1: Index ----

    def _render_index(self, hdc: HDC, w: int, h: int) -> None:
        s = min(w / 1280.0, h / 720.0)
        pad = int(32 * s)
        hdr_h = int(76 * s)
        ftr_h = int(84 * s)

        # Header
        self._fill_rect(hdc, 0, 0, w, hdr_h, COL_HEADER)
        self._fill_rect(hdc, 0, hdr_h - 1, w, hdr_h, COL_BORDER)
        self._text(hdc, "8-BIT ARCADE RECOMP", pad, 0, w // 2 + 120, hdr_h, COL_TEXT, int(26 * s), FW_BOLD)
        pad_label = "GAMEPAD READY" if self.poller.has_gamepad else "KEYBOARD"
        pad_col = COL_EMERALD if self.poller.has_gamepad else COL_TEXT_DIM
        info_txt = f"{len(self.games)} GAME{'S' if len(self.games) != 1 else ''} AVAILABLE   •   {pad_label}"
        self._text(hdc, info_txt, w // 2, 0, w - pad, hdr_h, pad_col, int(14 * s), FW_SEMIBOLD, DT_RIGHT | DT_VCENTER | DT_SINGLELINE)

        # Grid area
        gx1, gy1 = pad, hdr_h + int(22 * s)
        gx2, gy2 = w - pad, h - ftr_h - int(20 * s)
        gap = int(18 * s)
        items = self.page_slice()

        if not items:
            self._round_box(hdc, gx1, gy1 + 40, gx2, gy2 - 40, COL_CARD, COL_BORDER, radius=16)
            self._text(hdc, "NO COMPATIBLE ROMS FOUND", gx1 + 32, gy1 + 90, gx2 - 32, gy1 + 150, COL_AMBER, int(28 * s), FW_BOLD, DT_CENTER | DT_VCENTER | DT_SINGLELINE)
            self._text(
                hdc,
                "Place supported arcade ROM .zip files inside the 'roms/' folder and restart the launcher.",
                gx1 + 48, gy1 + 155, gx2 - 48, gy1 + 220, COL_TEXT_DIM, int(18 * s), FW_NORMAL, DT_CENTER | DT_WORDBREAK,
            )
        else:
            tw = (gx2 - gx1 - gap * (GRID_COLS - 1)) // GRID_COLS
            th = (gy2 - gy1 - gap * (GRID_ROWS - 1)) // GRID_ROWS
            for idx, entry in enumerate(items):
                r = idx // GRID_COLS
                c = idx % GRID_COLS
                tx1 = gx1 + c * (tw + gap)
                ty1 = gy1 + r * (th + gap)
                tx2 = tx1 + tw
                ty2 = ty1 + th
                selected = (self.index_zone == "grid" and self.grid_sel == idx)
                fill = COL_CARD_SEL if selected else COL_CARD
                border = COL_BORDER_SEL if selected else COL_BORDER
                self._round_box(hdc, tx1, ty1, tx2, ty2, fill, border, radius=14, border_w=3 if selected else 1)

                # Top subtle accent bar when focused
                if selected:
                    self._fill_rect(hdc, tx1 + 16, ty1 + 2, tx2 - 16, ty1 + 6, COL_CYAN)

                # Large Game Title
                name = entry.spec.display_name or entry.spec.title
                self._text(
                    hdc, name,
                    tx1 + int(18 * s), ty1 + int(16 * s),
                    tx2 - int(18 * s), ty1 + int(th * 0.50),
                    COL_TEXT, int(22 * s), FW_BOLD,
                    DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS,
                )

                # Large Set badge
                set_lbl = f"SET: {entry.spec.set_name or entry.spec.id}"
                self._text(
                    hdc, set_lbl,
                    tx1 + int(18 * s), ty1 + int(th * 0.52),
                    tx2 - int(18 * s), ty1 + int(th * 0.69),
                    COL_CYAN if selected else COL_AMBER, int(15 * s), FW_BOLD,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE, face="Consolas",
                )

                # Bottom meta + status pill
                meta = f"{entry.spec.year}  {entry.spec.manufacturer}" if entry.spec.year else entry.spec.cpu.upper()
                self._text(
                    hdc, meta,
                    tx1 + int(18 * s), ty2 - int(40 * s),
                    tx2 - int(112 * s), ty2 - int(12 * s),
                    COL_TEXT_DIM, int(12 * s), FW_NORMAL,
                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS,
                )
                pill_w = int(94 * s)
                pill_h = int(24 * s)
                if entry.is_compiled:
                    self._draw_pill(hdc, tx2 - pill_w - int(14 * s), ty2 - pill_h - int(14 * s), tx2 - int(14 * s), ty2 - int(14 * s), "COMPILED", COL_EMERALD_BG, COL_EMERALD, COL_EMERALD, int(11 * s))
                else:
                    self._draw_pill(hdc, tx2 - pill_w - int(14 * s), ty2 - pill_h - int(14 * s), tx2 - int(14 * s), ty2 - int(14 * s), "NOT BUILT", COL_AMBER_BG, COL_AMBER, COL_AMBER, int(11 * s))

                def _make_cb(e: GameEntry, i: int) -> Callable[[], None]:
                    def _cb() -> None:
                        self.index_zone = "grid"
                        self.grid_sel = i
                        self._open_detail(e)
                    return _cb

                self.hitboxes.append(HitBox(tx1, ty1, tx2, ty2, _make_cb(entry, idx)))

        # Bottom navigation bar
        fy1 = h - ftr_h
        self._fill_rect(hdc, 0, fy1, w, h, COL_HEADER)
        self._fill_rect(hdc, 0, fy1, w, fy1 + 1, COL_BORDER)
        by1 = fy1 + int(18 * s)
        by2 = h - int(18 * s)
        tp = self.total_pages()
        b_gap = int(10 * s)

        def bar_btn(slot: int, x: int, bw: int, label: str, enabled: bool = True, base: int = COL_BTN) -> int:
            sel = (self.index_zone == "bar" and self.bar_sel == slot)
            self._draw_button(
                hdc, x, by1, x + bw, by2, label, sel,
                lambda sl=slot: self._activate_bar_button(sl),
                base_color=base, px=int(14 * s), enabled=enabled,
            )
            return x + bw + b_gap

        x = pad
        x = bar_btn(0, x, int(110 * s), "|< First", enabled=(self.page > 0))
        x = bar_btn(1, x, int(110 * s), "< Prev", enabled=(self.page > 0))
        pg_w = int(140 * s)
        self._text(hdc, f"Page {self.page + 1} / {tp}", x, by1, x + pg_w, by2, COL_TEXT, int(15 * s), FW_BOLD, DT_CENTER | DT_VCENTER | DT_SINGLELINE)
        x += pg_w + b_gap
        x = bar_btn(2, x, int(110 * s), "Next >", enabled=(self.page + 1 < tp))
        x = bar_btn(3, x, int(110 * s), "Last >|", enabled=(self.page + 1 < tp))

        exit_w = int(108 * s)
        lctrl_w = int(196 * s)
        sel_lctrl = (self.index_zone == "bar" and self.bar_sel == 4)
        self._draw_button(
            hdc, w - pad - exit_w - b_gap - lctrl_w, by1, w - pad - exit_w - b_gap, by2,
            "Launcher Controls", sel_lctrl, lambda: self._activate_bar_button(4), px=int(14 * s),
        )
        sel_exit = (self.index_zone == "bar" and self.bar_sel == 5)
        self._draw_button(
            hdc, w - pad - exit_w, by1, w - pad, by2,
            "Exit", sel_exit, lambda: self._activate_bar_button(5), px=int(14 * s),
        )

    # ---- Render Screen 2: Game Detail ----

    def _render_detail(self, hdc: HDC, w: int, h: int) -> None:
        if self.active_entry is None:
            self.screen = SCREEN_INDEX
            return
        entry = self.active_entry
        spec = entry.spec
        cfg = self.active_game_cfg or load_game_config(spec)
        s = min(w / 1280.0, h / 720.0)
        pad = int(42 * s)
        hdr_h = int(124 * s)
        ftr_h = int(96 * s)

        # Header banner
        self._fill_rect(hdc, 0, 0, w, hdr_h, COL_HEADER)
        self._fill_rect(hdc, 0, hdr_h - 1, w, hdr_h, COL_BORDER)
        self._text(hdc, spec.display_name or spec.title, pad, int(18 * s), w - pad - 200, int(68 * s), COL_TEXT, int(36 * s), FW_BOLD)
        sub_line = f"{spec.year}  •  {spec.manufacturer}  •  Set: {spec.set_name or spec.id}  •  {spec.hardware or spec.cpu.upper()}"
        self._text(hdc, sub_line, pad, int(72 * s), w - pad - 200, hdr_h - int(16 * s), COL_CYAN, int(15 * s), FW_SEMIBOLD)

        pw, ph = int(158 * s), int(38 * s)
        if entry.is_compiled:
            self._draw_pill(hdc, w - pad - pw, int(42 * s), w - pad, int(42 * s) + ph, "COMPILED", COL_EMERALD_BG, COL_EMERALD, COL_EMERALD, int(14 * s))
        else:
            self._draw_pill(hdc, w - pad - pw, int(42 * s), w - pad, int(42 * s) + ph, "NOT BUILT", COL_AMBER_BG, COL_AMBER, COL_AMBER, int(14 * s))

        # Two side-by-side info cards
        cy1 = hdr_h + int(28 * s)
        cy2 = h - ftr_h - int(24 * s)
        gap = int(28 * s)
        cw = (w - pad * 2 - gap) // 2

        # Left card: Controls
        lx1, lx2 = pad, pad + cw
        self._round_box(hdc, lx1, cy1, lx2, cy2, COL_CARD, COL_BORDER, radius=14)
        self._text(hdc, "ASSIGNED CONTROLS", lx1 + int(24 * s), cy1 + int(16 * s), lx2 - int(24 * s), cy1 + int(50 * s), COL_AMBER, int(15 * s), FW_BOLD)
        self._fill_rect(hdc, lx1 + int(24 * s), cy1 + int(52 * s), lx2 - int(24 * s), cy1 + int(53 * s), COL_BORDER)
        y = cy1 + int(68 * s)
        row_h = max(int(28 * s), min(int(40 * s), (cy2 - y - int(20 * s)) // max(1, len(game_actions_for_spec(spec)))))
        for key, label in game_actions_for_spec(spec):
            b_str = format_binds_summary(cfg.actions.get(key, []))
            self._text(hdc, label, lx1 + int(24 * s), y, lx1 + cw // 2 + int(20 * s), y + row_h, COL_TEXT_DIM, int(15 * s), FW_NORMAL, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS)
            self._text(hdc, b_str, lx1 + cw // 2 + int(12 * s), y, lx2 - int(24 * s), y + row_h, COL_TEXT, int(15 * s), FW_SEMIBOLD, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, face="Consolas")
            y += row_h

        # Right card: Settings + Paths
        rx1, rx2 = lx2 + gap, w - pad
        self._round_box(hdc, rx1, cy1, rx2, cy2, COL_CARD, COL_BORDER, radius=14)
        self._text(hdc, "CURRENT SETTINGS", rx1 + int(24 * s), cy1 + int(16 * s), rx2 - int(24 * s), cy1 + int(50 * s), COL_AMBER, int(15 * s), FW_BOLD)
        self._fill_rect(hdc, rx1 + int(24 * s), cy1 + int(52 * s), rx2 - int(24 * s), cy1 + int(53 * s), COL_BORDER)
        settings_items: List[Tuple[str, str]] = [
            ("Fullscreen", "On" if cfg.fullscreen else "Off"),
            ("CRT Filter", CRT_LABELS.get(cfg.crt, "Curved")),
            ("VSync", VSYNC_LABELS.get(cfg.vsync, "60 Hz Sync")),
            ("Low-Latency", "On" if cfg.low_latency else "Off"),
            ("Audio", "On" if cfg.audio else "Off"),
            ("Lives / Bonus", f"{cfg.lives}  /  {cfg.bonus:,}"),
            ("Coinage", COINAGE_NAMES[cfg.coinage] if 0 <= cfg.coinage < len(COINAGE_NAMES) else "1C_1C"),
            ("Cabinet", "Upright" if cfg.cabinet else "Cocktail"),
        ]
        if spec.has_difficulty:
            settings_items.append(("Difficulty", DIFFICULTY_LABELS[cfg.difficulty]))
        if spec.has_overclock:
            settings_items.append(("CPU Overclock", f"{cfg.overclock}x"))
        settings_items.append(("Binary", spec.exe_name))
        settings_items.append(("Config", spec.effective_cfg_path))

        y = cy1 + int(68 * s)
        s_row_h = max(int(26 * s), min(int(36 * s), (cy2 - y - int(18 * s)) // max(1, len(settings_items))))
        for label, val in settings_items:
            self._text(hdc, label, rx1 + int(24 * s), y, rx1 + cw // 2, y + s_row_h, COL_TEXT_DIM, int(14 * s), FW_NORMAL)
            self._text(hdc, val, rx1 + cw // 2, y, rx2 - int(24 * s), y + s_row_h, COL_TEXT, int(14 * s), FW_SEMIBOLD, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, face="Consolas")
            y += s_row_h

        # Footer action bar
        fy1 = h - ftr_h
        self._fill_rect(hdc, 0, fy1, w, h, COL_HEADER)
        self._fill_rect(hdc, 0, fy1, w, fy1 + 1, COL_BORDER)
        btn_specs = [
            ("Play", COL_BTN_PLAY, _rgb(16, 163, 114)),
            ("Recompile" if entry.is_compiled else "Compile", COL_BTN, COL_BTN_SEL),
            ("Configure", COL_BTN, COL_BTN_SEL),
            ("Back", COL_BTN, COL_BTN_SEL),
        ]
        bw = int(190 * s)
        bh = int(52 * s)
        bgap = int(20 * s)
        total_bw = bw * 4 + bgap * 3
        bx = (w - total_bw) // 2
        by = fy1 + (ftr_h - bh) // 2
        for idx, (lbl, base_c, sel_c) in enumerate(btn_specs):
            self._draw_button(
                hdc, bx, by, bx + bw, by + bh, lbl, self.detail_btn == idx,
                lambda i=idx: self._activate_detail_button(i),
                base_color=base_c, sel_color=sel_c, px=int(18 * s),
            )
            bx += bw + bgap

    # ---- Render Screen 3: Game Configuration ----

    def _render_game_cfg(self, hdc: HDC, w: int, h: int) -> None:
        if self.active_entry is None or self.cfg_draft is None:
            self.screen = SCREEN_INDEX
            return
        spec = self.active_entry.spec
        cfg = self.cfg_draft
        s = min(w / 1280.0, h / 720.0)
        pad = int(42 * s)
        hdr_h = int(76 * s)
        ftr_h = int(80 * s)

        self._fill_rect(hdc, 0, 0, w, hdr_h, COL_HEADER)
        self._fill_rect(hdc, 0, hdr_h - 1, w, hdr_h, COL_BORDER)
        self._text(hdc, f"CONFIGURE  —  {spec.display_name or spec.title}", pad, 0, w - pad - 320, hdr_h, COL_TEXT, int(23 * s), FW_BOLD)
        self._text(hdc, "Enter: Bind/Cycle   •   Del: Clear Slot   •   Esc: Back", w - 480, 0, w - pad, hdr_h, COL_TEXT_DIM, int(13 * s), FW_NORMAL, DT_RIGHT | DT_VCENTER | DT_SINGLELINE)

        y_top = hdr_h + int(12 * s)
        if self.cfg_seq_active and 0 <= self.cfg_seq_idx < len(self.cfg_seq_keys):
            banner_h = int(42 * s)
            cur_key = self.cfg_seq_keys[self.cfg_seq_idx]
            cur_label = next((lbl for knd, k, lbl in self.cfg_rows if knd == "bind" and k == cur_key), cur_key)
            hint = "Esc allowed here • Wait 5s or click to finish" if cur_key == "ctrl_quit" else "Esc: Cancel wizard"
            banner_txt = f"SEQUENTIAL SETUP (SLOT {self.cfg_seq_slot + 1}) — Step {self.cfg_seq_idx + 1}/{len(self.cfg_seq_keys)}: Press input for '{cur_label}'   ({hint})"
            self._round_box(hdc, pad, y_top, w - pad, y_top + banner_h, COL_CARD_SEL, COL_CYAN, radius=10, border_w=2)
            self._text(hdc, banner_txt, pad + int(16 * s), y_top, w - pad - int(16 * s), y_top + banner_h, COL_CYAN, int(14 * s), FW_BOLD, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS)
            y_top += banner_h + int(10 * s)

        legend_h = int(52 * s)
        legend_y2 = h - ftr_h - int(10 * s)
        legend_y1 = legend_y2 - legend_h
        warn_h = int(28 * s) if self.cfg_warning else 0
        warn_gap = int(6 * s) if self.cfg_warning else 0

        list_y1 = y_top
        list_y2 = legend_y1 - warn_h - warn_gap - int(12 * s)
        row_h = int(36 * s)
        visible_rows = max(4, (list_y2 - list_y1) // row_h)
        total = len(self.cfg_rows)

        if self.cfg_row_idx < total:
            if self.cfg_row_idx < self.cfg_scroll:
                self.cfg_scroll = self.cfg_row_idx
            elif self.cfg_row_idx >= self.cfg_scroll + visible_rows:
                self.cfg_scroll = self.cfg_row_idx - visible_rows + 1
        self.cfg_scroll = max(0, min(max(0, total - visible_rows), self.cfg_scroll))

        self._round_box(hdc, pad, list_y1 - 6, w - pad, list_y2 + 6, COL_CARD, COL_BORDER, radius=12)

        slot_w = int(190 * s)
        slot_gap = int(14 * s)
        sx1 = w - pad - int(22 * s) - slot_w * 2 - slot_gap

        y = list_y1
        for idx in range(self.cfg_scroll, min(total, self.cfg_scroll + visible_rows)):
            kind, key, label = self.cfg_rows[idx]
            is_row_sel = (self.cfg_row_idx == idx)
            if is_row_sel:
                self._fill_rect(hdc, pad + 8, y + 2, w - pad - 8, y + row_h - 2, COL_CARD_SEL)

            if kind == "seq_hdr":
                self._text(hdc, "[WIZ] ", pad + int(20 * s), y, pad + int(86 * s), y + row_h, COL_EMERALD, int(12 * s), FW_BOLD, face="Consolas")
                self._text(hdc, label, pad + int(86 * s), y, w // 2, y + row_h, COL_TEXT if is_row_sel else COL_TEXT_DIM, int(14 * s), FW_BOLD if is_row_sel else FW_SEMIBOLD)
                for slot in (0, 1):
                    bx1 = sx1 + slot * (slot_w + slot_gap)
                    bx2 = bx1 + slot_w
                    selected = (is_row_sel and self.cfg_col_idx == slot)
                    def _mk_seq_cb(sl: int) -> Callable[[], None]:
                        def _cb() -> None:
                            self.cfg_row_idx = 0
                            self.cfg_col_idx = sl
                            self._start_sequential_capture(sl)
                        return _cb
                    self._draw_button(
                        hdc, bx1, y + 3, bx2, y + row_h - 3,
                        f"Bind All (Slot {slot + 1})", selected, _mk_seq_cb(slot),
                        base_color=_rgb(15, 76, 117), sel_color=COL_BTN_SEL,
                        text_color=COL_TEXT, px=int(13 * s),
                    )
            elif kind == "bind":
                self._text(hdc, "[KEY] ", pad + int(20 * s), y, pad + int(86 * s), y + row_h, COL_CYAN, int(12 * s), FW_BOLD, face="Consolas")
                self._text(hdc, label, pad + int(86 * s), y, w // 2, y + row_h, COL_TEXT if is_row_sel else COL_TEXT_DIM, int(14 * s), FW_SEMIBOLD if is_row_sel else FW_NORMAL)
                binds = cfg.actions.get(key, [])
                for slot in (0, 1):
                    bx1 = sx1 + slot * (slot_w + slot_gap)
                    bx2 = bx1 + slot_w
                    lbl = binds[slot].to_display() if slot < len(binds) else "—"
                    if self.cfg_capturing and self.cfg_capture_key == key and self.cfg_capture_slot == slot:
                        if key == "ctrl_quit":
                            rem = max(0.0, self.cfg_capture_deadline - time.monotonic())
                            lbl = f"Press input ({rem:.0f}s)..."
                        else:
                            lbl = "Press input..."
                    selected = (is_row_sel and self.cfg_col_idx == slot)
                    def _mk_bind_cb(ri: int, sl: int, k: str) -> Callable[[], None]:
                        def _cb() -> None:
                            self.cfg_row_idx = ri
                            self.cfg_col_idx = sl
                            self._start_game_capture(k, sl)
                        return _cb
                    self._draw_button(hdc, bx1, y + 3, bx2, y + row_h - 3, lbl, selected, _mk_bind_cb(idx, slot, key), px=int(13 * s))
            else:
                self._text(hdc, "[SET] ", pad + int(20 * s), y, pad + int(86 * s), y + row_h, COL_AMBER, int(12 * s), FW_BOLD, face="Consolas")
                self._text(hdc, label, pad + int(86 * s), y, w // 2, y + row_h, COL_TEXT if is_row_sel else COL_TEXT_DIM, int(14 * s), FW_SEMIBOLD if is_row_sel else FW_NORMAL)
                val_txt = f"<   {self._setting_value_label(key, cfg)}   >"
                vx1 = w - pad - int(22 * s) - int(280 * s)
                vx2 = w - pad - int(22 * s)
                def _mk_cyc_cb(ri: int, k: str) -> Callable[[], None]:
                    def _cb() -> None:
                        self.cfg_row_idx = ri
                        self._cycle_setting(k, 1)
                    return _cb
                self._draw_button(hdc, vx1, y + 3, vx2, y + row_h - 3, val_txt, is_row_sel, _mk_cyc_cb(idx, key), px=int(13 * s))
            y += row_h

        if self.cfg_warning:
            wy = legend_y1 - warn_h - warn_gap
            self._text(hdc, self.cfg_warning, pad, wy, w - pad, wy + warn_h, COL_RED, int(13 * s), FW_SEMIBOLD, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS)

        # Always-visible Reserved Hotkeys legend
        self._round_box(hdc, pad, legend_y1, w - pad, legend_y2, COL_PANEL, COL_BORDER, radius=10)
        line1 = "RESERVED HOTKEYS:  P: Pause/Resume   •   M: Mute   •   F2: Hard Reset   •   F5: Quicksave   •   F9: Quickload"
        line2 = "F6: Cycle CRT   •   F11: Fullscreen   •   F12: Screenshot   •   Esc: Quit (only for Quit to Launcher)"
        mid_ly = legend_y1 + legend_h // 2
        self._text(hdc, line1, pad + int(16 * s), legend_y1 + int(3 * s), w - pad - int(16 * s), mid_ly, COL_AMBER, int(12 * s), FW_SEMIBOLD, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS)
        self._text(hdc, line2, pad + int(16 * s), mid_ly, w - pad - int(16 * s), legend_y2 - int(3 * s), COL_TEXT_DIM, int(12 * s), FW_NORMAL, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS)

        # Footer
        fy1 = h - ftr_h
        self._fill_rect(hdc, 0, fy1, w, h, COL_HEADER)
        self._fill_rect(hdc, 0, fy1, w, fy1 + 1, COL_BORDER)
        footer_btns = [("Save & Back", COL_BTN_PLAY, _rgb(16, 163, 114)), ("Reset Defaults", COL_BTN, COL_BTN_SEL), ("Cancel", COL_BTN, COL_BTN_SEL)]
        bw, bh, bgap = int(200 * s), int(46 * s), int(20 * s)
        bx = (w - (bw * 3 + bgap * 2)) // 2
        by = fy1 + (ftr_h - bh) // 2
        for i, (lbl, bc, sc) in enumerate(footer_btns):
            sel = (self.cfg_row_idx == total and self.cfg_col_idx == i)
            self._draw_button(hdc, bx, by, bx + bw, by + bh, lbl, sel, lambda ii=i: self._activate_game_cfg_footer(ii), base_color=bc, sel_color=sc, px=int(15 * s))
            bx += bw + bgap

    # ---- Render Screen 4: Launcher Controls ----

    def _render_launcher_cfg(self, hdc: HDC, w: int, h: int) -> None:
        if self.lcfg_draft is None:
            self.screen = SCREEN_INDEX
            return
        cfg = self.lcfg_draft
        s = min(w / 1280.0, h / 720.0)
        pad = int(60 * s)
        hdr_h = int(84 * s)
        ftr_h = int(92 * s)

        self._fill_rect(hdc, 0, 0, w, hdr_h, COL_HEADER)
        self._fill_rect(hdc, 0, hdr_h - 1, w, hdr_h, COL_BORDER)
        self._text(hdc, "LAUNCHER CONTROLS", pad, 0, w // 2, hdr_h, COL_TEXT, int(26 * s), FW_BOLD)
        self._text(hdc, "Supports Keyboard + XInput / WinMM Gamepad", w // 2, 0, w - pad, hdr_h, COL_CYAN, int(14 * s), FW_SEMIBOLD, DT_RIGHT | DT_VCENTER | DT_SINGLELINE)

        total = len(LAUNCHER_ACTIONS)
        cy1 = hdr_h + int(28 * s)
        cy2 = h - ftr_h - int(24 * s)
        self._round_box(hdc, pad, cy1, w - pad, cy2, COL_CARD, COL_BORDER, radius=14)
        row_h = min(int(52 * s), (cy2 - cy1 - int(24 * s)) // max(1, total))
        y = cy1 + int(12 * s)
        for idx, (key, label) in enumerate(LAUNCHER_ACTIONS):
            is_row_sel = (self.lcfg_row_idx == idx)
            if is_row_sel:
                self._fill_rect(hdc, pad + 12, y + 3, w - pad - 12, y + row_h - 3, COL_CARD_SEL)
            self._text(hdc, label, pad + int(28 * s), y, w // 2, y + row_h, COL_TEXT if is_row_sel else COL_TEXT_DIM, int(17 * s), FW_SEMIBOLD if is_row_sel else FW_NORMAL)
            binds = cfg.actions.get(key, [])
            slot_w = int(200 * s)
            gap = int(16 * s)
            sx1 = w - pad - int(28 * s) - slot_w * 2 - gap
            for slot in (0, 1):
                bx1 = sx1 + slot * (slot_w + gap)
                bx2 = bx1 + slot_w
                lbl = binds[slot].to_display() if slot < len(binds) else "—"
                if self.lcfg_capturing and self.lcfg_capture_key == key and self.lcfg_capture_slot == slot:
                    rem = max(0.0, self.lcfg_capture_deadline - time.monotonic())
                    lbl = f"Press input ({rem:.0f}s)..."
                sel = (is_row_sel and self.lcfg_col_idx == slot)
                def _mk_lcb(ri: int, sl: int, k: str) -> Callable[[], None]:
                    def _cb() -> None:
                        self.lcfg_row_idx = ri
                        self.lcfg_col_idx = sl
                        self._start_launcher_capture(k, sl)
                    return _cb
                self._draw_button(hdc, bx1, y + 6, bx2, y + row_h - 6, lbl, sel, _mk_lcb(idx, slot, key), px=int(14 * s))
            y += row_h

        fy1 = h - ftr_h
        self._fill_rect(hdc, 0, fy1, w, h, COL_HEADER)
        self._fill_rect(hdc, 0, fy1, w, fy1 + 1, COL_BORDER)
        footer_btns = [("Save & Back", COL_BTN_PLAY, _rgb(16, 163, 114)), ("Reset Defaults", COL_BTN, COL_BTN_SEL), ("Cancel", COL_BTN, COL_BTN_SEL)]
        bw, bh, bgap = int(200 * s), int(48 * s), int(20 * s)
        bx = (w - (bw * 3 + bgap * 2)) // 2
        by = fy1 + (ftr_h - bh) // 2
        for i, (lbl, bc, sc) in enumerate(footer_btns):
            sel = (self.lcfg_row_idx == total and self.lcfg_col_idx == i)
            self._draw_button(hdc, bx, by, bx + bw, by + bh, lbl, sel, lambda ii=i: self._activate_launcher_cfg_footer(ii), base_color=bc, sel_color=sc, px=int(16 * s))
            bx += bw + bgap

    # ---- Render Compile Overlay ----

    def _render_compile_overlay(self, hdc: HDC, w: int, h: int) -> None:
        assert self.compile_job is not None
        running, success, rc, elapsed, logs = self.compile_job.snapshot()
        s = min(w / 1280.0, h / 720.0)
        mx1, my1 = int(120 * s), int(96 * s)
        mx2, my2 = w - int(120 * s), h - int(96 * s)
        self._round_box(hdc, mx1, my1, mx2, my2, COL_OVERLAY, COL_CYAN if running else (COL_EMERALD if success else COL_RED), radius=16, border_w=3)
        if running:
            dots = "." * (1 + int(elapsed * 2) % 3)
            title = f"COMPILING  {self.compile_job.spec.display_name}{dots}   ({elapsed:.1f}s)"
            tcol = COL_CYAN
        elif success:
            title = f"BUILD SUCCEEDED  ({elapsed:.1f}s)  —  Press Enter or Click to Continue"
            tcol = COL_EMERALD
        else:
            title = f"BUILD FAILED (exit {rc})  —  Press Enter / Esc or Click to Close"
            tcol = COL_RED
        self._text(hdc, title, mx1 + int(28 * s), my1 + int(18 * s), mx2 - int(28 * s), my1 + int(62 * s), tcol, int(20 * s), FW_BOLD)
        self._fill_rect(hdc, mx1 + int(28 * s), my1 + int(66 * s), mx2 - int(28 * s), my1 + int(67 * s), COL_BORDER)
        ly = my1 + int(82 * s)
        lh = int(26 * s)
        for line in logs:
            if ly + lh > my2 - int(22 * s):
                break
            lcol = COL_RED if "[ERROR]" in line else (COL_EMERALD if "[OK]" in line else COL_TEXT_DIM)
            self._text(hdc, line, mx1 + int(28 * s), ly, mx2 - int(28 * s), ly + lh, lcol, int(13 * s), FW_NORMAL, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS, face="Consolas")
            ly += lh


# ---------------------------------------------------------------------------
# Smoke Test & CLI Entry Point
# ---------------------------------------------------------------------------

def run_smoke_test() -> int:
    """Create window, render all 4 screens, test ROM filter/sort & config roundtrip."""
    app = ArcadeLauncher(windowed=True)
    try:
        app.create_window()
        # Verify ROM filtering & alphabetical sorting
        names = [e.spec.display_name.lower() for e in app.games]
        assert names == sorted(names), f"Games not sorted alphabetically: {names}"
        print(f"[SMOKE] Available ROMs detected: {len(app.games)} (sorted alphabetically)")

        # Verify config roundtrip in temp file
        if app.games:
            sample_spec = app.games[0].spec
            with tempfile.TemporaryDirectory() as td:
                tmp_cfg = Path(td) / f"{sample_spec.id}.cfg"
                orig = load_game_config(sample_spec)
                orig.lives = 5
                orig.crt = 2
                save_game_config(sample_spec, orig, tmp_cfg)
                assert tmp_cfg.is_file()
                text = tmp_cfg.read_text(encoding="utf-8")
                assert "lives = 5" in text and "crt = 2" in text
                l_cfg = LauncherConfig(actions=default_launcher_actions())
                tmp_lcfg = Path(td) / "launcher.cfg"
                save_launcher_config(l_cfg, tmp_lcfg)
                loaded_lcfg = load_launcher_config(tmp_lcfg)
                assert loaded_lcfg.actions["nav_up"] == l_cfg.actions["nav_up"]
            print("[SMOKE] Config roundtrip passed")

        # Render all 4 screens to backbuffer without errors
        ps = PAINTSTRUCT()
        hdc = user32.BeginPaint(app.hwnd, ctypes.byref(ps))
        mem_dc = app.gdi.ensure_backbuffer(hdc, app.width, app.height)

        app.screen = SCREEN_INDEX
        app._render(mem_dc)

        if app.games:
            app._open_detail(app.games[0])
            app._render(mem_dc)

            app._open_game_cfg(app.games[0])
            app._render(mem_dc)

            # Verify RESERVED_HOTKEY_INFO covers all RESERVED_GAME_VKS
            info_vks = {vk for vk, _, _ in RESERVED_HOTKEY_INFO}
            assert info_vks == set(RESERVED_GAME_VKS), f"Mismatch: {info_vks} vs {RESERVED_GAME_VKS}"

            # Verify sequential capture validation (reserved + duplicate + completion)
            app._start_sequential_capture(0)
            assert app.cfg_seq_active and app.cfg_seq_idx == 0
            app._render(mem_dc)

            # Step 0: reject reserved key P
            app._finish_game_capture(Binding(BIND_KEY, ord("P")))
            assert app.cfg_seq_active and app.cfg_seq_idx == 0
            assert "Pause" in app.cfg_warning, app.cfg_warning

            # Step 0: accept KEY_A
            app._finish_game_capture(Binding(BIND_KEY, ord("A")))
            assert app.cfg_seq_active and app.cfg_seq_idx == 1

            # Step 1: reject duplicate KEY_A
            app._finish_game_capture(Binding(BIND_KEY, ord("A")))
            assert app.cfg_seq_active and app.cfg_seq_idx == 1
            assert "already assigned" in app.cfg_warning, app.cfg_warning

            # Complete remaining steps with unique keys (avoiding any existing Slot 2 keys)
            used = {
                b for k, bl in app.cfg_draft.actions.items()
                for b in bl if not b.is_none()
            }
            candidates = [
                Binding(BIND_KEY, ord(c))
                for c in "BDFGHIJKLNOQRSTUVWXYZ0123456789"
                if ord(c) not in RESERVED_GAME_VKS
            ]
            while app.cfg_seq_active:
                cur_key = app.cfg_seq_keys[app.cfg_seq_idx]
                if cur_key == "ctrl_quit":
                    app._finish_game_capture(Binding(BIND_KEY, VK_ESCAPE))
                else:
                    pick = next(c for c in candidates if c not in used)
                    used.add(pick)
                    app._finish_game_capture(pick)
            assert not app.cfg_seq_active
            print("[SMOKE] Sequential capture validation passed (reserved + duplicate + Esc quit)")

        app._open_launcher_controls()
        app._render(mem_dc)

        user32.EndPaint(app.hwnd, ctypes.byref(ps))
        print("[SMOKE] Rendered all 4 screens cleanly")
    finally:
        app.destroy_window()
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="8-bit Arcade Recomp Fullscreen Launcher")
    parser.add_argument("--windowed", action="store_true", help="Launch in a 1280x720 window instead of fullscreen")
    parser.add_argument("--smoke-test", action="store_true", help="Run automated smoke test and exit")
    args = parser.parse_args(argv)

    if args.smoke_test:
        return run_smoke_test()

    app = ArcadeLauncher(windowed=args.windowed)
    return app.run()


if __name__ == "__main__":
    raise SystemExit(main())
