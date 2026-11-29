/* sheathe.dll -- the sheathe animation and sound for OTHER players.
 *
 * WoW 1.12.1 (WoW.exe 1.12.1.5875), 32-bit. Loaded by a DLL loader: exports
 * `Load`, returns 0 to say the mod is installed, non-zero to say it refused.
 *
 * WHAT THE CLIENT DOES.
 *
 * benilla-re, systems/objectlayer/sheathing.md and systems/objectlayer/unitanim.md
 * ("the sheathe setter", "the animation reconcile", "stand state and the
 * server byte", "drawing and sheathing"). A unit's sheathe state is byte 0 of
 * UNIT_FIELD_BYTES_2 (field 164): 0 away, 1 melee, 2 ranged. The server's copy
 * lives in the unit's DESCRIPTOR, at [[this+0x110]+0x278] -- the watcher loads
 * it at 0x604c99 as `mov edx, [eax+0x110]` then `movzx ecx, byte [edx+0x278]`,
 * the reconcile the same at 0x5fe152 and 0x5fe158 -- while the state the client
 * itself last applied is this+0xd40 and the one before it this+0xd3c, which the
 * setter writes at 0x611d64 and 0x611d6c. Every weapon change goes through the
 * one setter:
 *
 *   0x611cf0(state, instant, send)
 *     refuses a state the unit is already in, refuses 2 to a player whose class
 *     row is missing or has a relic slot (Paladin, Shaman, Druid), refuses
 *     without a body model; stores the state and the old one; sends CMSG_SETSHEATHED
 *     (0x1e0) for the ACTIVE PLAYER when `send` is set; then applies it:
 *         instant != 0  -> ApplySheatheChange@0x611770   the models move at once:
 *                          no animation, no sound
 *         instant == 0  -> AnimateSheatheChange@0x611b60, which starts from the
 *                          old state and plays StartMainHandSheatheAnim@0x6118a0
 *                          (bone 3, bit 0x100000), StartOffHandSheatheAnim@0x611960
 *                          (bone 2, bit 0x200000) and StartBothSheatheAnims@0x611a20
 *                          (both, 0x300000): 90 HipSheath for sheath types 3 and 7
 *                          (`1 << type & 0x88`), else 89 Sheath. Those sequences'
 *                          `$SHL` and `$SHR` model events reach
 *                          OnSheatheEvent@0x5ffb10(hand, bit), which re-attaches
 *                          the weapon AND plays PlaySheatheSound@0x458530.
 *
 * The whole difference in the client is one line of that document: "Only the
 * manual toggle plays the sheathe animations; every other change is at once."
 * The toggle is CGPlayer_C@0x5eb480, its first two gates are the active player
 * and IsClientControlled@0x5fa5f0, and its four sites (0x5eb65b, 0x5eb673,
 * 0x5eb681, 0x5eb6a8) are the only instant 0 anywhere in the client. So the
 * hand <-> sheath animation and its sound happen for the player you control and
 * never for anyone else: every other change passes instant 1, for every unit.
 *
 * THE TWO HOOKS.
 *
 * Both sites are calls of the setter for units the client has already decided
 * are not the one you control, and both pass instant 1:
 *
 *   0x604ca7  inside 0x604c70, "the watcher of byte +0x278: it resolves the GUID
 *             with mask 8 and calls 0x611cf0(byte, 1, 0), so it applies to any
 *             unit and never sends". The client's own code at that site is
 *             `call 0x468460` (mask 8), `mov edx, [eax+0x110]`, `movzx ecx, byte
 *             [edx+0x278]`, then push 0 / push 1 / push ecx / `mov ecx, eax` /
 *             call 0x611cf0: the state is the DESCRIPTOR's server byte, `this` is
 *             the object the lookup returned, and there is no player gate here at
 *             all, which is why it is the thing a remote player's change reaches.
 *
 *   0x5fe16e  inside 0x5fdf80, "the animation reconcile: ... a unit that is not
 *             the active player takes the server byte +0x278 (0x5fe16e). The
 *             local player is never reconciled to the server byte." The client's
 *             own code says why: at 0x5fe147 it does `mov ecx, esi` / `call
 *             0x5fa6d0` (IsActivePlayerUnit) / `test al, al` / `jne 0x5fe173`,
 *             so this site is only reached for a unit you do NOT control; then
 *             `mov ecx, [esi+0x110]` / `movzx eax, byte [ecx+0x278]` / `cmp
 *             [esi+0xd40], eax` / `je`, then push 1 / push 1 / push eax / `mov
 *             ecx, esi` / call 0x611cf0. So state = the descriptor's server byte,
 *             instant = 1, send = 1 and `this` = esi.
 *
 * Each hook sits on the five bytes of the site's three argument pushes, which
 * are the SEVEN bytes before the call minus the two bytes of its `mov ecx,<this>`
 * and the five of the call itself, and hands the client's own call back to it
 * with only `instant` changed:
 *
 *   0x604ca0  6a 00        push 0     send     <- the hook's 5 bytes are these
 *   0x604ca2  6a 01        push 1     instant     three pushes; pinned at install,
 *   0x604ca4  51           push ecx   state      all SEVEN bytes plus the call
 *   0x604ca5  8b c8        mov ecx, eax   this  <- the landing's resume: untouched
 *   0x604ca7  e8 <rel32>   call 0x611cf0         <- untouched, the client's own
 *
 *   0x5fe167  6a 01        push 1     send     <- the hook
 *   0x5fe169  6a 01        push 1     instant
 *   0x5fe16b  50           push eax   state
 *   0x5fe16c  8b ce        mov ecx, esi  this  <- resume
 *   0x5fe16e  e8 <rel32>   call 0x611cf0        <- untouched
 *
 * At both sites the register rule is the same, which is what lets one landing
 * shape serve both: `this` is in a register the site moves into ecx two bytes
 * later, and the state is the register the site pushed last -- eax for the
 * reconcile and ecx for the watcher -- so the landing reads both from registers,
 * not from esp. The landing saves everything, stores (this, state) into two
 * globals, calls one C function, then pushes the site's own send, the flag that
 * function answered and the state again, and `ret`s to the site's `mov ecx,<this>`,
 * so the client's own two bytes and its own E8 call run: the arguments on esp
 * and the registers at the call are exactly the stock ones, and nothing of the
 * watcher or of the reconcile is replayed. The stock 1 for anything the detour
 * declines is byte-for-byte the stock behavior; 0 puts the client's own sheathe
 * animation, its `$SHL`/`$SHR` events, its weapon move and its sheathe sound on
 * a unit you do not control, for the first time. Nothing of the setter is copied
 * and no second copy of its rules is kept here: the setter still refuses the
 * current state, still refuses 2 to a relic class, still refuses without a body
 * model, and still sends nothing here, because both sites pass send 0 and 1 and
 * the watcher passes 0 at all.
 *
 * WHY THE CALL TAKES NO ARGUMENTS.
 *
 * The landing stores `this` and the state in two globals and calls a function
 * that takes nothing. A function with no parameters has no stack arguments
 * under cdecl, stdcall or thiscall, so its epilogue can only be a plain `ret`
 * and esp comes back exactly where it was -- there is nothing for either side
 * to clean and no `add esp` in the landing to disagree with the compiler's
 * choice. The sibling project that carries the same instrument had to
 * disassemble its two-argument fixup to learn whether MSVC answered `ret` or
 * `ret 8` and make the landing's `add esp,N` match that build; here the
 * question cannot be asked, and verify_dll.py still checks the callee's epilogue
 * is a plain c3 ret and that neither detour's body reads the caller's frame at
 * or past [ebp+8].
 *
 * WHAT THE LOG SAYS (sheathe-mod.log.txt, next to the .dll).
 *
 *   One install line names the rungs, both hook sites, the setter and the
 *   logging level: that is the line a clean run writes. Lines that say something
 *   went wrong (a refusal, the pinned bytes moving under the store, VirtualAlloc
 *   or VirtualProtect refusing) are on every level. The "the sheathe call
 *   happened" lines and the tally are the diagnostic level, which `v` in the
 *   mode file turns on: they name the site, the unit and the state the landing
 *   really was handed, so a change can be matched against a crash report, and
 *   "the landing runs but the animation does not" separates from "the landing
 *   never runs". TrimLogFile at load cuts the file to its newest 64 KB once it
 *   is past 512 KB, on a line boundary, so a verbose session cannot leave a file
 *   the size of the session and the previous launch's install line is still
 *   there to compare a new run against.
 *
 *   Nothing in this file plays a sound. The sheathe sound is the client's own
 *   PlaySheatheSound, reached from the `$SHL` / `$SHR` events of the animation
 *   the client played: hearing it is proof the client's own path ran end to end
 *   on a unit you do not control.
 *
 * CONFIG -- the mode file.
 *
 *   sheathe-mod.mode next to this file. The first letter decides what runs:
 *     n        install nothing: the log, the pins and the refusal rules, and
 *              the hooks are left exactly as the client's own bytes
 *     s        install the landings but keep the stock `instant` for everything
 *              (the store, the landing and the run-back alone, no behavior change)
 *     a        install the hooks and animate: the rung this mod is about
 *     f        same as a; the shipping default when the mode file is absent
 *   After the rung, w and c say WHICH site installs -- w is the watcher of the
 *   server's sheathe byte, c is the animation reconcile's fallback; with neither
 *   letter, both.
 *
 *   Then, in any order, the units the flag is allowed to change:
 *     (nothing)  player units the client does not control: the shipping set
 *     p          every kind either site reaches: players, pets, creatures,
 *                totems, everything with a body model
 *     k          only the units whose player bit is clear: pets, creatures,
 *                totems, and the npcs the client has no player for
 *   p and k together mean every kind, the same as p alone.
 *
 *   `#` takes a comma-separated list of class ids and restricts the units to
 *   those classes -- the class byte is read the way the setter reads it for its
 *   ranged test, `mov eax, [esi+0x110]` then `movzx eax, byte [eax+0x79]` at
 *   0x611d12, the index into the client's ChrClasses rows at 0xc0def4:
 *     1 warrior   2 hunter    3 paladin   4 rogue     5 priest
 *     7 shaman    8 mage      9 warlock  11 druid
 *   (ids 6 and 10 are in the table's range but no vanilla class uses them, and
 *   a class whose row's +0x40 relic column is set -- paladin, shaman, druid --
 *   is one the setter already refuses for the ranged state, so a list holding
 *   only those three animates their melee and away changes.) A creature's class
 *   byte is whatever its fields object holds, so a class list with k is a test
 *   tool, not a setting to ship.
 *
 *   `x<n>` caps how many DIFFERENT units one launch is given the animation,
 *   counted by unit pointer so one unit that sheathes ten times is still one
 *   unit; the rest keep the stock at-once change. x0, the default, is no cap.
 *   A crowded city with a cap is how the frame time is kept down, and a small
 *   cap is how a suspected crash gets reproduced with less going on.
 *
 *   `v` turns the diagnostic logging on: one line per sheathe change, and a
 *   tally every 256 times a landing ran.
 *
 *   So `a` animates both sites for player units, `aw` only the watcher, `akv`
 *   only the creatures with per-change lines, `ac#1,8,11x40` the reconcile for
 *   warriors, mages and druids, forty units at most.
 *
 *   A letter that is not one of these is an error, so the whole file is read
 *   before anything is chosen, and the log names the letter that was not one.
 *
 *   The ladder is three rungs deep on purpose: n says whether the pins are true
 *   of this client at all, s says whether the store, the landing and the run-back
 *   survive a real sheathe change with the behavior untouched, and a is where the
 *   flag changes.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <excpt.h> /* EXCEPTION_CONTINUE_SEARCH: 0 = "keep searching", so after
                   * printing, the client's own reporter still runs */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STAMP "[sheathe] "

