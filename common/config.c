#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif

#include "config.h"

#include <windows.h>
#include <mmsystem.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Binary-compatible XInput structures (loaded dynamically, zero link dependency) */
typedef struct {
    WORD  wButtons;
    BYTE  bLeftTrigger;
    BYTE  bRightTrigger;
    SHORT sThumbLX;
    SHORT sThumbLY;
    SHORT sThumbRX;
    SHORT sThumbRY;
} DkXInputGamepad;

typedef struct {
    DWORD           dwPacketNumber;
    DkXInputGamepad Gamepad;
} DkXInputState;

typedef DWORD (WINAPI *FnXInputGetState)(DWORD dwUserIndex, DkXInputState *pState);

/* MAME dkong_dsw0 coinage mapping (dkong.cpp:1057-1065) */
typedef struct {
    const char *name;
    uint8_t     bits;
} CoinageEntry;

static const CoinageEntry k_coinage[8] = {
    { "1C_1C", 0x00u },
    { "2C_1C", 0x10u },
    { "3C_1C", 0x30u },
    { "4C_1C", 0x50u },
    { "5C_1C", 0x70u },
    { "1C_2C", 0x20u },
    { "1C_3C", 0x40u },
    { "1C_4C", 0x60u },
};

static const char *const k_action_keys[DK_ACT_COUNT] = {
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
};

static const char *const k_action_labels[DK_ACT_COUNT] = {
    "Move Right",
    "Move Left",
    "Move Up",
    "Move Down",
    "Jump",
    "Insert Coin",
    "Start 1P",
    "Start 2P",
    "Button 2",
    "Button 3",
    "Right Stick Up",
    "Right Stick Down",
    "Right Stick Left",
    "Right Stick Right",
    "Quit to Launcher",
};

static const char *const k_action_comments[DK_ACT_COUNT] = {
    "Move right",
    "Move left",
    "Climb up",
    "Climb down",
    "Jump / action",
    "Insert coin",
    "Start 1-player game",
    "Start 2-player game",
    "Secondary action (e.g. jump / button 2)",
    "Tertiary action (e.g. kick / button 3)",
    "Right stick up (twin-stick)",
    "Right stick down (twin-stick)",
    "Right stick left (twin-stick)",
    "Right stick right (twin-stick)",
    "Quit game / return to launcher",
};

const char *dkong_action_key(int action) {
    if (action < 0 || action >= DK_ACT_COUNT) return "";
    return k_action_keys[action];
}

const char *dkong_action_label(int action) {
    if (action < 0 || action >= DK_ACT_COUNT) return "";
    return k_action_labels[action];
}

/* Fixed application hotkeys that MUST NOT be rebound to gameplay actions */
int dkong_is_reserved_vk(uint32_t vk) {
    switch (vk) {
        case VK_ESCAPE:
        case 'P':
        case 'M':
        case VK_F2:
        case VK_F5:
        case VK_F6:
        case VK_F9:
        case VK_F11:
        case VK_F12:
            return 1;
        default:
            return 0;
    }
}

int dkong_is_reserved_vk_for_action(int action, uint32_t vk) {
    if (action == DK_ACT_QUIT && vk == VK_ESCAPE) {
        return 0;
    }
    return dkong_is_reserved_vk(vk);
}

static int str_eq_ci(const char *a, const char *b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return 0;
        }
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0');
}

static char *trim_ws(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) {
        s[--len] = '\0';
    }
    return s;
}

typedef struct {
    const char *name;
    uint32_t    code;
} NamedCode;

static const NamedCode k_named_keys[] = {
    { "KEY_UP",        VK_UP },
    { "KEY_DOWN",      VK_DOWN },
    { "KEY_LEFT",      VK_LEFT },
    { "KEY_RIGHT",     VK_RIGHT },
    { "KEY_SPACE",     VK_SPACE },
    { "KEY_ENTER",     VK_RETURN },
    { "KEY_RETURN",    VK_RETURN },
    { "KEY_SHIFT",     VK_SHIFT },
    { "KEY_CTRL",      VK_CONTROL },
    { "KEY_CONTROL",   VK_CONTROL },
    { "KEY_ALT",       VK_MENU },
    { "KEY_TAB",       VK_TAB },
    { "KEY_BACKSPACE", VK_BACK },
    { "KEY_INSERT",    VK_INSERT },
    { "KEY_DELETE",    VK_DELETE },
    { "KEY_HOME",      VK_HOME },
    { "KEY_END",       VK_END },
    { "KEY_PGUP",      VK_PRIOR },
    { "KEY_PGDN",      VK_NEXT },
    { "KEY_ESC",       VK_ESCAPE },
    { "KEY_ESCAPE",    VK_ESCAPE },
    { NULL, 0 }
};

static const NamedCode k_named_xpad[] = {
    { "PAD_UP",    XPAD_UP },
    { "PAD_DOWN",  XPAD_DOWN },
    { "PAD_LEFT",  XPAD_LEFT },
    { "PAD_RIGHT", XPAD_RIGHT },
    { "PAD_A",     XPAD_A },
    { "PAD_B",     XPAD_B },
    { "PAD_X",     XPAD_X },
    { "PAD_Y",     XPAD_Y },
    { "PAD_LB",    XPAD_LB },
    { "PAD_RB",    XPAD_RB },
    { "PAD_BACK",  XPAD_BACK },
    { "PAD_START", XPAD_START },
    { "PAD_LS",       XPAD_LS },
    { "PAD_RS",       XPAD_RS },
    { "PAD_RS_UP",    XPAD_RS_UP },
    { "PAD_RS_DOWN",  XPAD_RS_DOWN },
    { "PAD_RS_LEFT",  XPAD_RS_LEFT },
    { "PAD_RS_RIGHT", XPAD_RS_RIGHT },
    { NULL, 0 }
};

