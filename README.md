# weapondraw.dll — the sheathe animation and sound, for the players you do not control

The 1.12.1 client moves a unit's weapons between its hands and its sheath two
ways: **at once** (the models jump, no animation, no sound) or **with the
sheathe animations**, and only the manual toggle ever asks for the animated
half. So the weapons of the player you control slide out with their sound, and
every other change — your own attack starts, the server writing a remote
player's sheathe byte — is a silent jump. This mod puts the client's own
animated path on those other changes: it changes one argument of one call, and
the client's own animation starters, its own `$SHL`/`$SHR` model events and its
own `PlaySheatheSound` do the rest. Nothing is simulated and no sound is played
by this DLL.

```
the server writes UNIT_FIELD_BYTES_2 (field 164) for a remote player
   -> 0x604c70, the watcher of the descriptor's server byte, calls the setter with instant 1
   -> weapondraw.dll's landing hands that call instant 0 instead
   -> the client's own AnimateSheatheChange: 90 HipSheath / 89 Sheath
   -> the sequence's $SHL / $SHR events -> OnSheatheEvent -> PlaySheatheSound
```

The same sheathe changes also take the quiver or ammo pouch off the body, and
the mod can refuse that unequip so the pouch stays on: see *The quiver's hide,
and the hook that keeps it*.

## The client's facts

From `benilla-re`, `systems/objectlayer/sheathing.md` and
`systems/objectlayer/unitanim.md`, and confirmed against the code of three real
`Build 5875` clients (see the table below). A unit's sheathe state is byte 0 of
`UNIT_FIELD_BYTES_2` (field 164): 0 away, 1 melee, 2 ranged. The client's own
copy is `unit+0xd40` with the one before it at `unit+0xd3c`, and the setter is
what writes them (`mov dword [esi+0xd40], ecx` at `0x611d64`, `mov dword
[esi+0xd3c], eax` at `0x611d6c`). The **server's copy is not on the unit**: it is
the descriptor's byte, `[[unit+0x110]+0x278]`, which the watcher loads as
`mov edx, [eax+0x110]` at `0x604c93` then `movzx ecx, byte [edx+0x278]` at
`0x604c99`, and the reconcile does the same pair at `0x5fe152` and `0x5fe158`.
Every weapon change goes through one setter:

```
0x611cf0(state, instant, send)
    refuses state 2 for a player whose class row is missing or carries a relic
    slot (Paladin, Shaman, Druid), refuses the state the unit is already in,
    refuses a unit with no body model;
    stores the new and the old state, sends CMSG_SETSHEATHED (0x1e0) for the
    ACTIVE PLAYER when `send` is set, and applies it:
        instant != 0  ->  ApplySheatheChange   0x611770   models move at once
        instant == 0  ->  AnimateSheatheChange 0x611b60   90 HipSheath for
                                                   sheathe types 3 and 7
                                                   (`1 << type & 0x88`), else
                                                   89 Sheath
```

Those animation sequences carry the `$SHL` and `$SHR` model events, which reach
`OnSheatheEvent` at `0x5ffb10(hand, bit)` — that handler re-attaches the hand's
weapon **and** calls `PlaySheatheSound` at `0x458530`. So the animation and the
sound are one path: getting the animation gets the sound.

The whole difference in the client is one line of the document: *"Only the
manual toggle plays the sheathe animations; every other change is at once."*
The toggle is `0x5eb480`, and its four call sites (`0x5eb65b`, `0x5eb673`,
`0x5eb681`, `0x5eb6a8`) are the only `instant 0` in the client. Its first two
gates are the active player and `IsClientControlled` at `0x5fa5f0`, so that
path is closed to every other unit by construction.

## The twelve sites

All twelve are calls of `SetSheatheState 0x611cf0(state, instant, send)`, and all
twelve pass `instant 1`, which is why the stock client puts the weapons away or
out at once. Two are reached on a register that carries the state, ten bake it as
an immediate; two of those ten keep their unit in `edi` rather than `esi`:

| site | inside | what reaches it |
| --- | --- | --- |
| `0x604ca7` | `0x604c70`, the watcher of the descriptor's byte `+0x278` | a remote player's weapon change: `call 0x468460` (GUID, mask 8) → `mov edx, [eax+0x110]` → `movzx ecx, byte [edx+0x278]` → `push 0 / push 1 / push ecx / mov ecx, eax / call 0x611cf0`. There is no player gate here at all, which is why this is what a remote player's change reaches |
| `0x5fe16e` | `0x5fdf80`, the animation reconcile | the code says why it is remote-only: at `0x5fe147` `mov ecx, esi` / `call 0x5fa6d0` (`IsActivePlayerUnit`) / `test al, al` / `jne 0x5fe173` skips the active player; then `mov ecx, [esi+0x110]` / `movzx eax, byte [ecx+0x278]` / `cmp [esi+0xd40], eax` / `je`, then `push 1 / push 1 / push eax / mov ecx, esi / call 0x611cf0` |

The ten others are one letter's group each, `t1`…`t5` inside the reconcile and
`o1`…`o5` in the places the client's own play makes a setter call. Their state is
an immediate, so the change cannot be picked off a register and the hook has to
stand on the site's first push instead of its last:

| letter | call | hook → resume | state | what reaches it |
| --- | --- | --- | --- | --- |
| `t1` | `0x5fdfb9` | `0x5fdfb1` → `0x5fdfb7` | `push 0` | `test byte ptr [ebx+8], 4` on the AnimationData row `ebx = [[0xc0e070] + edi*4]` |
| `t2` | `0x5fe073` | `0x5fe06b` → `0x5fe071` | `push 0` | after `call 0x5fe180`, `test byte ptr [ebx+8], 0x10` |
| `t3` | `0x5fe118` | `0x5fe110` → `0x5fe116` | `push 0` | `test al, 0x10` over `mov eax, [ebx+8]`, the other animation states |
| `t4` | `0x5fe0f9` | `0x5fe0f1` → `0x5fe0f7` | `push 1` | flag `0x4` and `lea ecx, [esi+0xc48] / call 0x47bf60 / or eax, edx` — an attack target |
| `t5` | `0x5fe13b` | `0x5fe133` → `0x5fe139` | `push 1` | `test al, 0x20` then `call 0x60ecb0` — the other weapon-flag draw |
| `o1` | `0x5ecd80` | `0x5ecd78` → `0x5ecd7e` | `push 1` | the melee attack start: the swing is armed and the attacker's state is set |
| `o2` | `0x62583a` | `0x625832` → `0x625838` | `push 1` | the attacker-state message a remote unit's play answers |
| `o3` | `0x6e5930` | `0x6e5928` → `0x6e592e` | `push 2` | a ranged spell cast by the unit itself |
| `o4` | `0x6e78f3` | `0x6e78eb` → `0x6e78f1` | `push 2` | the spell start reached from another caster's message — its caster is `edi` |
| `o5` | `0x60f34c` | `0x60f344` → `0x60f34a` | `push 2` | the ranged cast visual kit, also with the caster in `edi` |

`notes.md` §11 is the stow half of that table and §12 the draw half: the three
`t` sites that bake `push 0` are the away direction the server's byte never
brings, and the seven that bake `push 1` or `push 2` are the drawing direction the
server's byte brings only for the unit on screen.

The register-form sites, both five-byte hooks:

```
0x604ca0  6a 00      push 0     send     <- the hook's 5 bytes are these
0x604ca2  6a 01      push 1     instant    three pushes; pinned at install,
0x604ca4  51         push ecx   state      all seven bytes plus the call
0x604ca5  8b c8      mov ecx, eax   this  <- the landing's resume: untouched
0x604ca7  e8 <rel32> call 0x611cf0          <- untouched, the client's own

0x5fe167  6a 01      push 1     send     <- the hook
0x5fe169  6a 01      push 1     instant
0x5fe16b  50         push eax   state
0x5fe16c  8b ce      mov ecx, esi  this  <- resume
0x5fe16e  e8 <rel32> call 0x611cf0         <- untouched
```

The ten immediate-form sites share this shape, and their pushes are **six** bytes
because the third one carries an immediate, so the hook starts on the site's first
push and covers the third push's opcode instead:

```
0x5fe0f1  6a 01      push 1     send     <- the hook's 5 bytes: 6a 01 6a 01 6a
0x5fe0f3  6a 01      push 1     instant
0x5fe0f5  6a 01      push 1     state    <- its opcode is the fifth byte, its
0x5fe0f6  01             <.     immediate stays and is what the landing
0x5fe0f7  8b ce      mov ecx, esi  this    re-pushes; no walk reaches it as a
0x5fe0f9  e8 <rel32> call 0x611cf0         <- start, so it is never fetched
```

The two register-form sites and the ten immediate-form ones follow the same rule,
which is what lets one landing shape serve all twelve: `this` is the register the
site moves into `ecx` two bytes later — `eax` for the watcher, `esi` for the
reconcile and its eight sites, `edi` for the two spell sites reached from
another caster's message — and the state is the register the site pushes last or
the immediate it pushes, which the landing re-pushes from its own copy of the
site's pin rather than from the hole the hook left. So the landing reads both from
registers and from its table, never from `esp`.

```
0x604ca0  6a 00      push 0     send     <- the hook's 5 bytes are these
0x604ca2  6a 01      push 1     instant    three pushes; pinned at install,
0x604ca4  51         push ecx   state      all seven bytes plus the call
0x604ca5  8b c8      mov ecx, eax   this  <- the landing's resume: untouched
0x604ca7  e8 <rel32> call 0x611cf0          <- untouched, the client's own

0x5fe167  6a 01      push 1     send     <- the hook
0x5fe169  6a 01      push 1     instant
0x5fe16b  50         push eax   state
0x5fe16c  8b ce      mov ecx, esi  this  <- resume
0x5fe16e  e8 <rel32> call 0x611cf0         <- untouched
```

Both sites follow the same register rule, which is what lets one landing shape
serve both: `this` is the register the site moves into `ecx` two bytes later
(`eax` for the watcher, `esi` for the reconcile), and the state is the register
the site pushes last (`ecx`, `eax`). So the landing reads both from registers,
not from `esp`.

## The quiver's hide, and the hook that keeps it