/* Which rung a mode rides: n pins only, s installs and keeps the stock flag,
 * a is the rung that answers the question this mod is about. f is the shipping
 * default and rides a. */
static char Rung(char mode)
{
    if (mode == 'n') return 'n';
    if (mode == 's') return 's';
    return 'a';
}

/* -------------------------------------------------- the client's facts ***/

/* The watcher of the server's sheathe byte, and the setter call inside it.
 * benilla-re's pinned window for 0x604c70 carries the xref `37:611cf0`, so the
 * call is at function + 0x37 = 0x604ca7, which the document names as well. */
#define ADDR_WATCHER        0x604c70u
#define ADDR_WATCHER_SITE  (ADDR_WATCHER + 0x37u)
static const unsigned char k_watcher_prologue[] = {
    0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x0C, 0x8B, 0x4D, 0x08
};
static const unsigned char k_watcher_call[] = {
    0x6A, 0x00,             /* push 0     (send)   */
    0x6A, 0x01,             /* push 1     (instant: the stock change is at once) */
    0x51,                   /* push ecx   (state)  */
    0x8B, 0xC8              /* mov ecx, eax (this) */
};

/* The animation reconcile, and the setter call inside it. Its pinned window
 * carries the xref `1ee:611cf0`, so the call is at function + 0x1ee = 0x5fe16e,
 * which the document's address list names as well. */
#define ADDR_RECONCILE        0x5fdf80u
#define ADDR_RECONCILE_SITE  (ADDR_RECONCILE + 0x1eeu)
static const unsigned char k_reconcile_prologue[] = {
    0x55, 0x8B, 0xEC, 0x51, 0x53, 0x56, 0x57, 0x8B, 0xF1
};
static const unsigned char k_reconcile_call[] = {
    0x6A, 0x01,             /* push 1     (send)   */
    0x6A, 0x01,             /* push 1     (instant) */
    0x50,                   /* push eax   (state)  */
    0x8B, 0xCE              /* mov ecx, esi (this) */
};

/* Everything that changes a unit's weapons, in one place, and its two halves. */
#define ADDR_SET_SHEATHE_STATE      0x611cf0u
#define ADDR_APPLY_SHEATHE_CHANGE   0x611770u
#define ADDR_ANIMATE_SHEATHE_CHANGE 0x611b60u
/* The three animation starters: main hand on bone 3 (bit 0x100000), off hand
 * on bone 2 (bit 0x200000), both (0x300000). */
#define ADDR_START_MAIN_SHEATHE_ANIM    0x6118a0u
#define ADDR_START_OFFHAND_SHEATHE_ANIM 0x611960u
#define ADDR_START_BOTH_SHEATHE_ANIMS   0x611a20u
/* The model event that moves a hand's weapon and plays the sheathe sound, and
 * the sound itself. */
#define ADDR_ON_SHEATHE_EVENT   0x5ffb10u
#define ADDR_PLAY_SHEATHE_SOUND 0x458530u
/* The manual toggle: the only instant 0 in the client, gated on the active
 * player first. */
#define ADDR_TOGGLE_SHEATHE 0x5eb480u
/* The client's own predicate for "is this the unit you control"; the setter's
 * own send gate calls the same function at 0x611d72. It is a thiscall: `this`
 * in ecx, so the landing page reaches it through a three-instruction jump
 * stub of our own rather than by pushing an argument. */
#define ADDR_IS_ACTIVE_PLAYER_UNIT 0x5fa6d0u

/* ------------------------------------------------- the landing (asm) ***/

/* The landings live in a page of their own: VirtualAlloc with execute rights,
 * the same as MinHook's heap trampolines, and never a rewrite of a file-backed
 * page. The imm32 slots hold what this process sees now -- the flag and the
 * detour are this image's own relocated addresses, the resume address is a
 * client address and the client never relocates -- which is what lets the
 * .dll load at any base.
 *
 * Stack rule. The landing is entered through the jmp the site now holds, so at
 * its first byte esp is the caller's own esp, call depth included: esp = S. The
 * three pushes the hook covered have NOT happened yet, so nothing of the
 * arguments is on the stack to read: both arguments come from registers, the
 * state from the register the site pushes last and `this` from the register the
 * site moves into ecx two bytes later. pushad takes esp to S-32 and pushfd to
 * S-36; the callee takes nothing, so the call leaves esp back at S-36 once it
 * returns, and popfd and popad close the window with esp = S again and the
 * site's own registers back -- which is what the resumed `mov ecx,<this>` needs.
 * The three arguments are then pushed again in the site's own order (send,
 * instant, state), esp goes to S-12, the resume address is pushed (S-16) and
 * `ret` returns to it with esp = S-12, so the client's own E8 pushes its return
 * address at S-16 exactly where the stock code would have put it. Nothing else
 * about esp ever differs from the stock run.
 *
 * The shape is one table per site rather than an assembler's output: the build
 * has no assembler to find, the five addresses are patched into named slots at
 * install, and verify_dll.py disassembles the array straight out of the linked
 * image, so the stack math can be re-read from real code rather than from a
 * comment. The resume is a slot and not a baked constant on purpose: a client
 * whose pins pass but whose site sits elsewhere still gets the resume its own
 * site needs, and BuildStub reads the landing back from the page after laying
 * it down, so a landing that does not name its own resume is refused before
 * any hook exists.
 *
 * Watcher: `this` is eax (mov ecx,eax two bytes after the hook), the state is
 * ecx (push ecx last) and the site's send immediate is 0.
 *
 *     60                 pushad
 *     9C                 pushfd
 *     89 05 <disp32>     mov  dword [g_arg_unit],  eax   slot UNIT
 *     89 0D <disp32>     mov  dword [g_arg_state], ecx   slot STATE
 *     B8 <imm32>         mov  eax, <DetourWatcher>       slot DETOUR
 *     FF D0              call eax
 *     9D                 popfd
 *     61                 popad
 *     6A 00              push 0     the site's own send
 *     FF 35 <disp32>     push dword [g_flag_watcher]     slot FLAG
 *     51                 push ecx   the state again
 *     68 <imm32>         push <resume> = 0x604ca5        slot RESUME
 *     C3                 ret        -> the site's mov ecx,eax
 *
 * `mov dword ptr [disp32], r32` is 89 with modrm mod 00 / reg <register> / rm
 * 101, the [disp32] absolute form: eax gives 05 and ecx 0D. `push dword ptr
 * [disp32]` is FF 35 -- it clobbers no register, which is why the flag read is
 * not a mov-plus-push pair that would step over the saved eax inside the
 * pushad window.
 */
