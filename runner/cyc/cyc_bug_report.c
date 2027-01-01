/*
 * cyc_bug_report.c - what a bug report holds, and writing it (cyc_bug_report.h).
 */
#include "cyc_bug_report.h"

#ifdef CYC_WITH_SDL

#include "cyc_diagnostics.h"
#include "cyc_host.h"
#include "cyc_host_extras.h"
#include "cyc_recomp.h"
#include "cyc_replay.h"
#include "cyc_ring.h"
#include "cyc_session.h"
#include "cyc_state.h"
#include "cyc_video.h"
#ifdef NESRECOMP_NET
#include "cyc_net.h"
#endif
#include "recomp_diagnostics/session_c.h"
#include "retro_presentation/png.h"

#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#ifndef CYC_BUILD_REVISION
#define CYC_BUILD_REVISION "unknown"
#endif

typedef struct { uint8_t *data; size_t len; uint32_t frame; } Kept;

static struct {
    char title[128], config[1100];
    Kept ring[CYC_BUG_STATES_MAX];       /* oldest first */
    int  count;
    uint32_t last_kept;
    /* the report being written */
    bool      captured, recorded, settled;
    uint8_t  *state;
    size_t    state_len;
    uint32_t *pixels;
    int       width, height, video[4];     /* video: mode, width, drawable (cyc_replay.c VIDEO) */
    uint32_t  frame;
    time_t    when;
    bool      online;
} B;

static bool online(void)
{
#ifdef NESRECOMP_NET
    return nes_netplay_active() != 0;
#else
    return false;
#endif
}

void cyc_bug_init(const char *title, const char *config_path)
{
    cyc_bug_shutdown();
    snprintf(B.title, sizeof(B.title), "%s", title ? title : "game");
    snprintf(B.config, sizeof(B.config), "%s", config_path ? config_path : "");
}

static void ring_drop(int n)
{
    if (n > B.count) n = B.count;
    for (int i = 0; i < n; ++i) free(B.ring[i].data);
    memmove(B.ring, B.ring + n, sizeof(B.ring[0]) * (size_t)(B.count - n));
    B.count -= n;
}

void cyc_bug_discard(void)
{
    free(B.state);
    free(B.pixels);
    B.state = NULL;
    B.pixels = NULL;
    B.captured = false;
}

void cyc_bug_shutdown(void)
{
    cyc_bug_discard();
    ring_drop(B.count);
    B.last_kept = 0;
}

void cyc_bug_frame(int keep)
{
    /* the recording has its own checkpoints; the box is open: keep what it was opened for */
    if (cyc_replay_active()) { if (B.count && !B.captured) ring_drop(B.count); return; }
    if (B.captured) return;
    const uint32_t frame = cyc_ring_frame;
    if (B.count && frame >= B.last_kept && frame - B.last_kept < CYC_BUG_STATE_FRAMES) return;
    if (B.count && frame < B.last_kept) ring_drop(B.count);      /* an older state was loaded */
    if (keep < 1) keep = 1;
    if (keep > CYC_BUG_STATES_MAX) keep = CYC_BUG_STATES_MAX;
    if (B.count >= keep) ring_drop(B.count - keep + 1);
    Kept k = { NULL, 0, frame };
    char err[200];
    B.last_kept = frame;
    if (cyc_state_save(&k.data, &k.len, err, sizeof(err))) B.ring[B.count++] = k;
}

bool cyc_bug_captured(void) { return B.captured; }

bool cyc_bug_capture(const uint32_t *pixels, int width, int height, char *err, size_t err_len)
{
    cyc_bug_discard();
    if (!cyc_state_save(&B.state, &B.state_len, err, err_len)) { B.state = NULL; return false; }
    if (pixels && width > 0 && height > 0) {
        const size_t bytes = (size_t)width * (size_t)height * sizeof(uint32_t);
        if ((B.pixels = (uint32_t *)malloc(bytes)) != NULL) {
            memcpy(B.pixels, pixels, bytes);
            B.width = width;
            B.height = height;
        }
    }
    B.frame = cyc_ring_frame;
    B.when = time(NULL);
    B.video[0] = cyc_video_mode();
    B.video[1] = cyc_video_width();
    cyc_video_drawable_size(&B.video[2], &B.video[3]);
    B.online = online();
    B.recorded = cyc_replay_active();
    B.settled = false;
    if (B.recorded) cyc_replay_cut();
    B.captured = true;
    return true;
}