The stock client also takes the quiver or ammo pouch off the body whenever the
weapons go back, and that unequip is the one thing this mod hooks that is not a
call of the setter. `UnequipCharacterSlot` at `0x478960` removes a body-slot
item from the character component -- `this` in `ecx`, the body slot as its one
stack argument -- and its slot-11 arm at `0x478a18` is the quiver's:
`cmp ebx, 0xb`, the model at `[esi+0x38]` into `ecx`, attachment `0x1a` into
`edx`, `call 0x47a380` to detach it, and the record at `[esi+0x4d4]` cleared.
The quiver is body slot 11 and nothing else: its record is found by
`FindItemByClass` (class 11) rather than by an equipment slot, the attach path
builds `Item\ObjectComponents\Quiver\` plus the record's model name and
attaches it at attachment 26, and there is no manual-unequip path to it -- the
only way the quiver leaves the body is this function.

It is unequipped from exactly four places, and all four are sheathe or ranged
changes, which is why hooking the function's entry covers every scenario the
stock client hides the quiver in:

| push | call | inside |
| --- | --- | --- |
| `0x611813` | `0x611815` | `0x611770`, ApplySheatheChange: the change out of state 2 to state 0 |
| `0x611ba6` | `0x611ba8` | `0x611b60`, AnimateSheatheChange: the same change, the animated half |
| `0x611f17` | `0x611f19` | `0x611e10`, RefreshRangedWeaponModel: the nonzero argument passed when the ranged state ends |
| `0x5def7f` | `0x5def81` | `0x5dee30`, OnVisibleItemChanged: the visible item of the ranged slot, offset `0x11`, changing |

The function has 39 callers in all; of the rest, the only one that can still
reach slot 11 is the loop at `0x5044b7` that clears slots 0 through 11 of a
DressUpModel's component, and the entry hook covers that one too. The hook is
the five-byte `E9` at the entry, over the seven-byte prologue
`55 8b ec 53 8b 5d 08`; the landing stores the body slot and the component in
two globals, calls the detour, and then either replays all seven bytes and
jumps back into the function at `0x478967` -- the stock unequip -- or answers
`ret 4` without touching the record or the attachment, and the quiver stays on.
The skip is safe in every scenario because the set path is self-cleaning: the
equip detaches attachment `0x1a` before it attaches the new quiver model, so an
old quiver is replaced cleanly at the next equip, and an unequip of a slot with
no record is already a no-op the stock function answers with its own cleanup.

The detour keeps the quiver only when the `sheatheQuiver` CVar says 1 -- the
addon's checkbox -- and never at rung `s`, where the whole run keeps the stock
behavior; the stats line's `quiver=` figure counts the unequips kept since the
install. There is no unit gating and no direction filter: the control is a
plain yes-or-no over every unequip of slot 11, which is what "in any scenario"
has to mean for a hook that stands at the function's own entry.

## Building

CMake (3.10+) plus an MSVC toolchain that can target 32-bit Windows, **and the
Windows SDK**: `<windows.h>` and the i686 import libraries (`kernel32.lib`,
`ntdll.lib`) are the SDK's, not the compiler's. A compiler alone answers
`C1083` at the first `#include` and `LNK1104` at every Win32 call, and
`build.py` names both missing files by name instead.

```
cmake --preset win32
cmake --build --preset release
python verify_dll.py build\Release\weapondraw.dll
```

`CMakePresets.json`'s `win32` preset carries `"architecture": "Win32"`; without
it CMake configures x64 and the result cannot load in the client, so `CMakeLists.txt`
stops that configure with a message rather than shipping a dead DLL.

Fallback, for a machine with MSVC but no CMake:

```
python build.py                    # finds cl, its include/lib trees: out\weapondraw.dll
python build.py --check            # compiles src/mod.c only, no link
```

`/TC` states the language (the `.def` exports the undecorated `Load` that the
loader resolves with `GetProcAddress(module, "Load")`; a C++ build mangles it),
`/MT` keeps the CRT static so the DLL imports only OS DLLs, and
`/NODEFAULTLIB:MSVCRT /MAP /INCREMENTAL:NO` keep the link honest. There is no
`/SUBSYSTEM:WINDOWS,5.0`: the x86 linker rejects it (`LNK4010 "invalid subsystem
version 5.0"`) and a 32-bit DLL already carries the subsystem the client loads.

## Files

| file | what it is |
| --- | --- |
| `src/mod.c` | the whole mod: the client's facts, the pinned windows, the two landing tables, the detours, the mode ladder, the logging and the exception instrument |
| `weapondraw.def` | the export list: one name, `Load` |
| `CMakeLists.txt` `CMakePresets.json` | the canonical 32-bit build |
| `build.py` | the no-CMake fallback: finds the compiler and the SDK trees by wildcard, names a missing install instead of leaving `LNK1104` to be guessed at |
| `verify_dll.py` | reads the tables and the slot defines out of `src/mod.c`, then checks them in the linked image: the detours' epilogues, the landings disassembled straight out of `.rdata`, the esp walk, the pins |
| `probe_hooksite.py` `probe_hooksite.local.txt` | the same pinned windows against a real `WoW.exe`: the bytes, capstone's instruction boundaries, and every E9/resume address proven to be an instruction start |
| `notes.md` | how the sites were found, and what was ruled out on the way |
| `addon\WeaponDraw\` | the debug addon: `/weapondraw` (`/sheathe` still answers), the window with its quiver checkbox, the readout frame, and the key bindings — what the mod's six CVars turn into in game |

## Hook contract

`weapondraw.dll` refuses, and logs why, rather than patching a client that is not
the build it was written for:

1. the nine-byte prologue of each hooked function, the quiver function's
   seven-byte prologue and nineteen-byte slot-11 arm, and the seven pinned bytes
   of each register-form call window or the eight pinned bytes of each
   immediate-form one, must match — a window that does not match refuses the
   whole install, since a hook cannot sit on a site the pins do not describe;
2. the byte at each site must be `e8`, and its `rel32` must resolve to the
   setter at `0x611cf0` — a pinned window whose call lands elsewhere is a
   different function that happens to look alike;
3. the landing page is `VirtualAlloc`'d with execute rights (a level, `0x40`,
   not a bit-or — `0x7` was refused with `GetLastError 0x57` in the sibling
   project), the five-byte `E9` is written only after `VirtualProtect` and read
   back with `memcmp`, and the page's permissions are restored;
4. `FlushInstructionCache` runs after the store, as the sibling project's patch
   path does.
5. the page is asked for once, before both hooks, so one launch has one landing
   page and one install line naming it — asking for it inside the hook path left
   two pages per launch and a hook pointing at the older one;
6. each landing is assembled with all five of its slots filled (detour, flag,
   unit, state, resume) and then read back out of the page it will be jumped
   into, and its resume slot must name the two bytes the hook left intact. An
   unfilled resume is a `ret` to address 0 inside the client's own function, the
   symptom a real client reported as `the instruction at "0x00000000"
   referenced memory at "0x00000000"`, and the read-back refuses it before any
   hook exists.

## Mode ladder (`weapondraw-mod.mode`, next to the `.dll`)

| letter | what runs |
| --- | --- |
| `n` | nothing is installed: the log, the pins and the refusal rules only |
| `s` | the landings install and run, and the stock `instant 1` is kept for everything: the store, the landing and the run-back alone, no behavior change |
| `a` | the hooks install and animate: the rung this mod is about |
| `f` | same as `a`; the shipping default when the mode file is absent |

After the rung, in any order:

- `w`, `c`, `t` and `o` say which sites install (the watcher, the reconcile's
  fallback, the reconcile's five forced-state sites, and the five the client's
  play makes — an attack start, an attacker-state message and three spell places;
  with none of the letters, all of them). Each of the ten forced-state sites is
  one letter's group, and they are named individually elsewhere as `t1`…`t5` and
  `o1`…`o5` — see *The twelve sites* below for what each one is. `t` and `o`
  matter on their own because they are the sites that carry the directions the
  server byte never reaches: three of the `t` sites are the away direction driven
  by the requested animation's weapon flags, and the other seven carry the
  drawing direction, driven by an attack or a spell — see `notes.md` §12;
- the direction the flag may change: nothing means both; `d` means only the
  weapon-drawing changes (state 1 melee and state 2 ranged), `z` means only the
  stowing ones (state 0). These are filters over the sites that were hooked: a
  direction whose every call site is unhooked still never animates, which is
  what `t` and `o` are for;
- the units the flag may change: nothing means player units the client does not
  control, which is the shipping set; `p` means every kind either site reaches
  (players, pets, creatures, totems); `k` means only the units whose player bit
  is clear;
- `h` skips a unit whose current health is at or below 0, which is what keeps
  a creature that is already dying from also playing a sheathe animation over
  its death animation. A unit whose health cannot be read is animated: the
  gate would rather animate than silently swallow a change;
- `#1,8,11` restricts the units to those class ids — the client's `ChrClasses`
  row indexes, the byte the setter reads at `[[unit+0x110]+0x79]` at `0x611d12`
  before its relic test: `1` warrior, `2` hunter, `3` paladin, `4` rogue,
  `5` priest, `7` shaman, `8` mage, `9` warlock, `11` druid;