static const unsigned char k_landing_watcher[] = {
    0x60,                                                          /* pushad */
    0x9C,                                                          /* pushfd */
    0x89, 0x05, 0x00, 0x00, 0x00, 0x00,   /* mov [g_arg_unit],  eax  slot UNIT  */
    0x89, 0x0D, 0x00, 0x00, 0x00, 0x00,   /* mov [g_arg_state], ecx  slot STATE */
    0xB8, 0x00, 0x00, 0x00, 0x00,         /* mov eax, <detour>       slot DETOUR */
    0xFF, 0xD0,                            /* call eax                              */
    0x9D, 0x61,                            /* popfd / popad                         */
    0x6A, 0x00,                            /* push 0     (the site's send)          */
    0xFF, 0x35, 0x00, 0x00, 0x00, 0x00,   /* push [g_flag_watcher]     slot FLAG   */
    0x51,                                  /* push ecx   (the state)                */
    0x68, 0x00, 0x00, 0x00, 0x00,         /* push <resume>             slot RESUME */
    0xC3                                   /* ret                                   */
};
#define STUB_LANDING_BYTES 38u
#define STUB_W_SLOT_UNIT    4u
#define STUB_W_SLOT_STATE   10u
#define STUB_W_SLOT_DETOUR  15u
#define STUB_W_SLOT_FLAG    27u
#define STUB_W_SLOT_RESUME  33u

/* Reconcile: `this` is esi (mov ecx,esi after the hook), the state is eax
 * (push eax last) and the site's send immediate is 1. esi is modrm 35 and
 * eax 05; push eax is 50. */
static const unsigned char k_landing_reconcile[] = {
    0x60,
    0x9C,
    0x89, 0x35, 0x00, 0x00, 0x00, 0x00,   /* mov [g_arg_unit],  esi */
    0x89, 0x05, 0x00, 0x00, 0x00, 0x00,   /* mov [g_arg_state], eax */
    0xB8, 0x00, 0x00, 0x00, 0x00,         /* mov eax, <detour>      */
    0xFF, 0xD0,
    0x9D, 0x61,
    0x6A, 0x01,                            /* push 1     (the site's send) */
    0xFF, 0x35, 0x00, 0x00, 0x00, 0x00,   /* push [g_flag_reconcile]   */
    0x50,                                  /* push eax   (the state)     */
    0x68, 0x00, 0x00, 0x00, 0x00,         /* push <resume>              */
    0xC3
};
#define STUB_C_SLOT_UNIT    4u
#define STUB_C_SLOT_STATE   10u
#define STUB_C_SLOT_DETOUR  15u
#define STUB_C_SLOT_FLAG    27u
#define STUB_C_SLOT_RESUME  33u

/* The predicate stub, in the same page: the client's own "is this the unit you
 * control" is a thiscall (`this` in ecx, eax answers), so the landing page
 * reaches it by loading ecx from the unit the landing just stored and tail-
 * calling. The tail jmp means the client's own `ret` returns to the C detour's
 * call, so esp needs nothing of its own. */
static const unsigned char k_stub_active[] = {
    0x8B, 0x0D, 0x00, 0x00, 0x00, 0x00,   /* mov ecx, [g_arg_unit]  slot UNIT */
    0xE9, 0x00, 0x00, 0x00, 0x00          /* jmp  <IsActivePlayerUnit>         */
};
#define STUB_ACTIVE_BYTES   11u
#define STUB_ACTIVE_SLOT_UNIT  2u
#define STUB_ACTIVE_SLOT_JUMP  7u

/* ------------------------------------------------------- runtime state ***/

static HMODULE g_self;
static DWORD g_t0;                /* GetTickCount at load: the log's zero */
static char g_dir[MAX_PATH];      /* the directory this .dll sits in      */
static char g_modePath[MAX_PATH]; /* <dir>\sheathe-mod.mode               */
static char g_logPath[MAX_PATH];  /* <dir>\sheathe-mod.log.txt            */
static char g_mode;               /* the mode file's first letter         */
static int g_verbose;             /* 'v' in the mode file                 */
static int g_all_units;           /* 'p': the player test is off          */
static int g_creature_only;       /* 'k': only units whose player bit is clear  */
static DWORD g_class_mask;        /* '#ids': bit (class id) set, 0 means no list */
static DWORD g_unit_limit;        /* 'x<n>': most distinct units, 0 means no cap */
static int g_want_watcher;        /* which sites this mode asked for       */
static int g_want_reconcile;
static int g_ready;               /* the landings are live: set after install */
static unsigned char *g_page;     /* the executable page holding the landings */
static unsigned char *g_stub_watcher;   /* this run's landing for each site  */
static unsigned char *g_stub_reconcile;
static unsigned char *g_stub_active;    /* the predicate stub in the page */

/* What the resumed call gets, one per site so the two cannot race each other
 * through one shared dword: the landing reads its own with `push [flag]` after
 * its detour returned. Volatile because the store is made by the landing's own
 * machine code, which the compiler cannot see. */
static volatile DWORD g_flag_watcher = 1u;
static volatile DWORD g_flag_reconcile = 1u;

/* The detours, in prototype form: BuildStub takes their addresses while it lays
 * the landing tables down, and they are defined below it, so the compiler needs
 * to know them first. Both take nothing, which is the whole point of the design
 * above. */
static void DetourWatcher(void);
static void DetourReconcile(void);

/* What the landings were last handed. volatile because the store is made by
 * the landing's own machine code, and because any thread that updates a unit
 * runs a landing. The exception instrument reads these, so a launch that dies
 * inside the animation path names the unit whose change was in flight without
 * needing the log's tail. */
static volatile DWORD g_arg_unit;  /* the landing stores these two, then calls */
static volatile DWORD g_arg_state;
static volatile DWORD g_seen_unit;
static volatile DWORD g_seen_state;
static volatile DWORD g_seen_site;
static volatile DWORD g_visits;

/* What the unit gates decided, so a tally can say which units a run was even
 * allowed to touch: how many were refused by each gate, and the distinct units
 * the animation was handed to. Only C writes these, so unlike the flags they do
 * not need volatile. */
#define G_ANIM_MAX 128u
static DWORD g_animated[G_ANIM_MAX];    /* the unit pointers animated so far */
static DWORD g_animated_n;
static DWORD g_refused_kind;
static DWORD g_refused_class;
static DWORD g_refused_limit;

/* ---------------------------------------------------------- logging *****/

/* TrimLogFile: at load a log already past LOG_MAX_BYTES is cut to its newest
 * LOG_KEEP_BYTES, and the cut starts at a newline so a line is never split in
 * half. A log under LOG_MAX_BYTES is left whole, which is what keeps the
 * previous launch's install line there to read. */
#define LOG_MAX_BYTES  (512u * 1024u)
#define LOG_KEEP_BYTES (64u * 1024u)

static void TrimLogFile(const char *path)
{
    FILE *f;
    long size, keep, start;
    char *buf;
    long i;

    if (!(f = fopen(path, "rb")))
        return;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    if (size < 0 || (unsigned long)size <= LOG_MAX_BYTES) {
        fclose(f);
        return;
    }
    keep = (long)LOG_KEEP_BYTES;
    start = size - keep;
    buf = (char *)malloc((size_t)keep + 1u);
    if (!buf) {
        fclose(f);
        return;
    }
    if (fseek(f, start, SEEK_SET) != 0 ||
        (long)fread(buf, 1, (size_t)keep, f) != keep) {
        free(buf);
        fclose(f);
        return;
    }
    fclose(f);
    for (i = 0; i < keep && buf[i] != '\n'; i++)
        ;
    if (i >= keep)
        i = 0;
    else
        i++;
    if (!(f = fopen(path, "wb"))) {
        free(buf);
        return;
    }
    fwrite(buf + i, 1, (size_t)(keep - i), f);
    fclose(f);
    free(buf);
}

static void LogMsg(const char *text)
{
    FILE *f;
    DWORD now;

    if (!g_logPath[0])
        return;
    f = fopen(g_logPath, "a");
    if (!f)
        return;
    now = GetTickCount();
    fprintf(f, "%7u %s%s\n", (unsigned)((now - g_t0) / 10u), STAMP, text);
    fclose(f);
}

static void LogWin(const char *what, DWORD err)
{
    char msg[256];

    snprintf(msg, sizeof msg, STAMP "%s failed with GetLastError %#x", what, err);
    LogMsg(msg);
}