void dkong_bind_to_name(InputBinding b, char *out, int out_size) {
    if (out_size <= 0) return;
    out[0] = '\0';

    if (b.kind == BIND_NONE) {
        snprintf(out, (size_t)out_size, "NONE");
        return;
    }

    if (b.kind == BIND_KEY) {
        uint32_t vk = b.code;
        if (vk >= 'A' && vk <= 'Z') {
            snprintf(out, (size_t)out_size, "KEY_%c", (char)vk);
            return;
        }
        if (vk >= '0' && vk <= '9') {
            snprintf(out, (size_t)out_size, "KEY_%c", (char)vk);
            return;
        }
        if (vk >= VK_F1 && vk <= VK_F12) {
            snprintf(out, (size_t)out_size, "KEY_F%u", (unsigned)(vk - VK_F1 + 1u));
            return;
        }
        if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) {
            snprintf(out, (size_t)out_size, "KEY_NUM%u", (unsigned)(vk - VK_NUMPAD0));
            return;
        }
        for (int i = 0; k_named_keys[i].name != NULL; i++) {
            if (k_named_keys[i].code == vk) {
                snprintf(out, (size_t)out_size, "%s", k_named_keys[i].name);
                return;
            }
        }
        snprintf(out, (size_t)out_size, "KEY_VK_%02X", (unsigned)(vk & 0xFFu));
        return;
    }

    if (b.kind == BIND_XPAD) {
        for (int i = 0; k_named_xpad[i].name != NULL; i++) {
            if (k_named_xpad[i].code == b.code) {
                snprintf(out, (size_t)out_size, "%s", k_named_xpad[i].name);
                return;
            }
        }
        snprintf(out, (size_t)out_size, "PAD_0x%04X", (unsigned)b.code);
        return;
    }

    if (b.kind == BIND_JOY) {
        if (b.code == JOY_DIR_UP)    { snprintf(out, (size_t)out_size, "JOY_UP"); return; }
        if (b.code == JOY_DIR_DOWN)  { snprintf(out, (size_t)out_size, "JOY_DOWN"); return; }
        if (b.code == JOY_DIR_LEFT)  { snprintf(out, (size_t)out_size, "JOY_LEFT"); return; }
        if (b.code == JOY_DIR_RIGHT) { snprintf(out, (size_t)out_size, "JOY_RIGHT"); return; }
        for (unsigned bit = 0; bit < 16u; bit++) {
            if (b.code == (1u << bit)) {
                snprintf(out, (size_t)out_size, "JOY_BTN%u", bit + 1u);
                return;
            }
        }
        snprintf(out, (size_t)out_size, "JOY_0x%08X", (unsigned)b.code);
    }
}

static int name_to_bind(const char *raw, InputBinding *out) {
    char buf[64];
    snprintf(buf, sizeof(buf), "%s", raw);
    char *s = trim_ws(buf);
    if (*s == '\0' || str_eq_ci(s, "NONE")) {
        out->kind = BIND_NONE;
        out->code = 0;
        return 1;
    }

    /* KEY_A..KEY_Z, KEY_0..KEY_9 */
    if (strlen(s) == 5 &&
        tolower((unsigned char)s[0]) == 'k' &&
        tolower((unsigned char)s[1]) == 'e' &&
        tolower((unsigned char)s[2]) == 'y' &&
        s[3] == '_') {
        unsigned char c = (unsigned char)toupper((unsigned char)s[4]);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
            out->kind = BIND_KEY;
            out->code = (uint32_t)c;
            return 1;
        }
    }

    /* KEY_F1..KEY_F12 */
    if ((strlen(s) == 6 || strlen(s) == 7) &&
        tolower((unsigned char)s[0]) == 'k' &&
        tolower((unsigned char)s[1]) == 'e' &&
        tolower((unsigned char)s[2]) == 'y' &&
        s[3] == '_' &&
        tolower((unsigned char)s[4]) == 'f') {
        int n = atoi(s + 5);
        if (n >= 1 && n <= 12) {
            out->kind = BIND_KEY;
            out->code = (uint32_t)(VK_F1 + (n - 1));
            return 1;
        }
    }

    /* KEY_NUM0..KEY_NUM9 */
    if (strlen(s) == 8 && str_eq_ci(s, "KEY_NUM0") == 0 &&
        tolower((unsigned char)s[0]) == 'k' &&
        tolower((unsigned char)s[4]) == 'n' &&
        tolower((unsigned char)s[5]) == 'u' &&
        tolower((unsigned char)s[6]) == 'm' &&
        isdigit((unsigned char)s[7])) {
        out->kind = BIND_KEY;
        out->code = (uint32_t)(VK_NUMPAD0 + (s[7] - '0'));
        return 1;
    }
    if (str_eq_ci(s, "KEY_NUM0")) {
        out->kind = BIND_KEY;
        out->code = VK_NUMPAD0;
        return 1;
    }

    /* KEY_VK_XX */
    if (strlen(s) == 9 &&
        tolower((unsigned char)s[0]) == 'k' &&
        tolower((unsigned char)s[1]) == 'e' &&
        tolower((unsigned char)s[2]) == 'y' &&
        s[3] == '_' &&
        tolower((unsigned char)s[4]) == 'v' &&
        tolower((unsigned char)s[5]) == 'k' &&
        s[6] == '_') {
        unsigned long vk = strtoul(s + 7, NULL, 16);
        if (vk > 0 && vk < 256) {
            out->kind = BIND_KEY;
            out->code = (uint32_t)vk;
            return 1;
        }
    }

    for (int i = 0; k_named_keys[i].name != NULL; i++) {
        if (str_eq_ci(s, k_named_keys[i].name)) {
            out->kind = BIND_KEY;
            out->code = k_named_keys[i].code;
            return 1;
        }
    }

    for (int i = 0; k_named_xpad[i].name != NULL; i++) {
        if (str_eq_ci(s, k_named_xpad[i].name)) {
            out->kind = BIND_XPAD;
            out->code = k_named_xpad[i].code;
            return 1;
        }
    }

    if (str_eq_ci(s, "JOY_UP"))    { out->kind = BIND_JOY; out->code = JOY_DIR_UP; return 1; }
    if (str_eq_ci(s, "JOY_DOWN"))  { out->kind = BIND_JOY; out->code = JOY_DIR_DOWN; return 1; }
    if (str_eq_ci(s, "JOY_LEFT"))  { out->kind = BIND_JOY; out->code = JOY_DIR_LEFT; return 1; }
    if (str_eq_ci(s, "JOY_RIGHT")) { out->kind = BIND_JOY; out->code = JOY_DIR_RIGHT; return 1; }
    if (strlen(s) >= 8 &&
        tolower((unsigned char)s[0]) == 'j' &&
        tolower((unsigned char)s[1]) == 'o' &&
        tolower((unsigned char)s[2]) == 'y' &&
        s[3] == '_' &&
        tolower((unsigned char)s[4]) == 'b' &&
        tolower((unsigned char)s[5]) == 't' &&
        tolower((unsigned char)s[6]) == 'n') {
        int btn = atoi(s + 7);
        if (btn >= 1 && btn <= 16) {
            out->kind = BIND_JOY;
            out->code = (1u << (unsigned)(btn - 1));
            return 1;
        }
    }

    return 0;
}

