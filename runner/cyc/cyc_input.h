/*
 * cyc_input.h - the windowed cycle host's input actions and their bindings.
 *
 * Every input the player has is an action with a keyboard binding and a
 * controller binding:
 *
 *   the controller buttons of each player (A B Select Start Up Down Left Right),
 *   read from the keyboard or from a game controller as the player's source
 *   says (config.ini [Input] PlayerNSource: 0 none, 1 keyboard, 2 gamepad);
 *   a keyboard player 1 also reads the first controller no player named, so a
 *   pad plugged in works at once and player 2 takes the next one;
 *
 *   host shortcuts, read from the keyboard and from every open controller:
 *   Disk (the FDS side swap, cyc_disk_action.h; offered only for a disk
 *   program), Menu (the runtime menu), Fast-forward (held), Screenshot,
 *   Fullscreen, Save-state browser (F7), Rewind (F8).
 *
 * A keyboard binding is an SDL scancode (0: unbound). A controller binding
 * uses recomp-ui's portable encoding (recomp_launcher.h RECOMP_LAUNCHER_PAD_*),
 * so the launcher's binding editor edits these values directly: 0 unbound,
 * 1 + button, 100 + axis * 2 + positive, 1000 + a mask of buttons held together
 * (a chord). In config.ini they are SDL's own names: "Z", "Left Shift",
 * "a", "leftshoulder", "lefttrigger+", "leftx-", "back+start", "none".
 *
 * A key or button bound to a shortcut is the shortcut's: while the shortcut is
 * held it does not also press a controller button.
 *
 * cyc_input_eval() is a pure function of the bindings and one frame of device
 * state, so the whole mapping is unit-tested without a window
 * (runner/cyc/input_test.c).
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#ifndef CYC_INPUT_PLAYERS
#define CYC_INPUT_PLAYERS 2
#endif
#if CYC_INPUT_PLAYERS < 2 || CYC_INPUT_PLAYERS > 4
#error CYC_INPUT_PLAYERS must be between 2 and 4
#endif
#define CYC_INPUT_BUTTONS 8      /* NES bit order, MSB first: A B Select Start Up Down Left Right */
#define CYC_INPUT_MAX_PADS 8
#define CYC_INPUT_PAD_AXES 6     /* SDL_CONTROLLER_AXIS_MAX */
/* Optional host-only game actions beside the NES pad: L and R, plus an
 * opt-in X, Y and Z (GAME_BUTTONS 3-5 in nesrecomp_add_cycle_game) and E1 to
 * E10 (6-15). They reach nes_input_game_buttons() offline, in replays and input
 * routes; online input carries only L, R and X (11-bit rows; L and R where a
 * peer seats several local players), so the others read 0 in a netplay room. */
#ifndef CYC_GAME_BUTTONS
#define CYC_GAME_BUTTONS 2
#endif
#if CYC_GAME_BUTTONS < 2 || CYC_GAME_BUTTONS > 15
#error CYC_GAME_BUTTONS must be 2 to 15
#endif
enum { CYC_GAME_L = 1u, CYC_GAME_R = 2u, CYC_GAME_X = 4u, CYC_GAME_Y = 8u, CYC_GAME_Z = 16u };
#define CYC_GAME_E(n) (1u << (4 + (n)))          /* E1 (n = 1) to E10 */
#define CYC_GAME_BUTTONS_MAIN (CYC_GAME_BUTTONS < 5 ? CYC_GAME_BUTTONS : 5)   /* L to Z: the launcher and the touch controls have these */

typedef enum {
    CYC_SC_DISK,
    CYC_SC_MENU,
    CYC_SC_FAST_FORWARD,
    CYC_SC_SCREENSHOT,
    CYC_SC_FULLSCREEN,
    CYC_SC_STATE_MENU,
    CYC_SC_REWIND,
    CYC_SC_BUG_REPORT,      /* cyc_bug_report.h */
    CYC_SC_QUICK_SAVE,      /* the save state slot of their own, without the menu */
    CYC_SC_QUICK_LOAD,
    CYC_SC_COUNT
} CycShortcut;