static void LogHex(const char *label, const unsigned char *bytes, unsigned n)
{
    char msg[512];
    char line[24];
    unsigned i;
    int used;

    used = snprintf(msg, sizeof msg, "%s: ", label);
    if (used < 0)
        used = 0;
    if ((size_t)used >= sizeof msg)
        used = (int)(sizeof msg - 1u);
    for (i = 0; i < n && (size_t)used < sizeof msg - 4u; i++) {
        snprintf(line, sizeof line, "%02x ", bytes[i]);
        snprintf(msg + used, (size_t)(sizeof msg) - (size_t)used, "%s", line);
        used += 3;
    }
    LogMsg(msg);
}

/* The one line every hooking rung prints per sheathe change on the diagnostic
 * level: naming the site, the unit and the state the landing really was handed
 * is what makes a change matchable against a crash report, and what separates
 * "the landing runs but the animation does not" from "the landing never runs". */
static void LogFirstCall(const char *site_name, DWORD unit, DWORD state)
{
    char msg[256];

    snprintf(msg, sizeof msg, "the sheathe call happened: %s, unit %#x, state %u",
             site_name, unit, state);
    LogMsg(msg);
}

static void LogTally(void)
{
    char msg[512];

    if (!g_verbose)
        return;
    snprintf(msg, sizeof msg,
             "the landings ran %u times: the last was the %c site, unit %#x, state"
             " %u, and the flags the resumed calls got were %u for the watcher and"
             " %u for the reconcile (1 is the stock at-once change, 0 is animated)."
             " of the visits that reached a unit, %u were refused by the kind gate,"
             " %u by the class list and %u by the cap, and %u different units were"
             " given the animation",
             (unsigned)g_visits, (char)g_seen_site, g_seen_unit, g_seen_state,
             (unsigned)g_flag_watcher, (unsigned)g_flag_reconcile,
             (unsigned)g_refused_kind, (unsigned)g_refused_class,
             (unsigned)g_refused_limit, (unsigned)g_animated_n);
    LogMsg(msg);
}

/* The mode line and the install line both name the selection the mode file
 * asked for, so the phrase builder is declared here and defined beside the
 * install line, after the addresses the install line prints. */
static void DescribeUnits(char *out, unsigned n);

/* --------------------------------------------------- the landing page ***/

/* Emits the two landings and the predicate stub into one executable page and
 * patches the slots the tables could not know: the flag and the detour are this
 * image's own relocated addresses, the resume address is a client address the
 * tables already name, and the jmp slot is a displacement from where the stub
 * really sits. */
static int BuildStub(void)
{
    unsigned char *page;
    unsigned char want_w[STUB_LANDING_BYTES];
    unsigned char want_c[STUB_LANDING_BYTES];
    DWORD detour_addr;
    DWORD value;
    DWORD resume_w;
    DWORD resume_c;
    long rel;
    char msg[512];

    if (!g_want_watcher && !g_want_reconcile) {
        LogMsg(STAMP " no site was asked for: nothing to install");
        return 0;
    }

    /* the tables and their slot maps must agree before any page is asked for
     * (verify_dll.py checks the same thing in the linked image, so a table
     * edited without its slots is caught twice, once here and once before the
     * .dll ships) */
    if (sizeof k_landing_watcher != STUB_LANDING_BYTES
        || sizeof k_landing_reconcile != STUB_LANDING_BYTES
        || sizeof k_stub_active != STUB_ACTIVE_BYTES) {
        LogMsg(STAMP " a landing table and its own _BYTES define disagree: refusing to patch");
        return 0;
    }
    if (k_landing_watcher[STUB_W_SLOT_DETOUR - 1u] != 0xB8u
        || k_landing_watcher[STUB_W_SLOT_FLAG - 1u] != 0x35u
        || k_landing_watcher[STUB_W_SLOT_RESUME - 1u] != 0x68u
        || k_landing_watcher[STUB_W_SLOT_UNIT - 1u] != 0x05u
        || k_landing_watcher[STUB_W_SLOT_STATE - 1u] != 0x0Du
        || k_landing_reconcile[STUB_C_SLOT_DETOUR - 1u] != 0xB8u
        || k_landing_reconcile[STUB_C_SLOT_FLAG - 1u] != 0x35u
        || k_landing_reconcile[STUB_C_SLOT_RESUME - 1u] != 0x68u
        || k_landing_reconcile[STUB_C_SLOT_UNIT - 1u] != 0x35u
        || k_landing_reconcile[STUB_C_SLOT_STATE - 1u] != 0x05u) {
        LogMsg(STAMP " a landing slot does not sit on a zeroed imm32 operand of its own"
                     " instruction: install would write an address into the middle of an"
                     " instruction");
        return 0;
    }

    /* the page. PAGE_EXECUTE_READWRITE is a LEVEL, not a bit-or, from the same
     * family VirtualAlloc's AllocationType uses: this page holds machine code
     * the client jumps into. 0x7, which an earlier draft of the sibling
     * project carried, was refused with GetLastError 0x57 and no store ever
     * happened. */
    page = (unsigned char *)VirtualAlloc(NULL, 0x1000u, 0x00003000u,
                                         0x00000040u);
    if (!page) {
        LogWin("VirtualAlloc for the landing page", GetLastError());
        LogMsg(STAMP " asked 0x1000 bytes, alloc 0x3000, protect 0x40: refusing to patch");
        return 0;
    }
    g_page = page;

    /* the two landings and the predicate stub, 64 bytes apart in the one page.
     * Each landing is assembled in a local copy first and then stored into the
     * page, because the read-back below has something to compare the page
     * against: the const tables still carry zeroes in every slot, so comparing
     * the page to a table would call an unfilled slot clean. */
    if (g_want_watcher) {
        memcpy(want_w, k_landing_watcher, sizeof k_landing_watcher);
        detour_addr = (DWORD)(size_t)DetourWatcher;
        memcpy(want_w + STUB_W_SLOT_DETOUR, &detour_addr, 4u);
        value = (DWORD)(size_t)&g_flag_watcher;
        memcpy(want_w + STUB_W_SLOT_FLAG, &value, 4u);
        value = (DWORD)(size_t)&g_arg_unit;
        memcpy(want_w + STUB_W_SLOT_UNIT, &value, 4u);
        value = (DWORD)(size_t)&g_arg_state;
        memcpy(want_w + STUB_W_SLOT_STATE, &value, 4u);
        /* the resume is the site's own address and so a slot like the rest: the
         * hook covers the site's three pushes plus the mov that puts `this` in
         * ecx, and the two bytes after the hook are that mov. This is also the
         * slot that decides where the landing's final ret goes, so an
         * unfilled one is a ret to address 0 inside the client's own function
         * -- which is exactly the crash a report shows as "the instruction at
         * 0x00000000 referenced memory at 0x00000000". */
        value = (DWORD)(ADDR_WATCHER_SITE - 2u);
        memcpy(want_w + STUB_W_SLOT_RESUME, &value, 4u);
        memcpy(page, want_w, sizeof k_landing_watcher);
        g_stub_watcher = page;
    }
    if (g_want_reconcile) {
        memcpy(want_c, k_landing_reconcile, sizeof k_landing_reconcile);
        detour_addr = (DWORD)(size_t)DetourReconcile;
        memcpy(want_c + STUB_C_SLOT_DETOUR, &detour_addr, 4u);
        value = (DWORD)(size_t)&g_flag_reconcile;
        memcpy(want_c + STUB_C_SLOT_FLAG, &value, 4u);
        value = (DWORD)(size_t)&g_arg_unit;
        memcpy(want_c + STUB_C_SLOT_UNIT, &value, 4u);
        value = (DWORD)(size_t)&g_arg_state;
        memcpy(want_c + STUB_C_SLOT_STATE, &value, 4u);
        value = (DWORD)(ADDR_RECONCILE_SITE - 2u);
        memcpy(want_c + STUB_C_SLOT_RESUME, &value, 4u);
        memcpy(page + 64u, want_c, sizeof k_landing_reconcile);
        g_stub_reconcile = page + 64u;
    }

    /* the predicate stub: its jmp slot is a displacement from where it sits, so
     * it is the only slot here that is not an absolute address */
    memcpy(page + 128u, k_stub_active, sizeof k_stub_active);
    value = (DWORD)(size_t)&g_arg_unit;
    memcpy(page + 128u + STUB_ACTIVE_SLOT_UNIT, &value, 4u);
    rel = (long)((size_t)ADDR_IS_ACTIVE_PLAYER_UNIT
                 - ((size_t)(page + 128u + STUB_ACTIVE_SLOT_JUMP) + 5u));
    memcpy(page + 128u + STUB_ACTIVE_SLOT_JUMP, &rel, 4u);
    g_stub_active = page + 128u;

    /* read both landings back out of the page they will be jumped into. Every
     * slot here is an address this process only knows now, so the page has to
     * prove it holds them: an unfilled detour is a call to 0 and an unfilled
     * resume is a ret to 0, both inside the client's own function, and either
     * one reaches the client only through a hook that is installed after this
     * point. The compare is against the local copies, which carry the same
     * slots filled: the const tables still hold zeroes in all of them. */
    if ((g_want_watcher
         && memcmp(page, want_w, sizeof k_landing_watcher) != 0)
        || (g_want_reconcile
            && memcmp(page + 64u, want_c, sizeof k_landing_reconcile) != 0)) {
        LogMsg(STAMP " a landing in the page is not what was laid down: refusing to hook a page that does not hold its own landings");
        return 0;
    }
    /* the resumes, read out of the page rather than named from the macros: the
     * landing has to resume at the two bytes its hook left intact, and only the
     * page can say it does */
    resume_w = 0u;
    resume_c = 0u;
    if (g_want_watcher)
        memcpy(&resume_w, (const void *)(g_stub_watcher + STUB_W_SLOT_RESUME), 4u);
    if (g_want_reconcile)
        memcpy(&resume_c, (const void *)(g_stub_reconcile + STUB_C_SLOT_RESUME), 4u);
    if ((g_want_watcher && resume_w != (DWORD)(ADDR_WATCHER_SITE - 2u))
        || (g_want_reconcile && resume_c != (DWORD)(ADDR_RECONCILE_SITE - 2u))) {
        LogMsg(STAMP " a landing does not resume at the two bytes its hook left intact: refusing to hook it");
        return 0;
    }

    snprintf(msg, sizeof msg,
             "the landings: %u bytes at %#x for the watcher site, %u at %#x for the"
             " reconcile site, in a page at %#x, calling the detours at %#x and %#x"
             " and reading the flags at %#x and %#x and resuming at %#x and %#x, all"
             " read back from the page; the predicate stub at %#x"
             " tail-calls the client's IsActivePlayerUnit at %#x",
             (unsigned)sizeof k_landing_watcher, (unsigned)(size_t)g_stub_watcher,
             (unsigned)sizeof k_landing_reconcile, (unsigned)(size_t)g_stub_reconcile,
             (unsigned)(size_t)g_page,
             (unsigned)(size_t)DetourWatcher, (unsigned)(size_t)DetourReconcile,
             (unsigned)(size_t)&g_flag_watcher, (unsigned)(size_t)&g_flag_reconcile,
             resume_w, resume_c,
             (unsigned)(size_t)g_stub_active,
             (unsigned)ADDR_IS_ACTIVE_PLAYER_UNIT);
    LogMsg(msg);
    if (g_verbose) {
        if (g_want_watcher)
            LogHex("the watcher landing's bytes", g_stub_watcher,
                   (unsigned)sizeof k_landing_watcher);
        if (g_want_reconcile)
            LogHex("the reconcile landing's bytes", g_stub_reconcile,
                   (unsigned)sizeof k_landing_reconcile);
        LogHex("the predicate stub's bytes", g_stub_active,
               (unsigned)sizeof k_stub_active);
    }
    return 1;
}