static void set_default_bind(ActionBinds *ab, BindKind k0, uint32_t c0, BindKind k1, uint32_t c1) {
    ab->count = 0;
    if (k0 != BIND_NONE) {
        ab->binds[ab->count].kind = k0;
        ab->binds[ab->count].code = c0;
        ab->count++;
    }
    if (k1 != BIND_NONE && ab->count < DK_MAX_BINDS) {
        ab->binds[ab->count].kind = k1;
        ab->binds[ab->count].code = c1;
        ab->count++;
    }
}

void dkong_config_defaults(DkongConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->lives   = 3;
    cfg->bonus   = 7000;
    cfg->coinage = 0; /* 1C_1C */
    cfg->cabinet = 1; /* upright */
    cfg->difficulty = 1; /* normal */
    cfg->fullscreen = 1;
    cfg->crt        = 1;
    cfg->vsync      = 1;
    cfg->low_latency = 1;
    cfg->scale      = 3;
    cfg->audio      = 1;
    cfg->overclock  = 1;

    set_default_bind(&cfg->actions[DK_ACT_RIGHT],  BIND_KEY, VK_RIGHT, BIND_XPAD, XPAD_RIGHT);
    set_default_bind(&cfg->actions[DK_ACT_LEFT],   BIND_KEY, VK_LEFT,  BIND_XPAD, XPAD_LEFT);
    set_default_bind(&cfg->actions[DK_ACT_UP],     BIND_KEY, VK_UP,    BIND_XPAD, XPAD_UP);
    set_default_bind(&cfg->actions[DK_ACT_DOWN],   BIND_KEY, VK_DOWN,  BIND_XPAD, XPAD_DOWN);
    set_default_bind(&cfg->actions[DK_ACT_JUMP],   BIND_KEY, VK_SPACE, BIND_XPAD, XPAD_A);
    set_default_bind(&cfg->actions[DK_ACT_COIN],   BIND_KEY, '5',      BIND_XPAD, XPAD_BACK);
    set_default_bind(&cfg->actions[DK_ACT_START1], BIND_KEY, '1',      BIND_XPAD, XPAD_START);
    set_default_bind(&cfg->actions[DK_ACT_START2], BIND_KEY, '2',      BIND_NONE, 0);
    set_default_bind(&cfg->actions[DK_ACT_BTN2],   BIND_KEY, 'X',      BIND_XPAD, XPAD_B);
    set_default_bind(&cfg->actions[DK_ACT_BTN3],   BIND_KEY, 'C',      BIND_XPAD, XPAD_X);
    set_default_bind(&cfg->actions[DK_ACT_R_UP],    BIND_KEY, VK_UP,    BIND_XPAD, XPAD_RS_UP);
    set_default_bind(&cfg->actions[DK_ACT_R_DOWN],  BIND_KEY, VK_DOWN,  BIND_XPAD, XPAD_RS_DOWN);
    set_default_bind(&cfg->actions[DK_ACT_R_LEFT],  BIND_KEY, VK_LEFT,  BIND_XPAD, XPAD_RS_LEFT);
    set_default_bind(&cfg->actions[DK_ACT_R_RIGHT], BIND_KEY, VK_RIGHT, BIND_XPAD, XPAD_RS_RIGHT);
    set_default_bind(&cfg->actions[DK_ACT_QUIT],   BIND_KEY, VK_ESCAPE, BIND_NONE, 0);
}

