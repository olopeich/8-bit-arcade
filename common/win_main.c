#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif

#include <windows.h>
#include <mmsystem.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cpu_host.h"
#include "config.h"
#include "crt_gl.h"
#include "game_api.h"

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t cpu_magic;
    uint32_t cpu_size;

    /* Remaining cycles in the interrupted frame for exact VBlank/IRQ/NMI timing */
    uint64_t remain_frame_cyc;

    /* Window geometry (used when auto-resuming across recompile) */
    int32_t  has_wnd_rect;
    int32_t  wnd_x;
    int32_t  wnd_y;
    int32_t  wnd_w;
    int32_t  wnd_h;
    int32_t  fullscreen;

    /* Size of game-specific state blob immediately following CPU state */
    uint32_t blob_size;
} CommonSaveHeader;

static const GameDriver *g_drv = NULL;
static const CpuHost    *g_cpu = NULL;
static DkongConfig       g_cfg;
static DkongPadState     g_pad;
static DkongCrt          g_crt;
static int               g_crt_ok = 0;
static int               g_crt_mode = DKONG_CRT_CURVED;

static uint8_t g_keys[256];

static int      g_wizard_active = 0;
static int      g_wizard_has_key = 0;
static uint32_t g_wizard_last_vk = 0;
static char     g_wizard_text[1024];

static HWND            g_hwnd = NULL;
static int             g_running = 1;
static int             g_quit_armed = 0;
static int             g_paused = 0;
static int             g_fullscreen = 0;
static int             g_has_focus = 1;
static int             g_cursor_hidden = 0;
static WINDOWPLACEMENT g_wp_prev;

static void update_cursor_visibility(void) {
    int should_hide = (g_fullscreen && g_has_focus && g_hwnd != NULL);
    if (should_hide && !g_cursor_hidden) {
        while (ShowCursor(FALSE) >= 0) {}
        SetCursor(NULL);
        g_cursor_hidden = 1;
    } else if (!should_hide && g_cursor_hidden) {
        while (ShowCursor(TRUE) < 0) {}
        SetCursor(LoadCursorA(NULL, IDC_ARROW));
        g_cursor_hidden = 0;
    }
}

static uint64_t    g_next_frame_cyc = 0;
static uint64_t    g_pending_frame_cyc = 0;
static int         g_has_pending_frame = 0;
static const char *g_missing_path_ref = "faltantes.txt";

static void machine_reset(const char *missing_path) {
    g_cpu->reset(g_drv, &g_cfg, missing_path);
    g_next_frame_cyc = 0;
    g_pending_frame_cyc = 0;
    g_has_pending_frame = 0;
}

static void toggle_fullscreen(HWND hwnd) {
    DWORD style = (DWORD)GetWindowLongPtrA(hwnd, GWL_STYLE);
    if (!g_fullscreen) {
        MONITORINFO mi;
        mi.cbSize = sizeof(mi);
        g_wp_prev.length = sizeof(g_wp_prev);
        if (GetWindowPlacement(hwnd, &g_wp_prev) &&
            GetMonitorInfoA(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &mi)) {
            SetWindowLongPtrA(hwnd, GWL_STYLE, (LONG_PTR)(style & ~(DWORD)WS_OVERLAPPEDWINDOW));
            SetWindowPos(hwnd, HWND_TOP,
                         mi.rcMonitor.left, mi.rcMonitor.top,
                         mi.rcMonitor.right - mi.rcMonitor.left,
                         mi.rcMonitor.bottom - mi.rcMonitor.top,
                         SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
            g_fullscreen = 1;
        }
    } else {
        SetWindowLongPtrA(hwnd, GWL_STYLE, (LONG_PTR)(style | (DWORD)WS_OVERLAPPEDWINDOW));
        SetWindowPlacement(hwnd, &g_wp_prev);
        SetWindowPos(hwnd, NULL, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        g_fullscreen = 0;
    }
    update_cursor_visibility();
}

static int save_state(const char *path, uint64_t remain_frame_cyc, int save_window) {
    size_t cpu_sz = g_cpu->cpu_state_size;
    size_t blob_sz = g_drv->state_size();
    uint8_t *cpu_buf = (uint8_t *)malloc(cpu_sz > 0 ? cpu_sz : 1);
    uint8_t *blob = (uint8_t *)malloc(blob_sz > 0 ? blob_sz : 1);
    if (!cpu_buf || !blob) {
        free(cpu_buf);
        free(blob);
        return 0;
    }
    if (!g_cpu->save_cpu(cpu_buf, cpu_sz) || !g_drv->save_state(blob, blob_sz)) {
        free(cpu_buf);
        free(blob);
        return 0;
    }

    CommonSaveHeader hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = g_drv->state_magic;
    hdr.version = g_drv->state_version;
    hdr.cpu_magic = g_cpu->cpu_magic;
    hdr.cpu_size = (uint32_t)cpu_sz;
    hdr.remain_frame_cyc = remain_frame_cyc;
    hdr.blob_size = (uint32_t)blob_sz;

    if (save_window && g_hwnd) {
        hdr.fullscreen = g_fullscreen;
        if (!g_fullscreen) {
            RECT rc;
            if (GetWindowRect(g_hwnd, &rc)) {
                hdr.has_wnd_rect = 1;
                hdr.wnd_x = rc.left;
                hdr.wnd_y = rc.top;
                hdr.wnd_w = rc.right - rc.left;
                hdr.wnd_h = rc.bottom - rc.top;
            }
        }
    }

    FILE *fp = fopen(path, "wb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Could not save state to '%s'\n", path);
        free(cpu_buf);
        free(blob);
        return 0;
    }
    int ok = (fwrite(&hdr, 1, sizeof(hdr), fp) == sizeof(hdr)) &&
             (cpu_sz == 0 || fwrite(cpu_buf, 1, cpu_sz, fp) == cpu_sz) &&
             (blob_sz == 0 || fwrite(blob, 1, blob_sz, fp) == blob_sz);
    fclose(fp);
    free(cpu_buf);
    free(blob);
    if (!ok) {
        fprintf(stderr, "[ERROR] Incomplete state write to '%s'\n", path);
        return 0;
    }
    return 1;
}

static int load_state(const char *path, uint64_t *out_remain_cyc, int restore_window) {
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        fprintf(stderr, "[ERROR] Could not open state '%s'\n", path);
        return 0;
    }
    CommonSaveHeader hdr;
    if (fread(&hdr, 1, sizeof(hdr), fp) != sizeof(hdr)) {
        fclose(fp);
        fprintf(stderr, "[ERROR] Invalid size in state '%s'\n", path);
        return 0;
    }
    size_t expected_cpu = g_cpu->cpu_state_size;
    size_t expected_blob = g_drv->state_size();
    if (hdr.magic != g_drv->state_magic || hdr.version != g_drv->state_version ||
        hdr.cpu_magic != g_cpu->cpu_magic || hdr.cpu_size != expected_cpu ||
        hdr.blob_size != expected_blob) {
        fclose(fp);
        fprintf(stderr, "[ERROR] Invalid header or version in state '%s'\n", path);
        return 0;
    }

    uint8_t *cpu_buf = (uint8_t *)malloc(expected_cpu > 0 ? expected_cpu : 1);
    uint8_t *blob = (uint8_t *)malloc(expected_blob > 0 ? expected_blob : 1);
    if (!cpu_buf || !blob) {
        free(cpu_buf);
        free(blob);
        fclose(fp);
        return 0;
    }
    if ((expected_cpu > 0 && fread(cpu_buf, 1, expected_cpu, fp) != expected_cpu) ||
        (expected_blob > 0 && fread(blob, 1, expected_blob, fp) != expected_blob)) {
        free(cpu_buf);
        free(blob);
        fclose(fp);
        fprintf(stderr, "[ERROR] Truncated state blob in '%s'\n", path);
        return 0;
    }
    fclose(fp);

    int ok = g_cpu->load_cpu(g_drv, &g_cfg, g_missing_path_ref,
                             cpu_buf, expected_cpu, blob, expected_blob);
    free(cpu_buf);
    free(blob);
    if (!ok) {
        return 0;
    }

    if (out_remain_cyc) {
        *out_remain_cyc = hdr.remain_frame_cyc;
    }

    if (restore_window && g_hwnd) {
        if (hdr.fullscreen && !g_fullscreen) {
            toggle_fullscreen(g_hwnd);
        } else if (!hdr.fullscreen && g_fullscreen) {
            toggle_fullscreen(g_hwnd);
        }
        if (!hdr.fullscreen && hdr.has_wnd_rect && hdr.wnd_w > 0 && hdr.wnd_h > 0) {
            SetWindowPos(g_hwnd, NULL, hdr.wnd_x, hdr.wnd_y, hdr.wnd_w, hdr.wnd_h,
                         SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE);
        }
    }

    g_cpu->render_frame(g_drv);
    return 1;
}