/* The facts a hook needs about its site, checked before any page is asked for:
 * the pinned pushes, that the pinned window really ends in a call, and that the
 * call is the setter. Factored out so a rung-s run and a rung-a run put the
 * SAME bytes in through the SAME checks: a run that dies while the other rung
 * is clean is then proof about the landing and the flag, not about the pins or
 * the store.

 * `which` says which of the two landings the hook would jump to, and is only
 * used to name the site in a refusal. */
static int CheckSite(DWORD hook_at, DWORD site, const unsigned char *pin, char which)
{
    unsigned char *at;
    DWORD call_at;
    DWORD delta;
    DWORD target;
    char msg[256];

    at = (unsigned char *)(size_t)hook_at;

    /* the seven bytes the hook and the resume cover, plus the call the resume
     * runs: pinning the pushes is only half of "this is the build the mod was
     * written for", the other half is that the call they stand in front of is
     * the setter. A pinned window whose E8 lands somewhere else is a different
     * function that happens to look alike, and a hook there is a hook into the
     * middle of someone else's arguments. */
    if (memcmp((const void *)(size_t)hook_at, pin, 7u) != 0) {
        snprintf(msg, sizeof msg,
                 "the 7 bytes at %#x are not the pinned push send / push instant"
                 " / push state / mov ecx: refusing to patch this client",
                 (unsigned)hook_at);
        LogMsg(msg);
        return 0;
    }
    call_at = (DWORD)(site);
    if (at[7u] != 0xE8u) {
        snprintf(msg, sizeof msg,
                 "the byte at the call %#x is %#x, not e8: the pinned window"
                 " does not end in a call, refusing to patch",
                 (unsigned)call_at, (unsigned)(size_t)at[7u]);
        LogMsg(msg);
        return 0;
    }
    memcpy(&delta, at + 8u, 4u);
    /* DWORD arithmetic: a rel32 is a signed displacement, and adding it as an
     * unsigned wraps to exactly the same address the call lands on. */
    target = (DWORD)(call_at + 5u + delta);
    if (target != ADDR_SET_SHEATHE_STATE) {
        snprintf(msg, sizeof msg,
                 "the call at %#x resolves to %#x, not the setter at %#x: this"
                 " client's %c site is not the sheathe setter, refusing to patch",
                 (unsigned)call_at, (unsigned)target,
                 (unsigned)ADDR_SET_SHEATHE_STATE, which);
        LogMsg(msg);
        return 0;
    }
    return 1;
}

/* One hook: the store and the read-back, once the page holds its landings and
 * the site has passed CheckSite. The landing is looked up AFTER BuildStub
 * because it is the copy in the executable page that the client jumps into,
 * never the const array: that array lives in the image's read-only data, where
 * a jmp would fault, and its imm32 slots are still the zeroes the tables carry,
 * so a hook aimed at it would both fault and hand the detour a null flag. */
static int PatchHook(DWORD hook_at, DWORD site, const unsigned char *pin, char which)
{
    unsigned char *at;
    unsigned char *page_base;
    unsigned char *landing;
    unsigned char patched[8];
    DWORD old_protect;
    DWORD call_at;
    long rel;
    int perms;
    char msg[256];

    at = (unsigned char *)(size_t)hook_at;
    call_at = (DWORD)(site);

    /* the pin again, so a hook is never installed on bytes that were not
     * checked at the moment of the store */
    if (memcmp((const void *)(size_t)hook_at, pin, 7u) != 0) {
        snprintf(msg, sizeof msg,
                 "the 7 bytes at %#x are not the pinned push send / push instant"
                 " / push state / mov ecx: refusing to patch this client",
                 (unsigned)hook_at);
        LogMsg(msg);
        return 0;
    }

    /* which landing this hook reaches: the copy BuildStub laid down in the
     * executable page, which is the only copy with the addresses this process
     * sees in its slots and the only one the client can execute */
    landing = (which == 'w') ? g_stub_watcher : g_stub_reconcile;
    if (!landing) {
        snprintf(msg, sizeof msg,
                 "the landing for the %c site was not laid down, so this hook has"
                 " nothing to jump to: refusing to patch",
                 which);
        LogMsg(msg);
        return 0;
    }
    rel = (long)((size_t)landing - ((size_t)at + 5u));
    /* E9 rel32 reaches the whole 4 GB space, so the .dll's own base and the
     * client's 0x400000 need no magnitude test; the read-back below is what
     * proves the displacement points at the landing. */
    page_base = (unsigned char *)((size_t)at & ~(size_t)0xFFFu);
    /* the site sits in the client's code section, which the PE loader leaves
     * writable only when the image carries the NTv4 hack flag in its section
     * headers; ask the way the sibling project does and let the read-back
     * decide, so a page that was already writable needs no dance and a page
     * that is not cannot leave the client half-patched. */
    perms = VirtualProtect(page_base, 0x1000u, 0x00000040u, (LPDWORD)&old_protect);
    patched[0] = 0xE9; /* jmp rel32 */
    memcpy(patched + 1, &rel, 4);
    memcpy(at, patched, 5);
    /* the client may already have this function's bytes in its front-side
     * pipeline; wow-mods' patch path flushes the same way */
    FlushInstructionCache(GetCurrentProcess(), at, 5);
    if (memcmp(at, patched, 5) != 0) {
        LogMsg(STAMP " the 5-byte landing store did not land (write-protected code page): refusing to run half-patched");
        VirtualProtect(page_base, 0x1000u, old_protect, (LPDWORD)&old_protect);
        return 0;
    }
    if (perms)
        VirtualProtect(page_base, 0x1000u, old_protect, (LPDWORD)&old_protect);
    snprintf(msg, sizeof msg, "hooked: jmp at %#x reaches the landing at %#x, which"
             " resumes at %#x and lets the client's own call at %#x run",
             (unsigned)hook_at, (unsigned)(size_t)landing,
             (unsigned)(size_t)(site - 2u), (unsigned)call_at);
    LogMsg(msg);
    return 1;
}

/* -------------------------------------------------------- the detour *****/

/* The client's own "is this the unit you control", reached through the page's
 * jump stub so the thiscall convention is the client's own and not a guess
 * here. */