void dkong_config_set_twin_stick_defaults(DkongConfig *cfg) {
    set_default_bind(&cfg->actions[DK_ACT_UP],      BIND_KEY, 'W',      BIND_XPAD, XPAD_UP);
    set_default_bind(&cfg->actions[DK_ACT_DOWN],    BIND_KEY, 'S',      BIND_XPAD, XPAD_DOWN);
    set_default_bind(&cfg->actions[DK_ACT_LEFT],    BIND_KEY, 'A',      BIND_XPAD, XPAD_LEFT);
    set_default_bind(&cfg->actions[DK_ACT_RIGHT],   BIND_KEY, 'D',      BIND_XPAD, XPAD_RIGHT);
    set_default_bind(&cfg->actions[DK_ACT_R_UP],    BIND_KEY, VK_UP,    BIND_XPAD, XPAD_RS_UP);
    set_default_bind(&cfg->actions[DK_ACT_R_DOWN],  BIND_KEY, VK_DOWN,  BIND_XPAD, XPAD_RS_DOWN);
    set_default_bind(&cfg->actions[DK_ACT_R_LEFT],  BIND_KEY, VK_LEFT,  BIND_XPAD, XPAD_RS_LEFT);
    set_default_bind(&cfg->actions[DK_ACT_R_RIGHT], BIND_KEY, VK_RIGHT, BIND_XPAD, XPAD_RS_RIGHT);
}

uint8_t dkong_config_dsw0(const DkongConfig *cfg) {
    uint8_t dsw = 0;

    switch (cfg->lives) {
        case 4: dsw |= 0x01u; break;
        case 5: dsw |= 0x02u; break;
        case 6: dsw |= 0x03u; break;
        default: break; /* 3 */
    }
    switch (cfg->bonus) {
        case 10000: dsw |= 0x04u; break;
        case 15000: dsw |= 0x08u; break;
        case 20000: dsw |= 0x0Cu; break;
        default: break; /* 7000 */
    }
    if (cfg->coinage >= 0 && cfg->coinage < 8) {
        dsw |= k_coinage[cfg->coinage].bits;
    }
    if (cfg->cabinet) {
        dsw |= 0x80u; /* Upright */
    }
    return dsw;
}

static void parse_action_value(ActionBinds *ab, int action, const char *key, const char *val) {
    char copy[128];
    snprintf(copy, sizeof(copy), "%s", val);

    ActionBinds parsed;
    memset(&parsed, 0, sizeof(parsed));

    char *tok = strtok(copy, ",");
    while (tok != NULL && parsed.count < DK_MAX_BINDS) {
        InputBinding b;
        if (!name_to_bind(tok, &b)) {
            fprintf(stderr, "[CFG] Unknown binding for '%s': '%s'\n", key, trim_ws(tok));
        } else if (b.kind == BIND_KEY && dkong_is_reserved_vk_for_action(action, b.code)) {
            char name[32];
            dkong_bind_to_name(b, name, (int)sizeof(name));
            fprintf(stderr,
                    "[CFG] Key '%s' is reserved by the application; ignored in '%s'.\n",
                    name, key);
        } else if (b.kind != BIND_NONE) {
            parsed.binds[parsed.count++] = b;
        }
        tok = strtok(NULL, ",");
    }

    if (parsed.count > 0) {
        *ab = parsed;
    } else {
        fprintf(stderr, "[CFG] '%s' has no valid bindings; keeping default.\n", key);
    }
}

