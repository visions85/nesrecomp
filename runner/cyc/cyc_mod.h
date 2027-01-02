/*
 * cyc_mod.h - what a game's trusted mod code can do with the machine on the
 * cycle backend.
 *
 * A mod is game code linked into the program (nesrecomp_add_cycle_game ...
 * HOST_EXTRAS, registered through runner/include/mod_runtime.h) that runs at
 * hook sites (cyc_hooks.h), at the end of each frame (cyc_host_extras.h
 * frame_end) and when the window presents a picture (cyc_render.h). Everything
 * below acts at an instruction boundary; none of it is guest time.
 *
 * Memory. cyc_mod_peek reads what a CPU read would return from RAM or ROM
 * without the read's side effects (I/O and open bus read 0 and return false
 * through cyc_mod_peek_ok). cyc_mod_poke stores to CPU RAM (any mirror), the
 * FDS's PRG RAM ($6000-$DFFF) or a cartridge's work RAM at $6000-$7FFF as
 * mapped now, through the compiled-code write watch, exactly as a CPU store
 * would change them; anything else is refused. Outside an isolated call these
 * change the running machine.
 *
 * Registers. cyc_mod_regs / cyc_mod_set_regs read and write A, X, Y, S and P
 * at the boundary (a hook site's callback sees the registers the program
 * entered the routine with). The PC is the scheduler's: a hook changes control
 * flow only by handling the routine (cyc_hooks.h).
 *
 * Isolated calls. Between cyc_mod_isolate_begin() and cyc_mod_isolate_end()
 * the machine is a scratch copy: the mod may poke RAM and call the program's
 * own routines with cyc_mod_call(), which JSRs to a routine with the given
 * registers and runs recompiled code, RAM views or the interpreter - whatever
 * would run there - until that routine returns. No clock runs meanwhile: no
 * PPU dot, APU or mapper clock, DMA, interrupt or disk activity, so a routine
 * that computes from memory (a level decoder, an object's movement) runs as it
 * would in the game, while one that waits for the hardware runs out of its
 * cycle budget and fails. cyc_mod_isolate_end() then restores everything the
 * calls and pokes changed - CPU, RAM, PRG/work RAM, CHR RAM, PPU, APU, mapper
 * and FDS drive state, compiled-view validity - bit for bit, so the game's
 * time line is exactly as if nothing ran. Hook sites do not fire and device
 * events are not recorded inside (the ring keeps a MOD_CALL summary per
 * routine per frame, and a MOD_FAIL event for a call that did not return).
 * Scopes do not nest.
 *
 * Committed calls. cyc_mod_call_commit() (outside a scope) runs a routine the
 * same way and then makes its memory effects real: every byte of CPU RAM and
 * PRG / work RAM it changed is stored into the running machine (through the
 * write watch, as its own stores would have been), and the registers it
 * returned with become the CPU's. It takes no guest time - the routine is
 * replaced by its result - so it is only for a hook site the mod handles
 * (cyc_hooks.h) whose original work the mod still wants done: the routine
 * must talk to memory only, and a call that stores to a device register is
 * refused (nothing committed), since its device effects would be lost.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

uint8_t cyc_mod_peek(uint16_t addr);
bool    cyc_mod_peek_ok(uint16_t addr, uint8_t *value);
bool    cyc_mod_poke(uint16_t addr, uint8_t value);

/* ---- ROM read substitution (Game Genie / code-patching cheats) ----
 *
 * A Game Genie code changes the VALUE the CPU reads at an address, which is how
 * it patches a game's own code without rewriting the image. Both CPU read paths
 * consult this: hw_bus_read() for a byte the recompiler left computed at run
 * time, and hw_read_rom() for one it folded to a constant, so one override
 * applies whichever way the address happens to be read.
 *
 * This substitutes on the value the bus delivers, and cannot reach what the
 * recompiler already turned into C: an opcode is a goto and an address operand
 * is a compile-time constant (recompiler/src/cyc_codegen.c). Immediates and
 * data operands are read at run time, so those are what it can change.
 *
 * Host policy, not machine state: overrides are not serialized, and the host
 * tears them down with cyc_mod_clear_rom_read_overrides(). Empty (NULL) unless
 * a game sets one, so every other title pays a load and a branch per ROM read;
 * with some set, only reads of a page that holds one look through the table. */