static void update_inputs(void) {
    dkong_pad_poll(&g_pad);
    if (g_hwnd && GetForegroundWindow() == g_hwnd) {
        int quit_now = (g_cfg.actions[DK_ACT_QUIT].count > 0)
                           ? dkong_action_pressed(&g_cfg, DK_ACT_QUIT, g_keys, &g_pad)
                           : (g_keys[VK_ESCAPE] != 0);
        if (!quit_now) {
            g_quit_armed = 1;
        } else if (g_quit_armed) {
            g_running = 0;
        }
    }
    GameInputs in;
    in.right   = (uint8_t)dkong_action_pressed(&g_cfg, DK_ACT_RIGHT,  g_keys, &g_pad);
    in.left    = (uint8_t)dkong_action_pressed(&g_cfg, DK_ACT_LEFT,   g_keys, &g_pad);
    in.up      = (uint8_t)dkong_action_pressed(&g_cfg, DK_ACT_UP,     g_keys, &g_pad);
    in.down    = (uint8_t)dkong_action_pressed(&g_cfg, DK_ACT_DOWN,   g_keys, &g_pad);
    in.jump    = (g_drv->num_buttons < 0 || (g_drv->twin_stick && g_drv->num_buttons < 1))
                     ? 0u
                     : (uint8_t)dkong_action_pressed(&g_cfg, DK_ACT_JUMP, g_keys, &g_pad);
    in.coin    = (uint8_t)dkong_action_pressed(&g_cfg, DK_ACT_COIN,   g_keys, &g_pad);
    in.start1  = (uint8_t)dkong_action_pressed(&g_cfg, DK_ACT_START1, g_keys, &g_pad);
    in.start2  = (uint8_t)dkong_action_pressed(&g_cfg, DK_ACT_START2, g_keys, &g_pad);
    in.button2 = (g_drv->num_buttons >= 2)
                     ? (uint8_t)dkong_action_pressed(&g_cfg, DK_ACT_BTN2, g_keys, &g_pad)
                     : 0u;
    in.button3 = (g_drv->num_buttons >= 3)
                     ? (uint8_t)dkong_action_pressed(&g_cfg, DK_ACT_BTN3, g_keys, &g_pad)
                     : 0u;
    in.r_right = g_drv->twin_stick
                     ? (uint8_t)dkong_action_pressed(&g_cfg, DK_ACT_R_RIGHT, g_keys, &g_pad)
                     : 0u;
    in.r_left  = g_drv->twin_stick
                     ? (uint8_t)dkong_action_pressed(&g_cfg, DK_ACT_R_LEFT,  g_keys, &g_pad)
                     : 0u;
    in.r_up    = g_drv->twin_stick
                     ? (uint8_t)dkong_action_pressed(&g_cfg, DK_ACT_R_UP,    g_keys, &g_pad)
                     : 0u;
    in.r_down  = g_drv->twin_stick
                     ? (uint8_t)dkong_action_pressed(&g_cfg, DK_ACT_R_DOWN,  g_keys, &g_pad)
                     : 0u;
    g_drv->set_inputs(&in);
}

