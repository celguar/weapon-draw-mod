/* weapondraw.dll -- the sheathe animation and sound for OTHER players.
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
 * THE QUIVER HOOK.
 *
 * A third hook, and the only one that is not a call of the setter: the quiver
 * or ammo pouch the stock client takes off a player when the weapons go back.
 * The quiver is character body slot 11 -- a record at [comp+0x4d4] on the
 * character component, the model attached at attachment 0x1a -- and the one
 * function that removes it is UnequipCharacterSlot at 0x478960: `this` in ecx,
 * the body slot on the stack, and the slot-11 arm detaches attachment 0x1a and
 * clears the record. It is called with 11 from exactly four sites, all of them
 * sheathe or ranged-weapon changes -- RefreshRangedWeaponModel leaving the
 * ranged state (0x611f17), ApplySheatheChange going 2 to 0 (0x611813),
 * AnimateSheatheChange (0x611ba6) and CGPlayer_C's OnVisibleItemChanged when
 * the quiver item itself changes (0x5def7f) -- while the other thirty-five
 * callers pass slots 0 to 10.
 *
 * So the hook stands at the function's entry rather than at a call site: the
 * five bytes of the prologue become an E9 to a landing of its own shape, which
 * stores the body slot and the component in two globals, calls one C detour,
 * and then either replays the seven prologue bytes it copied and jumps back
 * into the function at 0x478967 -- the stock unequip -- or answers `ret 4`
 * without touching the record or the attachment, and the quiver stays on. The
 * set path is what makes the skip safe in every scenario: EquipBodySlot
 * detaches attachment 0x1a before AttachQuiverModel, so the old quiver is
 * replaced cleanly at the next equip, and an unequip of a slot with no record
 * is already a no-op the stock function answers with its own cleanup and ret.
 *
 * The detour keeps the quiver only when the sheatheQuiver CVar says 1, which
 * is the addon's checkbox, and never at rung s: like the setter sites' flags,
 * the control is read at the change it decides, so the checkbox takes effect
 * at the next sheathe change, and the stats line's quiver= figure is the count
 * of unequips the mod has kept.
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
 * WHAT THE LOG SAYS (weapondraw-mod.log.txt, next to the .dll).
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
 *   weapondraw-mod.mode next to this file. The first letter decides what runs:
 *     n        install nothing: the log, the pins and the refusal rules, and
 *              the hooks are left exactly as the client's own bytes
 *     s        install the landings but keep the stock `instant` for everything
 *              (the store, the landing and the run-back alone, no behavior change)
 *     a        install the hooks and animate: the rung this mod is about
 *     f        same as a; the shipping default when the mode file is absent
 *   After the rung, w, c, t and o say WHICH site installs -- w is the watcher of
 *   the server's sheathe byte, c is the animation reconcile's fallback (the
 *   site that takes the server byte for a unit the client has no player for),
 *   t is the animation reconcile's five forced-state sites, where the state
 *   comes from the requested animation's weapon flag and not from the server
 *   byte, and o is the five the client's play makes -- a melee attack start, an
 *   attacker-state message, a spell that needs a ranged weapon cast by the unit
 *   itself, another caster's spell start and a ranged cast's visual kit. With
 *   none of the four letters, all of them.
 *
 *   Why the direction and the site are two questions about one thing: the
 *   sheathe state has ONE setter and the client reaches it from more than one
 *   call site, and which site a change arrives at is the client's choice. So
 *   a direction is only a filter over the sites that were hooked. A stow --
 *   the weapons going back, the state 0 -- is what three of the t sites carry:
 *   flag 0x4 forces the away state, flag 0x10 does too outside the ranged
 *   state, and the row is chosen from the animation id a unit's key bone
 *   armed, so it is an npc's or a remote player's own animation that drives
 *   them. The other two t sites and the o sites carry the unsheathe direction:
 *   the reconcile forces melee for an attack target with a swing animation and
 *   for flag 0x20, and the client's play asks for it at an attack start, at the
 *   attacker-state message and at three places a ranged spell is cast. With
 *   only w and c hooked, that is why the sheathe direction animated and a
 *   remote unit that was told to attack still drew at once: the direction was
 *   never the reason, the site was, and `t` and `o` are the letters that open
 *   them. Which site gets hooked is a decision of the install, so all four
 *   site letters are of the mode file only: the in-game control can allow or
 *   refuse a direction at the sites that are hooked, and cannot hook one that
 *   was not.
 *
 *   Then, in any order, the units the flag is allowed to change:
 *     (nothing)  player units the client does not control: the shipping set
 *     p          every kind either site reaches: players, pets, creatures,
 *                totems, everything with a body model
 *     k          only the units whose player bit is clear: pets, creatures,
 *                totems, and the npcs the client has no player for
 *   p and k together mean every kind, the same as p alone.
 *
 *   Then WHEN the change is worth animating, which is the direction the
 *   weapons go in. The state the site hands the setter is what tells the two
 *   apart: both sites reach the one setter, and 0 is the sheathe direction,
 *   the weapons going back to the sheath, while 1 melee and 2 ranged are the
 *   unsheathe direction, them coming out into hand:
 *     (nothing)  both directions: the shipping set
 *     d          only the unsheathe direction, the state 1 or 2
 *     z          only the sheathe direction, the state 0
 *   d and z together mean both directions, the same as neither, and a change
 *   toward a direction the letters exclude keeps the stock at-once move. The
 *   direction is only a filter: which site a direction's change happens to
 *   come through is the client's, so a direction whose changes all arrive at
 *   a call site this mod does not hook animates in neither mode, and that is
 *   what a run reading "unsheathe animates and sheathe does not" is proof of.
 *
 *   `h` is a condition on the unit rather than on the change: with it, a unit
 *   whose UNIT_FIELD_HEALTH is at or below 0 keeps the stock change. That is
 *   the same word the manual toggle tests at 0x5eb502 before it lets a toggle
 *   through, [[unit+0x110]+0x40], and a dead unit is what the client answers
 *   for an npc whose sheathe state moves while it plays its death animation:
 *   without h the corpse gets a sheathe animation over the dying one.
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
 *   The same grammar is also read from the client's own CVar at runtime, so an
 *   addon can change the units and turn the animation off in game; see the
 *   header of the in-game control channel further down for how the two are
 *   kept from disagreeing.
 *
 *   So `a` animates every site for player units, `aw` only the watcher, `akv`
 *   only the creatures with per-change lines, `ac#1,8,11x40` the reconcile's
 *   fallback for warriors, mages and druids, forty units at most, `atv` only
 *   the reconcile's forced-state sites with a line per change, `ao` only the
 *   ones the client's play makes, `ad` only the direction that takes the
 *   weapons out of a sheath and `azh` only the direction that puts them back,
 *   on units that are still alive. A site letter and a direction that do not
 *   meet -- `aoz`, the sheathe direction with only the play's draw sites hooked
 *   -- is not a contradiction, it is a run that animates nothing, and the
 *   tally's direction refusals are what says the filter is what stopped it
 *   rather than the site.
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

#define STAMP "[weapondraw] "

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

/* Every setter call that bakes the state as a third `push imm8` rather than
 * pushing a register, in the two places the client makes them. The animation
 * reconcile forces the state from the weapon flags of the AnimationData row of
 * the animation the key bone armed -- benilla-re's sheathing.md says "flag 0x4
 * forces (0, 1, 1) (`0x5fdfb9`)", "any other animation with flag 0x10 stows
 * (`0x5fe073`)", "flag 0x10 stows (`0x5fe118`)", "an attack target with a swing
 * animation (`0x5fe0f9`)" and "flag 0x20 or an attack target (`0x5fe13b`) draw
 * melee" -- and the client's play makes the rest: a melee attack start
 * (`0x5ecd80`) and the attacker-state message (`0x62583a`) pass (1, 1, 1), a
 * ranged spell passes (2, 1, 1) at the local cast (`0x6e5930`), at the spell
 * start of another caster (`0x6e78f3`) and at the cast visual kit (`0x60f34c`).
 *
 * The state is what splits the two directions of the change, so the sheathe
 * direction and the unsheathe direction are the two halves of ONE table rather
 * than two machineries: 0 away is the weapons going back into the sheath, 1 melee
 * and 2 ranged is them coming out into hand. Only the three state-0 calls were
 * hooked at first, which is why the sheathe direction animated for other players
 * while a remote unit that was told to attack still drew at once -- the draws
 * were made at calls that had no hook at all, and a direction letter cannot make
 * an unhooked site animate.
 *
 * The sites of this shape that are left OUT, and why: 0x5fdfd9 is the mount model,
 * whose forced stow runs every time a mount is up; 0x5fe005 is the ranged state
 * asking for state 2 again, which the setter refuses as the current state; 0x5ef630
 * (an emote) pushes the state as a register, so it carries the 7-byte window of the
 * two register-form sites rather than this 8-byte one; 0x60d367 (channelling at a
 * game object of type 17) has its `mov ecx,esi` before a conditional jump instead of
 * one byte before its call, so a hook there would resume at the call itself and not
 * at a mov; and 0x6127fb is the stand-state stow, which answers sitting down rather
 * than a weapon a player would want out. */
#define ADDR_RECONCILE_STOW_FLAG4  (ADDR_RECONCILE + 0x39u)   /* 0x5fdfb9 */
#define ADDR_RECONCILE_STOW_10     (ADDR_RECONCILE + 0xf3u)   /* 0x5fe073 */
#define ADDR_RECONCILE_STOW_10_R   (ADDR_RECONCILE + 0x198u)  /* 0x5fe118 */
#define ADDR_RECONCILE_DRAW_TARGET (ADDR_RECONCILE + 0x179u) /* 0x5fe0f9 */
#define ADDR_RECONCILE_DRAW_FLAG20 (ADDR_RECONCILE + 0x1bbu) /* 0x5fe13b */
#define ADDR_PLAY_MELEE_ATTACK     0x5ecd80u
#define ADDR_PLAY_ATTACKER_STATE   0x62583au
#define ADDR_PLAY_SPELL_LOCAL      0x6e5930u
#define ADDR_PLAY_SPELL_OTHER      0x6e78f3u
#define ADDR_PLAY_CAST_KIT         0x60f34cu

/* The pins, one per shape rather than one per site: these sites differ only in
 * the immediate of the third push, and two of them move edi into ecx instead of
 * esi -- the two spell sites reached from another caster's message keep their
 * caster in edi, while the one the caster itself reaches keeps it in esi, which
 * is the whole difference between the last two shapes. The window is eight
 * bytes, from the site's first push to the `mov ecx,<this>` two bytes before the
 * call. */
static const unsigned char k_stow_call[] = {
    0x6A, 0x01,             /* push 1     (send)    */
    0x6A, 0x01,             /* push 1     (instant) */
    0x6A, 0x00,             /* push 0     (state: away, the sheathe direction) */
    0x8B, 0xCE              /* mov ecx, esi (this)  */
};
static const unsigned char k_draw_melee_call[] = {
    0x6A, 0x01,             /* push 1     (send)    */
    0x6A, 0x01,             /* push 1     (instant) */
    0x6A, 0x01,             /* push 1     (state: melee, the unsheathe direction) */
    0x8B, 0xCE              /* mov ecx, esi (this)  */
};
static const unsigned char k_draw_ranged_call[] = {
    0x6A, 0x01,             /* push 1     (send)    */
    0x6A, 0x01,             /* push 1     (instant) */
    0x6A, 0x02,             /* push 2     (state: ranged) */
    0x8B, 0xCE              /* mov ecx, esi (this)  */
};
static const unsigned char k_draw_ranged_edi_call[] = {
    0x6A, 0x01,             /* push 1     (send)    */
    0x6A, 0x01,             /* push 1     (instant) */
    0x6A, 0x02,             /* push 2     (state: ranged) */
    0x8B, 0xCF              /* mov ecx, edi (this)  */
};

#define FORCED_SITES 10u
/* Which group a site belongs to, as the mode file's site letters: 't' is the
 * reconcile's own forced sites, which the requested animation's weapon flags
 * drive, and 'o' is the setter calls the client's play makes -- an attack, an
 * attacker-state message, a spell cast. Two letters rather than one per site
 * because what a player can ask for is which of the two machineries gets the
 * animation, and the direction letters already answer which way the weapons go. */
static const char g_forced_group[FORCED_SITES] = {
    't', 't', 't', 't', 't', 'o', 'o', 'o', 'o', 'o'
};
static const DWORD g_forced_call[FORCED_SITES] = {
    ADDR_RECONCILE_STOW_FLAG4,
    ADDR_RECONCILE_STOW_10,
    ADDR_RECONCILE_STOW_10_R,
    ADDR_RECONCILE_DRAW_TARGET,
    ADDR_RECONCILE_DRAW_FLAG20,
    ADDR_PLAY_MELEE_ATTACK,
    ADDR_PLAY_ATTACKER_STATE,
    ADDR_PLAY_SPELL_LOCAL,
    ADDR_PLAY_SPELL_OTHER,
    ADDR_PLAY_CAST_KIT
};
/* The state each site bakes, read off its own third push rather than assumed, and
 * checked against the pin it is paired with in BuildStub: the direction gate reads
 * exactly this, so a wrong byte here is a gate that filters the wrong way. */
static const unsigned char g_forced_state[FORCED_SITES] = {
    0u, 0u, 0u, 1u, 1u, 1u, 1u, 2u, 2u, 2u
};
/* Which of the four pinned windows a site carries, in the order of the arrays
 * above: 0 the stow pushes, 1 the melee draw, 2 the ranged draw, 3 the ranged
 * draw whose `this` is edi. */
static const unsigned char g_forced_pin[FORCED_SITES] = {
    0u, 0u, 0u, 1u, 1u, 1u, 1u, 2u, 3u, 3u
};
/* The register the site moves into ecx two bytes before its call, as the modrm of
 * the landing's `mov dword [g_arg_unit], <reg>`: the store's reg field is esi 6 in
 * 0x35 and edi 7 in 0x3d, and the two spell sites whose caster is held in edi are
 * the ones that move it. A landing that stored the wrong register would hand the
 * gates one unit and the resumed call another. */
static const unsigned char g_forced_this[FORCED_SITES] = {
    0x35u, 0x35u, 0x35u, 0x35u, 0x35u, 0x35u, 0x35u, 0x35u, 0x3Du, 0x3Du
};
/* The two modrm fields that name a register, because the two instructions that
 * carry one keep it in different ones. The site's `mov ecx,<reg>` is
 * `8B <modrm>` and keeps its register in the rm field -- 0xCE is `mov ecx,esi`,
 * 0xCF `mov ecx,edi` -- while the landing's `mov dword [disp32],<reg>` is
 * `89 <modrm>` and keeps it in the reg field -- 0x35 stores esi, 0x3d edi. The
 * same unit is therefore 6 in the pin's rm field and 6 shifted out of the
 * store's reg field, and a check that compared the two modrm bytes directly
 * would refuse a table that is right, which is what the first run of this image
 * did: it read `0xCE` against `0x35` and called the correct row wrong. */
#define MODRM_REG(m) (((unsigned char)(m) >> 3) & 0x07u)
#define MODRM_RM(m)  ((unsigned char)(m) & 0x07u)
/* The name the log prints for each site: what forces it, in the words the document
 * uses, so a per-change line can be matched to the animation or the play that made
 * the change. */