int cyc_bug_states_available(void)
{
    if (!B.recorded) return B.count;
    int n = 0;
    char path[1400];
    while (n < CYC_BUG_STATES_MAX && cyc_replay_segment((unsigned)n, path, sizeof(path))) ++n;
    return n;
}

/* ---- files (SDL_RWops: UTF-8 paths on every platform) ---- */

static bool put(const char *path, const void *data, size_t len)
{
    SDL_RWops *f = SDL_RWFromFile(path, "wb");
    if (!f) return false;
    const bool ok = SDL_RWwrite(f, data, 1, len) == len;
    return SDL_RWclose(f) == 0 && ok;
}

static bool copy(const char *from, const char *to)
{
    size_t len;
    void *data = SDL_LoadFile(from, &len);
    if (!data) return false;
    const bool ok = put(to, data, len);
    SDL_free(data);
    return ok;
}

static const char *base_name(const char *path)
{
    const char *base = path;
    for (const char *c = path; *c; ++c) if (*c == '/' || *c == '\\') base = c + 1;
    return base;
}

/* The folder can be read as one. */
static bool there(const char *path, char *out, size_t n)
{
#ifdef _WIN32
    wchar_t wide[1300];
    struct _stat64 st;
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, 1300) || _wstat64(wide, &st) != 0 || !(st.st_mode & _S_IFDIR)) return false;
#else
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) return false;
#endif
    return snprintf(out, n, "%s", path) < (int)n;
}

bool cyc_bug_folder(bool make, char *out, size_t n)
{
    char tmp[1300];
    if (recomp_diag_getenv("NESRECOMP_BUG_REPORT_DIR", tmp, sizeof(tmp)))
        return make ? recomp_diag_prepare_folder(tmp, out, n) : there(tmp, out, n);
    char *base = SDL_GetBasePath();
    if (base) {
        const bool ok = snprintf(tmp, sizeof(tmp), "%sbug-reports", base) < (int)sizeof(tmp) &&
                        (make ? recomp_diag_prepare_folder(tmp, out, n) : there(tmp, out, n));
        SDL_free(base);
        if (ok) return true;
    }
    char *pref = SDL_GetPrefPath("NESRecomp", "bug-reports");
    if (!pref) return false;
    const bool ok = recomp_diag_prepare_folder(pref, out, n);
    SDL_free(pref);
    return ok;
}

static void program_lines(FILE *f)
{
    fprintf(f, "Program: %s prg=%08X cart=%08X, revision " CYC_BUILD_REVISION "\n", cyc_native_program_name ? cyc_native_program_name : "",
            (unsigned)cyc_native_prg_hash, (unsigned)cyc_native_cart_hash);
#if defined(__linux__)
    char exe[4096];                  /* PATH_MAX: realpath writes up to that */
    struct stat st;
    if (realpath("/proc/self/exe", exe) && stat(exe, &st) == 0) {
        char stamp[32] = "";
        struct tm *tm = localtime(&st.st_mtime);
        if (tm) strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", tm);
        fprintf(f, "Executable: %s (built %s, %lld bytes)\n", exe, stamp, (long long)st.st_size);
    }
#else
    char *base = SDL_GetBasePath();
    fprintf(f, "Folder: %s\n", base ? base : "?");
    SDL_free(base);
#endif
}

