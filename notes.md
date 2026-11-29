# notes — how the two hook sites were found, and what was ruled out

Everything here is cited to a file on this machine. The three references are:

- `I:\code\wow\benilla\benilla-re` — the reverse-engineered 1.12.1 client
  (build 5875), which is what `src/mod.c` is written against.
- `I:\code\wow\wowdecomp_alpha` — the 0.5.3 alpha client, used only to learn
  what the sheathe machinery *is called*, never for an address.
- `I:\code\wow\misc\salmiak-shadow-mod` — the working 1.12.1 DLL mod whose
  build, logging and hook contract this project mirrors.

## 1. What the sheathe machinery is (alpha names, background only)

`wowdecomp_alpha` names the pieces: `CGUnit_C::SetSheatheReason`,
`MaybeStartSheatheAnim`, `SheatheAnimPlaying`, `HandleSheatheAnimEvent`,
`HandleRemotePlayerSheathing` (`Unit_C.cpp` ~9531), `HandleLocalPlayerSheathing`
(~9537) and `SndInterfacePlaySheatheSound` (`SoundInterface.cpp` 609), with
`ANIM_SHEATHE` / `ANIM_HIPSHEATHE` in `AnimCompiles.h` and the sound table in
`SheatheSoundLookups.dbc`. Those names are 0.5.3 and carry no address valid for
1.12.1; they are the reason to expect a "remote player sheathing" path to exist
at all, and nothing more. `SetSheatheState` does not exist in that tree.

## 2. The 1.12.1 facts

`benilla-re/systems/objectlayer/sheathing.md` (roots `0x611cf0`, `0x5eb480`,
`0x5fdf80`, `0x604c70`, `0x6127b0`, confidence "verified"):

- the state is byte 0 of `UNIT_FIELD_BYTES_2` (field 164), 0 away / 1 melee / 2
  ranged, cached at `+0xd40`, previous at `+0xd3c`, server copy `+0x278`;
  — the document's shorthand, and the real client's code shows it is shorthand for
  a different base: `+0xd40` and `+0xd3c` are on the unit and the setter writes
  them at `0x611d64` and `0x611d6c`, while the server's byte is the **descriptor's**
  `[[unit+0x110]+0x278]`. `src/mod.c` names the four offsets as
  `OFF_UNIT_DESCRIPTOR`/`OFF_SERVER_SHEATHE`/`OFF_SHEATHE_PREVIOUS`/
  `OFF_SHEATHE_CURRENT` for that reason, and its exception handler reads the
  descriptor pointer first and refuses to name a value it could not read;
- `0x611cf0(state, instant, send)` is the only setter; `instant != 0` →
  `ApplySheatheChange` `0x611770`, `instant == 0` → `AnimateSheatheChange`
  `0x611b60` (`functions.tsv`: `0x611cf0`, `0x611770`, `0x611b60`,
  `StartMainHandSheatheAnim 0x6118a0`, `StartOffHandSheatheAnim 0x611960`,
  `StartBothSheatheAnims 0x611a20`);
- "Only the manual toggle plays the sheathe animations; every other change is at
  once", and the toggle `0x5eb480`'s four sites `0x5eb65b/0x5eb673/0x5eb681/0x5eb6a8`
  are the only `instant 0` in the client;
- `0x604c70` "is the watcher of byte `+0x278`: it resolves the GUID with mask 8
  and calls `0x611cf0(byte, 1, 0)`, so it applies to any unit and never sends";
- `0x5fdf80` "the animation reconcile ... a unit that is not the active player
  takes the server byte `+0x278` (`0x5fe16e`). The local player is never
  reconciled to the server byte";
- `unitanim.md`: the animation pick is 90 HipSheath for sheathe types 3 and 7
  (`1 << type & 0x88`), else 89 Sheath; the sequences' `$SHL`/`$SHR` events reach
  `OnSheatheEvent 0x5ffb10(hand, bit)`, which re-attaches the weapon **and** calls
  `PlaySheatheSound 0x458530`. So the animation and the sound are one path:
  there is no separate sound patch.

## 3. Confirming the call windows (the pins)

`benilla-re/bundle/tables/signatures.tsv`, rows for the two functions. A row's
last column lists `offset:target` xrefs *relative to the row's address*, and its
long column is the pinned byte window with `?? ?? ?? ??` where a `rel32` sits —
so token index equals address offset.