static const char *const g_forced_name[FORCED_SITES] = {
    "the reconcile's stow forced by the animation's flag 0x4",
    "the reconcile's stow forced by flag 0x10 outside the ranged state",
    "the reconcile's stow forced by flag 0x10 in the other states",
    "the reconcile's melee draw forced by an attack target with a swing animation",
    "the reconcile's melee draw forced by flag 0x20 or an attack target",
    "a melee attack start",
    "the attacker-state message of a unit that is not in melee state yet",
    "a spell that needs a ranged weapon, cast by the unit itself",
    "the spell start of another caster",
    "a ranged cast visual kit at stage 0 or 4"
};
/* The same sites, short enough to sit inside a refusal's sentence. */
static const char *const g_forced_short[FORCED_SITES] = {
    "stow site forced by flag 0x4",
    "stow site forced by flag 0x10, first",
    "stow site forced by flag 0x10, second",
    "draw site forced by an attack target",
    "draw site forced by flag 0x20",
    "attack-start draw site",
    "attacker-state draw site",
    "spell draw site, local",
    "spell draw site, other caster",
    "cast-kit draw site"
};
/* The name each site gets in a short line -- the install line prints it next to
 * the site's full name, and the stats line's hooks= and flags= fields are lists
 * of these. A group letter with the site's place in that group is enough here:
 * twelve single letters would be twelve names nothing maps, while t1..t5 and
 * o1..o5 say which of the two machineries the site belongs to, which is what
 * the mode file's site letters ask for, and the place is what the install line
 * and this file's table agree on. */
static const char *const g_forced_letter[FORCED_SITES] = {
    "t1", "t2", "t3", "t4", "t5", "o1", "o2", "o3", "o4", "o5"
};

/* Which pinned window a site carries, in one place so the pins, the site check and
 * the hook cannot disagree about it. */
#define FORCED_PIN_BYTES 8u
static const unsigned char *ForcedPin(unsigned k)
{
    switch (g_forced_pin[k]) {
    case 1u:  return k_draw_melee_call;
    case 2u:  return k_draw_ranged_call;
    case 3u:  return k_draw_ranged_edi_call;
    default:  return k_stow_call;
    }
}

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

/* The quiver's hide, and the function that makes it. UnequipCharacterSlot
 * removes a body-slot item from the character component: `this` in ecx is the
 * component, the body slot is the one stack argument, and the slot-11 arm --
 * pinned below at its own address -- detaches attachment 0x1a, the quiver
 * model, and clears the record at [comp+0x4d4]. The quiver is body slot 11 and
 * nothing else: its record is found by FindItemByClass rather than by an
 * equipment slot, and of the function's 39 callers the four that pass 11 as an
 * immediate are all sheathe or ranged-weapon changes (0x611f17, 0x611813,
 * 0x611ba6, 0x5def7f), which is why hooking the function's entry covers every
 * scenario the stock client hides the quiver in. The only caller that reaches
 * 11 another way is the loop at 0x5044b7 that clears slots 0 through 11 of a
 * DressUpModel's component, and the entry hook covers that one too. The hook's
 * five bytes are the first five of the seven-byte
 * prologue: the tail of `mov ebx, [ebp+8]` is left in the client as bytes the
 * jmp never reaches, and the landing replays all seven bytes itself and
 * resumes at the function's +7, the instruction after the prologue. */
#define ADDR_UNEQUIP_CHARACTER_SLOT 0x478960u
#define ADDR_UNEQUIP_RESUME  (ADDR_UNEQUIP_CHARACTER_SLOT + 7u)
/* The arm of the function that is the quiver's: `cmp ebx, 0xb`, then the
 * detach of attachment 0x1a and the first byte of the record's clear. It is
 * pinned too, because a prologue alone says the address holds a function of
 * this shape, and this says it is the one that unequips the quiver. */
#define ADDR_UNEQUIP_SLOT11  (ADDR_UNEQUIP_CHARACTER_SLOT + 0xb8u)
#define QUIVER_BODY_SLOT     11u
static const unsigned char k_quiver_prologue[] = {
    0x55, 0x8B, 0xEC,                   /* push ebp / mov ebp, esp */
    0x53,                               /* push ebx */
    0x8B, 0x5D, 0x08                    /* mov ebx, [ebp+8]: the body slot */
};
static const unsigned char k_quiver_slot11[] = {
    0x83, 0xFB, 0x0B,                   /* cmp ebx, 0xb: the quiver's slot */
    0x75, 0x1A,                         /* jne past the arm */
    0x8B, 0x4E, 0x38,                   /* mov ecx, [esi+0x38]: the model */
    0xBA, 0x1A, 0x00, 0x00, 0x00,       /* mov edx, 0x1a: attachment 26 */
    0xE8, 0x56, 0x19, 0x00, 0x00,       /* call 0x47a380: detach it */
    0x89                                /* the first byte of the record's clear */
};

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

/* The forced-state sites, as ONE table laid down FORCED_SITES times: every site of
 * this shape is in a function that moves `this` from a register two bytes before
 * its call and bakes the state as a third `push imm8`, so what differs between the
 * instances is which detour it calls, whose flag that detour writes, where its
 * ret goes back, which register `this` came in and which state the site baked --
 * and all five of those are slots, which is why one table is enough here where the
 * two register-form sites need two.
 *
 * Shape, and why it is 43 bytes where the register-form landings are 38: the
 * state is not in a register, so writing it is the 10-byte mov m32,imm32 rather
 * than the 6-byte mov m32,r32, and pushing it again is the 2-byte push imm8
 * rather than the 1-byte push reg. The stack rule is the one above, unchanged:
 * the three pushes the hook covered have not happened, so the landing pushes
 * send, the flag and the state itself and then the resume.
 *
 * The hook of these sites is 5 bytes at the CALL minus 8, and the resume is the
 * call minus 2. The site's three pushes are three push imm8, 6 bytes, so a
 * 7-byte window from call minus 7 would start inside the first push, and an
 * E9 there is never fetched: the hook stands on the site's first push instead,
 * covering that push, the next one and the opcode of the third. The third
 * push's immediate byte, one byte before the resume, is a byte no instruction
 * start ever reaches, which is why the landing pushes the three arguments
 * again itself rather than letting the site's own pushes run.
 *
 *     60                 pushad
 *     9C                 pushfd
 *     89 <modrm> <disp32>
 *                        mov  dword [g_arg_unit],  esi      slot UNIT_REG is the
 *                        modrm, slot UNIT the address      <reg>, which the site
 *                                                          moves into ecx
 *     C7 05 <disp32> <imm32>
 *                        mov  dword [g_arg_state], 0        slot STATE, the imm is
 *                        a literal, slot STATE_IMM          the state the site baked
 *     B8 <imm32>         mov  eax, <DetourForced*>          slot DETOUR
 *     FF D0              call eax
 *     9D 61              popfd / popad
 *     6A 01              push 1     the site's own send
 *     FF 35 <disp32>     push dword [g_flag_forced[k]]      slot FLAG
 *     6A 00              push 0     the state the site baked
 *     68 <imm32>         push <resume> = the site's mov ecx,<reg>
 *     C3                 ret        -> that mov, then the client's own E8
 */
static const unsigned char k_landing_forced[] = {
    0x60,                                                          /* pushad */
    0x9C,                                                          /* pushfd */
    0x89, 0x35, 0x00, 0x00, 0x00, 0x00,   /* mov [g_arg_unit], <reg> slots UNIT_REG */
    0xC7, 0x05, 0x00, 0x00, 0x00, 0x00,   /* mov [g_arg_state], imm32 slot STATE  */
    0x00, 0x00, 0x00, 0x00,               /* that imm32: slot STATE_IMM, the state */
    0xB8, 0x00, 0x00, 0x00, 0x00,         /* mov eax, <detour>       slot DETOUR */
    0xFF, 0xD0,                            /* call eax                              */
    0x9D, 0x61,                            /* popfd / popad                         */
    0x6A, 0x01,                            /* push 1     (the site's send)          */
    0xFF, 0x35, 0x00, 0x00, 0x00, 0x00,   /* push [g_flag_forced[k]]   slot FLAG   */
    0x6A, 0x00,                            /* push 0     (the state)                */
    0x68, 0x00, 0x00, 0x00, 0x00,         /* push <resume>            slot RESUME */
    0xC3                                   /* ret                                   */
};
#define STUB_FORCED_BYTES 43u
#define STUB_F_SLOT_UNIT_REG 3u     /* the modrm of mov [disp32],<reg> */
#define STUB_F_SLOT_UNIT    4u
#define STUB_F_SLOT_STATE   10u
#define STUB_F_SLOT_STATE_IMM (STUB_F_SLOT_STATE + 4u) /* the mov's imm32 */
#define STUB_F_SLOT_DETOUR  19u
#define STUB_F_SLOT_FLAG    31u
#define STUB_F_SLOT_RESUME  38u
#define STUB_F_BYTE_SEND    28u    /* the immediate of the landing's own push 1 */
#define STUB_F_BYTE_STATE   36u   /* the immediate of the landing's own push <state> */

/* Where each landing sits in the page, so the log can name one page and a
 * landing's address is not a number spelled out in three places. The forced-state
 * sites are 64 apart and the predicate stub follows them, so the page is used up
 * in table order and STUB_PAGE_ACTIVE says where the last thing in it starts:
 * 779 of its 0x1000 bytes for the two register-form landings, ten forced-state
 * landings and the stub. */
#define STUB_PAGE_WATCHER   0u
#define STUB_PAGE_RECONCILE 64u
#define STUB_PAGE_FORCED    128u
#define STUB_PAGE_ACTIVE    (STUB_PAGE_FORCED + 64u * FORCED_SITES)
/* The quiver's landing follows the predicate stub: it is the last thing the
 * page holds, and the only one whose address the mode grammar does not name,
 * because every rung that installs anything installs it. */
#define STUB_PAGE_QUIVER    (STUB_PAGE_ACTIVE + STUB_ACTIVE_BYTES)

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

/* The quiver's landing, on its own page after the predicate stub: the only
 * landing that stands at a function entry instead of a call site, and the only
 * one that can answer the client with something other than the resumed call.
 * Its shape, and why the stack reads work out: the hook is the five bytes of
 * the function's first byte, so at the landing's first byte esp points at the
 * return address the caller's call pushed, and the one argument -- the body
 * slot -- sits four bytes above it. pushad and pushfd put esp 36 bytes below
 * that, so the argument is [esp+0x28] and `this`, the component, is still in
 * ecx: both go into globals of their own, then one zero-argument detour runs,
 * then the registers come back exactly as the function's first byte saw them.
 *
 *     60                 pushad
 *     9C                 pushfd
 *     8B 44 24 28        mov  eax, [esp+0x28]   the body slot
 *     89 05 <disp32>     mov  dword [g_quiver_slot], eax    slot BODY
 *     89 0D <disp32>     mov  dword [g_quiver_comp], ecx    slot COMP
 *     B8 <imm32>         mov  eax, <DetourQuiver>           slot DETOUR
 *     FF D0              call eax
 *     85 C0              test eax, eax           the answer, and tested here
 *                        because popad restores eax: a test after the pop
 *                        would read the caller's own register, which is what
 *                        the first build of this landing did, and the skip
 *                        went by the client's eax instead of the control
 *     75 0E              jne  +14 -> the skip's pop and ret below
 *     9D 61              popfd / popad           the stock run
 *     <7 bytes>          the prologue the hook covered, copied here at
 *                        install and checked against the client's own bytes
 *     E9 <disp32>        jmp  <resume> = the function's +7    slot RESUME:
 *                        the distance from the next instruction, not the
 *                        address -- the push/ret landings carry an address
 *                        in theirs, this one a displacement
 *     9D 61              popfd / popad           the skip
 *     C2 04 00           ret 4
 *
 * The answer decides the shape, and it is read where it is still the detour's
 * answer, between the call and the first pop. The detour answers 0 for the
 * stock unequip: the registers come back out of the window, the seven prologue
 * bytes are replayed from the landing's own copy, and the jmp goes back into
 * the function at 0x478967, which is exactly where the stock run would have
 * been after those seven bytes, with the stack as the stock prologue would
 * have left it. The detour answers 1 for the skip: the registers come back
 * out of the window and the landing answers `ret 4` without touching the
 * record or the attachment -- the same answer the stock function gives a slot
 * with no record, and the same register state the popad restored -- so the
 * quiver stays on. The two arguments are the only thing the function's own
 * first seven bytes would have read, and the skip path does not need them:
 * ret 4 pops the return address and the argument the way the stock `ret 4`
 * does. Each path carries its own popfd/popad, so the two answers never mix
 * the window's two halves. */
static const unsigned char k_landing_quiver[] = {
    0x60,                                           /* pushad */
    0x9C,                                           /* pushfd */
    0x8B, 0x44, 0x24, 0x28,                         /* mov eax, [esp+0x28] */
    0x89, 0x05, 0x00, 0x00, 0x00, 0x00,             /* mov [g_quiver_slot], eax */
    0x89, 0x0D, 0x00, 0x00, 0x00, 0x00,             /* mov [g_quiver_comp], ecx */
    0xB8, 0x00, 0x00, 0x00, 0x00,                   /* mov eax, <detour>       */
    0xFF, 0xD0,                                     /* call eax                */
    0x85, 0xC0,                                     /* test eax, eax: the answer,
                                                     * before any pop (popad
                                                     * restores eax)            */
    0x75, 0x0E,                                     /* jne +14: the skip below */
    0x9D,                                           /* popfd  (the stock run)  */
    0x61,                                           /* popad  (the stock run)  */
    0x55, 0x8B, 0xEC, 0x53, 0x8B, 0x5D, 0x08,       /* the copied prologue     */
    0xE9, 0x00, 0x00, 0x00, 0x00,                   /* jmp <resume>            */
    0x9D,                                           /* popfd  (the skip)       */
    0x61,                                           /* popad  (the skip)       */
    0xC2, 0x04, 0x00                                /* ret 4                   */
};
#define STUB_Q_BYTES         48u
#define STUB_Q_SLOT_BODY     8u    /* the first mov's disp32: &g_quiver_slot   */
#define STUB_Q_SLOT_COMP     14u   /* the second mov's disp32: &g_quiver_comp  */
#define STUB_Q_SLOT_DETOUR   19u   /* the mov eax's imm32: DetourQuiver        */
#define STUB_Q_SLOT_TEST     25u   /* 85 C0: test eax, eax, the detour's answer */
#define STUB_Q_SLOT_JNE      27u   /* 75 d8: the branch to the skip's pop/ret  */
#define STUB_Q_SLOT_PROLOGUE 31u   /* the seven bytes the hook covered         */
#define STUB_Q_SLOT_RESUME   39u   /* the jmp's disp32: the distance from the
                                      instruction after the jmp to
                                      ADDR_UNEQUIP_RESUME                       */

/* ------------------------------------------------------- runtime state ***/

/* Which directions of the change the flag is allowed to change, as bits. The
 * direction is the state the site hands the setter: 0 away is the weapons going
 * back to the sheath, and 1 melee or 2 ranged is them coming out into hand, so
 * one bit per direction and both by default is what 'd', 'z' or neither spell
 * into g_when_mask. */
#define WHEN_STOW  1u
#define WHEN_DRAW  2u