int dkong_config_load(DkongConfig *cfg, const char *path) {
    dkong_config_defaults(cfg);

    FILE *fp = fopen(path, "r");
    if (!fp) {
        return 0;
    }

    char line[256];
    int lineno = 0;
    while (fgets(line, sizeof(line), fp)) {
        lineno++;
        /* Strip inline comments starting with '#' or ';' */
        for (char *p = line; *p; p++) {
            if (*p == '#' || *p == ';') {
                *p = '\0';
                break;
            }
        }
        char *s = trim_ws(line);
        if (*s == '\0') {
            continue;
        }
        char *eq = strchr(s, '=');
        if (!eq) {
            fprintf(stderr, "[CFG] Invalid line %d in '%s' (missing '='): %s\n", lineno, path, s);
            continue;
        }
        *eq = '\0';
        char *key = trim_ws(s);
        char *val = trim_ws(eq + 1);

        if (str_eq_ci(key, "lives")) {
            int v = atoi(val);
            if (v >= 3 && v <= 6) cfg->lives = v;
            else fprintf(stderr, "[CFG] Invalid value for lives='%s' (valid: 3, 4, 5, 6)\n", val);
        } else if (str_eq_ci(key, "bonus")) {
            int v = atoi(val);
            if (v == 7000 || v == 10000 || v == 15000 || v == 20000) cfg->bonus = v;
            else fprintf(stderr, "[CFG] Invalid value for bonus='%s' (valid: 7000, 10000, 15000, 20000)\n", val);
        } else if (str_eq_ci(key, "coinage")) {
            int found = -1;
            for (int i = 0; i < 8; i++) {
                if (str_eq_ci(val, k_coinage[i].name)) {
                    found = i;
                    break;
                }
            }
            if (found >= 0) cfg->coinage = found;
            else fprintf(stderr, "[CFG] Invalid value for coinage='%s'\n", val);
        } else if (str_eq_ci(key, "cabinet")) {
            if (str_eq_ci(val, "upright")) cfg->cabinet = 1;
            else if (str_eq_ci(val, "cocktail")) cfg->cabinet = 0;
            else fprintf(stderr, "[CFG] Invalid value for cabinet='%s' (valid: upright, cocktail)\n", val);
        } else if (str_eq_ci(key, "difficulty")) {
            if (str_eq_ci(val, "easy") || strcmp(val, "0") == 0) cfg->difficulty = 0;
            else if (str_eq_ci(val, "normal") || strcmp(val, "1") == 0) cfg->difficulty = 1;
            else if (str_eq_ci(val, "hard") || str_eq_ci(val, "difficult") || strcmp(val, "2") == 0) cfg->difficulty = 2;
            else if (str_eq_ci(val, "very_hard") || str_eq_ci(val, "very_difficult") || strcmp(val, "3") == 0) cfg->difficulty = 3;
            else fprintf(stderr, "[CFG] Invalid value for difficulty='%s' (valid: easy, normal, hard, very_hard)\n", val);
        } else if (str_eq_ci(key, "fullscreen")) {
            if (strcmp(val, "1") == 0 || str_eq_ci(val, "true") || str_eq_ci(val, "on") ||
                str_eq_ci(val, "yes") || str_eq_ci(val, "si")) {
                cfg->fullscreen = 1;
            } else if (strcmp(val, "0") == 0 || str_eq_ci(val, "false") || str_eq_ci(val, "off") ||
                       str_eq_ci(val, "no")) {
                cfg->fullscreen = 0;
            } else {
                fprintf(stderr, "[CFG] Invalid value for fullscreen='%s' (valid: 1, 0)\n", val);
            }
        } else if (str_eq_ci(key, "crt")) {
            if (strcmp(val, "0") == 0 || str_eq_ci(val, "off") || str_eq_ci(val, "none")) {
                cfg->crt = 0;
            } else if (strcmp(val, "1") == 0 || str_eq_ci(val, "crt") || str_eq_ci(val, "curved") || str_eq_ci(val, "curvo")) {
                cfg->crt = 1;
            } else if (strcmp(val, "2") == 0 || str_eq_ci(val, "flat") || str_eq_ci(val, "plano")) {
                cfg->crt = 2;
            } else {
                fprintf(stderr, "[CFG] Invalid value for crt='%s' (valid: 0, 1, 2)\n", val);
            }
        } else if (str_eq_ci(key, "vsync")) {
            if (strcmp(val, "0") == 0 || str_eq_ci(val, "off") || str_eq_ci(val, "false") || str_eq_ci(val, "no")) {
                cfg->vsync = 0;
            } else if (strcmp(val, "1") == 0 || str_eq_ci(val, "on") || str_eq_ci(val, "true") ||
                       str_eq_ci(val, "yes") || strcmp(val, "60") == 0 || str_eq_ci(val, "sync")) {
                cfg->vsync = 1;
            } else if (strcmp(val, "2") == 0 || str_eq_ci(val, "native") || str_eq_ci(val, "align")) {
                cfg->vsync = 2;
            } else {
                fprintf(stderr, "[CFG] Invalid value for vsync='%s' (valid: 0, 1, 2)\n", val);
            }
        } else if (str_eq_ci(key, "low_latency")) {
            if (strcmp(val, "1") == 0 || str_eq_ci(val, "true") || str_eq_ci(val, "on") ||
                str_eq_ci(val, "yes") || str_eq_ci(val, "si")) {
                cfg->low_latency = 1;
            } else if (strcmp(val, "0") == 0 || str_eq_ci(val, "false") || str_eq_ci(val, "off") ||
                       str_eq_ci(val, "no")) {
                cfg->low_latency = 0;
            } else {
                fprintf(stderr, "[CFG] Invalid value for low_latency='%s' (valid: 1, 0)\n", val);
            }
        } else if (str_eq_ci(key, "scale")) {
            int v = atoi(val);
            if (v >= 1 && v <= 6) cfg->scale = v;
            else fprintf(stderr, "[CFG] Invalid value for scale='%s' (valid: 1..6)\n", val);
        } else if (str_eq_ci(key, "audio")) {
            int v = atoi(val);
            if (v == 0 || v == 1) cfg->audio = v;
            else fprintf(stderr, "[CFG] Invalid value for audio='%s' (valid: 0, 1)\n", val);
        } else if (str_eq_ci(key, "overclock")) {
            int v = atoi(val);
            if (v >= 1 && v <= 4) cfg->overclock = v;
            else fprintf(stderr, "[CFG] Invalid value for overclock='%s' (valid: 1..4)\n", val);
        } else {
            int matched = 0;
            for (int a = 0; a < DK_ACT_COUNT; a++) {
                if (str_eq_ci(key, k_action_keys[a])) {
                    parse_action_value(&cfg->actions[a], a, key, val);
                    matched = 1;
                    break;
                }
            }
            if (!matched) {
                fprintf(stderr, "[CFG] Unknown parameter on line %d: '%s'\n", lineno, key);
            }
        }
    }

    fclose(fp);
    return 1;
}

static void ensure_parent_dirs(const char *path) {
    if (!path || !path[0]) {
        return;
    }
    char buf[512];
    snprintf(buf, sizeof(buf), "%s", path);
    for (char *p = buf; *p; p++) {
        if (*p == '/' || *p == '\\') {
            if (p == buf || (p == buf + 2 && buf[1] == ':')) {
                continue;
            }
            char saved = *p;
            *p = '\0';
            CreateDirectoryA(buf, NULL);
            *p = saved;
        }
    }
}