/* Optional game actions, separate from the eight physical NES pad bits.
 * Strings use the same portable names as config.ini; NULL keeps a default. */
typedef struct CycInputProfile {
    const char *id;
    const char *game_label[CYC_GAME_BUTTONS];
    const char *game_key[CYC_GAME_BUTTONS];
    const char *game_pad[CYC_GAME_BUTTONS];
    const char *shortcut_pad[CYC_SC_COUNT];
    const char *shortcut_key[CYC_SC_COUNT];      /* NULL: the runtime's own */
    const char *touch_label[CYC_GAME_BUTTONS];   /* on-screen controls (cyc_touch.h): NULL has no button there */
    /* The right stick holds one of eight game buttons, by its direction: this one (an index) up, the next up-right, and on
     * clockwise. 0: none. A player who bound the right stick to anything keeps it for that. */
    int stick_first;
    /* Game buttons (a mask) whose controller button is also part of a shortcut's chord (cyc_input_taps). */
    uint32_t tap;
    /* The same for the NES pad's own buttons (bits as in CycInputState.buttons): cyc_input_tap_pad. */
    uint8_t tap_pad;
} CycInputProfile;

/* recomp-ui's portable controller-binding encoding (recomp_launcher.h). */
#define CYC_PAD_BUTTON(code) (1 + (code))
#define CYC_PAD_AXIS(code, positive) (100 + (code) * 2 + ((positive) ? 1 : 0))
#define CYC_PAD_COMBO(mask) (1000 + (int)(mask))
#define CYC_PAD_IS_BUTTON(v) ((v) > 0 && (v) < 100)
#define CYC_PAD_IS_AXIS(v) ((v) >= 100 && (v) < 1000)
#define CYC_PAD_IS_COMBO(v) ((v) >= 1000)

typedef struct {
    int key;   /* SDL_Scancode, 0 = unbound */
    int pad;   /* portable encoding, 0 = unbound */
} CycBinding;

typedef struct CycBindings {
    int  source[CYC_INPUT_PLAYERS];            /* 0 none, 1 keyboard, 2 gamepad */
    char device[CYC_INPUT_PLAYERS][40];        /* preferred controller GUID ("" = any free one) */
    int  deadzone[CYC_INPUT_PLAYERS];          /* 0..100 percent of full stick travel */
    CycBinding button[CYC_INPUT_PLAYERS][CYC_INPUT_BUTTONS];
    CycBinding shortcut[CYC_SC_COUNT];
    CycBinding game_button[CYC_INPUT_PLAYERS][CYC_GAME_BUTTONS];
    unsigned shortcut_off;                     /* bitmask to deactivate CycShortcuts the system cannot use */
    int stick_first;                           /* the profile's */
    bool stick_off;                            /* the player wants no game buttons on the right stick */
} CycBindings;

void cyc_bindings_default(CycBindings *b);
void cyc_bindings_profile(CycBindings *b, const CycInputProfile *profile);
const char *cyc_game_button_key(int button);
const char *cyc_game_button_label(int button);

/* Names: settings keys ("a", "disk") and player-facing labels. */
const char *cyc_button_key(int button);        /* "a" "b" "select" "start" "up" "down" "left" "right" */
const char *cyc_button_label(int button);      /* "A" ... "Right" */
const char *cyc_shortcut_key(int shortcut);    /* "disk" "menu" "fast_forward" "screenshot" "fullscreen" "state_menu" "rewind" .. */
const char *cyc_shortcut_label(int shortcut);  /* "Disk (swap side)" ... */
/* Whether a shortcut may take key v (pad false) or controller binding v (true):
 * nothing else has it. What a shortcut holds is no longer the game's, so a key
 * or a button somebody plays with is not free; a chord is, unless it is part of
 * another shortcut's chord or has that chord in it (both would go off). */
bool cyc_shortcut_free(const CycBindings *b, int shortcut, bool pad, int v);

/* Text forms (config.ini): false when the text names nothing SDL knows. */
void cyc_key_text(int scancode, char *out, size_t n);
bool cyc_key_parse(const char *text, int *scancode);
void cyc_pad_text(int binding, char *out, size_t n);
bool cyc_pad_parse(const char *text, int *binding);
/* A short label for toasts and the bar: "D", "LB", "RT", "BACK+START". */
void cyc_binding_hint(const CycBinding *b, char *out, size_t n);

