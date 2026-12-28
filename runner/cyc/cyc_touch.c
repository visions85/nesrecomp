/* cyc_touch.c - see cyc_touch.h. */
#include "cyc_touch.h"
#include "cyc_overlay.h"

#include <SDL.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { DPAD = -1, FINGERS = 10, MENU_BIT = CYC_INPUT_BUTTONS + CYC_GAME_BUTTONS, BUTTONS = MENU_BIT + 1 };
enum { SHAPE_ROUND, SHAPE_PILL, SHAPE_CROSS, SHAPES };
typedef struct { float x, y, r; int shape; const char *label; } Spot;   /* r: a pill's half height; its half width is PILL times that */
#define PILL 2.3f

static const CycInputProfile *s_profile;
static bool s_on, s_shown = true;
static int s_mode, s_size = 100, s_opacity = 65;
static SDL_Texture *s_tex[SHAPES];

/* shared with the thread that delivers the fingers */
static SDL_SpinLock s_lock;
static struct { SDL_FingerID id; bool down, pad; float x, y; uint32_t slid; } s_finger[FINGERS];
static uint32_t s_tapped;
static bool s_touched, s_live;                         /* s_live: fingers press buttons (shown, no menu) */
static int s_w, s_h;
static Spot s_spot[BUTTONS], s_pad;

bool cyc_touch_available(void)
{
#ifdef __ANDROID__
    return true;
#else
    static int on = -1;
    if (on < 0) { const char *e = getenv("NESRECOMP_TOUCH"); on = e && *e && *e != '0'; }
    return on != 0;
#endif
}

/* ---- where everything is (lock held) ---- */

static void place(int b, float x, float y, float r, int shape, const char *label)
{
    s_spot[b] = (Spot){x, y, r, shape, label};
}

static void layout(int w, int h)
{
    s_w = w; s_h = h;
    memset(s_spot, 0, sizeof s_spot);
    /* A share of the short side, but no larger than thumbs need: on a tablet
     * the controls stay in the corners. */
    float dpi = 0, u = (float)(w < h ? w : h) * (float)s_size / 100.0f;
    if (SDL_GetDisplayDPI(0, NULL, &dpi, NULL) == 0 && dpi > 60) {
        const float most = dpi * 3.1f * (float)s_size / 100.0f;   /* the short side of a large phone, in inches */
        if (u > most) u = most;
    }
    const float W = (float)w, H = (float)h, m = u * 0.045f;
    s_pad = (Spot){m + u * 0.20f, H - m - u * 0.20f, u * 0.20f, SHAPE_CROSS, NULL};
    const float r = u * 0.092f;
    place(0, W - m - r, H - m - r - u * 0.135f, r, SHAPE_ROUND, "A");
    place(1, W - m - r - u * 0.215f, H - m - r - u * 0.02f, r, SHAPE_ROUND, "B");
    /* The small ones at the top, beside a 4:3 picture and clear of what a
     * wide one keeps at its edges: a game's texts are at the middle. */
    const float side = m + u * 0.26f, top = m + u * 0.012f;
    place(MENU_BIT, side, top, u * 0.036f, SHAPE_PILL, "MENU");
    place(3, W - side, top, u * 0.036f, SHAPE_PILL, "START");
    place(2, W - side, top + u * 0.105f, u * 0.036f, SHAPE_PILL, "SELECT");
    const float s = u * 0.064f;
    const struct { float x, y; } at[] = {
        {m + s, H - m - u * 0.52f}, {W - m - s, H - m - u * 0.52f},                       /* L, R */
        {W - m - u * 0.40f, H - m - u * 0.30f}, {W - m - u * 0.205f, H - m - u * 0.375f},  /* X, Y */
        {W - m - u * 0.44f, H - m - s}};                                                 /* Z */
    for (int i = 0; i < CYC_GAME_BUTTONS_MAIN; ++i) {
        const char *label = s_profile ? s_profile->touch_label[i] : NULL;
        if (label) place(CYC_INPUT_BUTTONS + i, at[i].x, at[i].y, s, SHAPE_ROUND, label);
    }
}