```
line 20342  0x604c70  window 60 bytes  xrefs: 1a:468460 37:611cf0
  bytes at +0x30: 6a 00 6a 01 51 8b c8        byte at +0x37: e8
line 20203  0x5fdf80  window 499 bytes ... 1c9:5fa6d0 1ee:611cf0
  bytes at +0x1e7: 6a 01 6a 01 50 8b ce       byte at +0x1ee: e8
```

Those are exactly the two windows `src/mod.c` pins (`k_watcher_call` at
`0x604ca0`, `k_reconcile_call` at `0x5fe167`), and the two `e8` bytes are what
the runtime `E8`-resolves-to-`0x611cf0` check reads. The prologue pins come from
the same rows' first nine bytes: `55 8b ec 8b 45 0c 8b 4d 08` and
`55 8b ec 51 53 56 57 8b f1`.

The reconcile row calls the setter from eight offsets — `39, 59, 85, f3, 179,
198, 1bb, 1ee`. Only `1ee` is the "not the active player takes the server byte"
site, and `1c9:5fa6d0` sits just before it: the function has already asked
`IsActivePlayerUnit` there, which is why that site only ever runs for a unit you
do not control. The other seven are the animation's own weapon-flag decisions
(stow/draw for a requested animation) and are left alone: they are the client's
policy, not a remote player's sheathe byte.

The player test `src/mod.c` runs before it animates anything is `benilla-re`'s
own: `ui/unitinfo.md` 108 and 115 say "a unit that is a player (type bit 0x10)"
with "the type test is bit 4 of the object's type word (`[[obj+8]+8]`)", and
`ui/guild.md` 267 writes the same test as `shr ecx,4; test cl,1`. So `PlayerUnit`
reads `[[unit+8]+8]` and tests bit 4; it is the same test the setter itself runs
at `0x611d04` before its class test.

## 4. What was ruled out, and why

- **Hooking the `E8` itself.** The earlier draft cut the five bytes of the call.
  A `jmp` written at the call's address is re-executed if the trampoline returns
  to the call address, and skipping to `site+5` skips the call. Both are wrong
  programs, not a build problem. The landing therefore sits on the three
  argument pushes (`site-7`) instead, leaves the `mov ecx,<this>` two bytes and
  the `E8` five bytes intact, and returns to `site-2`: the client's own two
  bytes and its own call run, and nothing of the site is replayed.
- **The fabricated mapping from the same earlier draft** (`bre.h`, `s_classTable`,
  `BRE_ADDR_*`, `0x611d50`/`0x611d85` disassembly, the hook inside `WeaponInHands`
  at `0x611a08`): nothing like it exists in `benilla-re.h` (no `SetSheatheState`,
  no `0x611cf0`/`0x611b60` symbols) or in `salmiak-shadow-mod/src`, so it was
  dropped rather than corrected.
- **Patching the toggle `0x5eb480` or lifting its gates.** Its first two gates
  are the active player and `IsClientControlled` at `0x5fa5f0`; opening them
  would import a second copy of the client's whole policy (mount, stun, dead,
  attack target, channel, `+0xc8c`, animation-blocked, stand state, animations
  90/89, bones 3/2). Rejected.
- **Copying `AnimateSheatheChange` or playing the sound from the DLL.** The point
  is the client's own path, and the sound is downstream of it through `$SHL`/`$SHR`;
  hearing it is then proof the path ran end to end. Rejected.
