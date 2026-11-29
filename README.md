# sheathe.dll — the sheathe animation and sound, for the players you do not control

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
   -> sheathe.dll's landing hands that call instant 0 instead
   -> the client's own AnimateSheatheChange: 90 HipSheath / 89 Sheath
   -> the sequence's $SHL / $SHR events -> OnSheatheEvent -> PlaySheatheSound
```

## The client's facts

From `benilla-re`, `systems/objectlayer/sheathing.md` and
`systems/objectlayer/unitanim.md`, and confirmed against the code of two real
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

## The two hooks

Both are setter calls for units the client has already decided are not the one
you control, and both pass `instant 1`:

| site | inside | what reaches it |
| --- | --- | --- |
| `0x604ca7` | `0x604c70`, the watcher of the descriptor's byte `+0x278` | a remote player's weapon change: `call 0x468460` (GUID, mask 8) → `mov edx, [eax+0x110]` → `movzx ecx, byte [edx+0x278]` → `push 0 / push 1 / push ecx / mov ecx, eax / call 0x611cf0`. There is no player gate here at all, which is why this is what a remote player's change reaches |
| `0x5fe16e` | `0x5fdf80`, the animation reconcile | the code says why it is remote-only: at `0x5fe147` `mov ecx, esi` / `call 0x5fa6d0` (`IsActivePlayerUnit`) / `test al, al` / `jne 0x5fe173` skips the active player; then `mov ecx, [esi+0x110]` / `movzx eax, byte [ecx+0x278]` / `cmp [esi+0xd40], eax` / `je`, then `push 1 / push 1 / push eax / mov ecx, esi / call 0x611cf0` |

Each hook covers the five bytes of the site's three argument pushes, leaves the
site's two-byte `mov ecx,<this>` and its own `E8` alone, and hands that call
back with only `instant` changed:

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

## Building

CMake (3.10+) plus an MSVC toolchain that can target 32-bit Windows, **and the
Windows SDK**: `<windows.h>` and the i686 import libraries (`kernel32.lib`,
`ntdll.lib`) are the SDK's, not the compiler's. A compiler alone answers
`C1083` at the first `#include` and `LNK1104` at every Win32 call, and
`build.py` names both missing files by name instead.

```
cmake --preset win32
cmake --build --preset release
python verify_dll.py build\Release\sheathe.dll
```

`CMakePresets.json`'s `win32` preset carries `"architecture": "Win32"`; without
it CMake configures x64 and the result cannot load in the client, so `CMakeLists.txt`
stops that configure with a message rather than shipping a dead DLL.

Fallback, for a machine with MSVC but no CMake:

```
python build.py                    # finds cl, its include/lib trees: out\sheathe.dll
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
| `sheathe.def` | the export list: one name, `Load` |
| `CMakeLists.txt` `CMakePresets.json` | the canonical 32-bit build |
| `build.py` | the no-CMake fallback: finds the compiler and the SDK trees by wildcard, names a missing install instead of leaving `LNK1104` to be guessed at |
| `verify_dll.py` | reads the tables and the slot defines out of `src/mod.c`, then checks them in the linked image: the detours' epilogues, the landings disassembled straight out of `.rdata`, the esp walk, the pins |
| `probe_hooksite.py` `probe_hooksite.local.txt` | the same pinned windows against a real `WoW.exe`: the bytes, capstone's instruction boundaries, and every E9/resume address proven to be an instruction start |
| `notes.md` | how the sites were found, and what was ruled out on the way |

## Hook contract

`sheathe.dll` refuses, and logs why, rather than patching a client that is not
the build it was written for:

1. the nine-byte prologue of each hooked function, and the seven pinned bytes of
   each call window, must match;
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

## Mode ladder (`sheathe-mod.mode`, next to the `.dll`)

| letter | what runs |
| --- | --- |
| `n` | nothing is installed: the log, the pins and the refusal rules only |
| `s` | the landings install and run, and the stock `instant 1` is kept for everything: the store, the landing and the run-back alone, no behavior change |
| `a` | the hooks install and animate: the rung this mod is about |
| `f` | same as `a`; the shipping default when the mode file is absent |

After the rung, in any order:

- `w` and `c` say which site installs (the watcher, the reconcile's fallback;
  with neither letter, both);
- the units the flag may change: nothing means player units the client does not
  control, which is the shipping set; `p` means every kind either site reaches
  (players, pets, creatures, totems); `k` means only the units whose player bit
  is clear;
- `#1,8,11` restricts the units to those class ids — the client's `ChrClasses`
  row indexes, the byte the setter reads at `[[unit+0x110]+0x79]` at `0x611d12`
  before its relic test: `1` warrior, `2` hunter, `3` paladin, `4` rogue,
  `5` priest, `7` shaman, `8` mage, `9` warlock, `11` druid;
- `x40` caps how many **different** units one launch is given the animation,
  counted by unit pointer so one unit that sheathes ten times is still one unit,
  and the rest keep the stock at-once change; `x0`, the default, is no cap. A
  crowded city with a cap is how the frame time is kept down, and a small cap is
  how a suspected crash is reproduced with less going on;
- `v` turns the diagnostic logging on.

So `a` animates both sites for player units, `aw` only the watcher, `akv` only
the creatures with per-change lines, and `ac#1,8,11x40` the reconcile for
warriors, mages and druids, forty units at most. The selection a run is using is
named in both the mode line and the install line — kinds, class ids and cap — so
a report says which units the run was even allowed to touch. A letter that is
not one of these is an error, and the log names it.