static void draw_wizard_hdc(HWND hwnd, HDC hdc) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    FillRect(hdc, &rc, (HBRUSH)GetStockObject(BLACK_BRUSH));

    HFONT font = (HFONT)GetStockObject(OEM_FIXED_FONT);
    HFONT old_font = (HFONT)SelectObject(hdc, font);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(255, 255, 255));

    RECT tr = rc;
    tr.left += 28;
    tr.right -= 28;
    tr.top += 32;
    tr.bottom -= 20;
    DrawTextA(hdc, g_wizard_text, -1, &tr, DT_LEFT | DT_WORDBREAK);

    SelectObject(hdc, old_font);
}

static const char *crt_mode_name(int mode) {
    switch (mode) {
        case DKONG_CRT_CURVED: return "CRT curved";
        case DKONG_CRT_FLAT:   return "CRT flat";
        default:               return "off";
    }
}

static void present_hdc(HWND hwnd, HDC hdc) {
    if (g_wizard_active) {
        draw_wizard_hdc(hwnd, hdc);
        return;
    }

    const uint32_t *fb = g_drv->get_framebuffer();
    if (g_crt_ok) {
        dkong_crt_render(&g_crt, hwnd, fb, g_drv->fb_w, g_drv->fb_h, g_crt_mode);
        return;
    }

    RECT rc;
    GetClientRect(hwnd, &rc);
    int cw = rc.right - rc.left;
    int ch = rc.bottom - rc.top;
    if (cw <= 0 || ch <= 0) {
        return;
    }

    int dw, dh;
    if (cw * g_drv->fb_h > ch * g_drv->fb_w) {
        dh = ch;
        dw = (ch * g_drv->fb_w) / g_drv->fb_h;
    } else {
        dw = cw;
        dh = (cw * g_drv->fb_h) / g_drv->fb_w;
    }
    int dx = (cw - dw) / 2;
    int dy = (ch - dh) / 2;

    HBRUSH black = (HBRUSH)GetStockObject(BLACK_BRUSH);
    if (dy > 0) {
        RECT r = { 0, 0, cw, dy };
        FillRect(hdc, &r, black);
        RECT r2 = { 0, dy + dh, cw, ch };
        FillRect(hdc, &r2, black);
    }
    if (dx > 0) {
        RECT r = { 0, dy, dx, dy + dh };
        FillRect(hdc, &r, black);
        RECT r2 = { dx + dw, dy, cw, dy + dh };
        FillRect(hdc, &r2, black);
    }

    dkong_crt_sw_present(hdc, dx, dy, dw, dh, fb, g_drv->fb_w, g_drv->fb_h, g_crt_mode);
}

static void present_frame(HWND hwnd) {
    if (g_crt_ok && !g_wizard_active) {
        dkong_crt_render(&g_crt, hwnd, g_drv->get_framebuffer(), g_drv->fb_w, g_drv->fb_h, g_crt_mode);
        return;
    }
    HDC hdc = GetDC(hwnd);
    if (hdc) {
        present_hdc(hwnd, hdc);
        ReleaseDC(hwnd, hdc);
    }
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CLOSE:
            g_running = 0;
            return 0;

        case WM_DESTROY:
            g_has_focus = 0;
            update_cursor_visibility();
            g_running = 0;
            PostQuitMessage(0);
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_SETCURSOR:
            if (g_fullscreen && g_has_focus && LOWORD(lp) == HTCLIENT) {
                SetCursor(NULL);
                return TRUE;
            }
            return DefWindowProcA(hwnd, msg, wp, lp);

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            present_hdc(hwnd, hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_SETFOCUS:
            g_has_focus = 1;
            update_cursor_visibility();
            return 0;

        case WM_KILLFOCUS:
            memset(g_keys, 0, sizeof(g_keys));
            g_has_focus = 0;
            update_cursor_visibility();
            return 0;

#ifdef WM_DEVICECHANGE
        case WM_DEVICECHANGE:
            dkong_pad_on_device_change(&g_pad);
            return DefWindowProcA(hwnd, msg, wp, lp);
#endif

        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            int repeat = ((lp & (1L << 30)) != 0);
            if (wp < 256) {
                g_keys[wp] = 1u;
            }
            if (g_wizard_active) {
                if (!repeat && !g_wizard_has_key) {
                    g_wizard_last_vk = (uint32_t)wp;
                    g_wizard_has_key = 1;
                }
                return 0;
            }
            if (!repeat) {
                if (wp == 'P') {
                    g_paused = !g_paused;
                    if (g_paused) {
                        g_drv->audio_clear_buffers();
                    }
                    return 0;
                }
                if (wp == 'M') {
                    int m = !g_drv->audio_is_muted();
                    g_drv->audio_set_muted(m);
                    if (m) {
                        g_drv->audio_clear_buffers();
                    }
                    return 0;
                }
                if (wp == VK_F2) {
                    machine_reset(g_missing_path_ref);
                    return 0;
                }
                if (wp == VK_F5) {
                    uint64_t cyc = g_cpu->get_cycles();
                    uint64_t remain = (g_next_frame_cyc > cyc) ? (g_next_frame_cyc - cyc) : 0;
                    if (save_state(g_drv->default_quicksave, remain, 0)) {
                        printf("[STATE] Quicksave written to '%s' (PC=0x%04X, cycles=%llu)\n",
                               g_drv->default_quicksave, (unsigned)g_cpu->get_pc(),
                               (unsigned long long)cyc);
                    }
                    return 0;
                }
                if (wp == VK_F6) {
                    if (g_crt_mode == DKONG_CRT_CURVED)    g_crt_mode = DKONG_CRT_FLAT;
                    else if (g_crt_mode == DKONG_CRT_FLAT) g_crt_mode = DKONG_CRT_OFF;
                    else                                   g_crt_mode = DKONG_CRT_CURVED;
                    printf("[VIDEO] CRT filter: %s\n", crt_mode_name(g_crt_mode));
                    present_frame(hwnd);
                    return 0;
                }
                if (wp == VK_F9) {
                    uint64_t remain = 0;
                    if (load_state(g_drv->default_quicksave, &remain, 0)) {
                        g_pending_frame_cyc = remain;
                        g_has_pending_frame = 1;
                        present_frame(hwnd);
                        printf("[STATE] Quicksave loaded from '%s' (PC=0x%04X, cycles=%llu)\n",
                               g_drv->default_quicksave, (unsigned)g_cpu->get_pc(),
                               (unsigned long long)g_cpu->get_cycles());
                    }
                    return 0;
                }
                if (wp == VK_F11 || (wp == VK_RETURN && (lp & (1L << 29)) != 0)) {
                    toggle_fullscreen(hwnd);
                    return 0;
                }
                if (wp == VK_F12) {
                    if (g_drv->save_ppm(g_drv->default_shot)) {
                        printf("[VIDEO] Screenshot saved to '%s'\n", g_drv->default_shot);
                    }
                    return 0;
                }
            }
            if (msg == WM_SYSKEYDOWN && wp == VK_F4) {
                return DefWindowProcA(hwnd, msg, wp, lp);
            }
            return 0;
        }

        case WM_KEYUP:
        case WM_SYSKEYUP:
            if (wp < 256) {
                g_keys[wp] = 0u;
            }
            return 0;

        default:
            return DefWindowProcA(hwnd, msg, wp, lp);
    }
}