- **A two-argument fixup (the sibling project's shape).** Its landing had to
  disassemble its own fixup to learn whether MSVC answered `ret` or `ret 8` and
  make `add esp,N` agree. The detours here take nothing — `this` and the state
  travel in two globals the landing itself stores — so there is no stack
  parameter, the callee's epilogue can only be a plain `ret`, and there is no
  `add esp` to disagree with. `verify_dll.py` still checks the epilogue is `c3`
  and that the bodies read neither `[ebp+8]` nor `[esp+...]`.
- **`SafeReadable` + `MEMORY_INFORMATION` page flags in the exception handler.**
  No such helper and no `Flags & 0x04` residency bit exists in the SDK's `um`
  headers, so the handler reads through `ReadProcessMemory(GetCurrentProcess(), ...)`
  (declared in `memoryapi.h`, which `WinBase.h` includes), which answers `FALSE`
  for an unreachable address instead of faulting — the point being that a wild
  `unit` cannot raise a second access violation inside the handler.
- **`IsActivePlayerUnit` as a C function pointer.** `benilla-re.h` line 28775
  declares it `BRE_THISCALL uint32_t (void *this_)` at `0x5fa6d0`: `this` in `ecx`.
  The landing page therefore carries an 11-byte stub, `mov ecx,[g_arg_unit]` /
  `jmp 0x5fa6d0`, so the client's own `ret` returns to the C detour's `call`.

## 5. Verification trail

Build (both paths):

```
cmake --preset win32 && cmake --build --preset release   -> build\Release\sheathe.dll
python build.py                                         -> out\sheathe.dll
```

`python verify_dll.py build\Release\sheathe.dll out\sheathe.dll` — clean: tables
38/38/11 bytes matching their `_BYTES` defines, tail instructions `c3`/`c3`/`e9`,
the slot bytes sitting on zeroed `imm32`s preceded by the expected opcode byte,
esp walk `pushal pushfd mov mov mov call popfd popal push push push push ret`,
both detour epilogues a plain `ret`, machine `0x14c`, imports ⊆ OS DLLs, export
`Load`, each pin present in exactly one section.

`python probe_hooksite.py` reads `probe_hooksite.local.txt`, which names the two
`WoW.exe` copies on this machine, and both pass (exit 0). They are the two
`I:\code\wow\turtle\1_17_2\tools\SetupScript\Patch_1.17.0\WoW.exe` and
`...\Patch_1.17.1\WoW.exe` copies — 4,907,008 bytes each — and the probe prints
their build banner before it prints anything else:

```
"Build 5875 (Sep 19 2006 20:32:39)"   .rdata, file 0x40a372, both copies
imagebase 0x400000   .text va 0x1000 -> file 0x1000, size 0x3fe000
```

So the earlier claim that these copies are "not the build this mod is written for"
was wrong: they carry the 1.12.1 build number and its 19 Sep 2006 date. What they
are not is byte-identical to a stock retail copy — see below.

## 6. Against real clients

`python probe_hooksite.py`, three `WoW.exe` copies on this machine, exit 0:

- all four pinned windows matched: the nine-byte prologues `55 8b ec 8b 45 0c 8b
  4d 08` at `0x604c70` and `55 8b ec 51 53 56 57 8b f1` at `0x5fdf80`, the seven
  bytes `6a 00 6a 01 51 8b c8` at `0x604ca0` and `6a 01 6a 01 50 8b ce` at
  `0x5fe167`;
- each site's `e8` `rel32` resolves to the setter at `0x611cf0`;
- capstone's instruction starts from `0x604c70` over `0x60` bytes and from
  `0x5fdf80` over `0x230` bytes contain the hook address, the resume address and
  the call address — `0x604ca0 0x604ca5 0x604ca7` and `0x5fe167 0x5fe16c
  0x5fe16e` — so the five-byte overwrite begins on an instruction boundary and
  the resume is the `mov ecx,<this>`;
- the whole `.text` is compared between the copies. Between the two `Patch_1.17.x`
  copies the only difference is one byte in `0x3fe000` at `0x5b2122`, `9e` against
  `bc`. The third copy, `G:\Games\twmoa_1181\WoW.exe`, the client the crashing
  launch ran, differs from the first in **68 runs, 305 bytes**, and they reach up
  to `0x7e5b8f`, not down to `0x5b2123`: runs like `e8 ed 5a 00` against `e9 13 21
  90` at `0x404100` and `0x46abc4` are other mods' patches — that folder holds
  `VanillaFixes.exe`, `VfPatcher.dll` and `twloader.dll`, and the patcher rewrote
  call sites across `.text`, including two `CC`-filled slots at `0x755d15` and
  `0x755ddc` that are now code. What matters is the window: of those 68 runs, **none
  overlaps `0x5fa6d0..0x611d6c`**, which is `IsActivePlayerUnit`, both hook sites,
  the setter and its gates. So the crashing client's sheathe machinery is the bytes
  the mod was written for, and no other mod has taken the five bytes this one takes.
- and the boundary walk still answers for it: capstone's instruction starts over
  `0x5fdf80` for `0x230` bytes contain `0x5fe167`, `0x5fe16c` and `0x5fe16e` in
  all three, so the five-byte overwrite begins on an instruction boundary and the
  resume is the `mov ecx,<this>` on the crashing client too.

The disassembly of the two sites and of the setter (capstone over the real file)
is what corrected the base and confirmed the gates:

- watcher, real bytes at `0x604c8f`: `call 0x468460` (the GUID lookup, mask 8 in
  `ecx` — the row's `1a:468460` xref), then `mov edx, [eax+0x110]` at `0x604c93`
  and `movzx ecx, byte [edx+0x278]` at `0x604c99`. `this` is the object the lookup
  returned and the state is that descriptor's byte, and there is no player gate
  anywhere in the function before the call: this is why a remote player's change
  reaches it.
- reconcile, real bytes at `0x5fe147`: `mov ecx, esi` / `call 0x5fa6d0`
  (`IsActivePlayerUnit`) / `test al, al` / `jne 0x5fe173`, then `mov ecx,
  [esi+0x110]` / `movzx eax, byte [ecx+0x278]` / `cmp [esi+0xd40], eax` / `je`,
  then `push 1 / push 1 / push eax / mov ecx, esi / call 0x611cf0`. The site is
  reached only for a unit you do **not** control, and its `send` is 1 — but the
  setter's own send gate re-reads `[ebp+0x10]` *and* asks `IsActivePlayerUnit`
  again, so a remote unit still sends nothing.
- setter prologue `55 8b ec 83 ec 18 56 8b f1` (`mov esi, ecx` = `this`) and
  epilogue `ret 0xc`, matching `SetSheatheState(state, instant, send)`; the gates
  are `cmp ecx,2` → the class test `mov eax,[esi+8]` / `mov edx,[eax+8]` /
  `shr edx,4` / `test dl,1` (the player bit) → class row `mov eax,[esi+0x110]` /
  `movzx eax, byte [eax+0x79]` against `[0xc0def8]`/`[0xc0def4]` → relic `cmp
  dword [eax+0x40], 0`; the refuse-if-same test reads `[esi+0xd40]`; no-body-model
  reads `[esi+0xd8]`; the stores are `[esi+0xd40] = state` at `0x611d64` and
  `[esi+0xd3c] = old` at `0x611d6c`; and the tail picks `call 0x611b60`
  (`AnimateSheatheChange`) when `[ebp+0xc] == 0`, else `call 0x611770`
  (`ApplySheatheChange`) — the one branch the mod turns on.

## 7. The crash a real client reported, and what fixed it

The first installed build crashed in the user's client:

```
ERROR #132 (0x85100084) Fatal Exception
Exception code: 0xC0000005 (ACCESS_VIOLATION)
The instruction at "0x00000000" referenced memory at "0x00000000"
Program: G:\Games\twmoa_1181\WoW.exe
```

Both reports from that day, `2026-11-29 10.13.39` and `10.18.26`, decode the same
way, and the frame chain says where the fault is:

- `eip = 0`, `esp = 0x8a5fb0`, and `esp == ebp - 0x1c`. The reconcile's own
  `esp - 0xc` frame with its three pushes is `ebp - 0x1c` with no return address
  under them — the stack of the resume, not of anything else.
- the stack's return addresses end `... 0x5fe2f0 (call at 0x5fec0d -> 0x5fdf80)`:
  `PlayAnimation` called `UpdateSheatheForAnimation`, the function the reconcile
  hook lives in. So the fault is inside the hooked function, at its `ret`.
- the two reports are the only ones in that folder that list `sheathe.dll` among
  Loaded Modules; the earlier crashes from other days do not, so the client's own
  machinery was fine and the mod was what broke.
- the folder has `sheathe.dll` and `sheathe-mod.log.txt` but no `sheathe-mod.mode`
  — the run was the default rung `f`, both sites.

The mod's own log says more:

- it printed the landing-page line **twice**, once for a page at `0x31c0000`
  (the watcher hooked into it) and once for a page at `0x31d0000` (the reconcile
  hooked into it). Two `VirtualAlloc`s, one per site, because `PatchHook` called
  `BuildStub` itself: each site got a page of its own, and the hook the other
  site had already installed pointed at the older page.
- the last sheathe change in flight was the `c` site, unit `0x3dec9408`, state 1,
  and the landings had run **1** time — the watcher's visit happened, the crash
  came after the reconcile's.
- the handler line reads `ACCESS_VIOLATION 0xc0000005 at 0, read of 0`, and the
  unit words next to it are the mod's own re-reads: `server byte 0x1` at
  `[[unit+0x110]+0x278]`, `previous sheathe 0x1` at `unit+0xd3c`, `current
  sheathe 0` at `unit+0xd40`. So the unit and its state were fine: what faulted
  was an instruction fetch at 0.

What was wrong: the landing tables are `const` and their `RESUME` slot is a
zeroed `imm32` that nothing filled. The landing's last instruction is `push
<resume>; ret`, so it pushed 0 and jumped to address 0 — a `ret` to null inside
the client's own function, which is exactly "the instruction at 0 referenced
memory at 0". The log confirms the shape: two pages for one launch, and the
handler's line says the landings ran 1 time with the last change at the `c` site
— so the reconcile's landing ran, its detour and logging completed, and the fault
came at that landing's own last instruction. Both landings end at the same
`push 0; ret`, which is why either site's visit reaches address 0.

Fixed, and the fix is what the hook contract now states:

1. the page is asked for **once**, before both hooks. `CheckSite` was factored
   out of `PatchHook` and runs for both sites first, then one `BuildStub` writes
   both landings into that one page. `PatchHook` calling `BuildStub` itself was
   what asked a second time and left a hook pointing at the older page.
2. `BuildStub` fills the `RESUME` slot with `site - 2`, the `mov ecx,<this>` the
   five-byte overwrite left intact, and then assembles the landing into a local
   copy and reads it back out of the page with `memcmp`, refusing the site when
   the landing that lives in the page does not name its own resume. The install
   line prints both resumes read out of the page, so a report can be read
   without re-deriving them:

```
the watcher at 0x604ca5 hooks 0x604ca0, resume 0x604ca5  the reconcile at 0x5fe16c hooks 0x5fe167, resume 0x5fe16c
```

A run that installs and does not crash is what the re-test is for: `av` prints
one line per change, and the single-site rungs `aw` and `ac` say which site was
the bad one if a crash is still there — the reconcile is the one whose frame
the reports pointed at.

## 8. The units the flag is allowed to change

The mode file grew a third group of letters after the rung and the sites, and
the reason is that the two sites are not the only units they can reach. The
watcher's unit is whatever `0x468460`'s GUID lookup returned, with no player
gate in front of the call, so a creature whose row's sheathe byte changed reaches
it too; the reconcile is reached only after its own `IsActivePlayerUnit` said
no, so it is the units the client has no player for. `KindOk`, `UnitClass` and
`LimitRoom` are what the flag decision now runs:

- `KindOk` reads the setter's own player test — bit 4 of `[[unit+8]+8]`, the
  `shr edx,4 / test dl,1` at `0x611d04`. Default is the player kinds, `p` any
  kind, `k` only the ones with the bit clear, and the three are mutually
  exclusive in the file, with `p` and `k` together meaning `p`.
- `UnitClass` reads the class byte the way the setter reads it for its ranged
  test at `0x611d12`: `mov eax,[esi+0x110]` is the fields object and `movzx
  eax, byte [eax+0x79]` is the index into the client's `ChrClasses` rows at
  `0xc0def4`. Confirmed against the real client's bytes, and it is why a `#`
  list is spelled in class ids and not in names: ids are what the client compares.
  A creature's class byte is whatever its fields object happens to hold, so a
  class list over `k` is a test tool, not a setting to ship.
- `LimitRoom` counts **distinct unit pointers** per launch, so one unit that
  sheathes ten times is one unit and a busy unit never starves because of the
  cap. `G_ANIM_MAX 128` is how many the mod can remember, and a mode file asking
  for more is clamped to it and logged.
- the counters `g_refused_kind`, `g_refused_class`, `g_refused_limit` and
  `g_animated_n` are only ever written from C — the landing reads them, C writes
  them, so they do not need `volatile` like the flags do — and `LogTally` prints
  them every 256 visits when verbose, so a long run's tail says which units a run
  was even allowed to touch. Refusal counters that stay at 0 with a non-zero
  visit count mean the gates are not what stopped the animation.

## 9. The in-game control channel, and what an addon can and cannot do

The question the mode file leaves open is what an addon can drive at all. In 1.12
there is exactly one channel: the CVar. A vanilla addon's Lua cannot call an
exported `.dll` function — the client's Lua function table at `0x83dee0` holds the
client's own functions, and there is no way from Lua to add a foreign one — and it
cannot open a file. `SetCVar` is the only thing an addon writes that a `.dll` can
later read. `comfyatmosphere` is the working proof of that contract on this exact
client, 1.12.1 build 5875, so its numbers are copied rather than re-derived:

| what | where | why it is known |
| --- | --- | --- |
| the CVar lookup | `0x63dec0` | the sibling calls it with a name and treats **0** as "unknown or not registered", which is what makes the addon's `HasCVar` probe work |
| the CVar register | `0x63db90` | `ret 0x18`, eight arguments, `category 9`, `arg5 0`; the sibling registers five of its own names from the `.dll` this way and the game's Defaults button answers with the `.dll`'s defaults |
| the table's hash mask | `0xc4edb8` | still `-1` until the CVar table exists, so "the table is ready" is one dword read |
| the Lua state getter | `0x7040d0` = `mov eax,[0xceef74]; ret` | the sibling never registers CVars before that pointer has been non-zero for a second, and says a login screen that is not up means Lua is not up |
| a CVar's value string | struct `+0x20` | the same slot the client's Lua `GetCVar` at `0x488ba0` reads, and it is re-read every poll because `SetCVar` **replaces** the string instead of editing it |

What is different here, and why it still works: comfyatmosphere is a render mod, so
it already has a per-frame hook and polls its CVars once a frame. This mod hooks
the sheathe machinery, so `PollControls` runs at the top of `Decide` — at the
moment a sheathe change happens — and the only bounded wait is on rung `n`, where
nothing is hooked and `Decide` therefore never runs: without that wait a rung-`n`
run would register nothing and the addon would answer "the mod is not loaded" when
the mod is loaded and simply idle. The wait is 2 s and prints a line when Lua never
came up, so a rung-`n` run's log answers whether the channel exists at all.

The two channels the `.dll` writes (`sheatheStats` 400, `sheatheNote` 200) are
filled **inside the client's own string**, and only while it is still exactly that
width. comfyatmosphere proves that this is what the client keeps — it pads its
defaults with spaces and writes in place — and it also proves the failure mode: the
client saves a CVar to `Config.wtf` only when it differs from its registered
default, and a saved string comes back **trimmed** at the next login, so the width
check is what refuses the write from that login on. This file adds a once-per-
channel log line for that refusal, because a run whose in-game readout silently
stopped has to say why in the log.

The discipline the sibling uses for those reads and writes is `__try`/`__except`
around a bare dereference; this repo's flags are `/TC /O2 /W3 /MT` with no
`/EHa`, so SEH would be a C2275 error rather than a guard, and the guard instead is
the idiom this file already has: `ReadProcessMemory`/`WriteProcessMemory` on
`GetCurrentProcess()`, which cannot fault and answers with the byte count it moved.
`CvarValue` reads 64 bytes to get the length, and only when a caller asks for a
fixed width does it read `width + 1` and require the whole thing: the width is what
an in-place write below is bounded by, so a length guessed from a wild pointer
could never decide how many bytes get written into the client's heap.

The addon, `addon\SheatheTest\`, is what the channel turns into in game: `/sheathe`
with `probe`, `stats`, `watch [seconds]`, `on`, `off`, `units <grammar>`, `reset`,
`note`, a readout frame refreshed four times a second from `sheatheStats`, notices
drained from `sheatheNote` once per sequence number, and key bindings through
`Bindings.xml` with the `header=` label from `BINDING_HEADER_SHEATHETEST`. The
addon only uses its own globals plus `GetCVar`/`SetCVar` — the same shape as the
sibling's — and `HasCVar` is a `pcall`, which is what separates "the mod is not
loaded" from "the mod is loaded and its channel refused". Nothing here has been
run in a client yet: the addon's Lua is written against the sibling's proven
idioms, and the first run's `/sheathe probe` line and the log's
`controls: %u CVars registered…` line are the test.