The ladder is three rungs deep on purpose: `n` says whether the pins are true of
this client at all, `s` says whether the store, the landing and the run-back
survive a real sheathe change with the behavior untouched, and `a` is where the
flag changes.

## Logging (`sheathe-mod.log.txt`, next to the `.dll`)

One install line names the rung, both hook sites, the setter, the toggle and the
logging level: that is the line a clean run writes. Refusals (pinned bytes that
do not match, the `E8` that resolves elsewhere, a landing store that did not
land, `VirtualAlloc` or `VirtualProtect` refusing) are on every level. With `v`,
the per-change lines name the site, the unit and the state the landing really was
handed, so a change can be matched against a crash report, and "the landing runs
but the animation does not" separates from "the landing never runs". `LogTally`
prints the visit count, the flag the resumed calls got, and what the unit gates
decided — how many units were refused by the kind gate, by the class list and by
the cap, and how many different units were given the animation — at the end of
the install and every 256 times a landing ran afterwards, so a long run can be
read from its tail.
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

## What this machine produces

Both build paths were run and both images verified:

```
build\Release\sheathe.dll  142848 bytes  imagebase 0x10000000  machine 0x14c
out\sheathe.dll            142336 bytes  imagebase 0x14000000  machine 0x14c
   export Load (ordinal 1)          imports: kernel32.dll only
   k_landing_watcher   38 bytes in .rdata, tail c3
   k_landing_reconcile 38 bytes in .rdata, tail c3
   k_stub_active       11 bytes in .rdata, tail e9 to the client's IsActivePlayerUnit
   esp walk: pushal pushfd mov mov mov call popfd popal push push push push ret
   DetourWatcher / DetourReconcile epilogues: plain c3 ret, no frame read at or
                                            past [ebp+8] in either body
```

The landings are 38 bytes each and `verify_dll.py` re-derives their stack
balance from the linked image rather than from the comment: the landing is
entered with the caller's own `esp = S` (the three pushes have not happened yet),
`pushad`/`pushfd` take it to `S-36`, the zero-argument callee returns it there,
`popfd`/`popad` close the window at `S`, the three arguments go back at `S-12`,
the resume address at `S-16`, and `ret` returns to the site's `mov ecx,<this>`
with `esp = S-12` — so the client's own `E8` then pushes its return address at
`S-16`, exactly where the stock code would have put it. The detours take no
arguments for the same reason: with no stack parameters there is nothing to
clean, so the epilogue can only be a plain `ret` and no `add esp,N` in the
landing can disagree with the compiler's choice.

## Install

Put `sheathe.dll` in the client's folder and name it in `dlls.txt` (VanillaFixes
loads it this way: its `VfPatcher` injects the listed DLLs and calls their
exported `Load` on the main thread later). `DllMain` installs nothing, so a
loader that never calls `Load` leaves no log lines at all — which is what a run
with no log means.

`Load` returns 0 when the mod is installed and non-zero when it refused.

## Checked against real clients

Two `WoW.exe` copies on this machine carry the banner `Build 5875 (Sep 19 2006
20:32:39)` and were checked with `probe_hooksite.py`, which exits 0 for both:

```
I:\code\wow\turtle\1_17_2\tools\SetupScript\Patch_1.17.0\WoW.exe
   4,907,008 bytes  sha256 9013b0c0f1fcfe200b8556d276c86d03e419597be1c42d660ebf43c3f38adc6e
I:\code\wow\turtle\1_17_2\tools\SetupScript\Patch_1.17.1\WoW.exe
   4,907,008 bytes  sha256 cb1f3b12d7ee88ffc302855fff940a5ca34f96d910ea0b8a55b18d3eef9319dd
   imagebase 0x400000  .text va 0x1000 = file 0x1000, size 0x3fe000
```

For both, every pinned window matched: the nine-byte prologues of `0x604c70`,
`0x5fdf80` and the setter, the seven-byte call windows at `0x604ca0` and
`0x5fe167`, and each site's `E8` resolving to the setter at `0x611cf0`. Capstone
proves that the hook address, the resume address and the call address are
instruction starts in both functions, so the five-byte overwrite cannot begin in
the middle of an instruction. The two files' `.text` differs in **one byte out of
`0x3fe000`**, at `0x5b2122` (`9e` against `bc`), far from the watcher at
`0x604c70`, the reconcile at `0x5fdf80`, the setter at `0x611cf0`, the toggle at
`0x5eb480` and the sound path at `0x458530`: the code that decides is identical in
both.

## Honest limits

- These two copies are the build the mod is written for, but they are **not
  byte-identical to a stock retail `WoW-1.12.1.5875.exe`**: they are 4,907,008
  bytes against the reference copy's 4,775,986, and the extra is sections a stock
  copy does not carry (`.sxdata`, `.rsrc`, `.tdata`). The mod is gated on the
  bytes at the hook sites, not on file size or hash, so a stock copy whose sites
  match installs; one whose sites do not refuses and says which window
  disagreed.
- Nothing here has been run in a client. The mod's own claim is that one argument
  of one call changed; the animation and the sound that follow are the client's,
  and the only way to confirm them is a run and the log.
- The reconcile hook fires whenever an animation is requested, so rung `a` animates
  a remote player at animation-request time as well as at the server's byte
  change; whether that is the moment a given client's own animation policy wants
  is a question for a run, not something these files settle.
- State 2 (ranged) stays refused for Paladin, Shaman and Druid, because that is
  the setter's own rule — the class test `mov eax,[esi+8]` / `mov edx,[eax+8]` /
  `shr edx,4` / `test dl,1` and the relic-slot test `cmp dword [eax+0x40],0` are
  the setter's, and none of it is reproduced here.