static bool over(const Spot *p, float x, float y)
{
    if (p->r <= 0) return false;
    const float dx = x - p->x, dy = y - p->y;
    if (p->shape == SHAPE_PILL) return fabsf(dx) < p->r * PILL * 1.1f && fabsf(dy) < p->r * 1.9f;
    const float r = p->r * 1.28f;                       /* so that a thumb between A and B holds both */
    return dx * dx + dy * dy < r * r;
}

static uint32_t pad_bits(float x, float y)
{
    const float dx = x - s_pad.x, dy = y - s_pad.y, ax = fabsf(dx), ay = fabsf(dy);
    if (dx * dx + dy * dy < s_pad.r * s_pad.r * 0.03f) return 0;
    uint32_t bits = 0;
    /* A diagonal is where the smaller part is more than half of the larger:
     * running does not climb, and Down + A slides also with a tilted thumb. */
    if (ax > ay * 0.5f) bits |= 1u << (dx < 0 ? 6 : 7);
    if (ay > ax * 0.5f) bits |= 1u << (dy < 0 ? 4 : 5);
    return bits;
}

static uint32_t finger_bits(int i)
{
    if (!s_finger[i].down) return 0;
    if (s_finger[i].pad) return pad_bits(s_finger[i].x, s_finger[i].y);
    uint32_t bits = 0;
    for (int b = 0; b < BUTTONS; ++b)
        if (over(&s_spot[b], s_finger[i].x, s_finger[i].y)) bits |= 1u << b;
    return bits & s_finger[i].slid;
}

static int SDLCALL watch(void *user, SDL_Event *ev)
{
    (void)user;
    if (ev->type != SDL_FINGERDOWN && ev->type != SDL_FINGERUP && ev->type != SDL_FINGERMOTION) return 1;
    SDL_AtomicLock(&s_lock);
    int i = 0;
    while (i < FINGERS && !(s_finger[i].down && s_finger[i].id == ev->tfinger.fingerId)) ++i;
    if (ev->type == SDL_FINGERDOWN) {
        if (i == FINGERS) for (i = 0; i < FINGERS && s_finger[i].down;) ++i;
        s_touched = true;
        if (i < FINGERS && s_live) {
            s_finger[i].id = ev->tfinger.fingerId;
            s_finger[i].down = true;
            s_finger[i].x = ev->tfinger.x * (float)s_w;
            s_finger[i].y = ev->tfinger.y * (float)s_h;
            const float dx = s_finger[i].x - s_pad.x, dy = s_finger[i].y - s_pad.y, r = s_pad.r * 1.35f;
            /* What a finger may press: a thumb rolls from button to button,
             * but Start, Select and Menu only take a finger put on them. */
            uint32_t small = 1u << MENU_BIT | 1u << 2 | 1u << 3;
            s_finger[i].pad = false;
            s_finger[i].slid = ~0u;
            uint32_t bits = finger_bits(i);
            if (!bits) s_finger[i].pad = dx * dx + dy * dy < r * r;
            s_finger[i].slid = bits & small ? bits & small : ~small;
        }
    } else if (i < FINGERS) {
        s_finger[i].x = ev->tfinger.x * (float)s_w;
        s_finger[i].y = ev->tfinger.y * (float)s_h;
    }
    if (i < FINGERS) {
        if (s_live) s_tapped |= finger_bits(i);
        if (ev->type == SDL_FINGERUP) s_finger[i].down = false;
    }
    SDL_AtomicUnlock(&s_lock);
    return 1;
}

void cyc_touch_start(const CycInputProfile *profile)
{
    if (!cyc_touch_available() || s_on) return;
#ifndef __ANDROID__
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "1");
#endif
    s_profile = profile;
    memset(s_finger, 0, sizeof s_finger);
    s_tapped = 0;
    s_live = s_touched = false;
    s_w = s_h = 0;
    SDL_AddEventWatch(watch, NULL);
    s_on = true;
}

void cyc_touch_stop(void)
{
    if (!s_on) return;
    SDL_DelEventWatch(watch, NULL);
    for (int i = 0; i < SHAPES; ++i) { if (s_tex[i]) SDL_DestroyTexture(s_tex[i]); s_tex[i] = NULL; }
    s_on = false;
}