static int ActivePlayerUnit(void)
{
    int (*stub)(void);

    if (!g_stub_active)
        return 0;
    stub = (int (*)(void))(size_t)g_stub_active;
    return stub() != 0;
}

/* The kind gate: bit 4 of the type word of the unit's descriptor, [[unit+8]+8],
 * the same test the setter runs at 0x611d04 before its class test. A unit that
 * does not have it is a creature, a pet, a totem or a game object. The default
 * animates the player units, `p` any kind and `k` only the ones without the bit,
 * and the log names which of the three a run was using. */
static int KindOk(DWORD unit)
{
    DWORD desc;
    int player;

    if (unit == 0u || (unit & 3u) != 0u)
        return 0;
    desc = ((const DWORD *)((size_t)unit + 8u))[0];
    if (desc == 0u || (desc & 3u) != 0u)
        return 0;
    player = (((const DWORD *)((size_t)desc + 8u))[0] >> 4) & 1u;
    if (g_all_units)
        return 1;
    if (g_creature_only)
        return !player;
    return player;
}

/* The class byte, read exactly as the setter reads it for its ranged test at
 * 0x611d12: `mov eax, [esi+0x110]` is the fields object and `movzx eax, byte
 * [eax+0x79]` is the ChrClasses row index. -1 when the read is not possible.
 * For a player unit this is one of the eleven class ids; for a creature it is
 * whatever that field happens to hold, which is why a class list is a filter on
 * the player kinds and a test tool on the rest. */
static int UnitClass(DWORD unit)
{
    DWORD fields;
    DWORD cls;

    if (unit == 0u || (unit & 3u) != 0u)
        return -1;
    fields = ((const DWORD *)((size_t)unit + 0x110u))[0];
    if (fields == 0u || (fields & 3u) != 0u)
        return -1;
    cls = *(const unsigned char *)((size_t)fields + 0x79u);
    return (int)cls;
}

/* The class gate, only a gate when the mode file named ids: a mask with bit
 * (class id) set. A class that cannot be read is refused, because a unit whose
 * class is unknown is not known to be in the list either. */
static int ClassOk(DWORD unit)
{
    int cls;

    if (!g_class_mask)
        return 1;
    cls = UnitClass(unit);
    if (cls < 0 || cls > 31)
        return 0;
    if (((g_class_mask >> cls) & 1u) != 0u)
        return 1;
    return 0;
}

/* The per-launch cap. Counted by unit pointer, so one unit that sheathes ten
 * times is one unit and a crowded city that reaches the cap leaves the rest at
 * the stock at-once change. Under the cap the unit is remembered, so a unit
 * that animates again still counts once and the cap never starves a busy unit. */
static int LimitRoom(DWORD unit)
{
    unsigned i;

    if (!g_unit_limit)
        return 1;
    for (i = 0; i < g_animated_n; i++) {
        if (g_animated[i] == unit)
            return 1;
    }
    if (g_animated_n >= g_unit_limit || g_animated_n >= G_ANIM_MAX)
        return 0;
    g_animated[g_animated_n] = unit;
    g_animated_n++;
    return 1;
}

/* The one answer both sites need: 0 means "animate", 1 means "the stock at-once
 * change". It takes nothing for the reason in the header above, and it may do
 * whatever register work it likes because the landing's pushad/popad window
 * restores every register the client had at the site. */
static void Decide(DWORD site_tag, const char *site_name,
                   volatile DWORD *flag)
{
    DWORD unit;
    DWORD state;

    g_visits++;
    unit = g_arg_unit;
    state = g_arg_state;
    g_seen_unit = unit;
    g_seen_state = state;
    g_seen_site = site_tag;

    /* the stock flag until the gates say otherwise */
    *flag = 1u;
    if (!g_ready)
        return;
    if (g_mode == 's')
        return;

    /* only the three states this field can hold: a byte the server wrote that
     * is not one of them is not a sheathe state, and the client's answer for
     * it is the stock one, which is what the refusal rules then decide */
    if (state > 2u)
        return;

    /* the active player already has the manual toggle, which is the client's
     * own instant 0 path: leave that unit exactly as the client has it. */
    if (ActivePlayerUnit())
        return;

    if (!KindOk(unit)) {
        g_refused_kind++;
        return;
    }
    if (!ClassOk(unit)) {
        g_refused_class++;
        return;
    }
    if (!LimitRoom(unit)) {
        g_refused_limit++;
        return;
    }

    *flag = 0u;
    if (g_verbose)
        LogFirstCall(site_name, unit, state);
    if ((g_visits % 256u) == 0u)
        LogTally();
}

static void DetourWatcher(void)
{
    Decide((DWORD)'w', "player unit the client does not control", &g_flag_watcher);
}

static void DetourReconcile(void)
{
    Decide((DWORD)'c', "the animation reconcile's fallback", &g_flag_reconcile);
}

/* ------------------------------------------------- the exception instrument */

/* A launch that dies inside the animation path dies in a thread that has
 * nothing of this mod left on its stack, so the vectored handler prints what
 * the landings last held: the site that ran, the unit whose change was in
 * flight, its state, and the unit's own sheathe words read back so a report
 * says whether the state even reached the unit. It claims nothing -- it
 * returns EXCEPTION_CONTINUE_SEARCH, so the client's own reporter still writes
 * its usual Errors\*.txt -- and it is registered with AddVectoredExceptionHandler
 * resolved from kernel32 at runtime rather than through a header, because not
 * every <windows.h> this file can build with declares that API, and a missing
 * registration is logged and not fatal. */
typedef DWORD (WINAPI *PFN_VEHPTR)(PEXCEPTION_POINTERS);
typedef PVOID (WINAPI *PFN_ADDVEH)(DWORD, PFN_VEHPTR);

static DWORD g_handler_logged;

/* Where the sheathe words live, named from the instructions that read them
 * rather than from the document's shorthand: the server's copy is NOT on the
 * unit. The watcher takes the descriptor at `mov edx, [eax+0x110]` (0x604c93)
 * and then `movzx ecx, byte [edx+0x278]` (0x604c99); the reconcile does the
 * same pair at 0x5fe152 and 0x5fe158. The state the client applied and the one
 * before it are the unit's own, and the setter is what writes them: `mov
 * dword [esi+0xd40], ecx` at 0x611d64 and `mov dword [esi+0xd3c], eax` at
 * 0x611d6c. */
#define OFF_UNIT_DESCRIPTOR   0x110u
#define OFF_SERVER_SHEATHE    0x278u
#define OFF_SHEATHE_PREVIOUS  0xd3cu
#define OFF_SHEATHE_CURRENT   0xd40u

/* One dword at base+off, or 0 when the address cannot be read. The reads go
 * through ReadProcessMemory on our own process rather than a bare dereference:
 * inside a vectored handler the client's registers and pointers are exactly
 * what the fault left them, so a wild `unit` or a wild descriptor pointer is as
 * likely as a good one, and a bare read here would raise a second access
 * violation inside the handler. ReadProcessMemory answers FALSE for an address
 * it cannot reach instead of faulting, which is the whole guard. */
static int ReadOne(const void *base, unsigned off, DWORD *out)
{
    SIZE_T got = 0;

    if (!ReadProcessMemory(GetCurrentProcess(),
                           (LPCVOID)((size_t)base + (size_t)off),
                           (LPVOID)out, 4u, &got)
        || got != 4u) {
        return 0;
    }
    return 1;
}

/* One value as text, or a mark when the read refused it: a number the handler
 * made up would be read as a fact about the unit later. */
static void LogValue(int ok, DWORD value, char *out, unsigned n)
{
    if (ok)
        snprintf(out, n, "%#x", value);
    else
        snprintf(out, n, "unreadable");
}