typedef struct {
    uint16_t addr;   /* $8000-$FFFF */
    uint8_t  value;
    uint8_t  compare, qualified;
    uint32_t prg_offset;
} CycModReadOverride;
#define CYC_MOD_READ_OVERRIDES_MAX 64
extern const CycModReadOverride *cyc_mod_rom_read_overrides;
unsigned cyc_mod_rom_read_override_count(void);
/* Adds or replaces the override for addr. False when addr is not ROM, or the
 * table is full (count tells you how full; CYC_MOD_READ_OVERRIDES_MAX). */
bool cyc_mod_set_rom_read_override(uint16_t addr, uint8_t value);
/* Match the mapped physical PRG offset AND original value. Bank switching
 * cannot accidentally apply the cheat to another bank at the same address.
 * May be registered before loading a ROM (launcher activation); when a ROM is
 * already loaded, an out-of-range or mismatching request is refused. */
bool cyc_mod_set_prg_read_override(uint32_t offset, uint8_t compare, uint8_t value);
/* Drop one qualified override (a mod whose policy applies only while a state lasts removes it when
 * the state ends, so the table - and the ROM-read slow path - is empty again). False if absent. */
bool cyc_mod_remove_prg_read_override(uint32_t offset);
void cyc_mod_clear_rom_read_overrides(void);
/* Range redirect: CPU reads of physical PRG [offset, offset+len) return the
 * bytes at [src, src+len) instead (data tables that differ per mod choice and
 * do not fit the override table). Host policy like the overrides above: not
 * serialized, re-applied by the mod. Applied before the byte overrides, so an
 * override can still qualify against the redirected byte. len 0 removes the
 * redirect at offset. At most CYC_MOD_PRG_REDIRECTS_MAX ranges; ranges must
 * lie inside the PRG image and not overlap. */
#define CYC_MOD_PRG_REDIRECTS_MAX 8
typedef struct { uint32_t offset, len, src; } CycModPrgRedirect;
bool cyc_mod_set_prg_read_redirect(uint32_t offset, uint32_t len, uint32_t src);
extern const CycModPrgRedirect *cyc_mod_prg_redirects;   /* NULL when none */
unsigned cyc_mod_prg_redirect_count(void);

/* Optional trusted content tools. An escaped writable PRG pointer prevents
 * guarded native ROM admission until another image is loaded. A missing
 * native view is reported before interpreting modified ROM. Qualified
 * SNROM SRAM views remain eligible because they validate physical RAM bytes
 * and never fold external ROM data. Image files on disk are never changed. */
uint8_t *cyc_mod_prg_data_rw(size_t *size);
/* The same bytes to read only. Nothing is marked as modified: native code goes on
 * running and the image's checksum stays known. NULL for a disk or without PRG. */
const uint8_t *cyc_mod_prg_data(size_t *size);
/* Replace a geometry-preserving PRG+CHR-ROM payload atomically after its
 * package verification. CHR RAM is retained. Native PRG guards admit
 * exact-byte validated chunks; escaped writable pointers remain excluded.
 * Refused for FDS, incomplete payloads and isolated calls. */
bool cyc_mod_apply_cart_payload(const uint8_t *payload, size_t size);
/* Validate the complete current image before replacing any byte. A different
 * earlier overlay is a conflict, not permission to overwrite its changes. */
bool cyc_mod_apply_cart_payload_guarded(const uint8_t *expected,
                                      const uint8_t *payload, size_t size);
/* Data-only variant: transactionally refuses any changed PRG opcode or operand
 * used by ANY generated view. Accepted changes retain native dispatch; folded
 * ROM reads then fetch the mapped image. Does not undo prior writable-PRG use. */
bool cyc_mod_apply_cart_data_payload(const uint8_t *payload, size_t size);
/* Copy the loaded physical PRG + CHR-ROM without changing dispatch policy.
 * Returns the required size; copies only when capacity is sufficient. */
size_t cyc_mod_copy_cart_payload(uint8_t *out, size_t capacity);
/* MMC3 PRG expansion (engine extension; the real chip addresses 512 KB).
 * Appends `len` bytes (8 KB multiples) after the loaded PRG and powers the cart
 * on again; the stock image stays at offset 0 and the fixed $C000/$E000 slots
 * stay on its last two banks. Call once, at activation, before power-on.
 * R6/R7 values at or past the stock bank count select prg_alias[value]
 * (default: the stock wrap, so unmodified code behaves as before). */