- `x40` caps how many **different** units one launch is given the animation,
  counted by unit pointer so one unit that sheathes ten times is still one unit,
  and the rest keep the stock at-once change; `x0`, the default, is no cap. A
  crowded city with a cap is how the frame time is kept down, and a small cap is
  how a suspected crash is reproduced with less going on;
- `v` turns the diagnostic logging on;
- `q` turns the in-game CVar controls off: the mod never calls the client's
  CVar lookup or register and never writes into a CVar, so the mode file is the
  whole setting and a run can be read as "hooks only". See *Honest limits* for
  why that letter exists.

So `a` animates every site for player units in both directions, `aw` only the
watcher — which is a draw-only run, because the watcher is the server's byte
change and that only ever draws —, `at` the reconcile's forced sites alone,
`ao` only the ones the client's play makes, `atv` the forced sites with a line
per change, and `ac#1,8,11x40` the reconcile for warriors, mages and druids,
forty units at most. The selection a run is using is named in both the mode line
and the install line — sites, kinds, direction, the alive gate, class ids and
cap — so a report says which units the run was even allowed to touch. A letter
that is not one of these is an error, and the log names it with the whole order
it expects: rung, then `w`, `c`, `t`, `o`, then `p`, `k`, `v`, `q`, `d`, `z`,
`h`, then `#ids` and `x<n>`.

The ladder is three rungs deep on purpose: `n` says whether the pins are true of
this client at all, `s` says whether the store, the landing and the run-back
survive a real sheathe change with the behavior untouched, and `a` is where the
flag changes.

The quiver's hook is the one hook the ladder has no letter for: it installs on
every rung that installs hooks -- `s`, `a` and `f` -- and rung `n` checks its
pins without hooking it, but the mode file never says what it does: the
`sheatheQuiver` CVar decides, and rung `s` keeps the stock hide whatever the
control says.

## Logging (`weapondraw-mod.log.txt`, next to the `.dll`)