bool cyc_bug_send(const char *text, const char *github, int states, char *out, size_t out_len, char *err, size_t err_len)
{
    if (!B.captured) { snprintf(err, err_len, "nothing was captured"); return false; }
    if (states < 1) states = 1;
    if (states > CYC_BUG_STATES_MAX) states = CYC_BUG_STATES_MAX;
    char root[1100], stamp[32], work[1200], dir[1200], path[1700], from[1500];
    if (!cyc_bug_folder(true, root, sizeof(root))) { snprintf(err, err_len, "no folder can be written"); return false; }
    struct tm *tm = localtime(&B.when);
    if (!tm || !strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", tm)) snprintf(stamp, sizeof(stamp), "report");
    /* written under another name, so a folder with a report's name is whole */
    snprintf(work, sizeof(work), "%s/%s.partial", root, stamp);
    snprintf(path, sizeof(path), "%s/%s", work, B.recorded ? "replays" : "states");
    char made[1300];
    if (!recomp_diag_prepare_folder(path, made, sizeof(made))) {
        snprintf(err, err_len, "cannot create %s", path);
        return false;
    }
    bool ok = true;
    snprintf(path, sizeof(path), "%s/now.cycstate", work);
    ok = put(path, B.state, B.state_len) && ok;
    if (B.pixels) {
        snprintf(path, sizeof(path), "%s/screenshot.png", work);
        ok = rp_png_write_argb(path, B.pixels, B.width, B.height, B.width) == 0 && ok;
    }
    snprintf(path, sizeof(path), "%s/config.ini", work);
    copy(B.config, path);

    /* the last save states, oldest first in the list */
    int held = 0;
    if (B.recorded) {
        B.settled = cyc_replay_settle(2000);
        for (int back = 0; back < states && cyc_replay_segment((unsigned)back, from, sizeof(from)); ++back) {
            static const char *const PARTS[] = { "", ".state", ".config.ini", ".mods.toml" };
            const size_t stem = strlen(from);
            bool whole = true;
            for (int p = 0; p < 4; ++p) {
                snprintf(from + stem, sizeof(from) - stem, "%s", PARTS[p]);
                snprintf(path, sizeof(path), "%s/replays/%s", work, base_name(from));
                if (!copy(from, path) && p < 2) whole = false;
            }
            if (whole) ++held;
            else ok = false;
        }
    } else {
        for (int i = B.count > states ? B.count - states : 0; i < B.count; ++i) {
            snprintf(path, sizeof(path), "%s/states/frame-%08u.cycstate", work, (unsigned)B.ring[i].frame);
            if (put(path, B.ring[i].data, B.ring[i].len)) ++held;
            else ok = false;
        }
    }

    snprintf(path, sizeof(path), "%s/report.txt", work);
    FILE *f = tmpfile();
    if (f) {
        char when[40] = "";
        if (tm) strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", tm);
        fprintf(f, "%s\n\n----\n", text && *text ? text : "(no text)");
        fprintf(f, "Game: %s\n", B.title);          /* first: the other side knows a report by it */
        if (github && *github) fprintf(f, "GitHub: %s\n", github);
        fprintf(f, "Time: %s\nFrame: %u\n", when, (unsigned)B.frame);
        const CycHostExtras *x = cyc_session_extras();
        if (x && x->report_info) x->report_info(x->ctx, f);
        program_lines(f);
        fprintf(f, "Online: %s\n", B.online ? "yes" : "no");
        fprintf(f, "Picture: %dx%d, video mode %d\n", B.width, B.height, cyc_video_mode());
        char opts[2048];
        cyc_session_taken_options(opts, sizeof(opts));
        fputs(opts, f);
        if (B.recorded)
            fprintf(f, "Recording: %d segments in replays/, each a save state and the inputs after it%s\n"
                       "  replay them: python3 -I nesrecomp/tools/cyc/replay_diagnostic.py <this folder>/replays --exe EXE --rom ROM\n",
                    held, B.settled ? "" : " (THE LAST FRAMES MAY BE MISSING)");
        else
            fprintf(f, "Save states: %d in states/, ten seconds apart; the inputs were not recorded (%s)\n", held,
                    B.online ? "online play" : "Replay capture is off");
        /* a title's state may depend on the picture's geometry: the host takes it back exactly */
        fprintf(f, "Frozen moment: now.cycstate\n  load it: EXE ROM --headless --no-save --replay-exact --replay-video %d,%d,%d,%d%s "
                   "--load-state now.cycstate, with the OPTION lines above (--frames N counts from power-on)\n",
                B.video[0], B.video[1], B.video[2], B.video[3], cyc_session_mods_enabled() ? " --mods-root MODS" : "");
        const long size = ftell(f);
        char *body = size > 0 ? (char *)malloc((size_t)size) : NULL;
        rewind(f);
        ok = body && fread(body, 1, (size_t)size, f) == (size_t)size && put(path, body, (size_t)size) && ok;
        free(body);
        fclose(f);
    } else ok = put(path, text ? text : "", text ? strlen(text) : 0) && ok;

    if (!ok) { snprintf(err, err_len, "could not write everything into %s", work); return false; }
    snprintf(dir, sizeof(dir), "%s/%s", root, stamp);
    for (int n = 2; rename(work, dir) != 0; ++n) {         /* a second report in the same second */
        if (n > 9) { snprintf(err, err_len, "the report is in %s", work); return false; }
        snprintf(dir, sizeof(dir), "%s/%s-%d", root, stamp, n);
    }
    snprintf(out, out_len, "%s", dir);
    printf("[bug report] f=%u %s (%d save states)\n", (unsigned)B.frame, dir, held);
    fflush(stdout);
    cyc_diagnostics_note("[bug report] f=%u %s", (unsigned)B.frame, dir);
    cyc_bug_discard();
    return true;
}

#endif /* CYC_WITH_SDL */