static void pump_messages(void) {
    MSG msg;
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            g_running = 0;
            return;
        }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
}

static int any_input_held(void) {
    for (int i = 0; i < 256; i++) {
        if (g_keys[i]) return 1;
    }
    InputBinding dummy;
    dkong_pad_poll(&g_pad);
    return dkong_pad_detect_pressed(&g_pad, &dummy);
}

static int run_config_wizard(HWND hwnd, DkongConfig *cfg, const char *cfg_path) {
    DkongConfig defaults;
    dkong_config_defaults(&defaults);
    if (g_drv->twin_stick) {
        dkong_config_set_twin_stick_defaults(&defaults);
    }

    g_wizard_active = 1;
    printf("\n=== Initial Control Setup - %s (%s) ===\n", g_drv->title, cfg_path);
    printf("Press a key or gamepad button/direction for each action.\n");
    printf("Press ESC to keep the default value.\n");
    printf("Fixed hotkeys (non-redefinable): ESC, P, M, F2, F5, F6, F9, F11, F12\n\n");

    int active_acts[DK_ACT_COUNT];
    int active_count = 0;
    for (int a = 0; a < DK_ACT_COUNT; a++) {
        if (a == DK_ACT_JUMP && (g_drv->num_buttons < 0 || (g_drv->twin_stick && g_drv->num_buttons < 1))) {
            continue;
        }
        if (a == DK_ACT_BTN2 && g_drv->num_buttons < 2) {
            continue;
        }
        if (a == DK_ACT_BTN3 && g_drv->num_buttons < 3) {
            continue;
        }
        if ((a == DK_ACT_R_UP || a == DK_ACT_R_DOWN || a == DK_ACT_R_LEFT || a == DK_ACT_R_RIGHT) &&
            !g_drv->twin_stick) {
            continue;
        }
        if (a == DK_ACT_QUIT) {
            continue;
        }
        active_acts[active_count++] = a;
    }

    for (int step = 0; step < active_count; step++) {
        int act = active_acts[step];
        const char *label = dkong_action_label(act);
        if (act == DK_ACT_JUMP && g_drv->btn1_label && g_drv->btn1_label[0]) {
            label = g_drv->btn1_label;
        } else if (act == DK_ACT_BTN2 && g_drv->btn2_label && g_drv->btn2_label[0]) {
            label = g_drv->btn2_label;
        } else if (act == DK_ACT_BTN3 && g_drv->btn3_label && g_drv->btn3_label[0]) {
            label = g_drv->btn3_label;
        }
        char def_name[32];
        dkong_bind_to_name(defaults.actions[act].binds[0], def_name, (int)sizeof(def_name));
        char status_msg[192] = "";

        while (g_running && any_input_held()) {
            pump_messages();
            Sleep(10);
        }
        g_wizard_has_key = 0;

        printf("[%d/%d] %-16s (default: %s)... ", step + 1, active_count, label, def_name);
        fflush(stdout);

        for (;;) {
            snprintf(g_wizard_text, sizeof(g_wizard_text),
                     "INITIAL CONTROL SETUP - %s\r\n"
                     "File: %s\r\n\r\n"
                     "Step %d of %d\r\n\r\n"
                     "Press a key or gamepad button/direction for:\r\n"
                     "   >>>  %s  <<<\r\n\r\n"
                     "Default (press ESC to keep): %s\r\n\r\n"
                     "%s\r\n\r\n"
                     "Fixed application hotkeys (NON-redefinable):\r\n"
                     "  ESC: Quit      P: Pause       M: Mute\r\n"
                     "  F2 : Reset     F5/F9: Save/Load\r\n"
                     "  F6 : CRT Filter\r\n"
                     "  F11: Fullscreen  F12: Screenshot PPM\r\n",
                     g_drv->title, cfg_path, step + 1, active_count,
                     label, def_name, status_msg);
            present_frame(hwnd);

            while (g_running) {
                pump_messages();
                if (!g_running) {
                    g_wizard_active = 0;
                    return 0;
                }

                if (g_wizard_has_key) {
                    uint32_t vk = g_wizard_last_vk;
                    g_wizard_has_key = 0;

                    if (vk == VK_ESCAPE) {
                        cfg->actions[act] = defaults.actions[act];
                        printf("default (%s)\n", def_name);
                        goto next_action;
                    }
                    if (dkong_is_reserved_vk(vk)) {
                        InputBinding tmp = { BIND_KEY, vk };
                        char rname[32];
                        dkong_bind_to_name(tmp, rname, (int)sizeof(rname));
                        snprintf(status_msg, sizeof(status_msg),
                                 "WARNING: '%s' is reserved by the application. Choose another key.", rname);
                        break;
                    }

                    InputBinding chosen = { BIND_KEY, vk };
                    char cname[32];
                    dkong_bind_to_name(chosen, cname, (int)sizeof(cname));
                    cfg->actions[act].binds[0] = chosen;
                    cfg->actions[act].count = 1;
                    printf("%s\n", cname);
                    goto next_action;
                }

                InputBinding pad_b;
                dkong_pad_poll(&g_pad);
                if (dkong_pad_detect_pressed(&g_pad, &pad_b)) {
                    char pname[32];
                    dkong_bind_to_name(pad_b, pname, (int)sizeof(pname));
                    cfg->actions[act].binds[0] = pad_b;
                    cfg->actions[act].count = 1;
                    printf("%s\n", pname);
                    goto next_action;
                }

                Sleep(10);
            }
        }
    next_action:
        continue;
    }

    while (g_running && any_input_held()) {
        pump_messages();
        Sleep(10);
    }

    g_wizard_active = 0;
    if (dkong_config_save_ex4(cfg, cfg_path, g_drv->title,
                              g_drv->num_buttons, g_drv->btn1_label, g_drv->btn2_label,
                              g_drv->btn3_label, g_drv->has_difficulty, g_drv->has_overclock,
                              g_drv->twin_stick)) {
        printf("[CFG] Configuration saved to '%s'.\n\n", cfg_path);
    }
    return 1;
}