int dkong_config_save_ex4(const DkongConfig *cfg, const char *path, const char *title,
                          int num_buttons, const char *btn1_label, const char *btn2_label,
                          const char *btn3_label, int has_difficulty, int has_overclock,
                          int twin_stick) {
    ensure_parent_dirs(path);
    FILE *fp = fopen(path, "w");
    if (!fp) {
        fprintf(stderr, "[ERROR] Could not write '%s'\n", path);
        return 0;
    }

    const char *coin_str = (cfg->coinage >= 0 && cfg->coinage < 8) ? k_coinage[cfg->coinage].name : "1C_1C";
    const char *hdr_title = (title && title[0]) ? title : "Arcade Static Recompiler";
    static const char *const k_diff_names[4] = { "easy", "normal", "hard", "very_hard" };
    const char *diff_str = (cfg->difficulty >= 0 && cfg->difficulty < 4) ? k_diff_names[cfg->difficulty] : "normal";

    fprintf(fp, "# ===================================================================\n");
    fprintf(fp, "# %s Configuration\n", hdr_title);
    if (!has_difficulty) {
        fprintf(fp, "# Note: Original hardware has NO difficulty DIP switch;\n");
        fprintf(fp, "# difficulty scales automatically with each stage loop.\n");
    }
    fprintf(fp, "# To re-run the control setup wizard, delete this file or pass --setup\n");
    fprintf(fp, "# ===================================================================\n\n");

    fprintf(fp, "# --- DIP Switches ---\n");
    fprintf(fp, "# Starting lives. Valid values: 3, 4, 5, 6\n");
    fprintf(fp, "lives = %d\n\n", cfg->lives);

    fprintf(fp, "# Extra life score threshold (bonus). Valid values: 7000, 10000, 15000, 20000\n");
    fprintf(fp, "bonus = %d\n\n", cfg->bonus);

    fprintf(fp, "# Coins/credits ratio. Valid values:\n");
    fprintf(fp, "#   1C_1C, 2C_1C, 3C_1C, 4C_1C, 5C_1C, 1C_2C, 1C_3C, 1C_4C\n");
    fprintf(fp, "coinage = %s\n\n", coin_str);

    fprintf(fp, "# Cabinet type. Valid values: upright, cocktail\n");
    fprintf(fp, "cabinet = %s\n\n", cfg->cabinet ? "upright" : "cocktail");

    if (has_difficulty) {
        fprintf(fp, "# Game difficulty. Valid values: easy, normal, hard, very_hard\n");
        fprintf(fp, "difficulty = %s\n\n", diff_str);
    }

    fprintf(fp, "# --- Video & Audio ---\n");
    fprintf(fp, "# Start in fullscreen mode. Valid values: 1 (fullscreen), 0 (windowed)\n");
    fprintf(fp, "fullscreen = %d\n\n", cfg->fullscreen ? 1 : 0);

    fprintf(fp, "# MAME-style CRT filter (no external dependencies; uses system OpenGL\n");
    fprintf(fp, "# with automatic software GDI fallback). Valid values:\n");
    fprintf(fp, "#   1 = CRT curved (scanlines + Lanczos + shadow mask + curvature)\n");
    fprintf(fp, "#   2 = CRT flat (scanlines + Lanczos + shadow mask, no curvature)\n");
    fprintf(fp, "#   0 = off (sharp pixels)\n");
    fprintf(fp, "crt = %d\n\n", cfg->crt);

    fprintf(fp, "# Vertical Sync (OpenGL wglSwapIntervalEXT). Valid values:\n");
    fprintf(fp, "#   1 = on, sync to 60 Hz monitor (zero tearing, zero scroll judder, low CPU)\n");
    fprintf(fp, "#   2 = on, tear-free aligned swaps at original arcade Hz (best for VRR/144 Hz)\n");
    fprintf(fp, "#   0 = off (original arcade Hz via CPU timer)\n");
    fprintf(fp, "vsync = %d\n\n", (cfg->vsync >= 0 && cfg->vsync <= 2) ? cfg->vsync : 1);

    fprintf(fp, "# Low-latency input mode (OpenGL Hard GPU Sync + Adaptive Frame Delay).\n");
    fprintf(fp, "# Reduces input lag with VSync (vsync=1: both; vsync=2: Hard Sync; vsync=0: inactive).\n");
    fprintf(fp, "# Valid values: 1 (on, default), 0 (off)\n");
    fprintf(fp, "low_latency = %d\n\n", cfg->low_latency ? 1 : 0);

    fprintf(fp, "# Initial window scale. Valid values: 1..6\n");
    fprintf(fp, "scale = %d\n\n", cfg->scale);

    fprintf(fp, "# Audio enabled at startup. Valid values: 1 (on), 0 (off)\n");
    fprintf(fp, "audio = %d\n\n", cfg->audio ? 1 : 0);

    if (has_overclock) {
        fprintf(fp, "# CPU overclock multiplier to reduce original hardware slowdown (audio stays at 1x).\n");
        fprintf(fp, "# Valid values: 1 (original 1.5 MHz), 2 (3.0 MHz), 3 (4.5 MHz), 4 (6.0 MHz)\n");
        fprintf(fp, "overclock = %d\n\n", (cfg->overclock >= 1 && cfg->overclock <= 4) ? cfg->overclock : 1);
    }

    fprintf(fp, "# --- Gameplay Controls (Keyboard and/or Gamepad) ---\n");
    fprintf(fp, "# Specify 1 or 2 comma-separated bindings (e.g., KEY_SPACE, PAD_A)\n");
    fprintf(fp, "# Keyboard: KEY_A..KEY_Z, KEY_0..KEY_9, KEY_UP, KEY_DOWN, KEY_LEFT,\n");
    fprintf(fp, "#           KEY_RIGHT, KEY_SPACE, KEY_ENTER, KEY_SHIFT, KEY_CTRL, KEY_ALT,\n");
    fprintf(fp, "#           KEY_TAB, KEY_BACKSPACE, KEY_NUM0..KEY_NUM9, KEY_F1..KEY_F12\n");
    fprintf(fp, "# XInput  : PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_A, PAD_B, PAD_X,\n");
    fprintf(fp, "#           PAD_Y, PAD_LB, PAD_RB, PAD_BACK, PAD_START, PAD_LS, PAD_RS,\n");
    fprintf(fp, "#           PAD_RS_UP, PAD_RS_DOWN, PAD_RS_LEFT, PAD_RS_RIGHT\n");
    fprintf(fp, "# WinMM   : JOY_UP, JOY_DOWN, JOY_LEFT, JOY_RIGHT, JOY_BTN1..JOY_BTN16\n\n");

    for (int a = 0; a < DK_ACT_COUNT; a++) {
        if (a == DK_ACT_JUMP && (num_buttons < 0 || (twin_stick && num_buttons < 1))) {
            continue;
        }
        if (a == DK_ACT_BTN2 && num_buttons < 2) {
            continue;
        }
        if (a == DK_ACT_BTN3 && num_buttons < 3) {
            continue;
        }
        if ((a == DK_ACT_R_UP || a == DK_ACT_R_DOWN || a == DK_ACT_R_LEFT || a == DK_ACT_R_RIGHT) && !twin_stick) {
            continue;
        }
        const char *comment = k_action_comments[a];
        if (twin_stick) {
            if (a == DK_ACT_UP) comment = "Left stick up";
            else if (a == DK_ACT_DOWN) comment = "Left stick down";
            else if (a == DK_ACT_LEFT) comment = "Left stick left";
            else if (a == DK_ACT_RIGHT) comment = "Left stick right";
        }
        if (a == DK_ACT_JUMP && btn1_label && btn1_label[0]) {
            comment = btn1_label;
        } else if (a == DK_ACT_BTN2 && btn2_label && btn2_label[0]) {
            comment = btn2_label;
        } else if (a == DK_ACT_BTN3 && btn3_label && btn3_label[0]) {
            comment = btn3_label;
        }
        fprintf(fp, "# %s\n", comment);
        fprintf(fp, "%s = ", k_action_keys[a]);
        const ActionBinds *ab = &cfg->actions[a];
        if (ab->count == 0) {
            fprintf(fp, "NONE\n");
        } else {
            for (int i = 0; i < ab->count; i++) {
                char name[32];
                dkong_bind_to_name(ab->binds[i], name, (int)sizeof(name));
                fprintf(fp, "%s%s", (i > 0) ? ", " : "", name);
            }
            fprintf(fp, "\n");
        }
    }

    fprintf(fp, "\n# --- Fixed Application Hotkeys (NON-redefinable) ---\n");
    fprintf(fp, "# (Quit is configurable above via ctrl_quit; default: KEY_ESC)\n");
    fprintf(fp, "# P            : Pause / resume\n");
    fprintf(fp, "# M            : Mute / unmute audio\n");
    fprintf(fp, "# F2           : Hard reset\n");
    fprintf(fp, "# F5 / F9      : Quicksave / quickload (quicksave.bin)\n");
    fprintf(fp, "# F6           : Cycle CRT filter (curved / flat / off)\n");
    fprintf(fp, "# F11/Alt+Ent  : Toggle fullscreen\n");
    fprintf(fp, "# F12          : Save screenshot PPM\n");

    fclose(fp);
    return 1;
}