void cyc_touch_configure(int mode, int size, int opacity)
{
    if (mode != s_mode) s_shown = true;
    if (size != s_size) s_w = 0;                        /* laid out anew by the next draw */
    s_mode = mode; s_size = size; s_opacity = opacity;
}

void cyc_touch_apply(CycInputState *st, bool active)
{
    if (!s_on) return;
    bool other = false;
    for (int p = 0; p < CYC_INPUT_PLAYERS; ++p) other |= st->buttons[p] || st->game_buttons[p];
    SDL_AtomicLock(&s_lock);
    const bool was = s_shown;
    if (s_mode == CYC_TOUCH_ON) s_shown = true;
    else if (s_mode == CYC_TOUCH_OFF) s_shown = false;
    else if (s_touched) s_shown = true;
    else if (other) s_shown = false;
    s_touched = false;
    const bool live = active && s_shown && was;         /* the touch that brings them back presses nothing */
    if (!live) { for (int i = 0; i < FINGERS; ++i) s_finger[i].down = false; s_tapped = 0; }
    s_live = active && s_shown;
    uint32_t bits = s_tapped;
    s_tapped = 0;
    for (int i = 0; i < FINGERS; ++i) bits |= finger_bits(i);
    SDL_AtomicUnlock(&s_lock);
    for (int b = 0; b < CYC_INPUT_BUTTONS; ++b)
        if (bits >> b & 1) st->buttons[0] |= (uint8_t)(0x80 >> b);
    if ((st->buttons[0] & 0x0C) == 0x0C) st->buttons[0] &= (uint8_t)~0x0C;
    if ((st->buttons[0] & 0x03) == 0x03) st->buttons[0] &= (uint8_t)~0x03;
    st->game_buttons[0] |= bits >> CYC_INPUT_BUTTONS & ((1u << CYC_GAME_BUTTONS) - 1);
    if (bits >> MENU_BIT & 1) st->shortcut[CYC_SC_MENU] = true;
}

/* ---- the picture ---- */

static float box(float x, float y, float w, float h, float r)   /* distance to a rounded box's edge, below 0 inside */
{
    const float dx = fabsf(x) - w + r, dy = fabsf(y) - h + r;
    const float ox = dx > 0 ? dx : 0, oy = dy > 0 ? dy : 0, in = dx > dy ? dx : dy;
    return sqrtf(ox * ox + oy * oy) + (in < 0 ? in : 0) - r;
}

static SDL_Texture *shape_texture(SDL_Renderer *ren, int shape)
{
    if (s_tex[shape]) return s_tex[shape];
    const int h = shape == SHAPE_CROSS ? 512 : shape == SHAPE_ROUND ? 256 : 128;
    const int w = shape == SHAPE_PILL ? (int)(h * PILL) : h;
    uint32_t *px = malloc((size_t)w * (size_t)h * 4);
    if (!px) return NULL;
    const float half = (float)h * 0.5f - 2.0f, line = half * (shape == SHAPE_CROSS ? 0.025f : 0.06f);
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            const float x = (float)i + 0.5f - (float)w * 0.5f, y = (float)j + 0.5f - (float)h * 0.5f;
            float d;
            if (shape == SHAPE_ROUND) d = sqrtf(x * x + y * y) - half;
            else if (shape == SHAPE_PILL) d = box(x, y, (float)w * 0.5f - 2.0f, half, half);
            else {
                const float a = box(x, y, half, half * 0.36f, half * 0.1f), b = box(x, y, half * 0.36f, half, half * 0.1f);
                d = a < b ? a : b;
            }
            float in = 0.5f - d, ring = 0.5f - (fabsf(d + line) - line);
            in = in < 0 ? 0 : in > 1 ? 1 : in;
            ring = ring < 0 ? 0 : ring > 1 ? 1 : ring;
            const float alpha = in * (0.42f + 0.58f * ring);
            const uint32_t c = (uint32_t)(40.0f + 215.0f * ring);   /* dark inside, a light edge: visible on any picture */
            px[(size_t)j * (size_t)w + (size_t)i] = (uint32_t)(alpha * 255.0f) << 24 | c << 16 | c << 8 | c;
        }
    SDL_Texture *t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (t) {
        SDL_UpdateTexture(t, NULL, px, w * 4);
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(t, SDL_ScaleModeLinear);
    }
    free(px);
    return s_tex[shape] = t;
}