static HMODULE g_self;
static DWORD g_t0;                /* GetTickCount at load: the log's zero */
static char g_dir[MAX_PATH];      /* the directory this .dll sits in      */
static char g_modePath[MAX_PATH]; /* <dir>\weapondraw-mod.mode            */
static char g_logPath[MAX_PATH];  /* <dir>\weapondraw-mod.log.txt         */
static char g_mode;               /* the mode file's first letter         */
static int g_verbose;             /* 'v' in the mode file                 */
static int g_all_units;           /* 'p': the player test is off          */
static int g_creature_only;       /* 'k': only units whose player bit is clear  */
static DWORD g_class_mask;        /* '#ids': bit (class id) set, 0 means no list */
static DWORD g_unit_limit;        /* 'x<n>': most distinct units, 0 means no cap */
static DWORD g_when_mask = WHEN_DRAW | WHEN_STOW; /* 'd' and 'z': which directions
                                                   * the flag may change        */
static int g_need_alive;          /* 'h': a unit at or below 0 health is skipped */
static int g_want_watcher;        /* which sites this mode asked for       */
static int g_want_reconcile;
static int g_want_forced[FORCED_SITES]; /* one per forced-state site, set from its
                                          * group letter: 't' the reconcile's, 'o'
                                          * the play's */
static int g_controls = 1;        /* 'q' in the mode file sets this to 0 */
static int g_controls_refused;    /* the "no controls" line is logged once */
static int g_anim_allowed = 1;    /* the rung and the in-game control agree */
static int g_ready;               /* the landings are live: set after install */
static unsigned char *g_page;     /* the executable page holding the landings */
static unsigned char *g_stub_watcher;   /* this run's landing for each site  */
static unsigned char *g_stub_reconcile;
static unsigned char *g_stub_forced[FORCED_SITES]; /* one copy each of the forced-state landing */
static unsigned char *g_stub_active;    /* the predicate stub in the page */
static unsigned char *g_stub_quiver;    /* the quiver's landing in the page */

/* What the resumed call gets, one per site so the two cannot race each other
 * through one shared dword: the landing reads its own with `push [flag]` after
 * its detour returned. Volatile because the store is made by the landing's own
 * machine code, which the compiler cannot see. */
static volatile DWORD g_flag_watcher = 1u;
static volatile DWORD g_flag_reconcile = 1u;

/* One flag for each forced-state site too, for the same reason: a decision made
 * for one site is only ever handed to that site, so an animated change at 0x5fe073
 * cannot be what the hook at 0x5fdfb9 then reads. The array is in the site table's
 * order, which is the order the log and the stats line walk too. */
static volatile DWORD g_flag_forced[FORCED_SITES] = {
    1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u
};

/* Any forced-state site at all, which is what says whether a page is needed: the
 * two letters of the mode grammar each ask for a run of the table rather than one
 * site, so the question is about the whole table. */
static int AnyForcedWanted(void)
{
    unsigned k;

    for (k = 0u; k < FORCED_SITES; k++) {
        if (g_want_forced[k])
            return 1;
    }
    return 0;
}

/* Whether one of the two groups the grammar's site letters stand for has a
 * hooked site, which is what the mode line and the install line print: the
 * letter names a machinery, so the line says whether that machinery has a hook
 * rather than naming ten sites. */
static int GroupWanted(char group)
{
    unsigned k;

    for (k = 0u; k < FORCED_SITES; k++) {
        if (g_want_forced[k] && g_forced_group[k] == group)
            return 1;
    }
    return 0;
}

/* The detours, in prototype form: BuildStub takes their addresses while it lays
 * the landing tables down, and they are defined below it, so the compiler needs
 * to know them first. Both take nothing, which is the whole point of the design
 * above. One per forced-state site because a detour is the only thing that pairs
 * a landing with the site it answers for: it names that site and writes that
 * site's flag. */
static void DetourWatcher(void);
static void DetourReconcile(void);
/* The one detour that answers with a value: 1 skips the unequip the landing
 * stands on, 0 runs it. The landing reads the answer out of eax after the
 * popad window and branches on it, which is the only reason it is not a
 * void like the others -- there is no flag to write, because the quiver's
 * landing has nothing to resume into when the answer is yes. */
static int DetourQuiver(void);
static void DetourForced0(void);
static void DetourForced1(void);
static void DetourForced2(void);
static void DetourForced3(void);
static void DetourForced4(void);
static void DetourForced5(void);
static void DetourForced6(void);
static void DetourForced7(void);
static void DetourForced8(void);
static void DetourForced9(void);

/* The detour each forced-state site's landing calls, in the site table's order.
 * The landing's DETOUR and FLAG slots are filled from the same index, which is
 * what pairs a landing with the flag its detour writes: a landing that called
 * another site's detour would hand this site a decision made for a different
 * unit's gates. */
static void (*const k_detour_forced[FORCED_SITES])(void) = {
    DetourForced0, DetourForced1, DetourForced2, DetourForced3, DetourForced4,
    DetourForced5, DetourForced6, DetourForced7, DetourForced8, DetourForced9
};

/* What the landings were last handed. volatile because the store is made by
 * the landing's own machine code, and because any thread that updates a unit
 * runs a landing. The exception instrument reads these, so a launch that dies
 * inside the animation path names the unit whose change was in flight without
 * needing the log's tail. */
static volatile DWORD g_arg_unit;  /* the landing stores these two, then calls */
static volatile DWORD g_arg_state;
/* What the quiver's landing was last handed, for the same reason: the landing
 * stores the body slot and the component before it calls DetourQuiver, and
 * the detour reads them back -- the slot to test against QUIVER_BODY_SLOT and
 * the component to name in a report. volatile because the stores are made by
 * the landing's own machine code. */
static volatile DWORD g_quiver_slot;
static volatile DWORD g_quiver_comp;
/* Whether the quiver is kept, and how many unequips the mod has kept while it
 * was. g_quiver_keep is written by PollControls and read by DetourQuiver, both
 * on the client's main thread, so no lock; it stays 0 until the sheatheQuiver
 * control says 1, and the stats line's quiver= figure is g_quiver_kept. */
static int g_quiver_keep;
static DWORD g_quiver_kept;
/* Whether the sheatheQuiver control has already failed to be read and said so:
 * a run where the checkbox seems to do nothing needs this in its log to tell a
 * broken read from a control that never moved, and once per launch is enough
 * to say it -- a line per poll is a log no one can read. */
static unsigned char g_quiver_read_failed;
static volatile DWORD g_seen_unit;
static volatile DWORD g_seen_state;
/* The site's setter call, not a letter: twelve sites can be hooked now, and the
 * install line and every hook line print the addresses, so an address names one
 * install line and every hook line print the addresses, so an address names one
 * site to a crash report where a letter would need a legend of its own. */
static volatile DWORD g_seen_site_at;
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
static DWORD g_refused_dir;       /* 'd'/'z': the change was the other way */
static DWORD g_refused_alive;     /* 'h': the unit was at or below 0 health */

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

/* A line's list of sites, as their letters: 'w' the watcher and 'c' the
 * reconcile's fallback keep a single letter, and a forced-state site is named
 * by g_forced_letter. The list is only ever of the sites this run was asked to
 * hook, so a hooks= field reads as what the mode file's letters settled on and
 * a flags= field reads as which of those sites are currently handed the
 * animation rather than the stock at-once change -- a site that has not been
 * visited since the install is still at the stock 1 and is not in that list.
 * Nothing to list writes one '-', which is what keeps a stats field from
 * reading as an empty one. */
static void SiteLetters(char *out, unsigned n, int only_animated)
{
    unsigned k;
    size_t used = 0u;

    if (n == 0u)
        return;
    out[0] = '\0';
    if (g_want_watcher && (!only_animated || (DWORD)g_flag_watcher == 0u)) {
        if (used + 1u < n)
            out[used++] = 'w';
    }
    if (g_want_reconcile && (!only_animated || (DWORD)g_flag_reconcile == 0u)) {
        if (used + 1u < n)
            out[used++] = 'c';
    }
    for (k = 0u; k < FORCED_SITES; k++) {
        if (!g_want_forced[k])
            continue;
        if (only_animated && (DWORD)g_flag_forced[k] != 0u)
            continue;
        if (used + 2u >= n)
            break;
        out[used++] = g_forced_letter[k][0];
        out[used++] = g_forced_letter[k][1];
    }
    out[used] = '\0';
    if (used == 0u && n > 1u) {
        out[0] = '-';
        out[1] = '\0';
    }
}

static void LogTally(void)
{
    char msg[512];
    char letters[32];

    if (!g_verbose)
        return;
    /* Nothing has reached a landing yet, so there is no last visit to name: the
     * %c of a site letter that was never set writes a NUL byte and cuts the
     * line short, which is what a log line reading "the last was the " alone
     * used to mean. */
    if (!g_visits) {
        snprintf(msg, sizeof msg,
                 "the landings ran 0 times: nothing has reached one since this"
                 " install, so the sites are hooked but no sheathe change has"
                 " been seen yet");
        LogMsg(msg);
        return;
    }
    SiteLetters(letters, sizeof letters, 1);
    snprintf(msg, sizeof msg,
             "the landings ran %u times: the last was the site at %#x, unit %#x,"
             " state %u, and the sites whose resumed calls were last handed the"
             " animation instead of the stock at-once change are %s."
             " of the visits that reached a unit, %u were refused by the kind"
             " gate, %u by the class list, %u by the cap, %u because the change"
             " was the other direction and %u because the unit was at or below"
             " 0 health, and %u different units were given the animation",
             (unsigned)g_visits, (unsigned)g_seen_site_at, g_seen_unit, g_seen_state,
             letters,
             (unsigned)g_refused_kind, (unsigned)g_refused_class,
             (unsigned)g_refused_limit, (unsigned)g_refused_dir,
             (unsigned)g_refused_alive, (unsigned)g_animated_n);
    LogMsg(msg);
}

/* The mode line and the install line both name the selection the mode file
 * asked for, so the phrase builder is declared here and defined beside the
 * install line, after the addresses the install line prints. */
static void DescribeUnits(char *out, unsigned n);

/* Defined after Load, which is where the rung-n path needs it. */
static void WaitForControls(DWORD budget_ms);

/* --------------------------------------------------- the landing page ***/

/* One line per landing, with everything read out of the page rather than named
 * from the macros: a landing's own address is what matches a crash report's
 * instruction range against this mod, and the detour, flag and resume it holds
 * are what says the slots were filled where the table says they are. The slots
 * are arguments because the two landing shapes put them at different offsets. */