/* Hybrid wait until QPC target tick: Sleep(1) while >2ms remain, then spin-wait */
static void win_wait_until(LARGE_INTEGER freq, double target_tick) {
    double sleep_thresh = (double)freq.QuadPart * 0.002;
    LARGE_INTEGER now;

    for (;;) {
        QueryPerformanceCounter(&now);
        double remain = target_tick - (double)now.QuadPart;
        if (remain <= 0.0) {
            break;
        }
        if (remain > sleep_thresh) {
            Sleep(1);
            pump_messages();
            if (!g_running) {
                break;
            }
        }
    }
}

/* Hybrid frame pacing: Sleep(1) while >2ms remain, then QPC spin-wait */
static void win_throttle(LARGE_INTEGER freq, double frame_ticks, double *next_tick) {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    double cur = (double)now.QuadPart;

    double max_lag = (double)freq.QuadPart * 0.1;
    if (cur - *next_tick > max_lag) {
        *next_tick = cur;
    }

    *next_tick += frame_ticks;
    win_wait_until(freq, *next_tick);
}

static int query_display_hz(void) {
    DEVMODEA dm;
    memset(&dm, 0, sizeof(dm));
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency >= 24) {
        return (int)dm.dmDisplayFrequency;
    }
    return 60;
}

static void print_usage(const char *prog) {
    printf("Usage: %s [--config FILE] [--setup] [--no-wizard]\n"
           "          [--rom-dir DIR] [--missing FILE] [--scale 1..6]\n"
           "          [--fullscreen | --windowed] [--crt 0|1|2] [--vsync 0|1|2]\n"
           "          [--low-latency 0|1] [--save-on-missing FILE] [--resume FILE]\n"
           "          [--no-audio] [--overclock 1..4] [--test-frames N] [--dump-screen FILE]\n", prog);
    printf("Fixed application hotkeys (NON-redefinable):\n");
    printf("  Pause          : P\n");
    printf("  Mute           : M\n");
    printf("  Reset          : F2\n");
    printf("  Quicksave/Load : F5 / F9 (%s)\n", g_drv->default_quicksave);
    printf("  CRT Filter     : F6 (curved / flat / off)\n");
    printf("  Fullscreen     : F11 or Alt+Enter\n");
    printf("  Screenshot PPM : F12 (%s)\n", g_drv->default_shot);
    printf("  Quit           : Esc\n");
}

