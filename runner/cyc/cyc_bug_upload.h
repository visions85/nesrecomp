/*
 * cyc_bug_upload.h - a saved bug report goes to the title's maker too.
 *
 * Only for a title that names a place for it (CycHostExtras.post_bug_report)
 * and only for a report the player sends: the box (cyc_bug_ui.cpp) says what
 * goes where and has a tick to keep the report on the disk instead. Nothing is
 * asked of the network before that.
 *
 * The report is saved as ever (cyc_bug_report.h). Its folder then holds
 *
 *   not-sent        until it has arrived: a worker thread packs the folder and
 *                   posts it. Without a connection, or when the program ends
 *                   first, the next start tries again, for 30 days
 *   sent.txt        when it has, with the name the maker's side gave it
 *   refused.txt     the other side does not want it: no more tries
 *
 * What is sent is a ZIP of the folder (cyc_bug_pack) without the player's
 * name: in texts and in the recordings' headers the home folder is "~", the
 * account's name in any other path is "user", and the name for online play is
 * left out. The newest save states that fit go with it. What the player typed,
 * their GitHub username if they gave it, and a name the picture shows, go as
 * they are.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Packs the report in `folder` into the file `zip`. `home`: the player's home
 * folder, or "" where paths hold no name (Android). The same folder gives the same bytes every time, so the other
 * side knows a report it already has. All paths UTF-8. */
bool cyc_bug_pack(const char *folder, const char *zip, const char *home, size_t most, char *err, size_t err_len);

bool cyc_bug_upload_available(void);
/* A window starts: reports of earlier runs that are still to go. */
void cyc_bug_upload_init(void);
/* The player sent the report in this folder. */
void cyc_bug_upload_send(const char *folder);
/* What became of it, once: 1 arrived (text: its name there), 2 kept for the
 * next start, 3 refused, 0 nothing new. Reports of earlier runs go silently. */
int  cyc_bug_upload_result(char *text, size_t n);
/* Waits a little for a report on its way. */
void cyc_bug_upload_shutdown(void);

#ifdef __cplusplus
}
#endif