int dkong_config_save_ex3(const DkongConfig *cfg, const char *path, const char *title,
                          int num_buttons, const char *btn1_label, const char *btn2_label,
                          const char *btn3_label, int has_difficulty, int has_overclock) {
    return dkong_config_save_ex4(cfg, path, title, num_buttons, btn1_label, btn2_label, btn3_label,
                                 has_difficulty, has_overclock, 0);
}

int dkong_config_save_ex(const DkongConfig *cfg, const char *path, const char *title,
                         int num_buttons, const char *btn1_label, const char *btn2_label,
                         int has_difficulty, int has_overclock) {
    return dkong_config_save_ex3(cfg, path, title, num_buttons, btn1_label, btn2_label, NULL,
                                 has_difficulty, has_overclock);
}

int dkong_config_save_titled(const DkongConfig *cfg, const char *path, const char *title) {
    return dkong_config_save_ex(cfg, path, title, 1, NULL, NULL, 0, 0);
}

int dkong_config_save(const DkongConfig *cfg, const char *path) {
    return dkong_config_save_titled(cfg, path, "Donkey Kong (US set 1, TKG-04)");
}

static void probe_winmm_joy(DkongPadState *pad) {
    JOYCAPSA jc;
    memset(&jc, 0, sizeof(jc));
    if (joyGetDevCapsA(JOYSTICKID1, &jc, sizeof(jc)) == JOYERR_NOERROR) {
        pad->joy_available = 1;
        pad->joy_x_min = jc.wXmin;
        pad->joy_x_max = jc.wXmax;
        pad->joy_y_min = jc.wYmin;
        pad->joy_y_max = jc.wYmax;
    } else {
        pad->joy_available = 0;
        pad->joy_connected = 0;
        pad->joy_mask = 0;
        pad->joy_x_min = 0;
        pad->joy_x_max = 65535;
        pad->joy_y_min = 0;
        pad->joy_y_max = 65535;
    }
}

void dkong_pad_init(DkongPadState *pad) {
    memset(pad, 0, sizeof(*pad));

    /* Load XInput dynamically without extra import libraries */
    static const char *const dlls[] = { "xinput1_4.dll", "xinput9_1_0.dll", "xinput1_3.dll" };
    for (int i = 0; i < 3; i++) {
        HMODULE mod = LoadLibraryA(dlls[i]);
        if (mod) {
            FARPROC fn = GetProcAddress(mod, "XInputGetState");
            if (fn) {
                pad->xinput_dll = (void *)mod;
                pad->xinput_get_state = (void *)fn;
                break;
            }
            FreeLibrary(mod);
        }
    }

    /* Probe WinMM joystick once at init to avoid per-frame 14ms stall when absent */
    probe_winmm_joy(pad);
}