int main(int argc, char **argv) {
    g_drv = game_get_driver();
    g_cpu = arcade_get_cpu_host();

    const char *rom_dir = g_drv->default_rom_dir;
    const char *cfg_path = g_drv->default_cfg;
    const char *missing_path = g_drv->default_missing;
    const char *save_on_missing = NULL;
    const char *resume_path = NULL;
    const char *dump_screen_path = NULL;
    int cli_scale = -1;
    int cli_fullscreen = -1;
    int cli_crt = -1;
    int cli_vsync = -1;
    int cli_low_latency = -1;
    int cli_no_audio = 0;
    int cli_overclock = -1;
    int test_frames = 0;
    int force_setup = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--rom-dir") == 0 && i + 1 < argc) {
            rom_dir = argv[++i];
        } else if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
            cfg_path = argv[++i];
        } else if (strcmp(argv[i], "--setup") == 0) {
            force_setup = 1;
        } else if (strcmp(argv[i], "--no-wizard") == 0) {
            /* Legacy no-op: wizard now runs only with --setup */
        } else if (strcmp(argv[i], "--missing") == 0 && i + 1 < argc) {
            missing_path = argv[++i];
        } else if (strcmp(argv[i], "--save-on-missing") == 0 && i + 1 < argc) {
            save_on_missing = argv[++i];
        } else if (strcmp(argv[i], "--resume") == 0 && i + 1 < argc) {
            resume_path = argv[++i];
        } else if (strcmp(argv[i], "--scale") == 0 && i + 1 < argc) {
            cli_scale = atoi(argv[++i]);
            if (cli_scale < 1) cli_scale = 1;
            if (cli_scale > 6) cli_scale = 6;
        } else if (strcmp(argv[i], "--fullscreen") == 0) {
            cli_fullscreen = 1;
        } else if (strcmp(argv[i], "--windowed") == 0) {
            cli_fullscreen = 0;
        } else if (strcmp(argv[i], "--crt") == 0 && i + 1 < argc) {
            cli_crt = atoi(argv[++i]);
            if (cli_crt < 0) cli_crt = 0;
            if (cli_crt > 2) cli_crt = 2;
        } else if (strcmp(argv[i], "--vsync") == 0 && i + 1 < argc) {
            cli_vsync = atoi(argv[++i]);
            if (cli_vsync < 0) cli_vsync = 0;
            if (cli_vsync > 2) cli_vsync = 2;
        } else if (strcmp(argv[i], "--low-latency") == 0 && i + 1 < argc) {
            cli_low_latency = atoi(argv[++i]) ? 1 : 0;
        } else if (strcmp(argv[i], "--dump-screen") == 0 && i + 1 < argc) {
            dump_screen_path = argv[++i];
        } else if (strcmp(argv[i], "--no-audio") == 0) {
            cli_no_audio = 1;
        } else if (strcmp(argv[i], "--overclock") == 0 && i + 1 < argc) {
            cli_overclock = atoi(argv[++i]);
            if (cli_overclock < 1) cli_overclock = 1;
            if (cli_overclock > 4) cli_overclock = 4;
        } else if (strcmp(argv[i], "--test-frames") == 0 && i + 1 < argc) {
            test_frames = atoi(argv[++i]);
            if (test_frames < 0) test_frames = 0;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "[WARN] Unknown argument: %s\n", argv[i]);
        }
    }

    if (g_drv->twin_stick) {
        dkong_config_set_twin_stick_defaults(&g_cfg);
    }
    int cfg_existed = dkong_config_load(&g_cfg, cfg_path);
    if (cli_overclock >= 1) {
        g_cfg.overclock = cli_overclock;
    }
    int scale = (cli_scale >= 1) ? cli_scale : g_cfg.scale;
    int start_fullscreen = (cli_fullscreen >= 0) ? cli_fullscreen : g_cfg.fullscreen;
    g_crt_mode = (cli_crt >= 0) ? cli_crt : g_cfg.crt;
    int audio_on = cli_no_audio ? 0 : g_cfg.audio;
    int run_wizard = force_setup;

    if (!cfg_existed) {
        printf("[CFG] '%s' does not exist; creating with default values.\n", cfg_path);
        if (!run_wizard) {
            dkong_config_save_ex4(&g_cfg, cfg_path, g_drv->title,
                                  g_drv->num_buttons, g_drv->btn1_label, g_drv->btn2_label,
                                  g_drv->btn3_label, g_drv->has_difficulty, g_drv->has_overclock,
                                  g_drv->twin_stick);
        }
    } else {
        if (g_drv->has_overclock) {
            printf("[CFG] Loaded '%s' (lives=%d bonus=%d cab=%s dsw0=0x%02X fs=%d crt=%d scale=%d audio=%d oc=%d)\n",
                   cfg_path, g_cfg.lives, g_cfg.bonus,
                   g_cfg.cabinet ? "upright" : "cocktail",
                   dkong_config_dsw0(&g_cfg), start_fullscreen, g_crt_mode, scale, audio_on, g_cfg.overclock);
        } else {
            printf("[CFG] Loaded '%s' (lives=%d bonus=%d cab=%s dsw0=0x%02X fs=%d crt=%d scale=%d audio=%d)\n",
                   cfg_path, g_cfg.lives, g_cfg.bonus,
                   g_cfg.cabinet ? "upright" : "cocktail",
                   dkong_config_dsw0(&g_cfg), start_fullscreen, g_crt_mode, scale, audio_on);
        }
    }

    dkong_pad_init(&g_pad);
    g_missing_path_ref = missing_path;

    if (!g_drv->load_roms(rom_dir)) {
        return 1;
    }

    if (audio_on) {
        g_drv->audio_open();
    } else {
        g_drv->audio_set_muted(1);
    }

    machine_reset(missing_path);

    HINSTANCE hinst = GetModuleHandleA(NULL);
    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.style = CS_OWNDC | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = "ArcadeRecompWnd";
    if (!RegisterClassA(&wc)) {
        fprintf(stderr, "[ERROR] RegisterClassA failed (%lu)\n", (unsigned long)GetLastError());
        return 1;
    }

    char wnd_title[160];
    snprintf(wnd_title, sizeof(wnd_title), "%s (Static Recomp)", g_drv->title);

    if (cli_scale < 0) {
        RECT work;
        if (SystemParametersInfoA(SPI_GETWORKAREA, 0, &work, 0)) {
            int max_w = work.right - work.left - 32;
            int max_h = work.bottom - work.top - 64;
            while (scale > 1 && (g_drv->fb_w * scale > max_w || g_drv->fb_h * scale > max_h)) {
                scale--;
            }
        }
    }

    RECT wr = { 0, 0, g_drv->fb_w * scale, g_drv->fb_h * scale };
    AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
    g_hwnd = CreateWindowExA(
        0, "ArcadeRecompWnd", wnd_title,
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT,
        wr.right - wr.left, wr.bottom - wr.top,
        NULL, NULL, hinst, NULL
    );
    if (!g_hwnd) {
        fprintf(stderr, "[ERROR] CreateWindowExA failed (%lu)\n", (unsigned long)GetLastError());
        return 1;
    }

    if (start_fullscreen) {
        toggle_fullscreen(g_hwnd);
        g_wp_prev.showCmd = SW_SHOWNORMAL;
    }
    ShowWindow(g_hwnd, SW_SHOW);
    UpdateWindow(g_hwnd);
    update_cursor_visibility();

    if (run_wizard) {
        if (!run_config_wizard(g_hwnd, &g_cfg, cfg_path)) {
            g_drv->audio_close();
            DestroyWindow(g_hwnd);
            return 0;
        }
        g_drv->apply_config(&g_cfg);
    }

    g_crt_ok = dkong_crt_init(&g_crt, g_hwnd);
    int vsync_mode = (cli_vsync >= 0) ? cli_vsync : g_cfg.vsync;
    int low_latency = (cli_low_latency >= 0) ? cli_low_latency : g_cfg.low_latency;
    int vsync_pacing = 0;
    int frame_delay_active = 0;
    double active_hz = g_drv->target_hz;
    if (g_crt_ok) {
        printf("[VIDEO] OpenGL CRT filter active (mode=%s | %s | OpenGL %s)\n",
               crt_mode_name(g_crt_mode),
               g_crt.renderer[0] ? g_crt.renderer : "GPU",
               g_crt.version[0] ? g_crt.version : "2.0+");
        if (vsync_mode == 1) {
            int disp_hz = query_display_hz();
            int match_k = 0;
            for (int k = 1; k <= 4; k++) {
                int diff = disp_hz - 60 * k;
                if (diff >= -5 && diff <= 5) {
                    match_k = k;
                    break;
                }
            }
            if (match_k > 0 && dkong_crt_set_vsync(&g_crt, match_k)) {
                vsync_pacing = 1;
                active_hz = (double)disp_hz / (double)match_k;
                if (g_drv->audio_set_speed) {
                    g_drv->audio_set_speed(active_hz / g_drv->target_hz);
                }
                if (low_latency) {
                    dkong_crt_set_hard_sync(&g_crt, 1);
                    frame_delay_active = 1;
                } else {
                    dkong_crt_set_hard_sync(&g_crt, 0);
                }
                printf("[VIDEO] OpenGL VSync ON (display=%d Hz, interval=%d -> %.2f Hz, audio speed=%.4f, low_latency=%s)\n",
                       disp_hz, match_k, active_hz, active_hz / g_drv->target_hz,
                       low_latency ? "ON [Hard GPU Sync + Adaptive Frame Delay]" : "OFF");
            } else if (dkong_crt_set_vsync(&g_crt, 1)) {
                dkong_crt_set_hard_sync(&g_crt, low_latency ? 1 : 0);
                printf("[VIDEO] OpenGL VSync aligned (display=%d Hz, timer-paced at %.2f Hz, low_latency=%s)\n",
                       disp_hz, active_hz, low_latency ? "ON [Hard GPU Sync]" : "OFF");
            } else {
                dkong_crt_set_hard_sync(&g_crt, 0);
                printf("[VIDEO] OpenGL VSync unsupported; using timer pacing (%.2f Hz, low_latency=%s)\n",
                       active_hz, low_latency ? "OFF [requires VSync]" : "OFF");
            }
        } else if (vsync_mode == 2) {
            if (dkong_crt_set_vsync(&g_crt, 1)) {
                dkong_crt_set_hard_sync(&g_crt, low_latency ? 1 : 0);
                printf("[VIDEO] OpenGL VSync aligned at native %.2f Hz (low_latency=%s)\n",
                       active_hz, low_latency ? "ON [Hard GPU Sync]" : "OFF");
            } else {
                dkong_crt_set_hard_sync(&g_crt, 0);
                printf("[VIDEO] OpenGL VSync unsupported; using timer pacing (%.2f Hz, low_latency=%s)\n",
                       active_hz, low_latency ? "OFF [requires VSync]" : "OFF");
            }
        } else {
            (void)dkong_crt_set_vsync(&g_crt, 0);
            dkong_crt_set_hard_sync(&g_crt, 0);
            printf("[VIDEO] OpenGL VSync OFF (timer-paced at %.2f Hz, low_latency=%s)\n",
                   active_hz, low_latency ? "OFF [requires VSync]" : "OFF");
        }
    } else {
        printf("[VIDEO] OpenGL unavailable; using GDI renderer (mode=%s)\n",
               crt_mode_name(g_crt_mode));
    }

    if (resume_path && resume_path[0] != '\0') {
        uint64_t remain = 0;
        if (load_state(resume_path, &remain, 1)) {
            g_pending_frame_cyc = remain;
            g_has_pending_frame = 1;
            remove(resume_path);
            present_frame(g_hwnd);
            printf("[RESUME] Resuming from '%s' (PC=0x%04X, cycles=%llu, remain=%llu)\n",
                   resume_path, (unsigned)g_cpu->get_pc(), (unsigned long long)g_cpu->get_cycles(),
                   (unsigned long long)remain);
        } else {
            fprintf(stderr, "[WARN] Could not resume from '%s'; starting fresh.\n", resume_path);
        }
    }

    timeBeginPeriod(1);

    LARGE_INTEGER freq, t_start, t_fps, t_now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t_start);
    t_fps = t_start;

    double frame_ticks = (double)freq.QuadPart / active_hz;
    double next_tick = (double)t_start.QuadPart;
    LARGE_INTEGER prev_frame_t = t_start;
    int fast_frames = 0;

    int has_vblank_anchor = 0;
    LARGE_INTEGER last_vblank_t = t_start;
    double fd_delay_sec = 0.0;
    double fd_cpu_env_sec = 0.002;
    double fd_margin_sec = 0.0035;
    int fd_stable_frames = 0;

    uint64_t total_frames = 0;
    int fps_frames = 0;
    int exit_code = 0;
    g_quit_armed = 0;

    while (g_running) {
        pump_messages();
        if (!g_running) {
            break;
        }

        if (frame_delay_active && !g_paused && has_vblank_anchor && fd_delay_sec > 0.0005) {
            double target = (double)last_vblank_t.QuadPart + fd_delay_sec * (double)freq.QuadPart;
            win_wait_until(freq, target);
            if (!g_running) {
                break;
            }
            pump_messages();
            if (!g_running) {
                break;
            }
        }

        LARGE_INTEGER t_work_start;
        QueryPerformanceCounter(&t_work_start);
        update_inputs();

        if (!g_paused) {
            uint64_t budget = g_drv->cycles_per_frame;
            if (g_has_pending_frame) {
                budget = (g_pending_frame_cyc > 0u) ? g_pending_frame_cyc : g_drv->cycles_per_frame;
                g_has_pending_frame = 0;
            }
            uint64_t start_cyc = g_cpu->get_cycles();
            g_next_frame_cyc = start_cyc + budget;
            g_cpu->run(g_next_frame_cyc);

            uint32_t miss_key = 0, miss_from = 0;
            if (g_cpu->get_missing(&miss_key, &miss_from)) {
                uint64_t cur_cyc = g_cpu->get_cycles();
                g_drv->audio_catchup(cur_cyc);
                uint64_t remain = (g_next_frame_cyc > cur_cyc) ? (g_next_frame_cyc - cur_cyc) : 0u;
                if (miss_key > 0xFFFFu || miss_from > 0xFFFFu) {
                    fprintf(stderr,
                            "[STOP] Missing PC=0x%06X from 0x%06X -> logged in '%s'\n",
                            (unsigned)miss_key, (unsigned)miss_from, missing_path);
                } else {
                    fprintf(stderr,
                            "[STOP] Missing PC=0x%04X from 0x%04X -> logged in '%s'\n",
                            (unsigned)miss_key, (unsigned)miss_from, missing_path);
                }
                if (save_on_missing && save_on_missing[0] != '\0') {
                    if (save_state(save_on_missing, remain, 1)) {
                        printf("[STATE] State saved to '%s' (PC=0x%04X, cycles=%llu)\n",
                               save_on_missing, (unsigned)g_cpu->get_pc(), (unsigned long long)cur_cyc);
                    }
                }
                exit_code = 2;
                break;
            }

            g_cpu->on_vblank(g_drv);
            g_drv->audio_catchup(g_cpu->get_cycles());
            g_drv->audio_submit();
            g_cpu->render_frame(g_drv);
        }

        LARGE_INTEGER t_pre_present;
        QueryPerformanceCounter(&t_pre_present);
        double cpu_work_sec = (double)(t_pre_present.QuadPart - t_work_start.QuadPart) / (double)freq.QuadPart;

        present_frame(g_hwnd);
        if (vsync_pacing) {
            LARGE_INTEGER t_pres;
            QueryPerformanceCounter(&t_pres);
            double dt_frame = (double)(t_pres.QuadPart - prev_frame_t.QuadPart) / (double)freq.QuadPart;
            prev_frame_t = t_pres;
            if (dt_frame < 0.5 / active_hz) {
                fast_frames++;
                if (fast_frames >= 6) {
                    vsync_pacing = 0;
                    frame_delay_active = 0;
                    dkong_crt_set_hard_sync(&g_crt, 0);
                    active_hz = g_drv->target_hz;
                    frame_ticks = (double)freq.QuadPart / active_hz;
                    next_tick = (double)t_pres.QuadPart;
                    if (g_drv->audio_set_speed) {
                        g_drv->audio_set_speed(1.0);
                    }
                    printf("[VIDEO] GPU driver ignored VSync; falling back to timer pacing (%.2f Hz).\n", active_hz);
                }
            } else {
                fast_frames = 0;
            }
            if (frame_delay_active && !g_paused) {
                double frame_sec = 1.0 / active_hz;
                if (!has_vblank_anchor || dt_frame > 0.1) {
                    last_vblank_t = t_pres;
                    has_vblank_anchor = 1;
                    fd_stable_frames = 0;
                } else {
                    last_vblank_t = t_pres;
                    if (cpu_work_sec > fd_cpu_env_sec) {
                        fd_cpu_env_sec = cpu_work_sec;
                    } else {
                        fd_cpu_env_sec = fd_cpu_env_sec * 0.98 + cpu_work_sec * 0.02;
                    }
                    if (dt_frame > frame_sec * 1.35) {
                        fd_delay_sec -= 0.0015;
                        if (fd_delay_sec < 0.0) {
                            fd_delay_sec = 0.0;
                        }
                        fd_margin_sec += 0.0005;
                        if (fd_margin_sec > 0.008) {
                            fd_margin_sec = 0.008;
                        }
                        fd_stable_frames = 0;
                    } else {
                        fd_stable_frames++;
                        if (fd_stable_frames >= 10) {
                            double max_delay = frame_sec - 0.0035;
                            if (max_delay < 0.0) {
                                max_delay = 0.0;
                            }
                            double target_delay = frame_sec - (fd_cpu_env_sec + fd_margin_sec);
                            if (target_delay < 0.0) {
                                target_delay = 0.0;
                            } else if (target_delay > max_delay) {
                                target_delay = max_delay;
                            }
                            if (target_delay < fd_delay_sec) {
                                fd_delay_sec = target_delay;
                            } else if (fd_stable_frames >= 15) {
                                double step = target_delay - fd_delay_sec;
                                if (step > 0.00025) {
                                    step = 0.00025;
                                }
                                fd_delay_sec += step;
                            }
                        }
                    }
                }
            } else {
                has_vblank_anchor = 0;
                fd_stable_frames = 0;
            }
        } else {
            has_vblank_anchor = 0;
            fd_stable_frames = 0;
            win_throttle(freq, frame_ticks, &next_tick);
        }

        total_frames++;
        fps_frames++;

        QueryPerformanceCounter(&t_now);
        double dt = (double)(t_now.QuadPart - t_fps.QuadPart) / (double)freq.QuadPart;
        if (dt >= 1.0) {
            char title[192];
            snprintf(title, sizeof(title), "%s - %.1f FPS%s",
                     g_drv->title, (double)fps_frames / dt, g_paused ? " [PAUSED]" : "");
            SetWindowTextA(g_hwnd, title);
            fps_frames = 0;
            t_fps = t_now;
        }

        if (test_frames > 0 && total_frames >= (uint64_t)test_frames) {
            break;
        }
    }

    QueryPerformanceCounter(&t_now);
    double elapsed = (double)(t_now.QuadPart - t_start.QuadPart) / (double)freq.QuadPart;
    if (elapsed > 0.0 && test_frames > 0) {
        printf("[TEST] %llu frames in %.3f s -> %.2f FPS (target %.2f Hz)",
               (unsigned long long)total_frames, elapsed,
               (double)total_frames / elapsed, g_drv->target_hz);
        if (g_drv->print_test_stats) {
            printf(" | ");
            g_drv->print_test_stats(total_frames, elapsed);
        }
        printf("\n");
    }

    if (dump_screen_path && dump_screen_path[0] != '\0') {
        if (g_crt_ok) {
            if (dkong_crt_save_ppm(&g_crt, g_hwnd, dump_screen_path)) {
                printf("[VIDEO] CRT screenshot saved to '%s'\n", dump_screen_path);
            }
        } else {
            if (g_drv->save_ppm(dump_screen_path)) {
                printf("[VIDEO] Screenshot saved to '%s'\n", dump_screen_path);
            }
        }
    }

    dkong_crt_shutdown(&g_crt, g_hwnd);
    g_drv->audio_close();
    timeEndPeriod(1);
    if (g_hwnd) {
        DestroyWindow(g_hwnd);
    }
    return exit_code;
}