static DWORD WINAPI SheatheDyingHandler(PEXCEPTION_POINTERS info)
{
    PEXCEPTION_RECORD rec;
    DWORD unit;
    unsigned code;
    DWORD desc;
    DWORD server;
    DWORD prev;
    DWORD now;
    int ok_desc;
    int ok_server;
    int ok_prev;
    int ok_now;
    char server_txt[16];
    char prev_txt[16];
    char now_txt[16];
    char msg[512];

    rec = (info != NULL) ? info->ExceptionRecord : NULL;
    if (rec == NULL)
        return EXCEPTION_CONTINUE_SEARCH;
    code = rec->ExceptionCode;
    /* only the access violation a bad pointer or a stale animation produces, and
     * only its first occurrence: the client raises conditions of its own, and one
     * line is what is needed to know which unit's change was in flight */
    if (code != 0xC0000005u || g_handler_logged)
        return EXCEPTION_CONTINUE_SEARCH;
    g_handler_logged = 1;

    unit = g_seen_unit;
    desc = 0u;
    server = 0u;
    prev = 0u;
    now = 0u;
    /* two bases, because the client keeps the server's byte in the descriptor
     * and its own applied state on the unit: [unit+0x110] is the descriptor, and
     * a read that fails says so rather than naming a number it made up */
    ok_desc = (unit != 0u) ? ReadOne((const void *)(size_t)unit, OFF_UNIT_DESCRIPTOR, &desc) : 0;
    ok_server = (ok_desc && desc != 0u) ? ReadOne((const void *)(size_t)desc, OFF_SERVER_SHEATHE, &server) : 0;
    ok_prev = (unit != 0u) ? ReadOne((const void *)(size_t)unit, OFF_SHEATHE_PREVIOUS, &prev) : 0;
    ok_now = (unit != 0u) ? ReadOne((const void *)(size_t)unit, OFF_SHEATHE_CURRENT, &now) : 0;
    LogValue(ok_server, server & 0xFFu, server_txt, (unsigned)sizeof server_txt);
    LogValue(ok_prev, prev, prev_txt, (unsigned)sizeof prev_txt);
    LogValue(ok_now, now, now_txt, (unsigned)sizeof now_txt);
    snprintf(msg, sizeof msg,
             "handler: ACCESS_VIOLATION %#x at %#x, %s of %#x -- the address the client"
             " dereferenced. the last sheathe change was the %c site, unit %#x, state"
             " %u, and the landings ran %u times",
             code, (unsigned)(size_t)rec->ExceptionAddress,
             ((rec->NumberParameters > 0u && rec->ExceptionInformation[0] == 1u)
                   ? "write" : "read"),
             (unsigned)(rec->NumberParameters > 1u ? rec->ExceptionInformation[1] : 0u),
             (char)g_seen_site, unit, g_seen_state, (unsigned)g_visits);
    LogMsg(msg);
    snprintf(msg, sizeof msg,
             "handler: the unit the change was in flight for reads as server byte %s (the"
             " descriptor's [[unit+0x110]+0x278], the value both sites pass as state),"
             " previous sheathe %s (unit+0xd3c), current sheathe %s (unit+0xd40). the"
             " sheathe state is 0 away, 1 melee, 2 ranged, and a value called unreadable"
             " here is ReadProcessMemory refusing the address, not a value of the mod's",
             server_txt, prev_txt, now_txt);
    LogMsg(msg);
    if (!ok_server && !ok_prev && !ok_now) {
        LogMsg(STAMP " handler: none of the three sheathe words could be read for the unit named above, so only the lines above are usable");
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (ok_now && (now & 0xFFu) > 2u) {
        snprintf(msg, sizeof msg,
                 "handler: the unit's current sheathe reads %#x, which is not one of the"
                 " three states the setter can store, so the store wrote something of"
                 " its own", now);
        LogMsg(msg);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static void InstallHandler(void)
{
    HMODULE k;
    PVOID tag;
    PFN_ADDVEH adder;
    char msg[256];

    k = GetModuleHandleA("kernel32.dll");
    if (k == NULL) {
        LogMsg(STAMP " handler: no kernel32 to resolve AddVectoredExceptionHandler from, the dying-unit instrument stays off");
        return;
    }
    adder = (PFN_ADDVEH)GetProcAddress(k, "AddVectoredExceptionHandler");
    if (adder == NULL) {
        LogMsg(STAMP " handler: kernel32 does not export AddVectoredExceptionHandler, the dying-unit instrument stays off");
        return;
    }
    /* CALL_FIRST (1): asked before the SEH handlers the client's own modules
     * carry, which is the only way to see the fault before something else
     * swallows it */
    tag = adder(1u, SheatheDyingHandler);
    if (tag == NULL) {
        snprintf(msg, sizeof msg, STAMP " handler: AddVectoredExceptionHandler refused (GetLastError %#x), the dying-unit instrument stays off",
                 GetLastError());
        LogMsg(msg);
        return;
    }
    LogMsg(STAMP " handler: first-chance vectored handler registered, so the next access violation logs the unit whose sheathe change was in flight and the unit's own sheathe words (the client's own report is still written afterwards)");
}

/* ---------------------------------------------------------- install *****/

static int ReadModeFile(void)
{
    FILE *f;
    char buf[64];
    size_t n, i;
    char want_mode;
    int verbose = 0;
    int all_units = 0;
    int creature_only = 0;
    DWORD class_mask = 0u;
    DWORD limit = 0u;
    int pick_watcher = 0, pick_reconcile = 0;
    int seen_rung = 0;
    unsigned id;
    unsigned digits;
    char msg[256];
    char units[128];

    g_mode = 'f';
    g_verbose = 0;
    g_all_units = 0;
    g_creature_only = 0;
    g_class_mask = 0u;
    g_unit_limit = 0u;
    g_want_watcher = 1;
    g_want_reconcile = 1;

    if (!g_modePath[0])
        return 1;
    if (!(f = fopen(g_modePath, "r"))) {
        snprintf(msg, sizeof msg,
                 "no mode file (%s), so this is the default rung f, the shipping one",
                 g_modePath);
        LogMsg(msg);
        return 1;
    }
    n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    if (n == 0) {
        LogMsg(STAMP " the mode file is empty: using the default rung f, both sites");
        return 1;
    }
    want_mode = 'f';
    for (i = 0; i < n; i++) {
        if (buf[i] == '\n' || buf[i] == '\r' || buf[i] == ' ' || buf[i] == '\t')
            continue;
        if (!seen_rung && (buf[i] == 'n' || buf[i] == 's' || buf[i] == 'a'
                           || buf[i] == 'f')) {
            want_mode = buf[i];
            seen_rung = 1;
            continue;
        }
        if (seen_rung && (buf[i] == 'w' || buf[i] == 'c')) {
            if (buf[i] == 'w')
                pick_watcher = 1;
            else
                pick_reconcile = 1;
            continue;
        }
        if (buf[i] == 'p') {
            all_units = 1;
            continue;
        }
        if (buf[i] == 'k') {
            creature_only = 1;
            continue;
        }
        if (buf[i] == 'x') {
            /* x<n>: the cap on how many different units a launch animates. The
             * digits have to follow the x with no space, because a space is a
             * word break for the whole file. */
            limit = 0u;
            digits = 0u;
            i++;
            while (i < n && buf[i] >= '0' && buf[i] <= '9') {
                limit = limit * 10u + (unsigned)(buf[i] - '0');
                i++;
                digits++;
            }
            if (digits == 0u) {
                snprintf(msg, sizeof msg,
                         "mode file: an x with no digits after it, so no cap");
                LogMsg(msg);
                limit = 0u;
            } else if (limit > G_ANIM_MAX) {
                snprintf(msg, sizeof msg,
                         "mode file: the cap x%u is more than the %u units the mod"
                         " can remember, using %u",
                         (unsigned)limit, (unsigned)G_ANIM_MAX, (unsigned)G_ANIM_MAX);
                LogMsg(msg);
                limit = G_ANIM_MAX;
            }
            i--;
            continue;
        }
        if (buf[i] == '#') {
            /* #ids: a comma-separated list of class ids, and the list ends at the
             * first letter that is not one of them, which is what lets a cap
             * follow it. The ids are the client's ChrClasses row indexes, the
             * byte the setter reads at [[unit+0x110]+0x79] before its relic test,
             * so 0 is not a class and nothing above 11 has a row. */
            i++;
            while (i < n) {
                if (buf[i] == ',' || buf[i] == ' ' || buf[i] == '\t') {
                    i++;
                    continue;
                }
                if (buf[i] < '0' || buf[i] > '9')
                    break;
                id = 0u;
                while (i < n && buf[i] >= '0' && buf[i] <= '9') {
                    id = id * 10u + (unsigned)(buf[i] - '0');
                    i++;
                }
                if (id == 0u || id > 11u) {
                    snprintf(msg, sizeof msg,
                             "mode file: %u is not a class id the client's ChrClasses"
                             " rows answer for, skipping it",
                             id);
                    LogMsg(msg);
                    continue;
                }
                class_mask |= (1u << id);
            }
            if (!class_mask) {
                snprintf(msg, sizeof msg,
                         "mode file: the # list named no class, so the units are not"
                         " filtered by class");
                LogMsg(msg);
            }
            i--;
            continue;
        }
        if (buf[i] == 'v') {
            verbose = 1;
            continue;
        }
        snprintf(msg, sizeof msg,
                 "mode file: the letter %c is not a rung or a site or a unit or a"
                 " level (n, s, a, f then w, c then p, k, v then #ids and x<n>),"
                 " using the default rung f and reading the rest of the file",
                 buf[i]);
        LogMsg(msg);
    }
    g_mode = Rung(want_mode);
    g_verbose = verbose;
    g_all_units = all_units;
    g_creature_only = creature_only;
    g_class_mask = class_mask;
    g_unit_limit = limit;
    if (pick_watcher || pick_reconcile) {
        g_want_watcher = pick_watcher;
        g_want_reconcile = pick_reconcile;
    }
    DescribeUnits(units, sizeof units);
    snprintf(msg, sizeof msg, "mode: rung %c, sites %s%s, units %s, logging %s",
             g_mode,
             g_want_watcher ? "w" : "",
             g_want_reconcile ? "c" : "",
             units,
             verbose ? "verbose" : "quiet");
    LogMsg(msg);
    return 1;
}

/* The pins, which every rung checks before it does anything else: a run that
 * shows them clean and a hook run that dies is then proof about the hook, and
 * the same pins are what the probe tool prints out of a real client. */
static int CheckPins(void)
{
    if (memcmp((const void *)(size_t)ADDR_WATCHER, k_watcher_prologue,
               sizeof k_watcher_prologue) != 0) {
        LogMsg(STAMP " the watcher's prologue is not what this client has: the mod's addresses are for another build, and nothing is installed");
        return 0;
    }
    if (memcmp((const void *)(size_t)ADDR_RECONCILE, k_reconcile_prologue,
               sizeof k_reconcile_prologue) != 0) {
        LogMsg(STAMP " the reconcile's prologue is not what this client has: the mod's addresses are for another build, and nothing is installed");
        return 0;
    }
    if (memcmp((const void *)(size_t)(ADDR_WATCHER_SITE - 7u), k_watcher_call,
               sizeof k_watcher_call) != 0) {
        LogMsg(STAMP " the watcher's call site is not the pinned pushes: the hook would sit on the wrong instruction, and nothing is installed");
        return 0;
    }
    if (memcmp((const void *)(size_t)(ADDR_RECONCILE_SITE - 7u), k_reconcile_call,
               sizeof k_reconcile_call) != 0) {
        LogMsg(STAMP " the reconcile's call site is not the pinned pushes: the hook would sit on the wrong instruction, and nothing is installed");
        return 0;
    }
    return 1;
}

static void DescribeRung(char rung)
{
    switch (rung) {
    case 'n':
        LogMsg(STAMP "rung n only pins both call sites and their functions: the hooks are not installed at all");
        break;
    case 's':
        LogMsg(STAMP "rung s installs the landings and keeps the stock instant for every unit, so nothing about the sheathe behavior should move");
        break;
    default:
        LogMsg(STAMP "rung a: the units these sites reach, which are the units the client has already decided are not the one you control, get the client's own sheathe animation and sound instead of the at-once move");
        break;
    }
}

/* The install line names everything a player needs to know: the .dll, the
 * client's build, the rungs, both hook sites, the setter and the logging level.
 * It is the one line a clean run writes. */
/* The selection the mode file asked for, in one phrase, so the mode line and
 * the install line both name the units a run was allowed to touch: the kinds,
 * the class ids if the mode file gave any, and the cap. */
static void DescribeUnits(char *out, unsigned n)
{
    unsigned used;
    unsigned i;
    int first;

    if (g_all_units)
        snprintf(out, n, "all kinds");
    else if (g_creature_only)
        snprintf(out, n, "creature kinds");
    else
        snprintf(out, n, "player kinds");
    used = (unsigned)strlen(out);
    if (used >= n)
        return;
    if (!g_class_mask) {
        snprintf(out + used, n - used, ", any class");
        used += (unsigned)strlen(out + used);
    } else {
        snprintf(out + used, n - used, ", classes");
        used += (unsigned)strlen(out + used);
        first = 1;
        for (i = 0u; i < 32u && used < n; i++) {
            if (((g_class_mask >> i) & 1u) == 0u)
                continue;
            snprintf(out + used, n - used, "%s%u", first ? " " : ",", i);
            used += (unsigned)strlen(out + used);
            first = 0;
        }
    }
    if (used >= n)
        return;
    if (!g_unit_limit)
        snprintf(out + used, n - used, ", no cap");
    else
        snprintf(out + used, n - used, ", cap %u units", (unsigned)g_unit_limit);
}

static void LogInstallLine(const char *note)
{
    char msg[512];
    char units[128];

    DescribeUnits(units, sizeof units);
    snprintf(msg, sizeof msg,
             "installed: sheathe.dll for the client, rung %c, sites %s%s, units %s,"
             " logging %s; the server-sheathe-byte watcher at %#x hooks %#x, the"
             " animation reconcile at %#x hooks %#x, the setter is %#x, the manual"
             " toggle %#x; %s",
             g_mode,
             g_want_watcher ? "w" : "", g_want_reconcile ? "c" : "",
             units,
             g_verbose ? "verbose" : "quiet",
             (unsigned)ADDR_WATCHER, (unsigned)(ADDR_WATCHER_SITE - 7u),
             (unsigned)ADDR_RECONCILE, (unsigned)(ADDR_RECONCILE_SITE - 7u),
             (unsigned)ADDR_SET_SHEATHE_STATE, (unsigned)ADDR_TOGGLE_SHEATHE,
             note);
    LogMsg(msg);
}

DWORD Load(void)
{
    char msg[256];

    TrimLogFile(g_logPath);
    if (!ReadModeFile()) {
        snprintf(msg, sizeof msg, STAMP "the mode file could not be read; refusing to install anything");
        LogMsg(msg);
        return 1;
    }
    DescribeRung(g_mode);
    if (!CheckPins())
        return 1;

    if (g_mode == 'n') {
        /* the pins still run, because a rung-n run that shows them clean and a
         * hook run that dies is proof about the hook, not about the client's
         * facts */
        LogInstallLine("no hook installed (rung n)");
        return 0;
    }

    /* the sites are checked first and the page is asked for once after that:
     * asking for the page inside the hook path left two landing pages per
     * launch, the watcher hook pointing at the older one and the reconcile
     * hook at the newer, and a log that named two pages for one run. One page
     * is what a report needs to be readable against. */
    if ((g_want_watcher
         && !CheckSite(ADDR_WATCHER_SITE - 7u, ADDR_WATCHER_SITE, k_watcher_call, 'w'))
        || (g_want_reconcile
            && !CheckSite(ADDR_RECONCILE_SITE - 7u, ADDR_RECONCILE_SITE, k_reconcile_call, 'c')))
        return 1;

    if (!BuildStub()) {
        LogMsg(STAMP " the landing page could not be built: refusing to run half-patched");
        return 1;
    }

    if (g_want_watcher) {
        if (!PatchHook(ADDR_WATCHER_SITE - 7u, ADDR_WATCHER_SITE, k_watcher_call, 'w')) {
            LogMsg(STAMP " the watcher's hook did not install: refusing to run half-patched");
            return 1;
        }
    }
    if (g_want_reconcile) {
        if (!PatchHook(ADDR_RECONCILE_SITE - 7u, ADDR_RECONCILE_SITE, k_reconcile_call, 'c')) {
            LogMsg(STAMP " the reconcile's hook did not install: refusing to run half-patched");
            return 1;
        }
    }
    g_ready = 1;
    InstallHandler();
    LogInstallLine(g_mode == 's' ? "rung s: the flag stays stock"
                                 : "rung a: the client's own animation path now runs for these sites");
    if (g_verbose)
        LogTally();
    return 0;
}

/* ------------------------------------------------------------------ dll */

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpReserved)
{
    (void)lpReserved;
    if (reason == DLL_PROCESS_ATTACH) {
        char *slash;
        unsigned n, last;

        DisableThreadLibraryCalls(hModule);
        g_self = hModule;
        /* LogMsg's zero: GetTickCount here is the moment this DLL was loaded,
         * and every line is stamped relative to it, in ms. GetTickCount itself
         * counts ms since the SYSTEM booted, so its raw value is the same clock
         * for every client start on one boot and cannot separate runs -- which
         * is why the value is stored and subtracted rather than printed. */
        g_t0 = GetTickCount();
        /* Our own directory, from our own handle: GetModuleFileNameA on the
         * HMODULE DllMain was handed gives the full path of this DLL, and
         * cutting at the last backslash leaves the directory it sits in. No
         * assumption that the DLL lives beside Wow.exe: dlls.txt may name an
         * absolute path anywhere. */
        if (!GetModuleFileNameA(hModule, g_dir, MAX_PATH))
            g_dir[0] = 0;
        else {
            n = (unsigned)strlen(g_dir);
            slash = NULL;
            for (last = 0; last < n; ++last)
                if (g_dir[last] == '\\' || g_dir[last] == '/')
                    slash = g_dir + last;
            if (slash)
                slash[0] = 0;
            else
                g_dir[0] = 0;
        }
        snprintf(g_modePath, sizeof g_modePath, "%s\\sheathe-mod.mode", g_dir);
        snprintf(g_logPath, sizeof g_logPath, "%s\\sheathe-mod.log.txt", g_dir);
        /* Install nothing here: the loader lock. VanillaFixes injects VfPatcher
         * dll before any dlls.txt DLL and calls our `Load` on the main thread
         * later, so all of the install lives in Load. A loader that never calls
         * `Load` leaves no lines at all, which is what a run with no log means. */
    }
    /* DLL_PROCESS_DETACH: the landing page is left allocated. The client has no
     * unload path that re-injects mid-session, and leaking at process exit is
     * honest and cheap. */
    return TRUE;
}