bool cyc_mod_expand_prg(const uint8_t *data, size_t len);
/* Point an R6/R7 value (>= stock 8 KB bank count) at any physical 8 KB bank. */
bool cyc_mod_set_prg_alias(uint8_t value, uint32_t bank8);
/* Stock PRG length (before expansion) and current physical PRG length. */
size_t cyc_mod_prg_base_size(void);
size_t cyc_mod_prg_size(void);
/* The byte the CPU would read at `address` ($8000-$FFFF) if the MMC3 PRG register value `bank`
 * (an 8 KB bank number, alias values included) were mapped there: the physical image byte, then
 * the read redirects and qualified overrides, as the bus applies them. -1 past the image. Lets a
 * host renderer read stage data for banks that are not mapped right now. */
int cyc_mod_prg_bank_read(uint8_t bank, uint16_t address);
/* Whether this run has no window (--headless, --frames, QA routes): mods keep
 * their own files (saves) only when told a path explicitly. True until the
 * host has parsed its arguments. */
bool cyc_mod_headless(void);
void cyc_mod_set_headless(bool headless);
/* Mapped CHR RAM only; for a finished tile transfer, outside isolated calls. */
bool cyc_mod_chr_poke(uint16_t ppu_addr, uint8_t value);
/* Audio-only channel mute (bit 0 pulse 1, 1 pulse 2, 2 triangle, 3 noise, 4 DMC): the mix drops those channels, the
 * APU's state, timing and the machine hashes are untouched.  A mod that plays a sound of its own on a channel takes it
 * for the sound's duration and passes 0 to give it back.  Host policy: not saved in states. */
void cyc_mod_set_apu_audio_mute(uint8_t mask);
/* Trusted physical CIRAM upload, for a native room handoff completed outside
 * guest time. Offset is into cyc_ppu_ciram(), NOT a mirrored PPU address.
 * Caller owns mirroring/nametable layout. Refused in isolation, on NULL input
 * or outside physical CIRAM. Atomic validation; no clock or register effects. */
bool cyc_mod_ciram_upload(size_t offset, const uint8_t *bytes, size_t size);
/* A store to a device register as the program's own store instruction makes
 * it: one CPU write cycle at the current time (it advances the machine by that
 * cycle, as the instruction's write cycle would), through the same bus path,
 * so every PPU implementation (native, HLE, LLE) and the mapper see the access
 * with their usual timing; the effects are machine state (saved, replayed).
 * PPU registers $2000-$3FFF and cartridge registers $8000-$FFFF; RAM and work
 * RAM go through cyc_mod_poke. For a hook site's callback (an instruction
 * boundary, e.g. a mid-frame split handler that should write $2006 / $2005
 * values the program does not); no interrupt is polled during the cycle.
 * Refused (false, nothing done) inside isolated calls or for other addresses. */
bool cyc_mod_io_write(uint16_t addr, uint8_t value);

/* The player's mod selection changed by the running game itself (a title's own
 * settings screen), as a runtime menu Mods row changes it: option NULL turns
 * the feature on (value "1") or off ("0"); otherwise the feature's option gets
 * value. The selection is committed for the running image (so it is saved as
 * the launcher's would be) and the plugins activate again (reset callbacks
 * first). Call between frames (a host frame_end callback), not from a hook
 * site. False, with the reason in err, when the program has no mod catalog,
 * during online play, or when the mod runtime refuses the change. */
bool cyc_mod_change_selection(const char *package, const char *feature, const char *option,
                              const char *value, char *err, size_t cap);
/* The window's display settings, changed by the running game (a title's own
 * options screen) as the runtime menu's Graphics rows change them. A set is
 * queued: the window thread applies it before its next present and saves
 * config.ini; get reports a queued value at once. Callable from frame_end or
 * a hook site. A run without a window (headless) has none: get -1, set false.
 * Display settings are local to this machine, so online play allows them. */
enum {
    CYC_MOD_VIDEO_FULLSCREEN,     /* 0 window, 1 borderless (desktop), 2 exclusive */
    CYC_MOD_VIDEO_WINDOW_SCALE,   /* 1..8, used while windowed */
    CYC_MOD_VIDEO_INTEGER_SCALE,  /* 0/1 */
    CYC_MOD_VIDEO_FILTER,         /* 0 nearest, 1 linear, 2 sharp */
    CYC_MOD_VIDEO_VSYNC,          /* 0/1 */
    CYC_MOD_VIDEO_CROP_LEFT,      /* 0/1: black the native picture's left 8 columns */
    CYC_MOD_VIDEO_SETTINGS
};
int cyc_mod_video_get(int setting);
bool cyc_mod_video_set(int setting, int value);
/* The picture shader ([Display] Shader): "" none, else a path; a bundled
 * preset may be named "assets/shaders/<file>" (resolved beside the program).
 * get copies the current (or queued) path and returns false without a window.
 * set returns false without a window or for a path too long; *live (may be
 * NULL) says whether the running renderer can draw shaders (OpenGL): if not,
 * the choice is saved and takes effect at the next launch. */