One install line names the rung, the two register-form hook sites (the watcher and
the reconcile's fallback at their real addresses) and the twelve-site selection as
its letters; the ten forced-state sites then get one line each, because ten
addresses in one sentence do not read against a disassembler, and each of those
lines names the site's letter, its own address and the address its hook sits on —
which for these sites is the site's first push, eight bytes before its call.
Refusals (pinned bytes that do not match, the `E8` that resolves elsewhere, a
landing store that did not land, `VirtualAlloc` or `VirtualProtect` refusing)
are on every level, and each one names the site by address rather than by a
letter, because twelve sites no longer fit in a `w`/`c`. With `v`, the per-change
lines name the site, the unit and the state the landing really was handed, so a
change can be matched against a crash report, and "the landing runs
but the animation does not" separates from "the landing never runs". `LogTally`
prints the visit count, the last visit's site as an address, the letters of the
sites whose resumed calls were last handed the animation rather than the stock
at-once change, and what the unit gates decided — how many units were refused by
the kind gate, by the class list, by the cap, because the change was the other
direction and because the unit was at or below 0 health, plus how many different
units were given the animation — at the end of the install and every 256 times a
landing ran afterwards, so a long run can be read from its tail. The same
counts are the stats line's `refused=`, and its `flags=` is the same letters.
`TrimLogFile` cuts the file to its newest 64 KB once it passes 512 KB, on a line
boundary, so the previous launch's install line is still there to compare a new
run against.

The vectored exception handler (`AddVectoredExceptionHandler`, resolved from
kernel32 at runtime) prints the site, unit and state the landings last held
beside the three sheathe words at their real bases: the descriptor's server byte
at `[[unit+0x110]+0x278]` and the unit's own `unit+0xd3c` and `unit+0xd40`, each
read through `ReadProcessMemory` on our own process so a wild `unit` or a wild
descriptor pointer cannot raise a second fault inside the handler. A word that
cannot be read is printed as `unreadable` rather than as a number the handler
made up, and a `current` that is not one of the three states is called out
separately. It returns `EXCEPTION_CONTINUE_SEARCH`, so the client's own reporter
still writes its usual `Errors\*.txt` afterwards.

## In-game controls (`sheatheLoaded`, `sheatheAnim`, `sheatheUnits`, `sheatheStats`, `sheatheNote`, `sheatheQuiver`)

A 1.12 addon has exactly one way to reach a `.dll`: the CVar. Its Lua cannot call
an exported function and cannot open a file, and `SetCVar` is the only thing an
addon writes that a `.dll` can read back. So the `.dll` registers the CVars
itself, with the client's own `RegisterCVar` at `0x63db90` about a second after
the client's Lua has been up — registering from the `.dll` and not from the addon
is what lets the addon ask "is this mod loaded" at all, because `GetCVar` of a
name the client never registered raises a Lua error, and it is what makes the
game's Defaults button answer with this mod's own values. `comfyatmosphere` is
the working shape of that contract on this very client and its pins are copied
here: `0x63dec0` the lookup, `0x63db90` the register, `0xc4edb8` the table's hash
mask (still `-1` until the table exists), `0x7040d0` the Lua state getter over
`0xceef74`, and the value string at `+0x20` in the CVar struct, re-read every
poll because `SetCVar` replaces the string.

**The convention those two functions are called with, and the one thing that was
wrong at first.** Both take the *name in `ecx`*, not on the stack. The lookup's
own first instructions are `cmp dword [0xc4edb8],-1 / push ebx / push esi / push
edi / mov edi,ecx` — it sets no frame and reads no `[ebp+…]` at all, and both of
its exits are a plain `ret` (`c3`), so it takes **zero** stack arguments. The
register is the same shape plus `mov [ebp-4],edx` for the help string, six DWORDs
at `[ebp+8]`..`[ebp+0x1c]` and a closing `ret 0x18` (`c2 18 00`) that pops exactly
those six. A plain cdecl C call gives
neither half: it parks the name on the stack and leaves `ecx` at whatever the
previous instruction left, and both functions hand that `ecx` to the client's
hashing helper at `0x64b3f0`, whose first act is `mov esi,[ebp+8] / movzx
eax,byte [esi]` — with `ecx` 0 that reads address 0, which is the crash the
first two in-game runs reported (see `notes.md` §10). `src/mod.c` therefore
declares the two pins as `__fastcall` typedefs, MSVC's spelling of
ecx/edx-plus-stack, and the shipped image's calls read back as the client wants:

```
0x10003264  mov ecx, [name]        0x100032a1 mov ecx, [name]
0x100032a8  xor edx, edx                 push 0 / push 0 / push 9 / push 0
0x1000326b  call eax                     push <default> / push 0
                                          mov eax, 0x63db90 / call eax
                                          (nothing after: the callee's ret 0x18 cleans)
```

| CVar | direction | what it is |
| --- | --- | --- |
| `sheatheLoaded` | read by the addon | `1`: its only purpose is to exist, so the addon's probe can tell "the mod is loaded and its channel registered" from "the mod is not there" |
| `sheatheAnim` | read by the mod | `1` or `0`: whether the flag may change this run. The rung's only live part — a run that is installed can still be told to keep the stock at-once change, from in game |
| `sheatheUnits` | read by the mod | the mode file's own grammar, minus the rung and the sites: `p`, `k`, `v`, `q`, `d`, `z`, `h`, `#1,8,11`, `x40` (see `notes.md` §11 for what the direction and the alive gate are for, and §12 for the draw sites). Site letters are not accepted here — which sites get hooked is a choice the install already made. Empty means "back to what the mode file asked for", which the mod keeps as a snapshot |
| `sheatheStats` | written by the mod | the run's whole state, one padded line: `mode=;hooks=;anim=;quiver=;units=;visits=;refused=;different=;flags=;lua=;page=;controls=`. `hooks=` is the letters of the sites that installed, `w`, `c`, `t1`…`t5` and `o1`…`o5` concatenated, and `-` when none was; `quiver=` is a tally, not a state: how many unequips of the quiver the mod has kept since the install; `refused=` is kind,class,cap,direction,dead; `flags=` is the same letters, only for the sites whose resumed call was last handed the animation rather than the stock at-once change, `-` when none |
| `sheatheNote` | written by the mod | one line at a time, `<number> <text>`: the number only moves when there is something new to say, so the addon can tell a new note from the same one |
| `sheatheQuiver` | read by the mod | `1` or `0`: whether the stock unequip of the quiver or ammo pouch runs. `1` keeps the quiver on the body whenever the weapons go back, `0` lets the stock client hide it. The addon's checkbox and `/weapondraw quiver on|off` set it, and the mode file cannot: it is the one control with no rung letter |

The two written channels are filled **inside the client's own string**, in place,
and only while that string is still the width it was registered with — 400 and
200 characters. That is why the reads and writes go through
`ReadProcessMemory`/`WriteProcessMemory` on our own process rather than a bare
dereference: this file is built without `/EHa`, so a bare read of an address that
stopped being there would fault inside the sheathe machinery, and the length of a
wild pointer's string must not decide how many bytes get written. The client saves
a CVar to `Config.wtf` once it differs from its registered default and reads a
saved one back trimmed, so from the second login on those two strings come back
short: the mod then refuses to write them and says so once in the log
(`controls: the sheatheStats string holds 137 characters, not the 400…`), and the
addon's `Channel` hands the width back with `SetCVar` so the next poll writes a
line again.

The controls are read at the moment a sheathe change happens, because the mod has
no per-frame hook — it hooks the sheathe machinery, not the renderer. That is why
every control here takes effect at the **next** change, and why `addon\WeaponDraw\`
is built around the landing counter rather than around a button: a crowded city
answers in milliseconds and a lone stand answers never, which is the same fact the
log's "the landings ran N times" line carries.

Two kinds of letter cannot come from this channel: `q`, "no in-game controls
at all", and the site letters `w`, `c`, `t` and `o`. The in-game control is carried
by the client CVar calls themselves, so a `q` that arrived through it would switch
off the thing that carries it and leave the run with no way back; and which sites
get hooked is a decision the install already made — the hooks are written once, at
load, and the channel is read at the next sheathe change, so a letter that arrived
there could not unhook anything anyway. Either kind in `sheatheUnits` is logged as
"the letter … is not a rung or a site or a unit or a direction or a condition" and
the selection is left alone, so the only way to ask for hooks-only or for one
machinery's forced-state sites only is to put the letters in `weapondraw-mod.mode`
before the run starts — which is also why the stats line's `controls=` figure and
its `hooks=` letters are the ones that name what a run actually had.

## What this machine produces

Both build paths were run and both images verified:

```
build\Release\weapondraw.dll  159744 bytes  imagebase 0x10000000  machine 0x14c
out\weapondraw.dll            159232 bytes  imagebase 0x14000000  machine 0x14c
   export Load at RVA 0x2310 / 0x2250 (ordinal 1)   imports: kernel32.dll only
   k_landing_watcher   38 bytes in .rdata, tail c3
   k_landing_reconcile 38 bytes in .rdata, tail c3
   k_landing_forced    43 bytes in .rdata, tail c3, laid out ten times in the
                                            landing page at 128 + 64*k, 128..704,
                                            with the predicate stub at 768
   k_stub_active       11 bytes in .rdata, tail e9 to the client's IsActivePlayerUnit
   k_landing_quiver    48 bytes in .rdata, tail c2 04 00, at landing-page offset
                                            779, right after the predicate stub
                                            -- the last thing the page holds
   esp walk, the three setter tables: pushal pushfd mov mov mov call popfd popal
                                            push push push push ret, -16 after
                                            the last ret
   esp walk, the quiver table: pushal pushfd mov mov mov mov call test jne
                                            popfd popal push mov push mov jmp
                                            popfd popal ret -- the test sits on
                                            the detour's answer before any pop,
                                            because popal restores eax, and the
                                            jne's target is the skip's own
                                            popfd/popal/ret 4 while the
                                            fall-through replays the copied
                                            prologue and jmps back into the
                                            function
   DetourWatcher / DetourReconcile / DetourQuiver / DetourForced0 … DetourForced9
     epilogues: plain c3 ret, no stack-slot read at or past [ebp+8] in any body
   pins: k_watcher_prologue (9 bytes) k_watcher_call (7) k_reconcile_prologue (9)
     k_reconcile_call (7) k_stow_call k_draw_melee_call k_draw_ranged_call
     k_draw_ranged_edi_call (8 each), each present in exactly one section, and
     the quiver's two: k_quiver_prologue (7) in two -- the landing's own copy in
     .rdata and a coincidence inside the DLL's own code -- k_quiver_slot11 (19)
     in exactly one
```

The landings are 38 bytes for the two register-form sites and 43 for the one table
the ten forced sites share, and `verify_dll.py` re-derives their stack balance from
the linked image rather than from the comment: the landing is entered with the
caller's own `esp = S` (the site's own pushes have not happened yet),
`pushad`/`pushfd` take it to `S-36`, the zero-argument callee returns it there,
`popfd`/`popad` close the window at `S`, the three arguments go back at `S-12`,
the resume address at `S-16`, and `ret` returns to the site's own next
instruction with `esp = S-12` — so the client's own `E8` then pushes its return
address at `S-16`, exactly where the stock code would have put it. The forced
landing is 5 bytes longer because its state is an immediate the site baked
(`mov dword ptr [state], imm32` where the other two push a register) and because
it re-pushes the site's own two `push 1` immediates rather than leaving them in a
register, and it carries one more slot than the other two, the modrm of the unit
store, because two of the ten sites keep their unit in `edi`. The detours take no
arguments for the same reason: with no stack parameters there is nothing to clean,
so the epilogue can only be a plain `ret` and no `add esp,N` in the landing can
disagree with the compiler's choice.

The quiver landing walks a different stack because it is not entered through a
`call` whose arguments have to be re-pushed: the hook's `E9` jumped here, so at
its first byte `esp = S` with the return address at `[S]` and the body slot at
`[S+4]`. `pushad`/`pushfd` take it to `S-36`, the slot is read back from
`[esp+0x28]` — `S+4` again — the zero-argument `DetourQuiver` answers, and
`popfd`/`popad` close the window at `S` with every register back. From there the
two paths differ only in who pops what: the skip answers `ret 4`, which pops the
return address and the slot argument and lands at `S+8`, exactly the stack the
stock function's own `ret 4` would have left; the run path replays the seven
prologue bytes the hook covered and jumps back into the function at `0x478967`,
where the stock prologue's pushes and the function's own pops and `ret 4` do the
rest.

## Install

Put `weapondraw.dll` in the client's folder and name it in `dlls.txt` (VanillaFixes
loads it this way: its `VfPatcher` injects the listed DLLs and calls their
exported `Load` on the main thread later). `DllMain` installs nothing, so a
loader that never calls `Load` leaves no log lines at all — which is what a run
with no log means.

The debug addon is separate: copy `addon\WeaponDraw` into the client's `AddOns`
folder next to `WoW.exe`, so the client finds `WeaponDraw\WeaponDraw.toc`. It
does nothing the mod is not already doing — it turns the mod's six CVars into a
`/weapondraw` command (`/sheathe` still answers), the window with its quiver
checkbox, a readout and key bindings, and it pads the two written
channels back to the width the mod writes into. With the addon absent, the mode
file is the whole setting and the log is the whole readout.

`Load` returns 0 when the mod is installed and non-zero when it refused.

A run worth reporting names the mode file it used, because the letters decide what
the run was even allowed to do:

- `aq` — every site, the flag allowed to change, and **no in-game controls at all
  (zero client CVar calls)**. This is the run that answers whether the channel is
  involved: `aq` animates and `a` crashes names the channel, `aq` crashes names
  the hooks;
- `av` — the same with the log's per-change lines, so a crash report can be
  matched to the site, unit and state the landing was holding when it died;
- `aw` and `ac` — one landing each, which is how a fault is narrowed to the
  watcher or the reconcile's fallback. `aw` is also the draw-only run: the watcher
  is the server's byte change, and that only ever draws, so a run that animates
  with `aw` has never had a stow site hooked;
- `at` and `ao` — one machinery's five forced sites only, which are the runs that
  answer which of the two gets the animation on its own: `at` is the reconcile's,
  three of them the away direction driven by the animation's weapon flags and
  two of them the drawing one, and `ao` is the five the play makes, all of them
  the drawing one. `at` is also the run that decides whether the away direction
  animates at all, since the server's byte never brings it; `atz` asks for the
  reconcile's forced sites and nothing but the stowing direction, and `ad` asks
  for every hooked site but only the drawing changes, so on `ac` it draws and
  never stows;
- `f` and `s` — the rungs below animation: pins only, and store plus run-back with
  the behavior untouched.

With the addon in, `/weapondraw probe` prints the figures the log's install line and
stats line carry, and the stats line's `controls=` figure is what says whether the
run even had the in-game channel — `1` registered it, `0` means the mode file asked
for none and the addon's controls did nothing.

## Checked against real clients

Three `WoW.exe` copies on this machine carry the banner `Build 5875 (Sep 19 2006
20:32:39)` and were checked with `probe_hooksite.py`, which exits 0 for all three
and ends with `clients 3  distinct pinned windows 23 of 23`:

```
I:\code\wow\turtle\1_17_2\tools\SetupScript\Patch_1.17.0\WoW.exe
   4,907,008 bytes  sha256 9013b0c0f1fcfe200b8556d276c86d03e419597be1c42d660ebf43c3f38adc6e
I:\code\wow\turtle\1_17_2\tools\SetupScript\Patch_1.17.1\WoW.exe
   4,907,008 bytes  sha256 cb1f3b12d7ee88ffc302855fff940a5ca34f96d910ea0b8a55b18d3eef9319dd
G:\Games\twmoa_1181\WoW.exe
   4,907,008 bytes  sha256 43a397a8e413bfbd2d43012d9c3ed59662baf099fc93c88f95f1a686f9efa07b
   imagebase 0x400000  .text va 0x1000 = file 0x1000, size 0x3fe000
```

For all three, every pinned window matched: the nine-byte prologues of `0x604c70`,
`0x5fdf80` and the setter, the seven-byte call windows at `0x604ca0` and
`0x5fe167`, and the eight-byte ones at all ten forced-state sites — `0x5fdfb1`,
`0x5fe06b` and `0x5fe110` for the three that bake `push 0`, `0x5fe0f1` and
`0x5fe133` for the two that bake `push 1`, `0x5ecd78` and `0x625832` for the two
the play reaches with `push 1`, and `0x6e5928`, `0x6e78eb` and `0x60f344` for the
three that bake `push 2`. The last two of those windows end in `8b cf`, the
`mov ecx, edi` the two spell sites reached from another caster's message use, and
each of the twelve sites' `E8` resolves to the setter at `0x611cf0`. The quiver's
function carries two pins of its own: the seven-byte prologue at `0x478960` and
the nineteen-byte slot-11 arm at `0x478a18`, whose `E8` resolves to the detach at
`0x47a380`. The hook stands at the function's own entry, so there is no resume
sweep for it the way there is for the twelve: the seven pinned bytes decode to
exactly four instructions, and the resume at `0x478967` is the byte after them,
which is the pin's own proof of the boundary. Capstone
proves that the hook address, the resume address and the call address are
instruction starts in every one of the eight functions, so the five-byte
overwrite cannot begin in the middle of an instruction: in the reconcile the walk
from `0x5fdf80` over `0x230` bytes contains
`0x5fe167 0x5fe16c 0x5fe16e`, `0x5fdfb1 0x5fdfb7 0x5fdfb9`,
`0x5fe06b 0x5fe071 0x5fe073`, `0x5fe110 0x5fe116 0x5fe118`,
`0x5fe0f1 0x5fe0f7 0x5fe0f9` and `0x5fe133 0x5fe139 0x5fe13b`; the five play
sites are walked from the `ret` that ends the function before them, since a `ret`
is an instruction end both the loader and the processor agree on, starting at
`0x5eccce`, `0x625518`, `0x6e5784`, `0x6e748a` and `0x60ecf6` — the byte after the
`ret` at `0x5ecccd`, `0x625517`, `0x6e5783`, `0x6e7489` and `0x60ecf5`.

The ten immediate-form sites need the wider window because their third argument
is an immediate: their three pushes are six bytes, not five, so the `E9` stands on
the site's first push and covers `6a 01 6a 01 6a` — the byte the third push's
immediate leaves behind is never an instruction start, which is what the walk
says, and the resume is the site's own `mov ecx,<this>` two bytes before its call.

`.text` compared byte by byte: the 1.17.1 copy differs from the 1.17.0 copy in
**one run of one byte**, at `0x5b2122` (`9e` against `bc`). The `G:\Games\twmoa_1181`
copy — the one the mod was actually installed on — differs in **68 runs, 305 bytes
altogether**, and those are other mods' work: `E9` jumps into other mods' code,
`90` padding, and `CC`-filled slots that have been filled in. What matters is that
none of them falls inside any function the mod reads: the probe sweeps the whole
span `0x5fa6d0..0x611d6c`, which covers `IsActivePlayerUnit`, the two register-form
hook sites and the setter with its refusal gates, it sweeps the five functions
the play sites sit in — from `0x5eccce` over `0x140` bytes, `0x625518` over `0x400`,
`0x6e5784` over `0x300`, `0x6e748a` over `0x500` and `0x60ecf6` over `0x700` — and
it sweeps the quiver's own function, `0x478960` over `0x140` bytes, entry to its
`ret 4` — and no difference is inside any of them. So this mod's five bytes at each
of the twelve sites and at the quiver's entry are the only ones anyone has taken
there.

## Honest limits

- These three copies are the build the mod is written for, but they are **not
  byte-identical to a stock retail `WoW-1.12.1.5875.exe`**: they are 4,907,008
  bytes against the reference copy's 4,775,986, and the extra is sections a stock
  copy does not carry (`.sxdata`, `.rsrc`, `.tdata`). The mod is gated on the
  bytes at the hook sites, not on file size or hash, so a stock copy whose sites
  match installs; one whose sites do not refuses and says which window
  disagreed.
- The current image, with all twelve sites, has not been watched in game yet. What
  has been watched is the image one step before it, the one that carried the
  `__fastcall` CVar fix and hooked the watcher, the reconcile's fallback and the
  three forced stows: the user watched it animate **and play the sheathe sound**
  for the units the client does not control, in both directions — the away one
  through the stows — and `aw` alone animated nothing, and reported that a unit
  it was told to attack drew its weapon at once with no animation, which is the
  report §12 reads. The two crashes an earlier image reported are diagnosed and
  fixed in this source: the landing's unfilled return slot (`notes.md` §7) and
  the CVar helpers' calling convention, whose fault was at `0x64b3fd` reading
  `0x00000000` (§10). Nothing about the seven drawing sites has been watched, so
  `ao` and `a` are the runs that decide whether an attack or a spell animates the
  draw, and a crash report after one of them names the play hooks rather than the
  channel or the stows.
- The quiver's keep has not been watched in game yet either. The hook stands at
  the entry of the function, so every unequip of slot 11 passes through the
  detour, but the watch that would prove it is the stats' `quiver=` figure moving
  while the checkbox is ticked, and a weapon change that takes the pouch off with
  the checkbox off and leaves it on with the checkbox ticked.
- The direction is a property of the call site, not of the flag: a change is
  animated only where a hooked setter call hands it `instant 0`, and the setter
  has several call sites. `d` and `z` are filters over what is already hooked and
  cannot reach a site that was not hooked, which is why the stow letters `t`
  exist at all. The run that showed the asymmetry: the watcher's landing visited
  several times with `state 1` and the fallback's visited with `state 0`, while a
  remote player that put its weapon away animated nothing — the away change never
  came near the fallback.
- The reconcile hook fires whenever an animation is requested, so rung `a` animates
  a remote player at animation-request time as well as at the server's byte
  change; whether that is the moment a given client's own animation policy wants
  is a question for a run, not something these files settle.
- The stats and note channels stop being writable on a client that has no addon:
  the client saves a CVar to `Config.wtf` once it differs from its registered
  default and reads the saved one back trimmed, so from the second login on those
  strings are shorter than 400 and 200 and the mod refuses to write into them. The
  log says why once per channel, and `addon\WeaponDraw\` pads them back. The two
  control CVars (`sheatheAnim`, `sheatheUnits`) have no such limit: the mod only
  reads them.
- State 2 (ranged) stays refused for Paladin, Shaman and Druid, because that is
  the setter's own rule — the class test `mov eax,[esi+8]` / `mov edx,[eax+8]` /
  `shr edx,4` / `test dl,1` and the relic-slot test `cmp dword [eax+0x40],0` are
  the setter's, and none of it is reproduced here.
- The mode file is read by exact name, `weapondraw-mod.mode` beside the `.dll`, and
  a report's first line says which file was looked for. A real client showed the
  trap this leaves: its folder carried a file with the name spelled differently,
  and the log said `no mode file (G:\Games\twmoa_1181\weapondraw-mod.mode), so this
  is the default rung f`, so the run behind it was the shipping default rather
  than what that file said. A letter that never arrives is a letter that never
  applied, so a run that animates nothing to report starts by checking this line.
- A crash report from a client that carries other `.dll` mods is not automatically
  this mod's: the module list in the report says which image the faulting
  instruction belongs to. The last such report read here faulted at
  `0x5cfb3aad`, and the module map puts that at **ShadowMaps.dll + 0x33AAD**, a
  different mod's code, while this mod's own image sat at
  `0x5cf80000..0x5cfa8000` — the handler line's site, unit and state were still
  this run's, so they name the change that was in flight, not the code that died.
  Reporting a fault means naming both: the instruction address and the module it
  is in.
