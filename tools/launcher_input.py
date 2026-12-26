"""Zero-dependency ctypes keyboard + XInput + WinMM input poller for launcher.py."""

from __future__ import annotations

import ctypes
from ctypes import wintypes
import time
from typing import Dict, Set

from tools.launcher_cfg import (
    BIND_JOY,
    BIND_KEY,
    BIND_XPAD,
    JOY_DIR_DOWN,
    JOY_DIR_LEFT,
    JOY_DIR_RIGHT,
    JOY_DIR_UP,
    VK_CONTROL,
    VK_MENU,
    VK_SHIFT,
    XPAD_A,
    XPAD_B,
    XPAD_BACK,
    XPAD_DOWN,
    XPAD_LB,
    XPAD_LEFT,
    XPAD_LS,
    XPAD_RB,
    XPAD_RIGHT,
    XPAD_RS,
    XPAD_RS_DOWN,
    XPAD_RS_LEFT,
    XPAD_RS_RIGHT,
    XPAD_RS_UP,
    XPAD_START,
    XPAD_UP,
    XPAD_X,
    XPAD_Y,
    Binding,
    LauncherConfig,
)

# Repeat timing (seconds)
REPEAT_INITIAL_DELAY = 0.35
REPEAT_INTERVAL = 0.11
XPAD_DEADZONE = 8000

_XPAD_BITS = (
    XPAD_UP, XPAD_DOWN, XPAD_LEFT, XPAD_RIGHT,
    XPAD_START, XPAD_BACK, XPAD_LS, XPAD_RS,
    XPAD_LB, XPAD_RB, XPAD_A, XPAD_B, XPAD_X, XPAD_Y,
    XPAD_RS_UP, XPAD_RS_DOWN, XPAD_RS_LEFT, XPAD_RS_RIGHT,
)

# Virtual keys we scan for keyboard bindings (skip generic mouse buttons 0x01-0x06
# and left/right duplicate modifiers since config.c uses generic VK_SHIFT/CONTROL/MENU).
_SCAN_VKS = tuple(
    vk for vk in range(0x08, 0xDF)
    if vk not in (0x0A, 0x0B, 0x0E, 0x0F, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A,
                  0x1C, 0x1D, 0x1E, 0x1F, 0x5B, 0x5C, 0x5D, 0x5E, 0x5F,
                  0x90, 0x91, 0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5)
)


class _XInputGamepad(ctypes.Structure):
    _fields_ = [
        ("wButtons", wintypes.WORD),
        ("bLeftTrigger", wintypes.BYTE),
        ("bRightTrigger", wintypes.BYTE),
        ("sThumbLX", ctypes.c_short),
        ("sThumbLY", ctypes.c_short),
        ("sThumbRX", ctypes.c_short),
        ("sThumbRY", ctypes.c_short),
    ]


class _XInputState(ctypes.Structure):
    _fields_ = [
        ("dwPacketNumber", wintypes.DWORD),
        ("Gamepad", _XInputGamepad),
    ]


class _JoyCapsA(ctypes.Structure):
    _fields_ = [
        ("wMid", wintypes.WORD),
        ("wPid", wintypes.WORD),
        ("szPname", ctypes.c_char * 32),
        ("wXmin", wintypes.UINT),
        ("wXmax", wintypes.UINT),
        ("wYmin", wintypes.UINT),
        ("wYmax", wintypes.UINT),
        ("wZmin", wintypes.UINT),
        ("wZmax", wintypes.UINT),
        ("wNumButtons", wintypes.UINT),
        ("wPeriodMin", wintypes.UINT),
        ("wPeriodMax", wintypes.UINT),
        ("wRmin", wintypes.UINT),
        ("wRmax", wintypes.UINT),
        ("wUmin", wintypes.UINT),
        ("wUmax", wintypes.UINT),
        ("wVmin", wintypes.UINT),
        ("wVmax", wintypes.UINT),
        ("wCaps", wintypes.UINT),
        ("wMaxAxes", wintypes.UINT),
        ("wNumAxes", wintypes.UINT),
        ("wMaxButtons", wintypes.UINT),
        ("szRegKey", ctypes.c_char * 32),
        ("szOEMVxD", ctypes.c_char * 260),
    ]