bool cyc_mod_video_shader(char *out, size_t cap);
bool cyc_mod_video_set_shader(const char *path, bool *live);
/* The window host's side (cyc_sdl.c registers it once its window exists). */
typedef struct {
    int  (*get)(int setting);
    bool (*set)(int setting, int value);
    bool (*shader)(char *out, size_t cap);
    bool (*set_shader)(const char *path, bool *live);
} CycModVideoHost;
void cyc_mod_set_video_host(const CycModVideoHost *host);
/* The players' button bindings, read and changed by the running game (a title's
 * own button-config screen) as the launcher's Controls page changes them. An
 * action is a NES button 0-7 (A B Select Start Up Down Left Right, cyc_input.h
 * order) or 8 + a game button (L R X Y Z). A binding is the cyc_input.h form:
 * key = SDL scancode, pad = CYC_PAD_* encoding, 0 unbound.
 * family: CYC_PAD_FAMILY_* of player 1's controller (as the runtime menu names
 *   its buttons), -1 without a window.
 * capture: the window listens for the next key, controller button or trigger
 *   (after everything held when it starts is released) and binds it to the
 *   action: the key binding for a key, the controller binding otherwise. An
 *   action of the same player that had that key or button gets the old one
 *   (a swap). Escape cancels. Backspace takes the action's key and controller
 *   binding away; player 1's A stays (a menu could not be used any more, nor
 *   this undone). While listening, and until the bound input is
 *   released, the game reads no buttons and no shortcut fires. config.ini is
 *   saved. capture_poll: 0 listening (or still held), 1 a key bound, 2 a
 *   controller input bound, 3 cleared, -1 nothing pending / cancelled, -3 A
 *   not cleared.
 * reset: the player's buttons back to the defaults (the game's profile
 *   included), saved. All callable from frame_end or a hook site; without a
 *   window every call fails. Bindings are this machine's own: online play
 *   allows them. */
#define CYC_MOD_INPUT_ACTIONS 23
int  cyc_mod_input_family(void);
bool cyc_mod_input_binding(int player, int action, int *key, int *pad);
bool cyc_mod_input_key_name(int key, char *out, size_t cap);
bool cyc_mod_input_capture(int player, int action);
int  cyc_mod_input_capture_poll(void);
void cyc_mod_input_capture_cancel(void);
bool cyc_mod_input_reset(int player);
/* A shortcut's key and controller binding (CycShortcut), as cyc_mod_input_binding. */
bool cyc_mod_input_shortcut(int shortcut, int *key, int *pad);
/* capture for a shortcut: the next key, trigger or controller button; buttons
 * held together make a chord, complete when the first is let go. One that is
 * taken (cyc_shortcut_free) is refused, nothing swaps: capture_poll says -2.
 * Escape cancels, except for the menu's shortcut, which may have it. */
bool cyc_mod_input_capture_shortcut(int shortcut);
/* The game buttons on the right stick (CycInputProfile stick_first): on 1 / 0
 * sets and saves it, -1 asks. Returns what holds now, -1 without a window. */
int  cyc_mod_input_stick(int on);
typedef struct {
    int  (*family)(void);
    bool (*binding)(int player, int action, int *key, int *pad);
    bool (*key_name)(int key, char *out, size_t cap);
    bool (*capture)(int player, int action);
    int  (*capture_poll)(void);
    void (*capture_cancel)(void);
    bool (*reset)(int player);
    bool (*shortcut)(int shortcut, int *key, int *pad);
    int  (*stick)(int on);
    bool (*capture_shortcut)(int shortcut);
} CycModInputHost;
void cyc_mod_set_input_host(const CycModInputHost *host);
/* CPU writes to $2006 (completed address) and $2007 (address/value before the
 * write). Optional content-tool callback; suppressed during isolated calls.
 * The hook is host policy and is not serialized as machine state. */
typedef void (*CycModPpuWriteHook)(unsigned reg, uint16_t addr, uint8_t value, unsigned increment);
void cyc_mod_set_ppu_write_hook(CycModPpuWriteHook hook);

typedef struct {
    uint8_t  a, x, y, s, p;     /* p: N V - B D I Z C as pushed (B and bit 5 ignored on set) */
    uint16_t pc;                /* read only */
} CycModRegs;
void cyc_mod_regs(CycModRegs *out);
void cyc_mod_set_regs(const CycModRegs *in);