/* Controller families for menu labels. A PlayStation family names the pad
 * part the PlayStation way (L1, R2, OPTIONS, SHARE) and writes the face
 * buttons as the bytes below, which recomp-ui's menu draws as the cross,
 * circle, square and triangle shapes. Only for text that menu draws. */
#define CYC_PAD_FAMILY_GENERIC 0
#define CYC_PAD_FAMILY_PS3     3
#define CYC_PAD_FAMILY_PS4     4
#define CYC_PAD_FAMILY_PS5     5
#define CYC_PAD_FAMILY_IS_PS(f) ((f) >= CYC_PAD_FAMILY_PS3 && (f) <= CYC_PAD_FAMILY_PS5)
#define CYC_GLYPH_CROSS    "\x01"
#define CYC_GLYPH_CIRCLE   "\x02"
#define CYC_GLYPH_SQUARE   "\x03"
#define CYC_GLYPH_TRIANGLE "\x04"
void cyc_binding_hint_family(const CycBinding *b, int family, char *out, size_t n);

/* One frame of device state. */
typedef struct CycInputFrame {
    const uint8_t *keys;                       /* SDL_GetKeyboardState */
    int            key_count;
    int            pad_count;
    uint32_t       pad_buttons[CYC_INPUT_MAX_PADS];            /* bit n: SDL_GameControllerButton n */
    int16_t        pad_axes[CYC_INPUT_MAX_PADS][CYC_INPUT_PAD_AXES];
    const char    *pad_guid[CYC_INPUT_MAX_PADS];
} CycInputFrame;

typedef struct CycInputState {
    uint8_t buttons[CYC_INPUT_PLAYERS];        /* NES pad bits, opposite directions resolved */
    bool    shortcut[CYC_SC_COUNT];            /* held this frame */
    int     player_pad[CYC_INPUT_PLAYERS];     /* index into the frame's pads, -1 none */
    uint32_t game_buttons[CYC_INPUT_PLAYERS];  /* CYC_GAME_*; never latched by the NES */
    uint32_t game_pad[CYC_INPUT_PLAYERS];      /* those of them a controller button holds, and no key */
} CycInputState;

/* Which pad each gamepad-source player reads: its device GUID if connected,
 * else the first connected pad no earlier player took. */
void cyc_input_assign(const CycBindings *b, const CycInputFrame *f, int player_pad[CYC_INPUT_PLAYERS]);

void cyc_input_eval(const CycBindings *b, const CycInputFrame *f, CycInputState *out);

/* Game buttons whose controller button is also part of a shortcut's chord (a click of the right stick, with the left stick's
 * the Menu): which of the two is meant shows only when it is let go. Such a button is held for a moment then, and not at all
 * when a chord took it meanwhile. A key acts at once, as every other button. Call after cyc_input_eval, once per loop. */
#define CYC_INPUT_TAP_FRAMES 3
typedef struct {
    uint32_t held[CYC_INPUT_PLAYERS], taken[CYC_INPUT_PLAYERS];
    uint8_t left[CYC_INPUT_PLAYERS][CYC_GAME_BUTTONS];
    uint8_t pad_frames[CYC_INPUT_PLAYERS][CYC_INPUT_BUTTONS], pad_left[CYC_INPUT_PLAYERS][CYC_INPUT_BUTTONS], pad_taken[CYC_INPUT_PLAYERS];
} CycInputTaps;
void cyc_input_taps(CycInputTaps *t, const CycBindings *b, uint32_t mask, const CycInputFrame *f, CycInputState *st);
/* The NES pad's buttons (Select, when Back + another button is a shortcut), for a game where holding one means something too:
 * held longer than this many loops without a chord it is down, and stays so until it is let go. */
#define CYC_INPUT_HOLD_FRAMES 20
void cyc_input_tap_pad(CycInputTaps *t, const CycBindings *b, uint8_t mask, const CycInputFrame *f, CycInputState *st);

#ifdef __cplusplus
}
#endif