class _JoyInfoEx(ctypes.Structure):
    _fields_ = [
        ("dwSize", wintypes.DWORD),
        ("dwFlags", wintypes.DWORD),
        ("dwXpos", wintypes.DWORD),
        ("dwYpos", wintypes.DWORD),
        ("dwZpos", wintypes.DWORD),
        ("dwRpos", wintypes.DWORD),
        ("dwUpos", wintypes.DWORD),
        ("dwVpos", wintypes.DWORD),
        ("dwButtons", wintypes.DWORD),
        ("dwButtonNumber", wintypes.DWORD),
        ("dwPOV", wintypes.DWORD),
        ("dwReserved1", wintypes.DWORD),
        ("dwReserved2", wintypes.DWORD),
    ]


_JOYSTICKID1 = 0
_JOYERR_NOERROR = 0
_JOY_RETURNALL = 0x00FF
_JOY_POVCENTERED = 0xFFFF


class InputPoller:
    """Polls keyboard, XInput, and WinMM joysticks with repeat & capture support."""

    def __init__(self) -> None:
        self._user32 = ctypes.windll.user32
        self._user32.GetAsyncKeyState.argtypes = [ctypes.c_int]
        self._user32.GetAsyncKeyState.restype = ctypes.c_short

        self._winmm = ctypes.windll.winmm
        self._winmm.joyGetDevCapsA.argtypes = [ctypes.c_size_t, ctypes.POINTER(_JoyCapsA), wintypes.UINT]
        self._winmm.joyGetDevCapsA.restype = wintypes.UINT
        self._winmm.joyGetPosEx.argtypes = [wintypes.UINT, ctypes.POINTER(_JoyInfoEx)]
        self._winmm.joyGetPosEx.restype = wintypes.UINT

        self._xinput_get_state = None
        for dll_name in ("xinput1_4.dll", "xinput9_1_0.dll", "xinput1_3.dll"):
            try:
                dll = ctypes.WinDLL(dll_name)
                fn = dll.XInputGetState
                fn.argtypes = [wintypes.DWORD, ctypes.POINTER(_XInputState)]
                fn.restype = wintypes.DWORD
                self._xinput_get_state = fn
                break
            except (OSError, AttributeError):
                continue

        self._xpad_connected = False
        self._xpad_cooldown = 0.0
        self._xpad_mask = 0

        self._joy_connected = False
        self._joy_cooldown = 0.0
        self._joy_mask = 0
        self._joy_x_min = 0
        self._joy_x_max = 65535
        self._joy_y_min = 0
        self._joy_y_max = 65535

        self._prev_down: Set[Binding] = set()
        self._action_held_since: Dict[str, float] = {}
        self._action_next_repeat: Dict[str, float] = {}
        self._capture_armed = False
        self._capture_wait_release = False

        self.xpad_name = ""
        self.joy_name = ""
        self._probe_devices(time.monotonic())

    @property
    def has_gamepad(self) -> bool:
        return self._xpad_connected or self._joy_connected

    def on_device_change(self) -> None:
        self._xpad_cooldown = 0.0
        self._joy_cooldown = 0.0

    def _probe_devices(self, now: float) -> None:
        if self._xinput_get_state is not None and now >= self._xpad_cooldown:
            st = _XInputState()
            rc = self._xinput_get_state(0, ctypes.byref(st))
            if rc == 0:
                self._xpad_connected = True
                self.xpad_name = "XInput Pad"
                self._xpad_mask = self._extract_xpad_mask(st.Gamepad)
            else:
                self._xpad_connected = False
                self._xpad_mask = 0
                self._xpad_cooldown = now + 2.0

        if now >= self._joy_cooldown:
            jc = _JoyCapsA()
            if self._winmm.joyGetDevCapsA(_JOYSTICKID1, ctypes.byref(jc), ctypes.sizeof(jc)) == _JOYERR_NOERROR:
                self._joy_connected = True
                self._joy_x_min = jc.wXmin
                self._joy_x_max = jc.wXmax
                self._joy_y_min = jc.wYmin
                self._joy_y_max = jc.wYmax
                self.joy_name = jc.szPname.decode("ascii", errors="replace").strip() or "Joystick"
            else:
                self._joy_connected = False
                self._joy_mask = 0
                self._joy_cooldown = now + 2.0

    @staticmethod
    def _extract_xpad_mask(gp: _XInputGamepad) -> int:
        mask = int(gp.wButtons)
        if gp.sThumbLX < -XPAD_DEADZONE:
            mask |= XPAD_LEFT
        elif gp.sThumbLX > XPAD_DEADZONE:
            mask |= XPAD_RIGHT
        if gp.sThumbLY > XPAD_DEADZONE:
            mask |= XPAD_UP
        elif gp.sThumbLY < -XPAD_DEADZONE:
            mask |= XPAD_DOWN
        if gp.sThumbRX < -XPAD_DEADZONE:
            mask |= XPAD_RS_LEFT
        elif gp.sThumbRX > XPAD_DEADZONE:
            mask |= XPAD_RS_RIGHT
        if gp.sThumbRY > XPAD_DEADZONE:
            mask |= XPAD_RS_UP
        elif gp.sThumbRY < -XPAD_DEADZONE:
            mask |= XPAD_RS_DOWN
        return mask

    def _poll_gamepad_masks(self, now: float) -> None:
        if self._xinput_get_state is not None:
            if self._xpad_connected or now >= self._xpad_cooldown:
                st = _XInputState()
                rc = self._xinput_get_state(0, ctypes.byref(st))
                if rc == 0:
                    self._xpad_connected = True
                    self.xpad_name = "XInput Pad"
                    self._xpad_mask = self._extract_xpad_mask(st.Gamepad)
                else:
                    self._xpad_connected = False
                    self._xpad_mask = 0
                    self._xpad_cooldown = now + 2.0

        if self._joy_connected or now >= self._joy_cooldown:
            ji = _JoyInfoEx()
            ji.dwSize = ctypes.sizeof(ji)
            ji.dwFlags = _JOY_RETURNALL
            rc = self._winmm.joyGetPosEx(_JOYSTICKID1, ctypes.byref(ji))
            if rc == _JOYERR_NOERROR:
                self._joy_connected = True
                mask = int(ji.dwButtons) & 0xFFFF
                xr = self._joy_x_max - self._joy_x_min
                yr = self._joy_y_max - self._joy_y_min
                if xr > 0:
                    x_mid = (self._joy_x_min + self._joy_x_max) / 2.0
                    if ji.dwXpos < x_mid - xr * 0.30:
                        mask |= JOY_DIR_LEFT
                    elif ji.dwXpos > x_mid + xr * 0.30:
                        mask |= JOY_DIR_RIGHT
                if yr > 0:
                    y_mid = (self._joy_y_min + self._joy_y_max) / 2.0
                    if ji.dwYpos < y_mid - yr * 0.30:
                        mask |= JOY_DIR_UP
                    elif ji.dwYpos > y_mid + yr * 0.30:
                        mask |= JOY_DIR_DOWN
                if ji.dwPOV != _JOY_POVCENTERED and ji.dwPOV < 36000:
                    pov = ji.dwPOV
                    if pov <= 6750 or pov >= 29250:
                        mask |= JOY_DIR_UP
                    if 2250 <= pov <= 15750:
                        mask |= JOY_DIR_RIGHT
                    if 11250 <= pov <= 24750:
                        mask |= JOY_DIR_DOWN
                    if 20250 <= pov <= 33750:
                        mask |= JOY_DIR_LEFT
                self._joy_mask = mask
            else:
                self._joy_connected = False
                self._joy_mask = 0
                self._joy_cooldown = now + 2.0

    def get_pressed_bindings(self, is_focused: bool) -> Set[Binding]:
        now = time.monotonic()
        if not is_focused:
            self._action_held_since.clear()
            self._action_next_repeat.clear()
            return set()

        self._poll_gamepad_masks(now)
        down: Set[Binding] = set()

        for vk in _SCAN_VKS:
            if self._user32.GetAsyncKeyState(vk) & 0x8000:
                down.add(Binding(BIND_KEY, vk))
        for vk in (VK_SHIFT, VK_CONTROL, VK_MENU):
            if self._user32.GetAsyncKeyState(vk) & 0x8000:
                down.add(Binding(BIND_KEY, vk))

        if self._xpad_connected and self._xpad_mask:
            for bit in _XPAD_BITS:
                if self._xpad_mask & bit:
                    down.add(Binding(BIND_XPAD, bit))

        # Avoid duplicate WinMM reports for an XInput pad when XInput is active.
        if self._joy_connected and self._joy_mask and not self._xpad_connected:
            for bit in range(16):
                if self._joy_mask & (1 << bit):
                    down.add(Binding(BIND_JOY, 1 << bit))
            for dbit in (JOY_DIR_UP, JOY_DIR_DOWN, JOY_DIR_LEFT, JOY_DIR_RIGHT):
                if self._joy_mask & dbit:
                    down.add(Binding(BIND_JOY, dbit))

        return down

    def sync_baseline(self, is_focused: bool = True) -> None:
        self._prev_down = self.get_pressed_bindings(is_focused)
        self._action_held_since.clear()
        self._action_next_repeat.clear()

    def poll_actions(self, cfg: LauncherConfig, is_focused: bool) -> Set[str]:
        """Return launcher actions triggered this tick (edge + repeat for navigation)."""
        now = time.monotonic()
        down = self.get_pressed_bindings(is_focused)
        triggered: Set[str] = set()
        repeatable = {"nav_up", "nav_down", "nav_left", "nav_right", "nav_next_page", "nav_prev_page"}

        for action, binds in cfg.actions.items():
            active = any(b in down for b in binds if not b.is_none())
            if active:
                if action not in self._action_held_since:
                    self._action_held_since[action] = now
                    self._action_next_repeat[action] = now + REPEAT_INITIAL_DELAY
                    triggered.add(action)
                elif action in repeatable and now >= self._action_next_repeat[action]:
                    self._action_next_repeat[action] = now + REPEAT_INTERVAL
                    triggered.add(action)
            else:
                self._action_held_since.pop(action, None)
                self._action_next_repeat.pop(action, None)

        self._prev_down = down
        return triggered

    def arm_capture(self) -> None:
        """Prepare to capture the next newly pressed binding after release."""
        self._capture_armed = True
        self._capture_wait_release = True

    def cancel_capture(self) -> None:
        self._capture_armed = False
        self._capture_wait_release = False

    def poll_capture(self, is_focused: bool) -> Binding | None:
        """Return the first newly pressed Binding once previously held inputs release."""
        if not self._capture_armed:
            return None
        down = self.get_pressed_bindings(is_focused)
        if not is_focused:
            return None
        if self._capture_wait_release:
            if not down:
                self._capture_wait_release = False
                self._prev_down = set()
            else:
                self._prev_down = down
            return None

        fresh = down - self._prev_down
        self._prev_down = down
        if not fresh:
            return None

        # Prefer gamepad input if both somehow fire on the same tick, else deterministic order.
        ordered = sorted(fresh, key=lambda b: (0 if b.kind in (BIND_XPAD, BIND_JOY) else 1, b.code))
        chosen = ordered[0]
        self._capture_armed = False
        self._capture_wait_release = False
        return chosen
