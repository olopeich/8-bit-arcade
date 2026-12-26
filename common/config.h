#ifndef DKONG_CONFIG_H
#define DKONG_CONFIG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    DK_ACT_RIGHT = 0,
    DK_ACT_LEFT,
    DK_ACT_UP,
    DK_ACT_DOWN,
    DK_ACT_JUMP,
    DK_ACT_COIN,
    DK_ACT_START1,
    DK_ACT_START2,
    DK_ACT_BTN2,
    DK_ACT_BTN3,
    DK_ACT_R_UP,
    DK_ACT_R_DOWN,
    DK_ACT_R_LEFT,
    DK_ACT_R_RIGHT,
    DK_ACT_QUIT,
    DK_ACT_COUNT
} DkongAction;

typedef enum {
    BIND_NONE = 0,
    BIND_KEY,
    BIND_XPAD,
    BIND_JOY
} BindKind;

typedef struct {
    BindKind kind;
    uint32_t code;
} InputBinding;

#define DK_MAX_BINDS 2

typedef struct {
    InputBinding binds[DK_MAX_BINDS];
    int count;
} ActionBinds;

typedef struct {
    /* DIP Switches */
    int lives;      /* 3, 4, 5, 6 */
    int bonus;      /* 7000, 10000, 15000, 20000 */
    int coinage;    /* 0=1C_1C, 1=2C_1C, 2=3C_1C, 3=4C_1C, 4=5C_1C, 5=1C_2C, 6=1C_3C, 7=1C_4C */
    int cabinet;    /* 1=upright, 0=cocktail */
    int difficulty; /* 0=easy, 1=normal, 2=hard, 3=very_hard */

    /* Video & Audio */
    int fullscreen; /* 1=pantalla completa al iniciar, 0=ventana */
    int crt;        /* 0=desactivado, 1=CRT curvo (MAME), 2=CRT plano */
    int vsync;       /* 1=VSync 60Hz (smooth), 2=VSync aligned at native Hz, 0=off */
    int low_latency; /* 1=on (Hard GPU Sync + Adaptive Frame Delay), 0=off */
    int scale;      /* 1..6 */
    int audio;      /* 1=on, 0=off */
    int overclock;  /* 1..4 (1 = original CPU speed; 2..4 = overclock multiplier) */

    /* User-rebindable gameplay controls */
    ActionBinds actions[DK_ACT_COUNT];
} DkongConfig;

typedef struct {
    void     *xinput_dll;
    void     *xinput_get_state;
    int       xpad_connected;
    int       xpad_poll_cooldown;
    uint32_t  xpad_mask;       /* active DkXpad bitmask (incl. left stick) */

    int       joy_available;
    int       joy_reprobe;
    int       joy_connected;
    uint32_t  joy_mask;        /* bits 0..15 buttons, bits 16..19 U/D/L/R */
    uint32_t  joy_x_min, joy_x_max;
    uint32_t  joy_y_min, joy_y_max;
} DkongPadState;

/* XInput / joystick abstract button codes (stored in InputBinding.code) */
#define XPAD_UP    0x0001u
#define XPAD_DOWN  0x0002u
#define XPAD_LEFT  0x0004u
#define XPAD_RIGHT 0x0008u
#define XPAD_START 0x0010u
#define XPAD_BACK  0x0020u
#define XPAD_LS    0x0040u
#define XPAD_RS    0x0080u
#define XPAD_LB    0x0100u
#define XPAD_RB    0x0200u
#define XPAD_A     0x1000u
#define XPAD_B     0x2000u
#define XPAD_X     0x4000u
#define XPAD_Y        0x8000u
#define XPAD_RS_UP    0x00010000u
#define XPAD_RS_DOWN  0x00020000u
#define XPAD_RS_LEFT  0x00040000u
#define XPAD_RS_RIGHT 0x00080000u

#define JOY_DIR_UP    (1u << 16)
#define JOY_DIR_DOWN  (1u << 17)
#define JOY_DIR_LEFT  (1u << 18)
#define JOY_DIR_RIGHT (1u << 19)

void        dkong_config_defaults(DkongConfig *cfg);
void        dkong_config_set_twin_stick_defaults(DkongConfig *cfg);
int         dkong_config_load(DkongConfig *cfg, const char *path);
int         dkong_config_save(const DkongConfig *cfg, const char *path);
int         dkong_config_save_titled(const DkongConfig *cfg, const char *path, const char *title);
int         dkong_config_save_ex(const DkongConfig *cfg, const char *path, const char *title,
                                 int num_buttons, const char *btn1_label, const char *btn2_label,
                                 int has_difficulty, int has_overclock);
int         dkong_config_save_ex3(const DkongConfig *cfg, const char *path, const char *title,
                                  int num_buttons, const char *btn1_label, const char *btn2_label,
                                  const char *btn3_label, int has_difficulty, int has_overclock);
int         dkong_config_save_ex4(const DkongConfig *cfg, const char *path, const char *title,
                                  int num_buttons, const char *btn1_label, const char *btn2_label,
                                  const char *btn3_label, int has_difficulty, int has_overclock,
                                  int twin_stick);
uint8_t     dkong_config_dsw0(const DkongConfig *cfg);
int         dkong_is_reserved_vk(uint32_t vk);
int         dkong_is_reserved_vk_for_action(int action, uint32_t vk);
const char *dkong_action_key(int action);
const char *dkong_action_label(int action);
void        dkong_bind_to_name(InputBinding b, char *out, int out_size);

void dkong_pad_init(DkongPadState *pad);
void dkong_pad_on_device_change(DkongPadState *pad);
void dkong_pad_poll(DkongPadState *pad);
int  dkong_pad_detect_pressed(const DkongPadState *pad, InputBinding *out);
int  dkong_action_pressed(const DkongConfig *cfg, int action, const uint8_t keys[256], const DkongPadState *pad);

#ifdef __cplusplus
}
#endif

#endif /* DKONG_CONFIG_H */
