/*
 * cyc_bug_report.h - the player's bug report: freeze, type, save or send.
 *
 * The "Report a bug" shortcut (F9, controller Back + Y, or the menu's row)
 * pauses the game at a frame boundary and opens a text box (cyc_bug_ui.cpp).
 * What the report holds is taken when the box opens, so nothing typed or
 * waited for changes it. The report is one folder, and the game goes on:
 *
 *   bug-reports/YYYYMMDD-HHMMSS/        beside the executable (or the per-user folder;
 *                                       NESRECOMP_BUG_REPORT_DIR names another)
 *     report.txt                        the text, then the player's GitHub username if
 *                                       they gave one, and what the program knows
 *     screenshot.png                    the picture on screen
 *     now.cycstate                      the machine as it was frozen
 *     replays/*.cycreplay[.state ...]   the last N segments of the always-on
 *                                       recording (cyc_replay.h): a save state
 *                                       every ten seconds and every input since,
 *                                       so any frame in between can be reached
 *                                       (tools/cyc/replay_diagnostic.py)
 *     states/frame-NNNNNNNN.cycstate    instead of replays/ when nothing is being
 *                                       recorded (online play, or Replay capture
 *                                       off): the last N save states, ten seconds
 *                                       apart, kept in memory until a report
 *     config.ini                        the settings
 *
 * A title may name a place where its maker gets the reports: the box then
 * offers to send this one there too (cyc_bug_upload.h). Without that, nothing
 * is sent anywhere. Reports are never removed by the program. They hold no
 * ROM file, but do hold the machine's RAM and the game's save data.
 * Online play cannot be frozen for the other player: the match goes on behind
 * the box.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define CYC_BUG_STATES_MAX  60
#define CYC_BUG_STATE_FRAMES 600         /* as CYC_REPLAY_SEGMENT_FRAMES */

void cyc_bug_init(const char *title, const char *config_path);
void cyc_bug_shutdown(void);
/* After each finished frame: keeps the save states when no recording runs. */
void cyc_bug_frame(int keep);
/* Take the machine, the picture and the recording as they are now. */
bool cyc_bug_capture(const uint32_t *pixels, int width, int height, char *err, size_t err_len);
bool cyc_bug_captured(void);
/* How many save states a report could hold now. */
int  cyc_bug_states_available(void);
/* Write the captured report with at most `states` save states; the folder goes
 * into out. `github`: the player's name there, NULL or "" for none. False: err,
 * and the capture is kept for another try. */
bool cyc_bug_send(const char *text, const char *github, int states, char *out, size_t out_len, char *err, size_t err_len);
void cyc_bug_discard(void);
/* Where the reports are. Without `make`, false when there is no such folder yet. */
bool cyc_bug_folder(bool make, char *out, size_t n);

/* ---- the text box (cyc_bug_ui.cpp; recomp-ui builds) ---- */
/* The menu's row: the window captures and opens at its next loop. */
void cyc_bug_ui_request(void);
bool cyc_bug_ui_take_request(void);
/* *states, *send and github[40]: the player's choices, kept. send NULL: there is nowhere to send it, and no name is asked for. */
void cyc_bug_ui_open(int *states, bool *send, char *github, bool online);
bool cyc_bug_ui_is_open(void);
void cyc_bug_ui_event(const void *sdl_event);
bool cyc_bug_ui_type(const char *utf8);             /* TCP: as typed; false when closed */
void cyc_bug_ui_render(void);
/* One answer after the box closes: 1 saved (and to be sent, if *send), 2 cancelled, 0 none yet. */
int  cyc_bug_ui_result(char *folder, size_t n);

#ifdef __cplusplus
}
#endif