void dkong_pad_on_device_change(DkongPadState *pad) {
    pad->joy_reprobe = 1;
    pad->xpad_poll_cooldown = 0;
}

void dkong_pad_poll(DkongPadState *pad) {
    if (pad->xinput_get_state) {
        if (pad->xpad_connected || pad->xpad_poll_cooldown <= 0) {
            pad->xpad_connected = 0;
            pad->xpad_mask = 0;
            FnXInputGetState fn = (FnXInputGetState)pad->xinput_get_state;
            DkXInputState st;
            memset(&st, 0, sizeof(st));
            if (fn(0, &st) == ERROR_SUCCESS) {
                pad->xpad_connected = 1;
                pad->xpad_poll_cooldown = 0;
                uint32_t m = (uint32_t)st.Gamepad.wButtons;
                const SHORT dead = 12000;
                if (st.Gamepad.sThumbLX < -dead) m |= XPAD_LEFT;
                if (st.Gamepad.sThumbLX >  dead) m |= XPAD_RIGHT;
                if (st.Gamepad.sThumbLY >  dead) m |= XPAD_UP;
                if (st.Gamepad.sThumbLY < -dead) m |= XPAD_DOWN;
                if (st.Gamepad.sThumbRX < -dead) m |= XPAD_RS_LEFT;
                if (st.Gamepad.sThumbRX >  dead) m |= XPAD_RS_RIGHT;
                if (st.Gamepad.sThumbRY >  dead) m |= XPAD_RS_UP;
                if (st.Gamepad.sThumbRY < -dead) m |= XPAD_RS_DOWN;
                pad->xpad_mask = m;
            } else {
                pad->xpad_poll_cooldown = 30;
            }
        } else {
            pad->xpad_poll_cooldown--;
        }
    }

    if (pad->joy_reprobe) {
        pad->joy_reprobe = 0;
        probe_winmm_joy(pad);
    }

    if (!pad->joy_available) {
        pad->joy_connected = 0;
        pad->joy_mask = 0;
        return;
    }

    pad->joy_connected = 0;
    pad->joy_mask = 0;

    JOYINFOEX ji;
    memset(&ji, 0, sizeof(ji));
    ji.dwSize = sizeof(ji);
    ji.dwFlags = JOY_RETURNALL;
    if (joyGetPosEx(JOYSTICKID1, &ji) == JOYERR_NOERROR) {
        pad->joy_connected = 1;
        uint32_t m = (uint32_t)(ji.dwButtons & 0xFFFFu);
        uint32_t xr = pad->joy_x_max - pad->joy_x_min;
        uint32_t yr = pad->joy_y_max - pad->joy_y_min;
        if (xr > 0) {
            uint32_t cx = pad->joy_x_min + xr / 2u;
            uint32_t tx = xr / 4u;
            if (ji.dwXpos < cx - tx) m |= JOY_DIR_LEFT;
            if (ji.dwXpos > cx + tx) m |= JOY_DIR_RIGHT;
        }
        if (yr > 0) {
            uint32_t cy = pad->joy_y_min + yr / 2u;
            uint32_t ty = yr / 4u;
            if (ji.dwYpos < cy - ty) m |= JOY_DIR_UP;
            if (ji.dwYpos > cy + ty) m |= JOY_DIR_DOWN;
        }
        pad->joy_mask = m;
    } else {
        pad->joy_available = 0;
        pad->joy_connected = 0;
        pad->joy_mask = 0;
    }
}

int dkong_pad_detect_pressed(const DkongPadState *pad, InputBinding *out) {
    if (pad->xpad_connected && pad->xpad_mask != 0) {
        for (int i = 0; k_named_xpad[i].name != NULL; i++) {
            if (pad->xpad_mask & k_named_xpad[i].code) {
                out->kind = BIND_XPAD;
                out->code = k_named_xpad[i].code;
                return 1;
            }
        }
    }
    if (pad->joy_connected && pad->joy_mask != 0) {
        static const uint32_t dirs[4] = { JOY_DIR_UP, JOY_DIR_DOWN, JOY_DIR_LEFT, JOY_DIR_RIGHT };
        for (int i = 0; i < 4; i++) {
            if (pad->joy_mask & dirs[i]) {
                out->kind = BIND_JOY;
                out->code = dirs[i];
                return 1;
            }
        }
        for (unsigned bit = 0; bit < 16u; bit++) {
            if (pad->joy_mask & (1u << bit)) {
                out->kind = BIND_JOY;
                out->code = (1u << bit);
                return 1;
            }
        }
    }
    return 0;
}

int dkong_action_pressed(const DkongConfig *cfg, int action, const uint8_t keys[256], const DkongPadState *pad) {
    if (action < 0 || action >= DK_ACT_COUNT) return 0;
    const ActionBinds *ab = &cfg->actions[action];
    for (int i = 0; i < ab->count; i++) {
        InputBinding b = ab->binds[i];
        if (b.kind == BIND_KEY && b.code < 256u && keys[b.code]) {
            return 1;
        }
        if (b.kind == BIND_XPAD && pad->xpad_connected && (pad->xpad_mask & b.code)) {
            return 1;
        }
        if (b.kind == BIND_JOY && pad->joy_connected && (pad->joy_mask & b.code)) {
            return 1;
        }
    }
    return 0;
}
