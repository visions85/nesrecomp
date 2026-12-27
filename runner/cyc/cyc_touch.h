/*
 * cyc_touch.h - on-screen controls of the windowed cycle host.
 *
 * A direction pad at the lower left, the buttons at the lower right, Menu at
 * the upper left, Start and Select at the upper right. They are drawn over the picture in
 * drawable pixels (never into cyc_frame_argb()) and press player 1's buttons;
 * bindings do not matter to them. A title names the extra buttons it wants
 * (CycInputProfile.touch_label); L and R sit above the pad and the buttons.
 *
 * Used where the screen is the controller: Android, or NESRECOMP_TOUCH=1 (the
 * mouse is then a finger, for work on the layout). Elsewhere every call is a
 * no-op.
 *
 * Fingers are read by an event watch: SDL delivers them on the thread that got
 * them (Android's own), before its renderer moves them into the picture's
 * viewport. A tap shorter than a frame still counts for one.
 */
#pragma once
#include "cyc_input.h"
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

struct SDL_Renderer;
enum { CYC_TOUCH_AUTO, CYC_TOUCH_ON, CYC_TOUCH_OFF };   /* AUTO: until a controller or keyboard is used; a touch brings them back */

bool cyc_touch_available(void);
void cyc_touch_start(const CycInputProfile *profile);   /* before the renderer is created */
void cyc_touch_stop(void);                              /* before it is destroyed */
void cyc_touch_configure(int mode, int size, int opacity);
/* Adds what the fingers hold to player 1. active: the game is being played, no menu is over it. */
void cyc_touch_apply(CycInputState *st, bool active);
void cyc_touch_draw(struct SDL_Renderer *ren);          /* after the picture, before a menu */

#ifdef __cplusplus
}
#endif