bool cyc_mod_isolate_begin(void);
bool cyc_mod_isolated(void);

/* A trusted memory-only replacement inside an isolated call. Readiness closes
 * pending native work, verifies every code byte in driven CPU RAM or qualified
 * fixed SRAM, and refuses read/return observers, intervening hooks or an
 * insufficient call budget. The caller must make only write-watched RAM
 * changes until resume, on this thread, without another CPU/device operation.
 * cycles includes the final original driven read; resume publishes that read
 * through the ordinary bus and continues at an original instruction boundary.
 * A false readiness result leaves the original routine available. */
typedef struct {
    uint16_t addr;
    const uint8_t *bytes;
    size_t size;
} CycModCodeRegion;
bool cyc_mod_isolated_job_ready(const CycModCodeRegion *regions, size_t count,
                                uint64_t cycles);
void cyc_mod_isolated_job_resume(uint64_t cycles, uint16_t last_read,
                                 uint16_t resume_pc);
/* JSR `routine` with A, X, Y, S and P from *regs (S is where the return
 * address is pushed), run it until it returns, and give back the registers it
 * returned with. False when it did not return within the budget
 * (cyc_mod_set_call_budget, CPU cycles; default 2,000,000), jammed, or
 * returned past the caller's frame, or reached modified ROM without native
 * coverage. Ending the scope restores the scratch machine after failure.
 * Re-entry from an explicitly allowed hook shares the enclosing call's
 * remaining cycle budget; it cannot reset it. A fresh call after the
 * enclosing call returns has its own complete budget. */
bool cyc_mod_call(uint16_t routine, CycModRegs *regs);
void cyc_mod_isolate_end(void);
void cyc_mod_set_call_budget(uint64_t cycles);
/* Optional trusted routine observation. Defaults: no return observer and no
 * hooks in isolated scopes. Enable isolated hooks explicitly AFTER begin;
 * scope end resets the permission. The game's callbacks must keep their own
 * speculative presentation/simulation state separate from live state. */
void cyc_mod_set_return_hook(void (*hook)(void));
/* Pure observation of an isolated routine's 2A03 register writes. Cycle is
 * relative to the current outer call. No gameplay clocks run; scope end
 * clears the observer. Never mutate/reenter the machine from the callback. */
typedef void (*CycModApuWriteHook)(uint16_t addr,uint8_t value,uint64_t cycle);
extern CycModApuWriteHook cyc_mod_apu_write_hook;
bool cyc_mod_set_apu_write_hook(CycModApuWriteHook hook);
/* CPU adapter installed above: commits native device time before invoking
 * the trusted game callback. Other external RTS observers retain fallback. */
void cyc_mod_return_observer(void);
/* Pure, optional RAM operand verdict at the actual instruction PC. Physical
 * RAM, bus values and clocks are untouched. The callback must not mutate the
 * machine or reenter guest execution. NULL restores unmodified reads. */
void cyc_mod_set_ram_read_hook(uint8_t (*hook)(uint16_t pc, uint16_t addr, uint8_t value));
/* Paired trusted operand storage, including RMW reads and both writes. A true
 * writer handles the store in mod-owned state; physical RAM is unchanged.
 * Bus timing, open bus, instruction fetches and DMA remain physical. The mod
 * owns validation and serialization of its storage and isolated-call effects.
 * Install both callbacks or clear both. Refuses a partial pair without mutation.
 * Callbacks must not reenter guest execution. Legacy read-only hooks clear the
 * paired writer, retaining their original read-only/RMW-excluded contract. */
bool cyc_mod_set_ram_view(uint8_t (*read)(uint16_t,uint16_t,uint8_t),
                          bool (*write)(uint16_t,uint16_t,uint8_t));
/* Physical cartridge PRG offset for an ordinary ROM address, SIZE_MAX otherwise.
 * A pure mapping query; RAM/open mappings and FDS never impersonate ROM. */
size_t cyc_mod_prg_offset(uint16_t address);
void cyc_mod_allow_isolated_hooks(bool allow);
bool cyc_mod_call_commit_hooked(uint16_t routine, CycModRegs *regs);
bool cyc_mod_call_commit(uint16_t routine, CycModRegs *regs);

typedef struct {
    uint64_t scopes, calls, failures, cycles;
} CycModStats;
void cyc_mod_stats(CycModStats *out);

/* Host: end of frame (the ring's MOD_CALL summaries). */
void cyc_mod_frame_end(void);

#ifdef __cplusplus
}
#endif