static void text(SDL_Renderer *ren, const char *s, float x, float y, float room)
{
    const int n = (int)strlen(s), cols = n * 4 - 1;
    int k = (int)(room / (float)(cols > 7 ? cols : 7));
    if (k < 1) k = 1;
    int px = (int)x - cols * k / 2;
    const int py = (int)y - 5 * k / 2;
    for (; *s; ++s, px += 4 * k) {
        const uint8_t *g = cyc_overlay_glyph(*s);
        for (int r = 0; g && r < 5; ++r)
            for (int c = 0; c < 3; ++c)
                if (g[r] & (4 >> c)) { const SDL_Rect q = {px + c * k, py + r * k, k, k}; SDL_RenderFillRect(ren, &q); }
    }
}

static void draw_spot(SDL_Renderer *ren, const Spot *p, bool held)
{
    SDL_Texture *t = shape_texture(ren, p->shape);
    if (!t || p->r <= 0) return;
    const int alpha = held ? 255 : 255 * s_opacity / 100;
    const float hw = p->r * (p->shape == SHAPE_PILL ? PILL : 1.0f);
    const SDL_Rect at = {(int)(p->x - hw), (int)(p->y - p->r), (int)(hw * 2), (int)(p->r * 2)};
    SDL_SetTextureAlphaMod(t, (Uint8)alpha);
    SDL_SetTextureColorMod(t, 255, 255, held && p->shape != SHAPE_CROSS ? 120 : 255);
    SDL_RenderCopy(ren, t, NULL, &at);
    if (!p->label) return;
    const float room = p->shape == SHAPE_PILL ? hw * 1.45f : p->r * 1.45f, off = p->r * 0.05f + 1.0f;
    SDL_SetRenderDrawColor(ren, 0, 0, 0, (Uint8)alpha);   /* a shadow: the letters show on a bright picture too */
    text(ren, p->label, p->x + off, p->y + off, room);
    SDL_SetRenderDrawColor(ren, 255, 255, 255, (Uint8)alpha);
    text(ren, p->label, p->x, p->y, room);
}

void cyc_touch_draw(SDL_Renderer *ren)
{
    if (!s_on) return;
    int w = 0, h = 0, lw = 0, lh = 0;
    SDL_GetRendererOutputSize(ren, &w, &h);
    if (w <= 0 || h <= 0) return;
    Spot spot[BUTTONS], pad;
    uint32_t held = 0;
    SDL_AtomicLock(&s_lock);
    if (w != s_w || h != s_h) layout(w, h);
    memcpy(spot, s_spot, sizeof spot);
    pad = s_pad;
    for (int i = 0; i < FINGERS; ++i) held |= finger_bits(i);
    SDL_AtomicUnlock(&s_lock);
    if (!s_shown) return;
    SDL_Rect viewport;
    SDL_RenderGetLogicalSize(ren, &lw, &lh);
    SDL_RenderGetViewport(ren, &viewport);
    SDL_RenderSetLogicalSize(ren, 0, 0);
    SDL_RenderSetViewport(ren, NULL);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    draw_spot(ren, &pad, false);
    for (int d = 0; d < 4; ++d) {                       /* a mark on each arm: Up Down Left Right */
        const float dx = d == 2 ? -0.68f : d == 3 ? 0.68f : 0, dy = d == 0 ? -0.68f : d == 1 ? 0.68f : 0;
        const bool on = held >> (4 + d) & 1;
        const Spot dot = {pad.x + dx * pad.r, pad.y + dy * pad.r, pad.r * (on ? 0.26f : 0.13f), SHAPE_ROUND, NULL};
        draw_spot(ren, &dot, on);
    }
    for (int b = 0; b < BUTTONS; ++b) draw_spot(ren, &spot[b], held >> b & 1);
    SDL_RenderSetLogicalSize(ren, lw, lh);
    SDL_RenderSetViewport(ren, &viewport);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
}