static void LogLanding(const char *what, const unsigned char *landing,
                       unsigned detour_slot, unsigned flag_slot,
                       unsigned resume_slot, unsigned n)
{
    DWORD detour = 0u;
    DWORD flag = 0u;
    DWORD resume = 0u;
    char msg[256];

    memcpy(&detour, (const void *)(landing + detour_slot), 4u);
    memcpy(&flag, (const void *)(landing + flag_slot), 4u);
    memcpy(&resume, (const void *)(landing + resume_slot), 4u);
    snprintf(msg, sizeof msg,
             "the %s landing is %u bytes at %#x, calls the detour at %#x, reads"
             " the flag at %#x and resumes at %#x",
             what, n, (unsigned)(size_t)landing, (unsigned)detour,
             (unsigned)flag, (unsigned)resume);
    LogMsg(msg);
}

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
    unsigned char want_f[FORCED_SITES][STUB_FORCED_BYTES];
    unsigned char want_q[STUB_Q_BYTES];
    const unsigned char *pin;
    DWORD detour_addr;
    DWORD value;
    DWORD resume_w;
    DWORD resume_c;
    DWORD resume_q;
    DWORD resume;
    long rel;
    unsigned k;
    char msg[512];

    if (!g_want_watcher && !g_want_reconcile && !AnyForcedWanted()) {
        LogMsg(STAMP " no site was asked for: nothing to install");
        return 0;
    }

    /* the tables and their slot maps must agree before any page is asked for
     * (verify_dll.py checks the same thing in the linked image, so a table
     * edited without its slots is caught twice, once here and once before the
     * .dll ships) */
    if (sizeof k_landing_watcher != STUB_LANDING_BYTES
        || sizeof k_landing_reconcile != STUB_LANDING_BYTES
        || sizeof k_landing_forced != STUB_FORCED_BYTES
        || sizeof k_landing_quiver != STUB_Q_BYTES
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
        || k_landing_reconcile[STUB_C_SLOT_STATE - 1u] != 0x05u
        || k_landing_forced[STUB_F_SLOT_DETOUR - 1u] != 0xB8u
        || k_landing_forced[STUB_F_SLOT_FLAG - 1u] != 0x35u
        || k_landing_forced[STUB_F_SLOT_RESUME - 1u] != 0x68u
        || k_landing_forced[STUB_F_SLOT_UNIT - 1u] != 0x35u
        || k_landing_forced[STUB_F_SLOT_UNIT_REG - 1u] != 0x89u
        || k_landing_forced[STUB_F_SLOT_STATE - 1u] != 0x05u
        || k_landing_forced[STUB_F_SLOT_STATE - 2u] != 0xC7u
        || k_landing_quiver[STUB_Q_SLOT_DETOUR - 1u] != 0xB8u
        || k_landing_quiver[STUB_Q_SLOT_RESUME - 1u] != 0xE9u
        || k_landing_quiver[STUB_Q_SLOT_BODY - 1u] != 0x05u
        || k_landing_quiver[STUB_Q_SLOT_COMP - 1u] != 0x0Du) {
        LogMsg(STAMP " a landing slot does not sit on a zeroed imm32 operand of its own"
                     " instruction: install would write an address into the middle of an"
                     " instruction");
        return 0;
    }
    /* the quiver's landing replays the prologue it covers, so the table has to
     * carry the client's own seven bytes in its slot; the detour's answer has
     * to be tested between the call and the first pop, because popad restores
     * eax and a test after the pop reads the caller's own register -- the bug
     * the first build of this landing shipped with; and the jne that skips the
     * unequip has to land on the skip's own popfd/popad/ret 4 at the table's
     * end: a prologue that is not the client's would resume the function at
     * bytes that are not the function's, and a jne that misses the skip would
     * fall into the prologue replay. */
    if (memcmp(k_landing_quiver + STUB_Q_SLOT_PROLOGUE, k_quiver_prologue,
               sizeof k_quiver_prologue) != 0
        || k_landing_quiver[STUB_Q_SLOT_TEST - 2u] != 0xFFu
        || k_landing_quiver[STUB_Q_SLOT_TEST - 1u] != 0xD0u
        || k_landing_quiver[STUB_Q_SLOT_TEST] != 0x85u
        || k_landing_quiver[STUB_Q_SLOT_TEST + 1u] != 0xC0u
        || k_landing_quiver[STUB_Q_SLOT_JNE] != 0x75u
        || k_landing_quiver[STUB_Q_SLOT_JNE + 1u]
             != (unsigned char)(STUB_Q_BYTES - 5u - STUB_Q_SLOT_JNE - 2u)
        || k_landing_quiver[STUB_Q_BYTES - 5u] != 0x9Du
        || k_landing_quiver[STUB_Q_BYTES - 4u] != 0x61u
        || k_landing_quiver[STUB_Q_BYTES - 3u] != 0xC2u
        || k_landing_quiver[STUB_Q_BYTES - 2u] != 0x04u
        || k_landing_quiver[STUB_Q_BYTES - 1u] != 0x00u) {
        LogMsg(STAMP " the quiver landing's prologue slot does not carry the"
                     " client's seven prologue bytes, its test does not sit on"
                     " the detour's answer before any pop, or its jne does not"
                     " land on the skip's pop/ret at the table's end: refusing"
                     " to patch");
        return 0;
    }

    /* the four pinned windows have to be the eight bytes the hook of these
     * sites covers, or a pin that grew would be compared over the wrong length
     * and the hook would sit off the instruction it was written for */
    if (sizeof k_stow_call != FORCED_PIN_BYTES
        || sizeof k_draw_melee_call != FORCED_PIN_BYTES
        || sizeof k_draw_ranged_call != FORCED_PIN_BYTES
        || sizeof k_draw_ranged_edi_call != FORCED_PIN_BYTES) {
        LogMsg(STAMP " a pinned window of the forced-state sites is not the 8 bytes the hook covers: refusing to patch");
        return 0;
    }

    /* every row of the forced-state table has to describe the pinned window it is
     * paired with, before any page is asked for, because the landing is one table
     * and the rows are what make its instances differ: the state the site baked, the
     * push that carries it, and the register the site moves into ecx two bytes
     * before its call, which is both the register the landing stores the unit from
     * and the two bytes the resume walks back into. A row that disagrees with its
     * pin is a table someone edited rather than a fact about the client, and the
     * resumed call would then get arguments the site never had -- or store the unit
     * a landing never saw. */
    for (k = 0u; k < FORCED_SITES; k++) {
        pin = ForcedPin(k);
        if (pin[4u] != 0x6Au
            || pin[6u] != 0x8Bu
            || MODRM_RM(pin[7u]) != MODRM_REG(g_forced_this[k])
            || (DWORD)pin[5u] != (DWORD)g_forced_state[k]
            || g_forced_state[k] > 2u) {
            snprintf(msg, sizeof msg,
                     "the forced-state site at %#x does not agree with the pinned"
                     " window it is paired with: its state, its third push or the"
                     " register it moves into ecx is not what its table row says,"
                     " refusing to patch",
                     (unsigned)g_forced_call[k]);
            LogMsg(msg);
            return 0;
        }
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
        memcpy(page + STUB_PAGE_WATCHER, want_w, sizeof k_landing_watcher);
        g_stub_watcher = page + STUB_PAGE_WATCHER;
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
        memcpy(page + STUB_PAGE_RECONCILE, want_c, sizeof k_landing_reconcile);
        g_stub_reconcile = page + STUB_PAGE_RECONCILE;
    }

    /* the forced-state sites: one table, one copy each 64 bytes apart, each filled
     * with its own detour, its own flag, its own resume, the register its site
     * moves into ecx and the state its third push baked. The detour and the flag
     * come from the same index, which is what pairs a landing with the flag its
     * detour writes: a landing that read another site's flag would hand the site a
     * decision made for a different unit's gates. The state and the register are
     * the two slots that make one table serve both directions and both functions
     * rather than one table per shape. */
    for (k = 0u; k < FORCED_SITES; k++) {
        if (!g_want_forced[k])
            continue;
        pin = ForcedPin(k);
        memcpy(want_f[k], k_landing_forced, sizeof k_landing_forced);
        want_f[k][STUB_F_SLOT_UNIT_REG] = g_forced_this[k];
        detour_addr = (DWORD)(size_t)k_detour_forced[k];
        memcpy(want_f[k] + STUB_F_SLOT_DETOUR, &detour_addr, 4u);
        value = (DWORD)(size_t)&g_flag_forced[k];
        memcpy(want_f[k] + STUB_F_SLOT_FLAG, &value, 4u);
        value = (DWORD)(size_t)&g_arg_unit;
        memcpy(want_f[k] + STUB_F_SLOT_UNIT, &value, 4u);
        value = (DWORD)(size_t)&g_arg_state;
        memcpy(want_f[k] + STUB_F_SLOT_STATE, &value, 4u);
        value = (DWORD)g_forced_state[k];
        memcpy(want_f[k] + STUB_F_SLOT_STATE_IMM, &value, 4u);
        /* the landing re-pushes the state its site baked, and the table carries
         * the stow's 0 in that slot because the three stow sites were the first
         * ones this table was written for: a draw site's copy has to take the
         * state out of its own pin, or the resumed call would push the away
         * state for a unit that was about to draw. The send is 1 in every pin
         * and the table bakes 1, but it is read from the pin for the same
         * reason the state is. */
        want_f[k][STUB_F_BYTE_SEND] = pin[1u];
        want_f[k][STUB_F_BYTE_STATE] = pin[5u];
        /* the resume of a forced-state site is its call minus 2, the mov that puts
         * `this` in ecx: the hook stood one byte before that pair's start, on the
         * site's first push, and left the third push's immediate as a byte the
         * resume walks past */
        value = (DWORD)(g_forced_call[k] - 2u);
        memcpy(want_f[k] + STUB_F_SLOT_RESUME, &value, 4u);
        /* the landing has to hand the site the send and the state its own pinned
         * pushes were read as, and the register its own mov used: read out of the
         * copy that is about to go into the page, not out of the table, whose
         * slots are still zeroes */
        if (want_f[k][STUB_F_BYTE_SEND] != pin[1u]
            || want_f[k][STUB_F_BYTE_STATE] != pin[5u]
            || MODRM_REG(want_f[k][STUB_F_SLOT_UNIT_REG]) != MODRM_RM(pin[7u])) {
            snprintf(msg, sizeof msg,
                     "the forced-state landing for the site at %#x does not re-push"
                     " the send and the state its own pinned pushes carried: the"
                     " resumed call would get arguments the site never had",
                     (unsigned)g_forced_call[k]);
            LogMsg(msg);
            return 0;
        }
        memcpy(page + STUB_PAGE_FORCED + 64u * k, want_f[k],
               sizeof k_landing_forced);
        g_stub_forced[k] = page + STUB_PAGE_FORCED + 64u * k;
    }

    /* the quiver's landing: laid down at every rung that builds anything,
     * because it is the one hook the mode grammar has no letter for. It is
     * assembled in a local copy like the others, its slots filled with this
     * process's addresses and the resume with the client's own, and the
     * prologue slot is not filled here at all: the table already carries the
     * client's seven bytes, and the check above is what proves they are the
     * client's. */
    memcpy(want_q, k_landing_quiver, sizeof k_landing_quiver);
    detour_addr = (DWORD)(size_t)DetourQuiver;
    memcpy(want_q + STUB_Q_SLOT_DETOUR, &detour_addr, 4u);
    value = (DWORD)(size_t)&g_quiver_slot;
    memcpy(want_q + STUB_Q_SLOT_BODY, &value, 4u);
    value = (DWORD)(size_t)&g_quiver_comp;
    memcpy(want_q + STUB_Q_SLOT_COMP, &value, 4u);
    /* the resume slot of this landing is the disp32 of an E9 jmp, not the
     * absolute address the push/ret landings carry in theirs: the jmp measures
     * from the instruction after it, so the slot holds the distance from just
     * past the jmp to the function's +7. The predicate stub below computes its
     * own jmp slot the same way. The first build stored the address here and
     * the stock run jumped into whatever sat 4.5 MB past the landing page. */
    rel = (long)((size_t)ADDR_UNEQUIP_RESUME
                 - ((size_t)(page + STUB_PAGE_QUIVER + STUB_Q_SLOT_RESUME) + 4u));
    memcpy(want_q + STUB_Q_SLOT_RESUME, &rel, 4u);
    memcpy(page + STUB_PAGE_QUIVER, want_q, sizeof k_landing_quiver);
    g_stub_quiver = page + STUB_PAGE_QUIVER;

    /* the predicate stub: its jmp slot is a displacement from where it sits, so
     * it is the only slot here that is not an absolute address */
    memcpy(page + STUB_PAGE_ACTIVE, k_stub_active, sizeof k_stub_active);
    value = (DWORD)(size_t)&g_arg_unit;
    memcpy(page + STUB_PAGE_ACTIVE + STUB_ACTIVE_SLOT_UNIT, &value, 4u);
    rel = (long)((size_t)ADDR_IS_ACTIVE_PLAYER_UNIT
                 - ((size_t)(page + STUB_PAGE_ACTIVE + STUB_ACTIVE_SLOT_JUMP) + 5u));
    memcpy(page + STUB_PAGE_ACTIVE + STUB_ACTIVE_SLOT_JUMP, &rel, 4u);
    g_stub_active = page + STUB_PAGE_ACTIVE;

    /* read the landings back out of the page they will be jumped into. Every
     * slot here is an address this process only knows now, so the page has to
     * prove it holds them: an unfilled detour is a call to 0 and an unfilled
     * resume is a ret to 0, both inside the client's own function, and either
     * one reaches the client only through a hook that is installed after this
     * point. The compare is against the local copies, which carry the same
     * slots filled: the const tables still hold zeroes in all of them. */
    if ((g_want_watcher
         && memcmp(page + STUB_PAGE_WATCHER, want_w,
                   sizeof k_landing_watcher) != 0)
        || (g_want_reconcile
            && memcmp(page + STUB_PAGE_RECONCILE, want_c,
                      sizeof k_landing_reconcile) != 0)
        || memcmp(page + STUB_PAGE_QUIVER, want_q,
                  sizeof k_landing_quiver) != 0) {
        LogMsg(STAMP " a landing in the page is not what was laid down: refusing to hook a page that does not hold its own landings");
        return 0;
    }
    for (k = 0u; k < FORCED_SITES; k++) {
        if (!g_want_forced[k])
            continue;
        if (memcmp(page + STUB_PAGE_FORCED + 64u * k, want_f[k],
                   sizeof k_landing_forced) != 0) {
            snprintf(msg, sizeof msg,
                     "the forced-state landing for the site at %#x is not what was"
                     " laid down: refusing to hook a page that does not hold its"
                     " own landing",
                     (unsigned)g_forced_call[k]);
            LogMsg(msg);
            return 0;
        }
    }
    /* the resumes, read out of the page rather than named from the macros: the
     * landing has to resume at the two bytes its hook left intact, and only the
     * page can say it does */
    resume_w = 0u;
    resume_c = 0u;
    resume_q = 0u;
    if (g_want_watcher)
        memcpy(&resume_w, (const void *)(g_stub_watcher + STUB_W_SLOT_RESUME), 4u);
    if (g_want_reconcile)
        memcpy(&resume_c, (const void *)(g_stub_reconcile + STUB_C_SLOT_RESUME), 4u);
    memcpy(&resume_q, (const void *)(g_stub_quiver + STUB_Q_SLOT_RESUME), 4u);
    if ((g_want_watcher && resume_w != (DWORD)(ADDR_WATCHER_SITE - 2u))
        || (g_want_reconcile && resume_c != (DWORD)(ADDR_RECONCILE_SITE - 2u))
        || resume_q != (DWORD)((size_t)ADDR_UNEQUIP_RESUME
                               - ((size_t)(g_stub_quiver + STUB_Q_SLOT_RESUME)
                                  + 4u))) {
        LogMsg(STAMP " a landing does not resume at the two bytes its hook left intact: refusing to hook it");
        return 0;
    }
    for (k = 0u; k < FORCED_SITES; k++) {
        if (!g_want_forced[k])
            continue;
        resume = 0u;
        memcpy(&resume, (const void *)(g_stub_forced[k] + STUB_F_SLOT_RESUME), 4u);
        if (resume != (DWORD)(g_forced_call[k] - 2u)) {
            snprintf(msg, sizeof msg,
                     "the forced-state landing for the site at %#x resumes at %#x,"
                     " not at the two bytes its hook left intact at %#x: refusing"
                     " to hook it",
                     (unsigned)g_forced_call[k], (unsigned)resume,
                     (unsigned)(g_forced_call[k] - 2u));
            LogMsg(msg);
            return 0;
        }
    }

    /* The page line is the install summary's companion and stays at every
     * level. The per-landing lines -- one per site, read back from the page --
     * are debug detail like the per-site and per-hook lines: a quiet run, the
     * default and what a run without a mode file gets, keeps the page line and
     * the install sentence, and the per-landing lines and the byte dumps come
     * only with 'v'. One line per landing, read back from the page: twelve
     * sites can be hooked now, and one sentence holding all of their addresses
     * is harder to read against a crash report than one line per landing. */
    snprintf(msg, sizeof msg,
             "the landings are in a page at %#x of %#x bytes: %u for the watcher,"
             " %u for the reconcile's fallback, %u each for the %u forced-state"
             " sites 64 apart, %u for the quiver's unequip, and the predicate"
             " stub at %#x tail-calls the client's IsActivePlayerUnit at %#x",
             (unsigned)(size_t)g_page, 0x1000u,
             (unsigned)sizeof k_landing_watcher,
             (unsigned)sizeof k_landing_reconcile,
             (unsigned)sizeof k_landing_forced, (unsigned)FORCED_SITES,
             (unsigned)sizeof k_landing_quiver,
             (unsigned)(size_t)g_stub_active,
             (unsigned)ADDR_IS_ACTIVE_PLAYER_UNIT);
    LogMsg(msg);
    if (g_verbose) {
        if (g_want_watcher)
            LogLanding("watcher", g_stub_watcher, STUB_W_SLOT_DETOUR,
                       STUB_W_SLOT_FLAG, STUB_W_SLOT_RESUME,
                       (unsigned)sizeof k_landing_watcher);
        if (g_want_reconcile)
            LogLanding("reconcile fallback", g_stub_reconcile, STUB_C_SLOT_DETOUR,
                       STUB_C_SLOT_FLAG, STUB_C_SLOT_RESUME,
                       (unsigned)sizeof k_landing_reconcile);
        for (k = 0u; k < FORCED_SITES; k++) {
            if (!g_want_forced[k])
                continue;
            LogLanding(g_forced_name[k], g_stub_forced[k], STUB_F_SLOT_DETOUR,
                       STUB_F_SLOT_FLAG, STUB_F_SLOT_RESUME,
                       (unsigned)sizeof k_landing_forced);
        }
        {
            /* the quiver landing has no flag to read: its answer is the detour's
             * own return value, so the line names the two globals it stores and
             * the two answers it can give instead of a flag slot. */
            DWORD q_detour = 0u;
            DWORD q_resume = 0u;
            memcpy(&q_detour, (const void *)(g_stub_quiver + STUB_Q_SLOT_DETOUR), 4u);
            memcpy(&q_resume, (const void *)(g_stub_quiver + STUB_Q_SLOT_RESUME), 4u);
            snprintf(msg, sizeof msg,
                     "the quiver landing is %u bytes at %#x, calls the detour at"
                     " %#x, stores the body slot and the component, replays the"
                     " seven prologue bytes and resumes at %#x or answers ret 4",
                     (unsigned)sizeof k_landing_quiver,
                     (unsigned)(size_t)g_stub_quiver, (unsigned)q_detour,
                     (unsigned)(g_stub_quiver + STUB_Q_SLOT_RESUME + 4u
                                + (int)q_resume));
            LogMsg(msg);
        }
        if (g_want_watcher)
            LogHex("the watcher landing's bytes", g_stub_watcher,
                   (unsigned)sizeof k_landing_watcher);
        if (g_want_reconcile)
            LogHex("the reconcile landing's bytes", g_stub_reconcile,
                   (unsigned)sizeof k_landing_reconcile);
        for (k = 0u; k < FORCED_SITES; k++) {
            if (!g_want_forced[k])
                continue;
            LogHex(g_forced_name[k], g_stub_forced[k],
                   (unsigned)sizeof k_landing_forced);
        }
        LogHex("the quiver landing's bytes", g_stub_quiver,
               (unsigned)sizeof k_landing_quiver);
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

 * `name` says which of the sites the hook would jump to, and is only used to
 * name the site in a refusal. The distance from the hook to the call is what
 * says which of the two pinned shapes the site is: 7 bytes where the state is
 * a register push, and 8 where it is a third push imm8, whose immediate byte
 * the hook leaves just before the resume. */
static int CheckSite(DWORD hook_at, DWORD site, const unsigned char *pin,
                     const char *name)
{
    unsigned char *at;
    unsigned lead;
    DWORD call_at;
    DWORD delta;
    DWORD target;
    char msg[256];

    at = (unsigned char *)(size_t)hook_at;
    lead = (unsigned)(site - hook_at);

    /* the pinned window and the call it ends in. The length is not a constant
     * here: the register-form sites are hooked at call minus 7 and the forced
     * stows at call minus 8, and deriving it from the two addresses the caller
     * passes is what keeps one check honest for both shapes -- a site whose
     * distance is neither is the mod's own arithmetic being wrong, and that is
     * refused before any byte is compared. */
    if (lead != 7u && lead != 8u) {
        snprintf(msg, sizeof msg,
                 "the site of the %s hook is %u bytes after the hook, not the 7"
                 " or 8 the two pinned shapes are: the mod's own arithmetic is"
                 " wrong, refusing to patch",
                 name, lead);
        LogMsg(msg);
        return 0;
    }
    if (memcmp((const void *)(size_t)hook_at, pin, lead) != 0) {
        snprintf(msg, sizeof msg,
                 "the %u bytes at %#x are not the pinned push send / push instant"
                 " / push state / mov ecx: refusing to patch this client",
                 lead, (unsigned)hook_at);
        LogMsg(msg);
        return 0;
    }
    call_at = (DWORD)(site);
    if (at[lead] != 0xE8u) {
        snprintf(msg, sizeof msg,
                 "the byte at the call %#x is %#x, not e8: the pinned window"
                 " does not end in a call, refusing to patch",
                 (unsigned)call_at, (unsigned)(size_t)at[lead]);
        LogMsg(msg);
        return 0;
    }
    memcpy(&delta, at + lead + 1u, 4u);
    /* DWORD arithmetic: a rel32 is a signed displacement, and adding it as an
     * unsigned wraps to exactly the same address the call lands on. */
    target = (DWORD)(call_at + 5u + delta);
    if (target != ADDR_SET_SHEATHE_STATE) {
        snprintf(msg, sizeof msg,
                 "the call at %#x resolves to %#x, not the setter at %#x: this"
                 " client's %s site is not the sheathe setter, refusing to patch",
                 (unsigned)call_at, (unsigned)target,
                 (unsigned)ADDR_SET_SHEATHE_STATE, name);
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
/* Which landing a site's hook jumps to, in one place so PatchHook and the
 * install cannot disagree about it: the answer is always the copy BuildStub
 * laid down in the page, looked up by the site's own address rather than by a
 * letter, now that twelve sites share these two functions. */
static unsigned char *LandingFor(DWORD site)
{
    unsigned k;

    if (site == ADDR_WATCHER_SITE)
        return g_stub_watcher;
    if (site == ADDR_RECONCILE_SITE)
        return g_stub_reconcile;
    for (k = 0u; k < FORCED_SITES; k++) {
        if (g_forced_call[k] == site)
            return g_stub_forced[k];
    }
    return 0;
}

static int PatchHook(DWORD hook_at, DWORD site, const unsigned char *pin,
                     const char *name)
{
    unsigned char *at;
    unsigned char *page_base;
    unsigned char *landing;
    unsigned char patched[8];
    DWORD old_protect;
    DWORD call_at;
    unsigned lead;
    long rel;
    int perms;
    char msg[256];

    at = (unsigned char *)(size_t)hook_at;
    call_at = (DWORD)(site);
    lead = (unsigned)(site - hook_at);

    /* the pin again, so a hook is never installed on bytes that were not
     * checked at the moment of the store */
    if (lead != 7u && lead != 8u) {
        snprintf(msg, sizeof msg,
                 "the site of the %s hook is %u bytes after the hook, not the 7"
                 " or 8 the two pinned shapes are: refusing to patch",
                 name, lead);
        LogMsg(msg);
        return 0;
    }
    if (memcmp((const void *)(size_t)hook_at, pin, lead) != 0) {
        snprintf(msg, sizeof msg,
                 "the %u bytes at %#x are not the pinned push send / push instant"
                 " / push state / mov ecx: refusing to patch this client",
                 lead, (unsigned)hook_at);
        LogMsg(msg);
        return 0;
    }

    /* which landing this hook reaches: the copy BuildStub laid down in the
     * executable page, which is the only copy with the addresses this process
     * sees in its slots and the only one the client can execute */
    landing = LandingFor(site);
    if (!landing) {
        snprintf(msg, sizeof msg,
                 "the landing for the site at %#x was not laid down, so this hook"
                 " has nothing to jump to: refusing to patch",
                 (unsigned)call_at);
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
    /* the per-hook proof line is debug detail like the per-site ones: a quiet
     * run keeps the install sentence, and a hook that did NOT install says so
     * and refuses the run either way, so nothing a quiet run hides can be a
     * failure that goes unnoticed */
    if (g_verbose) {
        snprintf(msg, sizeof msg, "hooked: jmp at %#x reaches the landing at %#x, which"
                 " resumes at %#x and lets the client's own call at %#x run",
                 (unsigned)hook_at, (unsigned)(size_t)landing,
                 (unsigned)(size_t)(site - 2u), (unsigned)call_at);
        LogMsg(msg);
    }
    return 1;
}

/* The quiver's hook, which is not a call-site hook: it stands at the function's
 * own first byte, so there is no lead, no resume-before-call and no site to
 * name -- the pin is the function's prologue, checked again here at the moment
 * of the store for the same reason PatchHook checks the site's pin twice, and
 * the landing is the copy BuildStub laid down, which replays the seven prologue
 * bytes the five-byte store covers and either resumes inside the function at
 * its +7 or answers ret 4 for the skipped unequip. The store itself is the
 * same discipline: the page the function sits in is asked to become writable,
 * the five bytes are written, the instruction cache is flushed, the read-back
 * proves the store landed, and a page that refuses leaves the client exactly
 * as it was. */
static int PatchQuiverHook(void)
{
    unsigned char *at;
    unsigned char *page_base;
    unsigned char patched[8];
    DWORD old_protect;
    long rel;
    int perms;
    char msg[256];

    at = (unsigned char *)(size_t)ADDR_UNEQUIP_CHARACTER_SLOT;
    if (memcmp((const void *)(size_t)ADDR_UNEQUIP_CHARACTER_SLOT,
               k_quiver_prologue, sizeof k_quiver_prologue) != 0) {
        snprintf(msg, sizeof msg,
                 "the %u bytes at %#x are not the pinned prologue of the"
                 " function that unequips a body slot: refusing to patch this"
                 " client",
                 (unsigned)sizeof k_quiver_prologue,
                 (unsigned)ADDR_UNEQUIP_CHARACTER_SLOT);
        LogMsg(msg);
        return 0;
    }
    if (!g_stub_quiver) {
        LogMsg(STAMP " the quiver landing was not laid down, so this hook has nothing to jump to: refusing to patch");
        return 0;
    }
    rel = (long)((size_t)g_stub_quiver - ((size_t)at + 5u));
    page_base = (unsigned char *)((size_t)at & ~(size_t)0xFFFu);
    perms = VirtualProtect(page_base, 0x1000u, 0x00000040u, (LPDWORD)&old_protect);
    patched[0] = 0xE9; /* jmp rel32 */
    memcpy(patched + 1, &rel, 4);
    memcpy(at, patched, 5);
    FlushInstructionCache(GetCurrentProcess(), at, 5);
    if (memcmp(at, patched, 5) != 0) {
        LogMsg(STAMP " the 5-byte landing store did not land (write-protected code page): refusing to run half-patched");
        VirtualProtect(page_base, 0x1000u, old_protect, (LPDWORD)&old_protect);
        return 0;
    }
    if (perms)
        VirtualProtect(page_base, 0x1000u, old_protect, (LPDWORD)&old_protect);
    if (g_verbose) {
        snprintf(msg, sizeof msg,
                 "hooked: the quiver's unequip at %#x jumps to the landing at"
                 " %#x, which replays the seven prologue bytes and resumes at"
                 " %#x, or answers ret 4 when the detour keeps the quiver",
                 (unsigned)ADDR_UNEQUIP_CHARACTER_SLOT,
                 (unsigned)(size_t)g_stub_quiver,
                 (unsigned)ADDR_UNEQUIP_RESUME);
        LogMsg(msg);
    }
    return 1;
}

/* ------------------------------------------------- the mode grammar *******/

/* The mode grammar in one function, so the mode file and the in-game control
 * described below cannot drift apart: the same letters mean the same thing in
 * both. `allow_rung` and `allow_sites` say whether this string may carry them
 * at all, which is how the in-game control is kept from asking for something
 * that was already decided while the client was starting -- which sites get
 * hooked is a decision the install makes once, and nothing later can unhook a
 * site. `src` is the name the log lines print for where the text came from. */
static void ParseGrammar(const char *buf, size_t n, int allow_rung, int allow_sites,
                         const char *src)
{
    size_t i;
    char want_mode;
    int seen_rung;
    int verbose, all_units, creature_only;
    int pick_watcher, pick_reconcile, pick_forced_t, pick_forced_o;
    int controls;
    int seen_dir, alive;
    DWORD dir_mask, class_mask, limit;
    unsigned id, digits, s;
    char msg[256];

    want_mode = 'f';
    seen_rung = 0;
    verbose = 0;
    all_units = 0;
    creature_only = 0;
    class_mask = 0u;
    limit = 0u;
    pick_watcher = 0;
    pick_reconcile = 0;
    pick_forced_t = 0;
    pick_forced_o = 0;
    controls = 1;
    seen_dir = 0;
    alive = 0;
    dir_mask = WHEN_DRAW | WHEN_STOW;

    for (i = 0; i < n; i++) {
        if (buf[i] == '\n' || buf[i] == '\r' || buf[i] == ' ' || buf[i] == '\t')
            continue;
        if (allow_rung && !seen_rung
            && (buf[i] == 'n' || buf[i] == 's' || buf[i] == 'a' || buf[i] == 'f')) {
            want_mode = buf[i];
            seen_rung = 1;
            continue;
        }
        if (allow_sites && seen_rung && (buf[i] == 'w' || buf[i] == 'c'
                                         || buf[i] == 't' || buf[i] == 'o')) {
            /* w and c are the two sites whose state comes in a register, and
             * they are hooked one each. The forced-state sites are hooked as
             * two groups rather than one per site: t is the reconcile's five,
             * which the weapon flags of the animation the key bone armed drive,
             * and o is the five the client's play makes -- an attack, an
             * attacker-state message, a spell cast. What a player can ask for
             * is which of these two machineries gets the animation, and the
             * direction letters already say which way the weapons go at any of
             * them, so one letter per machinery is enough and one per site
             * would be ten letters nothing maps. */
            if (buf[i] == 'w')
                pick_watcher = 1;
            else if (buf[i] == 'c')
                pick_reconcile = 1;
            else if (buf[i] == 't')
                pick_forced_t = 1;
            else
                pick_forced_o = 1;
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
        if (buf[i] == 'd' || buf[i] == 'z') {
            /* d and z are the two directions of the change, read from the
             * state the site hands the setter: 0 away is the weapons going
             * back into the sheath, 1 melee and 2 ranged are them coming out.
             * A string that names one of them starts from no direction at all,
             * which is what makes `d` mean only the draw direction; naming
             * both is naming neither. */
            if (!seen_dir) {
                seen_dir = 1;
                dir_mask = 0u;
            }
            if (buf[i] == 'd')
                dir_mask |= WHEN_DRAW;
            else
                dir_mask |= WHEN_STOW;
            continue;
        }
        if (buf[i] == 'h') {
            /* h: skip a unit that is dead. This is the client's own test for
             * whether the toggle is worth answering for, the one at 0x5eb502,
             * and the reason it is a letter of its own is that the over-trigger
             * it refuses is a real one: a npc whose sheathe state moves while it
             * is dying plays the sheathe animation over its death animation. */
            alive = 1;
            continue;
        }
        if (buf[i] == 'x') {
            /* x<n>: the cap on how many different units one launch animates.
             * The digits have to follow the x with no space, because a space
             * is a word break for the whole string. */
            limit = 0u;
            digits = 0u;
            i++;
            while (i < n && buf[i] >= '0' && buf[i] <= '9') {
                limit = limit * 10u + (unsigned)(buf[i] - '0');
                i++;
                digits++;
            }
            if (digits == 0u) {
                snprintf(msg, sizeof msg, "%s: an x with no digits after it,"
                         " so no cap", src);
                LogMsg(msg);
                limit = 0u;
            } else if (limit > G_ANIM_MAX) {
                snprintf(msg, sizeof msg, "%s: the cap x%u is more than the %u"
                         " units the mod can remember, using %u",
                         src, (unsigned)limit, (unsigned)G_ANIM_MAX,
                         (unsigned)G_ANIM_MAX);
                LogMsg(msg);
                limit = G_ANIM_MAX;
            }
            i--;
            continue;
        }
        if (buf[i] == '#') {
            /* #ids: a comma-separated list of class ids, and the list ends at
             * the first letter that is not one of them, which is what lets a
             * cap follow it. The ids are the client's ChrClasses row indexes,
             * the byte the setter reads at [[unit+0x110]+0x79] before its relic
             * test, so 0 is not a class and nothing above 11 has a row. */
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
                             "%s: %u is not a class id the client's ChrClasses"
                             " rows answer for, skipping it", src, id);
                    LogMsg(msg);
                    continue;
                }
                class_mask |= (1u << id);
            }
            if (!class_mask) {
                snprintf(msg, sizeof msg, "%s: the # list named no class,"
                         " so the units are not filtered by class", src);
                LogMsg(msg);
            }
            i--;
            continue;
        }
        if (buf[i] == 'v') {
            verbose = 1;
            continue;
        }
        if (allow_sites && buf[i] == 'q') {
            /* q: no in-game controls at all. This is the one letter that is not
             * about units because it is the switch that lets a run be read as
             * "hooks only": with it, this file never calls the client's CVar
             * Lookup or Register and never writes into a CVar, so a crash that
             * still happens is the hooks' and a clean run that still animates
             * proves the channel was never the problem. Like the site letters it
             * is the install's decision, which is why the in-game control cannot
             * carry it: the channel is what carries that control, so turning it
             * off from in game would take the switch with it. */
            controls = 0;
            continue;
        }
        snprintf(msg, sizeof msg,
                 "%s: the letter %c is not a rung or a site or a unit or a"
                 " direction or a condition (n, s, a, f then w, c, t, o then p, k,"
                 " v, q, d, z, h then #ids and x<n>), using the default rung f and"
                 " reading the rest of the string",
                 src, buf[i]);
        LogMsg(msg);
    }
    if (allow_rung)
        g_mode = Rung(want_mode);
    if (allow_sites)
        g_controls = controls;
    g_verbose = verbose;
    g_all_units = all_units;
    g_creature_only = creature_only;
    g_class_mask = class_mask;
    g_unit_limit = limit;
    g_when_mask = dir_mask;
    g_need_alive = alive;
    if (allow_sites && (pick_watcher || pick_reconcile || pick_forced_t
                        || pick_forced_o)) {
        /* a string that names any site at all replaces the whole selection, so
         * a letter that was left out means that site is not hooked rather than
         * that it keeps whatever the previous call left behind. The forced
         * sites get their group's answer, which is what one grammar letter
         * means for all ten of them. */
        for (s = 0u; s < FORCED_SITES; s++)
            g_want_forced[s] = (g_forced_group[s] == 't') ? pick_forced_t
                                                          : pick_forced_o;
        g_want_watcher = pick_watcher;
        g_want_reconcile = pick_reconcile;
    }
}

/* -------------------------------------------- the in-game control channel */

/* A 1.12 addon has exactly one way to talk to a .dll: the CVar. The client's
 * Lua cannot call an exported function and cannot open a file, and SetCVar is
 * the only thing an addon writes that a .dll can read back. comfyatmosphere is
 * the working shape of that contract on this very client, 1.12.1 build 5875,
 * and it is copied here: the .dll registers the CVars itself, with its own
 * values as the defaults, and the addon turns the ones that exist into an
 * options panel that calls SetCVar as its controls move. Registering from the
 * .dll, and not from the addon, is what lets the addon ask "is this .dll
 * loaded" at all -- GetCVar of a name that was never registered raises a Lua
 * error, so the addon adds its controls only where these exist -- and it is
 * what makes the panel's Defaults button answer with this mod's own values.
 *
 * What is different here, and why it still works: comfyatmosphere is a render
 * mod, so it polls once a frame from its hook on d3d9's Present, on the
 * client's main thread, with no Lua running. This mod hooks the sheathe
 * machinery, so the moment it runs any code is the moment a sheathe change
 * happens, and that is where the controls are polled. The same thread, so the
 * reads never race the Lua that set them -- but a control only takes effect at
 * the next change, which is why the debug addon's command says when the mod
 * did not answer and why a crowded city answers in milliseconds while a stand
 * still answers never.
 *
 * Nothing is registered until the client's Lua has been up for a full second.
 * The sibling project found that registering on the first frame where the CVar
 * table existed left the client white-screened after the login screen; the
 * wait is what an addon's RegisterCVar would have had behind it.
 *
 * If any of these client things is not where build 5875 keeps it, the channel
 * turns itself off and logs why, and the sheathe hooks stay exactly as they
 * were: an addon that finds no CVars simply finds no controls. */

#define ADDR_CVAR_LOOKUP      0x63dec0u
#define ADDR_CVAR_REGISTER   0x63db90u
#define ADDR_CVAR_TABLE_READY 0xc4edb8u
#define ADDR_CVAR_LUA_GETTER  0x7040d0u
#define ADDR_CVAR_LUA_STATE   0xceef74u
#define CVAR_CATEGORY         9u
#define CVAR_LUA_SETTLE_MS    1000u
#define CVAR_POLL_START_MS    2000u
#define CVAR_VALUE_BYTES      64u
#define CVAR_STATS_BYTES      400u
#define CVAR_NOTE_BYTES       200u

/* the bytes the sibling project validated at the same addresses on the same
 * build; -1 is a wildcard, and the four wildcards in each of the first two
 * heads are the absolute address of the CVar table's hash mask, which is
 * checked against the pin below rather than skipped. The getter's wildcards
 * are the address of the client's Lua state pointer. */
static const int k_cvar_lookup_head[] = {
    0x83, 0x3D, -1, -1, -1, -1, 0xFF, 0x53, 0x56, 0x57, 0x8B, 0xF9
};
static const int k_cvar_register_head[] = {
    0x55, 0x8B, 0xEC, 0x51, 0x83, 0x3D, -1, -1, -1, -1, 0xFF, 0x53
};
static const int k_cvar_lua_head[] = {
    0xA1, -1, -1, -1, -1, 0xC3
};

static const char *const k_cvar_names[] = {
    "sheatheLoaded",   /* existence is the "is the mod here" probe */
    "sheatheAnim",     /* 1 animates, 0 keeps the stock at-once change */
    "sheatheUnits",    /* the mode file's unit grammar, and nothing else */
    "sheatheStats",    /* written by the mod, read by the addon */
    "sheatheNote",     /* one short line the mod leaves for the chat */
    "sheatheQuiver"    /* 1 keeps the quiver on, 0 lets the stock client hide it */
};
#define CVAR_COUNT ((unsigned)(sizeof k_cvar_names / sizeof k_cvar_names[0]))
#define CVAR_LOADED  0u
#define CVAR_ANIM    1u
#define CVAR_UNITS   2u
#define CVAR_STATS   3u
#define CVAR_NOTE    4u
#define CVAR_QUIVER  5u

/* How the two pinned functions are actually called, which is not how C calls
 * them. Their own first instructions say it: CVar Lookup at 0x63dec0 is
 * `push ebp / mov ebp,esp / push ecx / cmp [0xc4edb8],-1 / push ebx / push esi
 * / push edi / mov edi,ecx`, and the only place its name can come from is that
 * mov of ecx: it reads no [ebp+8] at all, and it closes with a plain `ret`
 * rather than a `ret imm`, so it takes zero stack arguments. CVar Register at
 * 0x63db90 is the same shape with one more register -- `mov [ebp-4],edx` keeps
 * EDX for the help string -- plus six DWORDs at [ebp+8] .. [ebp+0x1c] and a
 * closing `ret 0x18`, which pops exactly those six.
 *
 * A plain cdecl C call gets neither: it puts the name on the stack and leaves
 * ecx at whatever the previous instruction left, and both functions hand that
 * ecx to the client's hashing helper at 0x64b3f0, whose first act is
 * `mov esi,[ebp+8] / movzx eax,byte [esi]`. With ecx at 0 that helper reads
 * address 0, which is the crash a client report shows as "the instruction at
 * 0x0064B3FD referenced memory at 0x00000000" with ESI and EDI both 0. This is
 * also why the run died a couple of minutes in rather than at start: the
 * registers are read at the first sheathe change, which is the first moment
 * this file has for touching the client.
 *
 * So C has to say this shape, and __fastcall is MSVC's spelling of it: it puts
 * the first three arguments in ecx, edx and the rest on the stack right to
 * left, so the calls below compile to `mov ecx, [name] / mov edx, [help] /
 * push x6 .. x3 / call` with nothing after the call, because Register cleans up
 * its own six DWORDs with ret 0x18 and Lookup cleans up none. A plain cdecl
 * call gets neither half: the name would sit on the stack while ecx kept
 * whatever the previous instruction left, and both functions hand that ecx to
 * the client's hashing helper at 0x64b3f0, whose first act is `mov esi, [ebp+8]
 * / movzx eax, byte [esi]`. With ecx at 0 that helper reads address 0, the
 * ACCESS_VIOLATION a client report shows as "the instruction at 0x0064B3FD
 * referenced memory at 0x00000000" with esi and edi both 0 -- two minutes into
 * a session rather than at load, because these are the only calls into the
 * client's CVar machinery this file makes and they happen at the first sheathe
 * change. comfyatmosphere reaches the same two addresses on the same build the
 * same way, and the compiler's own listing of the calls below is the proof. */
typedef void *(__fastcall *CvarLookupFn)(const char *name);
typedef void *(__fastcall *CvarRegisterFn)(const char *name, const char *help,
                                           DWORD flags, const char *dflt,
                                           void *callback, DWORD category,
                                           DWORD arg5, void *cb_arg);

static unsigned char g_cvar_state;     /* 0 unchecked, 1 pinned, 2 refused */
static unsigned char g_cvar_registered;

/* what the mode file asked for, kept so an empty in-game control means "the
 * mode file's selection" rather than "the mod's own default" */
static int g_file_all_units;
static int g_file_creature_only;
static int g_file_verbose;
static DWORD g_file_class_mask;
static DWORD g_file_unit_limit;
static DWORD g_file_when_mask;
static int g_file_need_alive;

/* the client's CVar structs, kept for the whole launch: the client never
 * frees a CVar it registered, and the value string at +0x20 is re-read every
 * poll because SetCVar replaces it */
static DWORD g_cvar[CVAR_COUNT];
static DWORD g_cvar_lua_since;         /* the tick the client's Lua first answered at */
static char g_cvar_last_anim[CVAR_VALUE_BYTES];
static char g_cvar_last_units[CVAR_VALUE_BYTES];
static char g_cvar_last_quiver[CVAR_VALUE_BYTES];
static DWORD g_note_seq;
static char g_stats_text[CVAR_STATS_BYTES + 1u];
static char g_note_text[CVAR_NOTE_BYTES + 1u];

/* the CVar's value string, read through the same guarded read the handler
 * uses rather than walked byte by byte: the width is what the two in-place
 * channels are written by, so the length has to come from a read that cannot
 * fault, and a string wider than the widest channel is not one of ours. */
static char g_cvar_probe[CVAR_STATS_BYTES + 2u];

/* the two fixed channels are written inside the client's own string, so they
 * are only writable while that string is still the width it was registered
 * with. The client saves a CVar to Config.wtf once it differs from its
 * default, and reads a saved one trimmed, so from the second login on the
 * channels are short until something pads them back -- which is what the
 * debug addon does. Each channel says this once rather than every poll,
 * because the reason has to be in the log for a run whose readout silently
 * stopped, and a poll line every change is a log no one can read. */
static unsigned char g_stats_trimmed;
static unsigned char g_note_trimmed;

static int CvarHeadsOk(void)
{
    const int *head;
    const unsigned char *at;
    size_t i;
    DWORD embedded;

    at = (const unsigned char *)(size_t)ADDR_CVAR_LOOKUP;
    head = k_cvar_lookup_head;
    for (i = 0; i < sizeof k_cvar_lookup_head / sizeof k_cvar_lookup_head[0]; i++) {
        if (head[i] >= 0 && at[i] != (unsigned char)head[i])
            return 0;
    }
    memcpy(&embedded, at + 2u, 4u);
    if (embedded != ADDR_CVAR_TABLE_READY)
        return 0;
    at = (const unsigned char *)(size_t)ADDR_CVAR_REGISTER;
    head = k_cvar_register_head;
    for (i = 0; i < sizeof k_cvar_register_head / sizeof k_cvar_register_head[0]; i++) {
        if (head[i] >= 0 && at[i] != (unsigned char)head[i])
            return 0;
    }
    memcpy(&embedded, at + 6u, 4u);
    if (embedded != ADDR_CVAR_TABLE_READY)
        return 0;
    at = (const unsigned char *)(size_t)ADDR_CVAR_LUA_GETTER;
    head = k_cvar_lua_head;
    for (i = 0; i < sizeof k_cvar_lua_head / sizeof k_cvar_lua_head[0]; i++) {
        if (head[i] >= 0 && at[i] != (unsigned char)head[i])
            return 0;
    }
    memcpy(&embedded, at + 1u, 4u);
    if (embedded != ADDR_CVAR_LUA_STATE)
        return 0;
    return 1;
}

/* the CVar table exists once its hash mask has been set; until then the two
 * pinned functions walk an empty table and the wildcard bytes above them
 * still name the mask, which is why the heads and the mask are checked
 * together. */
static int CvarTableReady(void)
{
    DWORD mask;

    memcpy(&mask, (const void *)(size_t)ADDR_CVAR_TABLE_READY, 4u);
    return mask != 0xffffffffu;
}

/* the client's Lua state pointer, read the way the sibling project reads it:
 * it stays 0 until the login screen is up, and the registration is held off
 * until it has been non-zero for a whole second. DWORD arithmetic, so a tick
 * counter that wrapped still answers the right number of milliseconds. */
static int CvarLuaSettled(void)
{
    DWORD lua;
    DWORD now;

    memcpy(&lua, (const void *)(size_t)ADDR_CVAR_LUA_STATE, 4u);
    if (lua == 0u) {
        g_cvar_lua_since = 0u;
        return 0;
    }
    now = (DWORD)GetTickCount();
    if (g_cvar_lua_since == 0u)
        g_cvar_lua_since = now;
    return (now - g_cvar_lua_since) >= CVAR_LUA_SETTLE_MS;
}

/* The handler's guarded one-dword read, used here for the client's CVar
 * structs: `ReadOne` is defined with the instrument that made it worth having
 * there, and this is its second caller. */
static int ReadOne(const void *base, unsigned off, DWORD *out);

/* the write the two fixed channels make, the partner of that read: an
 * address that stopped being writable would otherwise fault inside the
 * sheathe machinery, where no handler of this file gets a second chance. */
static int ClientWrite(void *dst, const void *src, unsigned n)
{
    SIZE_T put = 0;

    if (!WriteProcessMemory(GetCurrentProcess(), (LPVOID)(size_t)dst,
                            (LPCVOID)src, (SIZE_T)n, &put)
        || put != (SIZE_T)n)
        return 0;
    return 1;
}

/* where a CVar's value string sits and how long it is. The pointer is
 * re-read every call because SetCVar replaces the string, and the address is
 * only asked to look like a heap address: a client-allocated value string is
 * not always aligned, and a byte read of an address inside a mapped page is
 * the whole risk here, the same discipline the unit reads above use. */
static int CvarValue(unsigned which, DWORD *str, size_t *len, unsigned want)
{
    DWORD at;
    SIZE_T got = 0;

    if (which >= CVAR_COUNT || g_cvar[which] == 0u)
        return 0;
    /* the client's CVar struct: the value string is the slot the Lua GetCVar
     * reads at +0x20, and it is re-read every time because SetCVar replaces
     * the string rather than editing it. Read through the same API the
     * handler uses, so a struct that is not where it looks is refused rather
     * than faulted inside the sheathe machinery. */
    if (!ReadOne((const void *)(size_t)g_cvar[which], 0x20u, str))
        return 0;
    at = *str;
    if (at < 0x00010000u || at >= 0x80000000u)
        return 0;
    if (!ReadProcessMemory(GetCurrentProcess(), (LPCVOID)(size_t)at,
                           (LPVOID)g_cvar_probe, (SIZE_T)CVAR_VALUE_BYTES, &got)
        || got != (SIZE_T)CVAR_VALUE_BYTES)
        return 0;
    g_cvar_probe[CVAR_VALUE_BYTES] = 0;
    *len = strlen(g_cvar_probe);
    if (*len < CVAR_VALUE_BYTES || want == 0u)
        return 1;
    /* no terminator in the short read, and the caller asked for a fixed width:
     * the exact width is what an in-place write below is bounded by, so the
     * whole string is read before that write is allowed at all. */
    if (!ReadProcessMemory(GetCurrentProcess(), (LPCVOID)(size_t)at,
                           (LPVOID)g_cvar_probe, (SIZE_T)(want + 1u), &got)
        || got != (SIZE_T)(want + 1u))
        return 0;
    g_cvar_probe[want + 1u] = 0;
    *len = strlen(g_cvar_probe);
    return 1;
}

static int CvarText(unsigned which, char *out, size_t n)
{
    size_t len;
    DWORD str;

    if (n == 0u)
        return 0;
    if (!CvarValue(which, &str, &len, 0u))
        return 0;
    if (len >= n)
        len = n - 1u;
    /* out of the probe, which is the bytes the guarded read above just took
     * from the client: copying out of the client's own string again would be
     * an unguarded read of an address this file has no control over */
    memcpy(out, g_cvar_probe, len);
    out[len] = 0;
    return 1;
}

static void RegisterCVars(void)
{
    CvarLookupFn lookup;
    CvarRegisterFn reg;
    const char *dflt;
    char anim[2];
    void *cv;
    unsigned i;
    char msg[256];

    /* the two fixed-width channels are padded before they are handed over,
     * because the client keeps the string it is given and the writes below
     * are only made while that string is still exactly this width */
    for (i = 0; i < CVAR_STATS_BYTES; i++)
        g_stats_text[i] = ' ';
    g_stats_text[CVAR_STATS_BYTES] = 0;
    for (i = 0; i < CVAR_NOTE_BYTES; i++)
        g_note_text[i] = ' ';
    g_note_text[CVAR_NOTE_BYTES] = 0;

    lookup = (CvarLookupFn)(size_t)ADDR_CVAR_LOOKUP;
    reg = (CvarRegisterFn)(size_t)ADDR_CVAR_REGISTER;
    anim[0] = g_anim_allowed ? '1' : '0';
    anim[1] = 0;

    for (i = 0; i < CVAR_COUNT; i++) {
        cv = lookup(k_cvar_names[i]);
        if (!cv) {
            if (i == CVAR_ANIM)
                dflt = anim;
            else if (i == CVAR_UNITS)
                dflt = "";
            else if (i == CVAR_STATS)
                dflt = g_stats_text;
            else if (i == CVAR_NOTE)
                dflt = g_note_text;
            else if (i == CVAR_QUIVER)
                dflt = "0";
            else
                dflt = "1";
            cv = reg(k_cvar_names[i], NULL, 0u, dflt, NULL, (DWORD)CVAR_CATEGORY,
                     0u, NULL);
        }
        g_cvar[i] = cv ? (DWORD)(size_t)cv : 0u;
        if (!cv) {
            snprintf(msg, sizeof msg,
                     "controls: the client's Register at %#x refused %s: that"
                     " control does not exist in game",
                     (unsigned)ADDR_CVAR_REGISTER, k_cvar_names[i]);
            LogMsg(msg);
        }
    }
    g_cvar_registered = 1;
    snprintf(msg, sizeof msg,
             "controls: %u CVars registered with the client, %.1f s after the"
             " client's Lua came up; the addon's controls exist now",
             (unsigned)CVAR_COUNT,
             (double)((DWORD)GetTickCount() - g_cvar_lua_since) / 1000.0);
    LogMsg(msg);
}

/* one short line for the chat, with a sequence number in front so the addon
 * can tell a repeat from a new one. The client stores the string the CVar
 * was registered with, so the write is made in place and only while the
 * string is still the fixed width the default asked for -- an addon that
 * ever SetCVar's it to something shorter would otherwise be written over. */
static void WriteNote(const char *text)
{
    size_t len;
    DWORD str;
    char line[CVAR_NOTE_BYTES + 1u];
    char msg[256];
    unsigned used;

    if (!CvarValue(CVAR_NOTE, &str, &len, CVAR_NOTE_BYTES))
        return;
    if (len != CVAR_NOTE_BYTES) {
        if (!g_note_trimmed) {
            g_note_trimmed = 1u;
            snprintf(msg, sizeof msg,
                     " controls: the sheatheNote string holds %d characters,"
                     " not the %d it was registered with, so the client saved it"
                     " trimmed and an in-place write has nowhere to go: the"
                     " addon pads it back at this width and the next line fills"
                     " it again",
                     (int)len, (int)CVAR_NOTE_BYTES);
            LogMsg(msg);
        }
        return;
    }
    g_note_seq++;
    snprintf(line, sizeof line, "%u %s", (unsigned)g_note_seq, text);
    used = strlen(line);
    if (used > CVAR_NOTE_BYTES)
        used = CVAR_NOTE_BYTES;
    while (used < CVAR_NOTE_BYTES)
        line[used++] = ' ';
    /* the write, and its answer: this is the client's own heap, and a string
     * that stopped being there between the read above and here would fault
     * inside the sheathe machinery a bare write would not be caught in */
    if (!ClientWrite((void *)(size_t)str, line, CVAR_NOTE_BYTES))
        LogMsg(STAMP " controls: the note line could not be written into the"
                     " client's CVar, so the addon's chat line is missing");
}

/* the whole state of the run in one line the addon can lay out: what is
 * installed, what the controls said, and what the gates decided. Written in
 * place like the note, so the addon's stats frame never waits for a new
 * CVar. */
static void WriteStats(void)
{
    size_t len;
    DWORD str;
    char units[128];
    char hooks[32];
    char flags[32];
    char line[CVAR_STATS_BYTES + 1u];
    char msg[256];
    unsigned used;

    if (!CvarValue(CVAR_STATS, &str, &len, CVAR_STATS_BYTES))
        return;
    if (len != CVAR_STATS_BYTES) {
        if (!g_stats_trimmed) {
            g_stats_trimmed = 1u;
            snprintf(msg, sizeof msg,
                     " controls: the sheatheStats string holds %d characters,"
                     " not the %d it was registered with, so the client saved it"
                     " trimmed and the readout has nowhere to be written: the"
                     " addon pads it back at this width and the next poll fills"
                     " it again",
                     (int)len, (int)CVAR_STATS_BYTES);
            LogMsg(msg);
        }
        return;
    }
    DescribeUnits(units, sizeof units);
    SiteLetters(hooks, sizeof hooks, 0);
    SiteLetters(flags, sizeof flags, 1);
    snprintf(line, sizeof line,
             "mode=%c;hooks=%s;anim=%d;quiver=%d;units=%s;visits=%d;"
             "refused=%d,%d,%d,%d,%d;"
             "different=%d;flags=%s;lua=%d;page=%x;controls=%d",
             g_mode, hooks, g_anim_allowed, (int)g_quiver_kept, units,
             (int)g_visits,
             (int)g_refused_kind, (int)g_refused_class, (int)g_refused_limit,
             (int)g_refused_dir, (int)g_refused_alive,
             (int)g_animated_n, flags,
             g_cvar_lua_since ? 1 : 0, (unsigned)(size_t)g_page, g_controls);
    used = strlen(line);
    if (used > CVAR_STATS_BYTES)
        used = CVAR_STATS_BYTES;
    while (used < CVAR_STATS_BYTES)
        line[used++] = ' ';
    if (!ClientWrite((void *)(size_t)str, line, CVAR_STATS_BYTES))
        LogMsg(STAMP " controls: the stats line could not be written into the"
                     " client's CVar");
}

/* the knobs, applied. An empty sheatheUnits control means the mode file's
 * selection, and a non-empty one replaces it in full, so the addon can hold
 * one string and re-send it instead of remembering what the mode file said.
 * The rung and the sites are not in here: which sites get hooked is a choice
 * the install made, and the only live part of the ladder is whether the flag
 * is allowed to change, which is what sheatheAnim is for. */
static void PollControls(void)
{
    char text[CVAR_VALUE_BYTES];

    /* q in the mode file: this file does not touch the client's CVar machinery
     * at all, so a run can be read as hooks only */
    if (!g_controls) {
        if (!g_controls_refused) {
            g_controls_refused = 1u;
            LogMsg(STAMP " controls: the mode file asked for none, so this file"
                         " never calls the client's CVar Lookup or Register and"
                         " never writes into a CVar: the mode file is the whole"
                         " setting and the addon finds no controls");
        }
        return;
    }

    if (g_cvar_state == 0u) {
        g_cvar_state = CvarHeadsOk() ? 1u : 2u;
        if (g_cvar_state == 2u)
            LogMsg(STAMP " controls: the client's CVar functions are not where"
                         " this WoW.exe keeps them, so there are no in-game"
                         " controls and the mode file is the whole setting");
    }
    if (g_cvar_state != 1u)
        return;
    if (!g_cvar_registered) {
        if (!CvarTableReady() || !CvarLuaSettled())
            return;
        RegisterCVars();
        WriteNote("the mod registered its controls, the in-game settings exist");
    }

    if (CvarText(CVAR_ANIM, text, sizeof text)) {
        if (text[0] == '1' && strcmp(text, g_cvar_last_anim) != 0) {
            g_cvar_last_anim[0] = '1';
            g_anim_allowed = 1;
            WriteNote("the sheatheAnim control turned the animation on");
        } else if (text[0] == '0' && strcmp(text, g_cvar_last_anim) != 0) {
            g_cvar_last_anim[0] = '0';
            g_anim_allowed = 0;
            WriteNote("the sheatheAnim control kept the stock at-once change");
        }
    }

    /* the quiver control, read on the same timing as the rest: a slot-11
     * unequip is a sheathe change too, so DetourQuiver polls here and the
     * checkbox takes effect at the next one. The cache starts empty, so the
     * first poll writes its note whatever the value is -- the same thing the
     * sheatheAnim branch above does -- and the default is 0, which is the
     * stock hide. */
    if (CvarText(CVAR_QUIVER, text, sizeof text)) {
        if (text[0] == '1' && strcmp(text, g_cvar_last_quiver) != 0) {
            g_cvar_last_quiver[0] = '1';
            g_quiver_keep = 1;
            WriteNote("the sheatheQuiver control keeps the quiver on the body");
        } else if (text[0] == '0' && strcmp(text, g_cvar_last_quiver) != 0) {
            g_cvar_last_quiver[0] = '0';
            g_quiver_keep = 0;
            WriteNote("the sheatheQuiver control let the stock client hide the quiver");
        }
    } else if (!g_quiver_read_failed) {
        g_quiver_read_failed = 1u;
        LogMsg(STAMP " controls: the sheatheQuiver control could not be read"
                     " this poll -- the client's CVar value did not answer the"
                     " guarded read -- so this run keeps the last value it saw"
                     " and the checkbox cannot change it; logged once per launch");
    }

    if (CvarText(CVAR_UNITS, text, sizeof text)) {
        if (strcmp(text, g_cvar_last_units) != 0) {
            memcpy(g_cvar_last_units, text, sizeof g_cvar_last_units);
            if (text[0] == 0) {
                g_all_units = g_file_all_units;
                g_creature_only = g_file_creature_only;
                g_class_mask = g_file_class_mask;
                g_unit_limit = g_file_unit_limit;
                g_verbose = g_file_verbose;
                g_when_mask = g_file_when_mask;
                g_need_alive = g_file_need_alive;
                WriteNote("the units control went back to the mode file's"
                          " selection");
            } else {
                ParseGrammar(text, strlen(text), 0, 0,
                             "the sheatheUnits control");
                WriteNote("the units control set a new selection of units");
            }
        }
    }

    WriteStats();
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

/* The direction gate, a gate only when the mode file or the in-game control
 * named d or z: which way the weapons are meant to go. This is read off the
 * state the site hands the setter, and the one setter is where both sites'
 * changes end up, so the state is the whole fact -- 0 away is the sheathe
 * direction and 1 melee or 2 ranged is the unsheathe direction. Unlike the unit
 * gates this one says nothing about the unit: it is the only gate whose refusal
 * is not about a unit the run happened to reach.
 *
 * The test is a mask test and not a shift by the constant: WHEN_STOW and WHEN_DRAW
 * are the bits of g_when_mask, 1 and 2, and an earlier version shifted the mask
 * by those values as if they were bit positions, which read bit 1 for the stow
 * and bit 2 for the draw out of a mask that only ever sets bits 0 and 1. The
 * default mask 3 then refused every draw before the gate ever looked at a unit,
 * and `d` kept the stow direction it was never meant to keep -- which is exactly
 * what the in-game window showed: the draw button changed nothing and the stow
 * button switched the sheathe direction off. A name that stands for a bit and for
 * a bit position at once is the trap; one meaning, mask tests only. */
static int WhenOk(DWORD state)
{
    if (state == 0u)
        return (g_when_mask & WHEN_STOW) != 0u;
    return (g_when_mask & WHEN_DRAW) != 0u;
}

/* The dead-unit condition: UNIT_FIELD_HEALTH, the signed word at [[unit+0x110]+0x40]
 * -- the fields object the class byte is read from as well -- compared the same
 * way the manual toggle does at 0x5eb502, which refuses its toggle when the word
 * is at or below 0. This is not a client precondition here: it is the answer to
 * an over-trigger the run keeps showing, an npc whose sheathe state moves while
 * it plays its death animation, which without the letter gets a sheathe
 * animation laid over the dying one. A unit whose health cannot be read is NOT
 * refused: the condition only skips what is known to be dead, and a unit that
 * is not known dead keeps the behavior the letters alone ask for. */
static int AliveOk(DWORD unit)
{
    DWORD fields;
    DWORD health;

    if (!g_need_alive)
        return 1;
    if (unit == 0u || (unit & 3u) != 0u)
        return 1;
    fields = ((const DWORD *)((size_t)unit + 0x110u))[0];
    if (fields == 0u || (fields & 3u) != 0u)
        return 1;
    health = ((const DWORD *)((size_t)fields + 0x40u))[0];
    return (int)health > 0;
}

/* The one answer both sites need: 0 means "animate", 1 means "the stock at-once
 * change". It takes nothing for the reason in the header above, and it may do
 * whatever register work it likes because the landing's pushad/popad window
 * restores every register the client had at the site. The in-game controls are
 * read here, on this first visit: it is the client's own main thread, so a
 * string the addon's SetCVar wrote cannot be raced, and it is the only place
 * this mod has for touching the client outside the hook. */
static void Decide(DWORD site_at, const char *site_name,
                   volatile DWORD *flag)
{
    DWORD unit;
    DWORD state;

    PollControls();

    g_visits++;
    unit = g_arg_unit;
    state = g_arg_state;
    g_seen_unit = unit;
    g_seen_state = state;
    g_seen_site_at = site_at;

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

    /* the direction first, because it is the gate that needs no read at all:
     * a change the letters exclude is not a unit this run was even allowed to
     * touch, and the state is already in hand */
    if (!WhenOk(state)) {
        g_refused_dir++;
        return;
    }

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
    if (!AliveOk(unit)) {
        g_refused_alive++;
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
    Decide(ADDR_WATCHER_SITE, "player unit the client does not control",
           &g_flag_watcher);
}

static void DetourReconcile(void)
{
    Decide(ADDR_RECONCILE_SITE, "the animation reconcile's fallback",
           &g_flag_reconcile);
}

/* The decision one forced-state site's change gets, in one place because all
 * ten are the same question: which site it was, what forces it and whose flag
 * it writes are the same row of the site table every time, which is what keeps
 * a landing's detour, flag and name about one site rather than a landing that
 * answers for another one. */
static void DecideForced(unsigned k)
{
    Decide(g_forced_call[k], g_forced_name[k], &g_flag_forced[k]);
}

/* One detour per forced-state site, because the landing's DETOUR and FLAG slots
 * are filled from the same index and this is the only code that pairs the two:
 * a landing that called another site's detour would be handed a decision made
 * for a different unit's gates. They are written out rather than generated, and
 * each is one line that names its row. */
static void DetourForced0(void)
{
    DecideForced(0u);
}

static void DetourForced1(void)
{
    DecideForced(1u);
}

static void DetourForced2(void)
{
    DecideForced(2u);
}

static void DetourForced3(void)
{
    DecideForced(3u);
}

static void DetourForced4(void)
{
    DecideForced(4u);
}

static void DetourForced5(void)
{
    DecideForced(5u);
}

static void DetourForced6(void)
{
    DecideForced(6u);
}

static void DetourForced7(void)
{
    DecideForced(7u);
}

static void DetourForced8(void)
{
    DecideForced(8u);
}

static void DetourForced9(void)
{
    DecideForced(9u);
}

/* The quiver's detour, and the only one with an answer: 1 skips the unequip
 * the landing stands on, 0 runs it. It takes nothing like the others -- the
 * body slot and the component went into g_quiver_slot and g_quiver_comp
 * before the call -- and the slot test comes first so the control is only
 * polled at the unequips that can hide a quiver, which are sheathe changes
 * too: the same timing as Decide. Rung s keeps the stock hide, exactly as
 * Decide keeps the stock flag there, and g_ready keeps the stock until every
 * hook of the run is installed. The count is what the stats line's quiver=
 * reads: how many unequips the mod has kept since this install. */
static int DetourQuiver(void)
{
    if (g_quiver_slot != QUIVER_BODY_SLOT)
        return 0;
    PollControls();
    if (!g_ready)
        return 0;
    if (g_mode == 's')
        return 0;
    if (!g_quiver_keep)
        return 0;
    g_quiver_kept++;
    /* the first few refuses, so a run whose checkbox is supposed to decide
     * has its own answer in the log: each line is one unequip the mod
     * refused, and a run where the control decides shows these and no more
     * while a run where it does nothing shows them whether or not it was
     * ticked -- which is how the two are told apart from one launch */
    if (g_quiver_kept <= 8u) {
        char msg[160];
        snprintf(msg, sizeof msg,
                 "quiver: unequip of slot %u refused, the stock hide skipped"
                 " (keep #%u since install, the control read as on)",
                 (unsigned)g_quiver_slot, (unsigned)g_quiver_kept);
        LogMsg(msg);
    }
    return 1;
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
             " dereferenced. the last sheathe change was at the site %#x, unit %#x, state"
             " %u, and the landings ran %u times",
             code, (unsigned)(size_t)rec->ExceptionAddress,
             ((rec->NumberParameters > 0u && rec->ExceptionInformation[0] == 1u)
                   ? "write" : "read"),
             (unsigned)(rec->NumberParameters > 1u ? rec->ExceptionInformation[1] : 0u),
             (unsigned)g_seen_site_at, unit, g_seen_state, (unsigned)g_visits);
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
    size_t n;
    char msg[256];
    char units[128];
    unsigned k;

    /* the defaults a run gets before the file is read, so a file that says
     * nothing about a letter leaves that letter at its default rather than at
     * whatever a previous call left in the global */
    g_mode = 'f';
    g_verbose = 0;
    g_all_units = 0;
    g_creature_only = 0;
    g_class_mask = 0u;
    g_unit_limit = 0u;
    g_when_mask = WHEN_DRAW | WHEN_STOW;
    g_need_alive = 0;
    g_controls = 1;
    g_want_watcher = 1;
    g_want_reconcile = 1;
    for (k = 0u; k < FORCED_SITES; k++)
        g_want_forced[k] = 1;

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
    /* the one grammar the in-game control reads too, so the letters cannot mean
     * one thing to the file and another to the control: this is the install
     * speaking, which is the only place a rung, a site pick or the no-controls
     * switch may come from, and 1,1 is what says so */
    ParseGrammar(buf, n, 1, 1, "mode file");
    /* the snapshot the in-game control goes back to when it is emptied, kept
     * separate from the globals because the control writes over those */
    g_file_all_units = g_all_units;
    g_file_creature_only = g_creature_only;
    g_file_class_mask = g_class_mask;
    g_file_unit_limit = g_unit_limit;
    g_file_when_mask = g_when_mask;
    g_file_need_alive = g_need_alive;
    g_file_verbose = g_verbose;
    DescribeUnits(units, sizeof units);
    snprintf(msg, sizeof msg,
             "mode: rung %c, sites %s%s%s%s, units %s, controls %s, logging %s",
             g_mode,
             g_want_watcher ? "w" : "",
             g_want_reconcile ? "c" : "",
             GroupWanted('t') ? "t" : "",
             GroupWanted('o') ? "o" : "",
             units,
             g_controls ? "in game" : "none",
             g_verbose ? "verbose" : "quiet");
    LogMsg(msg);
    return 1;
}

/* The pins, which every rung checks before it does anything else: a run that
 * shows them clean and a hook run that dies is then proof about the hook, and
 * the same pins are what the probe tool prints out of a real client. */
static int CheckPins(void)
{
    unsigned k;
    char msg[256];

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
    /* the quiver's function and its slot-11 arm: the prologue says the address
     * holds a function of this shape, and the arm -- cmp ebx, 0xb, the detach
     * of attachment 0x1a and the first byte of the record's clear -- says it is
     * the one that unequips the quiver. A client with the prologue but a
     * different arm is a build this mod was not written for. */
    if (memcmp((const void *)(size_t)ADDR_UNEQUIP_CHARACTER_SLOT,
               k_quiver_prologue, sizeof k_quiver_prologue) != 0) {
        LogMsg(STAMP " the quiver's unequip prologue is not what this client has: the mod's addresses are for another build, and nothing is installed");
        return 0;
    }
    if (memcmp((const void *)(size_t)ADDR_UNEQUIP_SLOT11,
               k_quiver_slot11, sizeof k_quiver_slot11) != 0) {
        LogMsg(STAMP " the quiver's slot-11 arm is not what this client has: the address is not the unequip of the quiver, and nothing is installed");
        return 0;
    }
    /* the forced-state sites: ten of them across four functions, in four
     * pinned windows, so a client that has the two prologues but different
     * pushes at any of the ten is a build the mod was not written for and its
     * hook would sit on the wrong instruction */
    for (k = 0u; k < FORCED_SITES; k++) {
        if (memcmp((const void *)(size_t)(g_forced_call[k] - 8u), ForcedPin(k),
                   FORCED_PIN_BYTES) != 0) {
            snprintf(msg, sizeof msg,
                     "the forced-state site at %#x is not the pinned pushes: the"
                     " hook would sit on the wrong instruction, and nothing is"
                     " installed",
                     (unsigned)g_forced_call[k]);
            LogMsg(msg);
            return 0;
        }
    }
    return 1;
}

static void DescribeRung(char rung)
{
    switch (rung) {
    case 'n':
        LogMsg(STAMP "rung n only pins the call sites, the ten forced-state sites and their functions: the hooks are not installed at all");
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
    used = (unsigned)strlen(out);
    if (used >= n)
        return;
    /* the direction and the dead-unit condition, because the two answer "when
     * should it work" and the readout has to say what a run was set to */
    if ((g_when_mask & WHEN_STOW) != 0u && (g_when_mask & WHEN_DRAW) != 0u)
        snprintf(out + used, n - used, ", both directions");
    else if ((g_when_mask & WHEN_DRAW) != 0u)
        snprintf(out + used, n - used, ", only unsheathe");
    else if ((g_when_mask & WHEN_STOW) != 0u)
        snprintf(out + used, n - used, ", only sheathe");
    else
        snprintf(out + used, n - used, ", no direction");
    used = (unsigned)strlen(out);
    if (used >= n)
        return;
    if (g_need_alive)
        snprintf(out + used, n - used, ", alive only");
    else
        snprintf(out + used, n - used, ", any health");
}

static void LogInstallLine(const char *note)
{
    char msg[512];
    char units[128];
    char letters[32];
    unsigned k;

    DescribeUnits(units, sizeof units);
    SiteLetters(letters, sizeof letters, 0);
    snprintf(msg, sizeof msg,
             "installed: weapondraw.dll for the client, rung %c, sites %s, units %s,"
             " logging %s; the watcher of the server's sheathe byte at %#x hooks"
             " %#x and the animation reconcile at %#x hooks %#x for the fallback,"
             " and the forced-state sites are hooked at their call minus 8: all of"
             " them jump to a landing that resumes at the site's mov of this into"
             " ecx just before the client's own call to the setter at %#x;"
             " the manual toggle is %#x; %s",
             g_mode, letters, units,
             g_verbose ? "verbose" : "quiet",
             (unsigned)ADDR_WATCHER, (unsigned)(ADDR_WATCHER_SITE - 7u),
             (unsigned)ADDR_RECONCILE, (unsigned)(ADDR_RECONCILE_SITE - 7u),
             (unsigned)ADDR_SET_SHEATHE_STATE, (unsigned)ADDR_TOGGLE_SHEATHE,
             note);
    LogMsg(msg);
    /* the quiver's hook in a line of its own at every rung: it is the one
     * hook the mode grammar has no letter for, and on the rungs that install
     * it the line has to say that the sheatheQuiver control, not the mode
     * file, decides what it does. Rung n installs nothing, and rung s
     * installs the hook but keeps the stock hide whatever the control says --
     * DetourQuiver answers 0 before it reads the control there -- so the line
     * says which of the three it is rather than claiming a hook the rung did
     * not install or a decision the rung does not make. */
    if (g_mode == 'n')
        snprintf(msg, sizeof msg,
                 "installed: the quiver's unequip, UnequipCharacterSlot at %#x,"
                 " is pinned but not hooked at rung n, and the sheatheQuiver"
                 " control is not read",
                 (unsigned)ADDR_UNEQUIP_CHARACTER_SLOT);
    else if (g_mode == 's')
        snprintf(msg, sizeof msg,
                 "installed: the quiver's unequip, UnequipCharacterSlot at %#x,"
                 " is hooked at its own first byte, but rung s keeps the stock"
                 " hide of the quiver whatever the sheatheQuiver control says",
                 (unsigned)ADDR_UNEQUIP_CHARACTER_SLOT);
    else
        snprintf(msg, sizeof msg,
                 "installed: the quiver's unequip, UnequipCharacterSlot at %#x, is"
                 " hooked at its own first byte; the sheatheQuiver control decides"
                 " whether the stock hide of the quiver runs",
                 (unsigned)ADDR_UNEQUIP_CHARACTER_SLOT);
    LogMsg(msg);
    /* the forced-state sites in lines of their own: ten addresses do not belong
     * in one sentence, and a hook address that is the site's first push is only
     * useful against a disassembler once it is next to the site it stands on.
     * Debug detail: a quiet run -- the default, and what a run without a mode
     * file gets -- keeps the one install sentence and names the sites there,
     * and the per-site lines come only with 'v', which is what the mode file
     * is for */
    if (g_verbose) {
        for (k = 0u; k < FORCED_SITES; k++) {
            if (!g_want_forced[k])
                continue;
            snprintf(msg, sizeof msg,
                     "installed: the forced-state site %s at %#x is hooked at %#x, the"
                     " site's first of the three pushes the setter call takes",
                     g_forced_letter[k], (unsigned)g_forced_call[k],
                     (unsigned)(g_forced_call[k] - 8u));
            LogMsg(msg);
        }
    }
}

DWORD Load(void)
{
    char msg[256];
    unsigned k;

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
        if (g_controls)
            WaitForControls(CVAR_POLL_START_MS);
        else
            LogMsg(STAMP " controls: the mode file asked for none, so even this"
                         " debug rung does not register them: the addon finds no"
                         " controls and the mode file is the whole setting");
        return 0;
    }

    /* the sites are checked first and the page is asked for once after that:
     * asking for the page inside the hook path left two landing pages per
     * launch, the watcher hook pointing at the older one and the reconcile
     * hook at the newer, and a log that named two pages for one run. One page
     * is what a report needs to be readable against. */
    if ((g_want_watcher
         && !CheckSite(ADDR_WATCHER_SITE - 7u, ADDR_WATCHER_SITE, k_watcher_call,
                       "watcher of the server's sheathe byte"))
        || (g_want_reconcile
            && !CheckSite(ADDR_RECONCILE_SITE - 7u, ADDR_RECONCILE_SITE,
                          k_reconcile_call, "the reconcile's fallback")))
        return 1;
    for (k = 0u; k < FORCED_SITES; k++) {
        if (!g_want_forced[k])
            continue;
        if (!CheckSite(g_forced_call[k] - 8u, g_forced_call[k], ForcedPin(k),
                       g_forced_short[k]))
            return 1;
    }

    if (!BuildStub()) {
        LogMsg(STAMP " the landing page could not be built: refusing to run half-patched");
        return 1;
    }

    if (g_want_watcher) {
        if (!PatchHook(ADDR_WATCHER_SITE - 7u, ADDR_WATCHER_SITE, k_watcher_call,
                       "watcher of the server's sheathe byte")) {
            LogMsg(STAMP " the watcher's hook did not install: refusing to run half-patched");
            return 1;
        }
    }
    if (g_want_reconcile) {
        if (!PatchHook(ADDR_RECONCILE_SITE - 7u, ADDR_RECONCILE_SITE, k_reconcile_call,
                       "the reconcile's fallback")) {
            LogMsg(STAMP " the reconcile's hook did not install: refusing to run half-patched");
            return 1;
        }
    }
    for (k = 0u; k < FORCED_SITES; k++) {
        if (!g_want_forced[k])
            continue;
        if (!PatchHook(g_forced_call[k] - 8u, g_forced_call[k], ForcedPin(k),
                       g_forced_short[k])) {
            snprintf(msg, sizeof msg,
                     "the forced-state hook for the site at %#x did not install:"
                     " refusing to run half-patched",
                     (unsigned)(g_forced_call[k] - 8u));
            LogMsg(msg);
            return 1;
        }
    }
    /* the quiver's hook last: it is the one hook with no site letter and no
     * direction of its own, and a run that refuses here has refused after
     * every sheathe hook is in, which the log above then says in order. */
    if (!PatchQuiverHook()) {
        LogMsg(STAMP " the quiver's hook did not install: refusing to run half-patched");
        return 1;
    }
    g_ready = 1;
    InstallHandler();
    LogInstallLine(g_mode == 's' ? "rung s: the flag stays stock"
                                 : "rung a: the client's own animation path now runs for these sites");
    if (g_verbose)
        LogTally();
    return 0;
}

/* The rung-n path is the one that has no visits to poll from: with nothing
 * hooked, `Decide` never runs, so the CVars would never be registered and the
 * addon would answer "the mod is not loaded" when it is. This bounded wait is
 * only for that rung, which is a debug rung: a real run pays no startup cost
 * here, and its controls come up at the first sheathe change, which is what
 * the debug addon's probe reports. The name is not PollAtStartup because the
 * windows.h this file already pulls in declares that as a Winsock API
 * function, and C then reads the definition as a redeclaration. */
static void WaitForControls(DWORD budget_ms)
{
    DWORD start;

    start = (DWORD)GetTickCount();
    while ((DWORD)GetTickCount() - start < budget_ms) {
        PollControls();
        if (g_cvar_registered || g_cvar_state == 2u)
            return;
    }
    if (!g_cvar_registered)
        LogMsg(STAMP " controls: the client's Lua was not up inside the time this"
                     " rung waits, so the CVars were registered later, at the first"
                     " time this mod ran, or not at all: the addon's controls"
                     " depend on them");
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
        snprintf(g_modePath, sizeof g_modePath, "%s\\weapondraw-mod.mode", g_dir);
        snprintf(g_logPath, sizeof g_logPath, "%s\\weapondraw-mod.log.txt", g_dir);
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
