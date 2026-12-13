# notes — how the hook sites were found, and what was ruled out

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

## 10. The crash the CVar channel reported, and what fixed it

After the resume slots were filled, four more installs ran on the `G:\Games\twmoa_1181`
client, and the mode file's letters say what each one asked for:

```
20:44  mode file awc   both sites   handler: landings ran 1 time,  last change the c site
20:47  mode file awc   both sites   handler: landings ran 11 times, last change the c site
20:48  mode file aw    watcher only handler: landings ran 1 time,  last change the w site
20:50  mode file ac    reconcile    handler: landings ran 4 times,  last change the c site
```

Every one ended in the same fatal exception, and the mod's own handler line is the
whole answer:

```
handler: ACCESS_VIOLATION 0xc0000005 at 0x64b3fd, read of 0 -- the address
the client dereferenced. the last sheathe change was the c site, unit
0x3de08008, state 1, and the landings ran 1 times
```

- `0x64b3fd` is inside the client, not inside this `.dll`: the mod's image is one
  contiguous `VirtualAlloc`'d page at `0x6810000` and its code sits in the module, so
  an instruction address in the client's own range is the client's instruction.
- `1` and `11` and `4` landings had run before the fault. The very first landing does
  `PollControls` before it decides anything, so the fault is in the first thing this
  `.dll` ever calls into the client for — and the crash reports' `Exception: 0023:0064B3FD`
  line names the same instruction for the `aw` and `ac` runs, which is the proof
  neither hook is what died: with only the watcher hooked, only the watcher's landing
  ran, and the same instruction faulted.
- the crash reports' module list and `esp`/`ebp` chain are not needed here: the
  instruction is a name in the client, and one disassembly says why it faults.

Disassembled out of the real client (`G:\Games\twmoa_1181\WoW.exe`, capstone over
`.text`):

```
0x63dec0  cmp   dword ptr [0xc4edb8], -1     the CVar lookup
0x63dec7  push  ebx / push esi / push edi
0x63deca  mov   edi, ecx                      <- the name arrives in ecx
0x63decc  je    0x63df49                      <- table not ready -> return 0
0x63dece  push  edi / call 0x64b3f0            <- the hashing helper, one arg
   ...
0x63df45  mov   eax, ebx / pop ebx
0x63df48  ret                                  <- c3: zero stack args
0x63df4e  ret                                  <- the other exit, also c3

0x63db90  push  ebp / mov ebp, esp / push ecx   the CVar register
0x63db94  cmp   dword ptr [0xc4edb8], -1
0x63db9b  push  ebx / push esi / push edi
0x63db9e  mov   dword ptr [ebp-4], edx          <- the help string arrives in edx
0x63dba1  mov   edi, ecx                        <- and the name is in ecx
0x63dba3  je    0x63dc8a
0x63dba9  push  edi / call 0x64b3f0
   the body reads [ebp+8] [ebp+0xc] [ebp+0x10] [ebp+0x14] [ebp+0x18] [ebp+0x1c]
0x63dc87  ret 0x18                              <- c2 18 00: six DWORDs, callee
0x63ddd6  ret 0x18                                 cleans them

0x64b3f0  push  ebp / mov ebp, esp / sub esp, 0x400 / push esi
0x64b3fa  mov   esi, dword ptr [ebp+8]
0x64b3fd  movzx eax, byte ptr [esi]             <- the fault: esi was 0
```

The helper's one argument is a string pointer and its first act is to read the
character at it, which is why an `ecx` of 0 is a read of address 0 and not a
wrong-but-harmless hash. The bytes at the fault are `56 8b 75 08 0f b6 06`
(`push esi`, `mov esi,[ebp+8]`, `movzx eax,byte [esi]`) — capstone's own address
for the last of those is `0x64b3fd`, the address the client's report names.

What the two calls have to be, therefore: `Lookup` takes one pointer and no stack
arguments at all — it sets up no frame and its `ret` is `c3`, so a stack argument
would be left on the client's stack by the caller and never popped. `Register`
takes the name in `ecx`, the help in `edx` and six DWORDs on the stack that its
own `ret 0x18` pops. A cdecl C call answers neither half: the name goes on the
stack, `ecx` keeps whatever the previous instruction left, and the callee pops
nothing, so the client's stack would grow by 4 every lookup as well as faulting.
`comfyatmosphere`, which works on this client, spells them as function-pointer
typedefs in the convention C can name:

```cpp
using LookupFn   = void *(__fastcall *)(const char *name);
using RegisterFn = void *(__fastcall *)(const char *name, const char *help, ...);
```

C has no `__thiscall`-style spelling for a free function in a typedef that MSVC
accepts under `/TC` — `__thiscall` in a typedef is C2061/C2275 — but `__fastcall`
is the same three-register convention the client has (`ecx`, `edx`, then the
stack right to left), and it is what the calls below need: `name` reaches `ecx`,
`help` reaches `edx`, the remaining six arguments for `Register` are pushed and
`ret 0x18` pops them, and `Lookup` is called with nothing on the stack at all.
`fc_only.c` (a two-typedef probe) and the disassembly of the shipped image's own
`RegisterCVars` are the two halves of that proof; the image's calls read:

```
0x10003264  mov ecx, [name]        0x100032a1 mov ecx, [name]
0x1000326b  call eax               0x100032a8 xor edx, edx
                                   push 0 / push 0 / push 9 / push 0
                                   push <default> / push 0
0x100032b5  mov eax, 0x63db90
0x100032ba  call eax               (no add esp after either call)
```

which is the client's own shape: name in `ecx`, help in `edx`, category `9` at
`[ebp+0x14]`, default at `[ebp+0xc]`, callback 0, and nothing after the call
because `Register` cleans its own six DWORDs. `Lookup` is now called with zero
stack arguments, so it is `Lookup` and not `Lookup` plus 4 bytes of stack that the
plain `ret` returns to.

Why this also says why the crash was late rather than at load: the channel is only
polled where a sheathe change happens, so the first call into the client's CVar
machinery is the first landing visit, seconds into a session. The two sites being
hooked and reported `hooked:` in the log, and the fault arriving only after a visit,
is what separated this from §7's fault at load-adjacent time.

Two things came out of the same evidence and are now in the mod:

- `q` in the mode file makes `PollControls` return before touching anything, and
  `Load` skips the rung-`n` wait: with it the `.dll` performs **zero** client CVar
  calls, so a run reads as hooks only. The in-game grammar refuses the letter on
  purpose: the channel is what carries that control, so turning it off from in game
  would take its own switch with it.
- `sheatheStats` now carries `controls=%d`, so the addon's readout names the same
  thing, and `sheatheNote`/`LogMsg` say `the mode file asked for none` once instead
  of leaving the reader to wonder why the panel is empty.

## 11. The direction the animation was missing, and the three sites that fixed it

### What the client showed

The image that already had the `__fastcall` fix (§10) was watched in game for the
first time. `aq` and `av` animated **and played the sheathe sound** for the
players the client does not control, with no crash report from this module;
`aw`, the watcher alone, animated nothing at all. The same install one letter
apart, so the difference is which site was hooked and not what the flag was set
to:

```
mode a  sites w    watcher only          the log's visit lines: none
mode a  sites wc   watcher + fallback    visit lines at state 0, the fallback's
```

The fallback visits at `state 0`, and the watcher only ever visits on a draw: it
fires on the server's sheathe byte at `[[unit+0x110]+0x278]`, and the client
pushes that byte up. So the away direction had exactly one landing that could
answer for a remote player, and units that put their weapons away still
animated nothing — which says the away change was never reaching that landing,
not that the landing was there and chose not to animate.

### The disassembly that says why

The reconcile function was disassembled again with capstone over three real
clients (`dis_reconcile.py`, `show_branches.py` in the scratch folder). The
setter is not called from one place, it is called from **eight**, and the mod had
hooked one of them. `esi` is `this`, `ebx` is the AnimationData row
`ebx = [[0xc0e070] + edi*4]` for the animation id `edi` the key bone armed:

| site | state it passes | what reaches it |
| --- | --- | --- |
| `0x5fdfb9` | `push 0` | `test byte ptr [ebx+8], 4` |
| `0x5fdfd9` | `push 0` | `[esi+0xdc] != 0`: mounted or pet |
| `0x5fe005` | `push 2` | `[esi+0xd40] == 2` and **not** the active player: ranged draw |
| `0x5fe073` | `push 0` | after `call 0x5fe180`, `test byte ptr [ebx+8], 0x10` |
| `0x5fe0f9` | `push 1` | after `lea ecx,[esi+0xc48] / call 0x47bf60 / or eax,edx`, `call 0x5fcc10` |
| `0x5fe118` | `push 0` | `test al,0x10` over `mov eax,[ebx+8]`, the other animation states |
| `0x5fe13b` | `push 1` | `test al,0x20` then `call 0x60ecb0` |
| `0x5fe167` | the server's byte | the separate function at `0x5fe147` |

Five of the eight bake the state as an **immediate**, so a change that arrives
there can never come near `0x5fe167`, and the three that bake `push 0` are the
away direction — the state is the animation row's weapon flag, so those are the
sites a remote unit's own animation drives. That is the whole answer to the
asymmetry: the hook was not wrong, it was the only site that reads a value the
client had already picked, and the away changes did not go through it.

One function boundary in the earlier notes was wrong and is corrected here:
`0x5fdf80` ends with a `ret` at `0x5fe146`, so `0x5fe167` is not inside it at all.
It belongs to a separate function starting at `0x5fe147`:
`mov ecx,esi / call 0x5fa6d0 / test al,al / jne 0x5fe173` is the local-player
skip, and `mov ecx,[esi+0x110] / movzx eax,byte ptr [ecx+0x278] / cmp
[esi+0xd40],eax / je 0x5fe173` is the "the server's byte already matches our
state" skip, before the three pushes and the `call 0x611cf0`. The fallback path
therefore never applies to the local player, which is why the local player was
never the one the mod had to answer for. `ADDR_RECONCILE + 0x1ee` was address
arithmetic only, and the stow defines are spelled the same way for the same
reason.

### The three that were hooked, and the window they need

`0x5fdfb9`, `0x5fe073` and `0x5fe118`: the flag-`0x4` stow and the two flag-`0x10`
ones, which is what `benilla-re`'s `sheathing.md` names as "flag 0x4 forces (0,
1, 1)", "any other animation with flag 0x10 stows" and, in the other states,
"flag 0x10 stows". `0x5fdfd9`, the mounted and pet site, was left alone on
purpose: its `push 0` reaches a unit that is not the unit on screen, and
animating that is a question for a run rather than a free second hook.

Their pushes are **six bytes, not five** — `push 1 / push 1 / push 0`, where the
two register-form sites push a register for the state — so the `E9` cannot stand
on the second push and keep the third. It stands on the site's **first push**,
`call - 8`, and covers `6a 01 6a 01 6a`. The byte the third push's immediate
leaves behind, `0x5fdfb6`, `0x5fe070` and `0x5fe115`, is never an instruction
start: the walk from `0x5fdf80` over `0x230` bytes goes
`0x5fdfaf 0x5fdfb1 0x5fdfb3 0x5fdfb5 0x5fdfb7 0x5fdfb9`, and the same around the
other two (`… 0x5fe065 0x5fe06b 0x5fe06d 0x5fe06f 0x5fe071 0x5fe073` and
`… 0x5fe10e 0x5fe110 0x5fe112 0x5fe114 0x5fe116 0x5fe118`), so the hole sits
between `push 0` and `mov ecx,esi` and no instruction start reaches it. The pin
is 8 bytes (`6A 01 6A 01 6A 00 8B CE`) rather than 7, the resume is `call - 2`
— the site's own `mov ecx,esi` — and the landing re-pushes both `push 1`
immediates and the state, so the arguments the setter gets are the site's own.

The three of them share **one** landing table, `k_landing_stow`, 43 bytes, laid
down three times in the page at `128 + 64*k`. Detour, flag and resume are all
slots, so the copies differ only in bytes the install fills, and one table with
one `STUB_S_*` slot map is what keeps a log line's address and a refusal's name
from disagreeing about which stow a line is about. Site identity in a run is the
**address** (`g_seen_site_at`, printed as `%#x`) rather than a letter, because
five sites no longer fit in `w`/`c`; `CheckSite` and `PatchHook` walk
`lead = site - hook_at`, 7 for the register form and 8 for the stow form, instead
of a hardcoded 7, and `PatchHook` finds its landing through `LandingFor(site)`
rather than a `char which`. `BuildStub` also refuses a stow landing whose
re-pushed immediates are not the ones the site's own pin carries, because a
landing that pushes something else would hand the setter an argument the stock
code never passed.

What was rejected instead: hooking the setter's own entry at `0x611cf0` and
rewriting the `instant` DWORD on the stack. It would have covered every site,
but at the entry the setter's own refusal gates have not answered yet, so the
detour would have to reproduce the "state is already current" test and the
class/relic rules to know whether rewriting the argument is even legal, and one
shared hook gives up the per-site flags that are how a fault is narrowed to one
site. The per-site form has both for free: the site's registers are already the
unit and the state, and the gates are the setter's own.

### The condition that came out of the same run

`/sheathe units p` animates every kind either site reaches, and the user saw
npcs play a **sheathe animation over their death animation**. `p` is a kind
filter, not a live-unit filter: a corpse whose weapons were still being put
away gets the animation. The client's own health word is read the way its
manual toggle does — at `0x5eb502` the toggle refuses with
`mov eax,[esi+0x110] / mov ecx,[eax+0x40] / test ecx,ecx / jle` — and `sounds.md`
line 123 agrees, health is the signed DWORD at the fields object's `+0x40`. So
`h` skips a unit at or below 0 health, and `AliveOk` returns "animate" when the
word cannot be read: the gate would rather animate than silently swallow a
change, which is the same reason the class gate refuses an unreadable class
only there, where refusing is the default.

### The letters that carry all of this

`d` only the drawing changes (state 1 and 2), `z` only the stowing ones (state
0), `h` skip a unit at or below 0 health, and `t` the three forced stow sites.
The first three are **filters**: they cannot make an unhooked site animate, and
only `t` can make the away direction reachable at all. The order the error
string prints is the order the grammar reads: rung, then `w`, `c`, `t`, then
`p`, `k`, `v`, `q`, `d`, `z`, `h`, then `#ids` and `x<n>`.

The addon's window is the same letters: its two questions, "which direction" and
"skip dead units", are exactly `d`/`z` and `h`, so the window only turns buttons
into a grammar string. One record, `sel = { kind, dir, alive, classes, cap,
verbose }`, is filled by `GrammarParse` and re-sent by `GrammarBuild` in the
DLL's own read order, which is why the readout and the control cannot drift.
`WHEN_DIR` rows `both`/`draw`/`stow` and `WHEN_COND` rows `alive`/`health` are
the button rows, the frames are `SheatheTestWhen<Dir|Cond><row>`, and the window
grew to `SetHeight(272)` with the first row at `y = -62` and a 26-pixel button
step. `/sheathe when [both|draw|stow]`, `/sheathe dead on|off` and `/sheathe
when` alone (which toggles the window) are the slash forms, and `Bindings.xml`
carries `SHEATHETEST_WHEN*` and `DEAD`/`ALIVE` for them.

One bug found in the addon and fixed there: `GrammarParse` had a duplicated
empty `elseif c == "d" or c == "z" then` branch after the real one, and Lua
takes the first match, so `d` and `z` were being swallowed before they set
anything — the window's direction buttons did nothing. A dead `local j;` came
out of the same lines. `SheatheTest.toc` now lists only `SheatheTest.lua`, the
`Bindings.xml` line removed to match the sibling's proven toc, and the toc's
absence of a `Bindings` entry is what `comfyatmosphere` ships and still loads.

### Verification trail, current image

- `probe_hooksite.py` over three real `Build 5875 (Sep 19 2006 20:32:39)` clients
  exits 0 and ends `clients 3  distinct pinned windows 14 of 14`: the two
  register-form windows plus the three stow windows, each pinned to its own
  `6a 01 6a 01 6a 00 8b ce`, each `E8` resolving to `0x611cf0`, and the
  invariants `hook + len(pin) == call` and `resume == call - 2` hold per site.
- `verify_dll.py` had to be grown for this image and now exits 0 on both build
  outputs: `k_landing_stow` in `TABLES` (43 bytes, tail `ret`, zero argument
  bytes pushed for the detour call), `k_stow_call` in `PIN_TABLES`, the detour
  list grown to all five, and a **whole-symbol** match against the link map —
  `DetourStowFlag10` is a prefix of `DetourStowFlag10Other`, so the substring
  match that used to be there read the wrong function's body.
- `build\Release\sheathe.dll` 154112 bytes and `out\sheathe.dll` 153088 bytes,
  both `machine 0x14c`, `export Load` ordinal 1 at RVA `0x2120` / `0x2110`,
  `kernel32.dll` the only import, three landings of 38/38/43 bytes with `esp`
  walking to -16 after the last `ret`, and the `k_stub_active` tail `jmp`.

### What was put into the client for the run that decides this

The client folder still carried the **previous** image, 148480 bytes at `2b0516d1559db3ed`,
so the first thing a run needs is the new bytes: `out\sheathe.dll` (153088 bytes,
`d8e9b25ce0db1bed`) was copied over `G:\Games\twmoa_1181\sheathe.dll`, with the
image that was there kept as `sheathe-prev-image.dll` in the scratch folder so a
run can be compared against the image that already animated rather than against a
guess. The addon's copy in `Interface\AddOns\SheatheTest` was the 18149-byte
revision from before the window existed; the trio in `addon\SheatheTest\`
(196 / 29663 / 1055 bytes) replaced it, which is what makes `/sheathe when` answer
at all. And the mode file: the folder's only `.mode` for this mod was named
`sheathe-modsss.mode`, which `Load` never looks for, so `sheathe-mod.mode` was
written with `actv` — all five sites and the log's per-change lines — beside it.
The misnamed file was left in place rather than deleted, because a file the mod
never reads is a file whose letters never applied, and that is the fact worth
keeping rather than hiding.

Nothing about the stow sites has been watched in game yet, so `at`, `atz` and
`ad` are the runs that decide whether the away direction animates and sounds,
and `h` is the run that decides whether the dead-npc over-trigger goes away.

## 12. The drawing direction, and the seven sites that make it reachable

### What the client showed once the stows were in

The stow half worked: the image with `t` installed animated and sounded the
**away** direction for the units the client does not control, and the same run
told through the addon's window did the same. The drawing direction did not
follow. The user's words for it, from the first in-game watch of that image:

```
"draw" / d     doesn't change anything
"stow" / z     actually disabled the weapon going back to its sheath
```

so the two direction letters were behaving as one another's opposite. Two
answers came out of the same watch, and they are different bugs:

- the direction letters were inverted **in the gate**, not in the log;
- a remote unit that is **told to attack** runs and draws at once, with no
  animation, in a run that animates everything the stow sites reach — which
  says the drawing change was reaching a site that was never hooked, the same
  shape of answer §11 reached for the away direction one letter earlier.

### The direction gate, and what was wrong with it

`WHEN_STOW 1u` and `WHEN_DRAW 2u` are **mask values**, not bit indexes: the
default mask is `WHEN_STOW | WHEN_DRAW`, `3u`, and the letters clear one bit
(`g_when_mask &= ~WHEN_DRAW`). `WhenOk` was written as though they were
indexes —

```c
if (state == 0u) return (g_when_mask >> WHEN_STOW) & 1u;
return (g_when_mask >> WHEN_DRAW) & 1u;
```

— and `3u >> 2u` is `0`, so the drawing direction was refused in every run
whatever the letters said, while `3u >> 1u` is `1` and the stowing direction
answered for the mask's other bit. That is the inversion the user saw: `d`,
which clears the drawing bit, still left the stowing test answering `1`, and
`z`, which clears the stowing bit, took the drawing test down to `0`. The fix
tests the bit itself:

```c
if (state == 0u) return (g_when_mask & WHEN_STOW) != 0u;
return (g_when_mask & WHEN_DRAW) != 0u;
```

and the comment on those defines says what the old form used to answer, so the
same sentence does not have to be re-derived the next time a mask is read.

### The seven sites the drawing direction reaches

The reconcile is not the only caller of the setter, and §11's table already
lists two sites inside it that bake `push 1`: `0x5fe0f9` (flag `0x4` and an
attack target, `lea ecx, [esi+0xc48] / call 0x47bf60 / or eax, edx`) and
`0x5fe13b` (`test al, 0x20` then `call 0x60ecb0`). Those are the drawing
direction driven by the requested animation's weapon flags. The five outside it
are the ones a remote unit reaches when it is **told to do something**, found
by capstone over the three real clients (`dis_draw.py`, `dis_draw2.py`,
`dis_align2.py` in the scratch folder: every site's `E8` resolves to
`0x611cf0` in all three):

| site | state | what the code around it says |
| --- | --- | --- |
| `0x5ecd80` | `push 1` | the melee attack start: `test ebx, ebx / je 0x5fca80`, the swing animation is armed |
| `0x62583a` | `push 1` | the attacker-state message: the unit is not in melee state yet |
| `0x6e5930` | `push 2` | a spell that needs a ranged weapon, reached from the caster itself |
| `0x6e78f3` | `push 2` | the spell start reached from **another** caster's message: `mov ecx, edi` |
| `0x60f34c` | `push 2` | the ranged cast visual kit at stage 0 or 4: `mov ecx, edi` |

That is the whole answer to the report: out of combat a remote unit's change
comes from the server's byte and the watcher at `0x604ca0` already answers it,
which is why the out-of-combat draw animated; a unit that is told to attack
never touches the server's byte, it touches its own attack start, and that
site was unhooked. So the two directions are not symmetric the way the flag
is: the away direction had three sites and the drawing one has seven, and a
run that animates both has to hook all twelve.

`0x5fe005`, the reconcile's own ranged draw, is not in this table because its
`call 0x5fa6d0 / test al,al` gate is the local player's and the setter's own
refusal answers it for a remote one, and it is the one site whose `E8` the
probe does not even try to hook. `0x5ef630`, the emote site, and `0x6127fb`
and `0x60d367`, the stand and channelling ones, are left alone for the reason
in §11's rule: their `this` is not in the register the site pushes last, so
they need a landing of their own shape, and nothing about the user's report
asked for them.

### The window they share

Their pushes are the same six bytes as the stows' — `push 1 / push 1 / push <state>` —
so the same rule applies: hook at `call - 8`, resume at `call - 2`, the eight-byte
pin `6a 01 6a 01 6a <state> 8b ce`. Two of the five pins differ in one byte:
`0x6e78f3` and `0x60f34c` move **edi** into ecx, so their window ends `8b cf`
and their landing's unit store is `modrm 0x3d` rather than `0x35`. That is why
the pin table is four shapes rather than ten sites and why `g_forced_this` exists
next to it: the register the site hands `ecx` is the unit the gates must be
handed the same unit as, and a landing that stored `esi` for those two would
read the gates on one unit and resume the call on another. The two bytes the
stow pins and the draw pins share, and differ in, are exactly the third
push's immediate, which is what `g_forced_state` reads and `BuildStub`
refuses a mismatched pairing on.

### The names and the reporting that had to grow

Twelve sites do not fit in a `w`/`c` or in one line, so:

- the site letters are `w`, `c`, `t` (the five inside the reconcile) and `o`
  (the five the play makes), and each forced site is addressed individually as
  `t1`…`t5` and `o1`…`o5` in the log's install line, the stats line's
  `hooks=` and its `flags=`;
- the ten share **one** landing table, `k_landing_forced`, 43 bytes,
  instantiated ten times at `STUB_PAGE_FORCED + 64*k`, with a slot for the
  unit-register modrm that the two `edi` sites need — the earlier three-site
  table did not have that slot, because none of the three needed a second
  register;
- `SiteLetters(char*, unsigned, int only_animated)` is one routine for both
  strings, so `hooks=` and `flags=` cannot disagree about the letter a site
  has;
- the install line prints one line per forced site rather than twelve addresses
  in a sentence, because the line has to be readable against a disassembler.

### Verification trail, current image

- `probe_hooksite.py` over the same three real clients exits 0 and ends
  `clients 3  distinct pinned windows 21 of 21`: the two register-form
  windows, the ten eight-byte forced windows — each pinned to its own shape,
  including the two `8b cf` ones — and each of the twelve `E8`s resolving to
  `0x611cf0`. The five play sites are walked from the `ret` that ends the
  function before them rather than from a function entry, because for those
  five the entry is not what makes the walk: a `ret` is an instruction end
  both the loader and the processor agree on. The probe also sweeps the five
  functions those sites sit in against the other clients, which is what says
  no other mod has taken bytes there.
- `verify_dll.py` grew again: `k_landing_forced` in `TABLES` with the
  `UNIT_REG` slot, the three new pin arrays in `PIN_TABLES`, and the detour
  list grown to `_DetourForced0`…`_DetourForced9` — which is also why the
  whole-symbol match matters, since `DetourForced0` is a prefix of
  `DetourForced1` is not, but `DetourStowFlag10` was a prefix of
  `DetourStowFlag10Other` in the previous image.
- `build\Release\sheathe.dll` 156672 bytes and `out\sheathe.dll` 155648 bytes,
  both `machine 0x14c`, export `Load` ordinal 1, three landings of
  38/38/43 bytes with `esp` walking to `-16` after the last `ret`, and the
  `k_stub_active` tail `jmp`.

### What has not been watched yet

The `o` sites have never been seen in game: the run that answers whether an
attack-start draw animates and sounds for a remote unit is `ao`, and the run
that asks for both machineries and both directions is `a` or `awcto`. The
log's `flags=` letters, not the install line, are what say which of the twelve
were last handed the animation, so a run that installed twelve sites and
animated only the stows is visible as `flags=t1,t2,t3` rather than as a
silent install line.

### The refusal the first run of this image wrote, and what it cost

The first launch of the ten-site image never reached a hook: `Load` refused and
the loader said the DLL was not there. The log had the reason, twice:

```
the forced-state site at 0x5fdfb9 does not agree with the pinned window it is
paired with: its state, its third push or the register it moves into ecx is not
what its table row says, refusing to patch
the landing page could not be built: refusing to run half-patched
```

That is the table check doing its job on a table that was right. The check
compared `pin[7]` — the modrm of the site's `mov ecx,<reg>`, `0xCE` for esi and
`0xCF` for edi — against `g_forced_this[k]`, which is the modrm of the landing's
`mov dword [g_arg_unit],<reg>`, `0x35` for esi and `0x3D` for edi. The two
instructions keep the same register in different modrm fields: `8B CE` is
`mod 11, reg 001 (ecx), rm 110 (esi)`, so the register is in the **rm** field,
while `89 35` is `mod 00, reg 110 (esi), rm 101 (disp32)`, so it is in the
**reg** field. `0xCE` and `0x35` are both esi and neither equals the other, so
the check read a correct row as a wrong one and refused before any page was
asked for. The fix compares the fields, not the bytes:

```c
#define MODRM_REG(m) (((unsigned char)(m) >> 3) & 0x07u)
#define MODRM_RM(m)  ((unsigned char)(m) & 0x07u)
```

and both places that compared the two modrms — the table check and the landing's
own read-back, one step later in the loop that fills each landing — now use it.
The check is still for what it was written for, and the run shows it: a row whose
state disagrees with its pin's third push, or whose register disagrees with the
`mov ecx` the site really makes, still refuses. It was only ever comparing the
wrong two bytes of the right pair.

### The second refusal, one step later, and the other half of the same mistake

With the table check fixed, the next launch got further and refused again, on
the landing's own read-back:

```
the forced-state landing for the site at 0x5fe0f9 does not re-push the send and
the state its own pinned pushes carried: the resumed call would get arguments
the site never had
```

Same class, other direction. `k_landing_forced` bakes `push 1 / push 1 / push 0`
in its re-push trio because the three stow sites were the first ones the table
was written for, and the install filled every *slot* — detour, flag, unit, state
address, the state's `imm32`, resume — but never the two baked **immediates** the
landing re-pushes. The three stows matched by luck, state 0 against the table's
0; `0x5fe0f9` bakes `push 1`, so its copy still re-pushed 0 and the read-back
caught it. The fill now takes both bytes out of the site's own pin:

```c
want_f[k][STUB_F_BYTE_SEND]  = pin[1u];
want_f[k][STUB_F_BYTE_STATE] = pin[5u];
```

so the resumed call pushes the send and the state the site itself pushed, and the
read-back stays what it was: a comparison of the copy that is about to go into
the page against the pin, not against the table whose slots are still zeroes.
Both refusals were a per-site fact stored as a table constant, and both are now
read from the row instead of baked.

### What was put into the client for the run that decides this

The client folder's `sheathe.dll` was the stow-only image, 153088 bytes
`9186476597b2`; it was kept as `sheathe-prev-image.dll` in the scratch folder.
The ten-site image that went in over it refused twice, once at the table check
(155648 bytes `5578bfd9930e`, kept as `sheathe-refusing-image.dll`) and once at
the landing's read-back (155648 bytes `33d180a25fb0`, kept as
`sheathe-refusing-image2.dll`); the build that fills both from the row,
155648 bytes `dedd9e7d1b44`, is what is deployed now. The
client's copy of the addon was the 29663-byte revision that still prints the
two-number `flags=` figure; the trio in `addon\SheatheTest\` (196 / 30517 /
1055 bytes) replaced it, which is what makes `/sheathe probe` answer with the
site letters. The folder's mode file was rewritten from `awctv` to `awctov`, all
twelve sites with a line per change, and `dlls.txt` still names `sheathe.dll`
beside `ShadowMaps.dll`. So the next run's log line says whether the twelve
installed, and its `flags=` letters say which of them a remote unit's attack
reached.

## 13. The quiver's hide, and the hook that keeps it

### What was asked, and why it is not one of the twelve

The request was a checkbox that keeps the equipped quiver or ammo pouch on the
body when the weapons go back, in any scenario. The twelve sites of §11 and §12
are all calls **into** the sheathe setter, so none of them is where the quiver
leaves: the unequip is a different function, reached from the same changes but
from its own callers. The question was where that function is, what removes the
quiver from it, and whether one hook can cover every scenario.

### The mechanism, from the client's bytes

`UnequipCharacterSlot` at `0x478960` removes a body-slot item from the
character component: `this` in `ecx` is the component, the body slot is its one
stack argument. Its prologue is seven bytes, `55 8b ec 53 8b 5d 08` --
`push ebp`, `mov ebp, esp`, `push ebx`, `mov ebx, [ebp+8]` -- and the function
ends `pop edi; pop esi; pop ebx; pop ebp; ret 4`. The slot-11 arm is at
`0x478a18`:

```
0x478a18  83 fb 0b              cmp ebx, 0xb          ; the quiver's slot
0x478a1b  75 1a                 jne past the arm
0x478a1d  8b 4e 38              mov ecx, [esi+0x38]   ; the character model
0x478a20  ba 1a 00 00 00        mov edx, 0x1a         ; attachment 26
0x478a25  e8 56 19 00 00        call 0x47a380         ; detach the quiver model
0x478a2a  89 ...                the record at [esi+0x4d4] cleared
```

The quiver is body slot 11 and nothing else. Its record is not found by an
equipment slot: `0x611e10` (`RefreshRangedWeaponModel`) resolves it with
`FindItemByClass` over class 11, and the equip path attaches
`Item\ObjectComponents\Quiver\` plus the record's model name at attachment 26.
There is no manual-unequip path to it -- the only way the quiver leaves the body
is this function.

The set path is its mirror, and it is self-cleaning. `0x478aa0` bounds-checks
the slot against `[0xc0dc14]` and calls `0x478ad0`, which records the item at
`[comp+0x4a8+slot*4]` -- slot 11's record is `[comp+0x4d4]`, the same word the
unequip clears -- sets the component's changed flag at `[comp+0xa]`, and for
slot 11 at `0x478b60`: detach attachment `0x1a` when the new item is nonzero,
then `call 0x479c50` to attach the new quiver model. So an old quiver is always
replaced cleanly at the next equip, and a skipped unequip can never leave two
quivers on the body.

Of the function's 39 callers, exactly four pass 11 as an immediate, and all
four are sheathe or ranged-weapon changes:

| push | call | inside |
| --- | --- | --- |
| `0x5def7f` | `0x5def81` | `0x5dee30`, OnVisibleItemChanged: the visible item of the ranged slot, offset `0x11`, changing |
| `0x611813` | `0x611815` | `0x611770`, ApplySheatheChange: the change out of state 2 to state 0 |
| `0x611ba6` | `0x611ba8` | `0x611b60`, AnimateSheatheChange: the same change, the animated half |
| `0x611f17` | `0x611f19` | `0x611e10`, RefreshRangedWeaponModel: the nonzero argument passed when the ranged state ends |

The rest pass slots 0 through 10. The only caller that reaches 11 another way
is the loop at `0x5044b7` inside `0x504490`, `DressUpModel::ClearModel`
(benilla-re, verified), which walks `edi` from 0 to 11 clearing the preview
model's own component; the dispatch table of `0x478bd0` was checked entry by
entry and covers slots 0 through 10 with no 11 entry and a default that only
returns. The entry hook covers the dress-up loop too, which is one reason for
hooking the entry at all.

### The hook, and why it stands at the function's own entry

The machinery is call-site specific -- each of the four callers sits at its own
`push`/`call` pair -- so hooking the four sites would mean four windows and
four landings. The function's entry is one window for every scenario, the
dress-up loop included, and the function has no unit gating to undo: it does
the same work for any component it is handed, which is what "in any scenario"
has to mean.

The hook is the five-byte `E9` at `0x478960`, over the seven-byte prologue; the
tail of `mov ebx, [ebp+8]` is left in the client as bytes the `jmp` never
reaches. The landing (`k_landing_quiver`, 48 bytes, at
`STUB_PAGE_QUIVER = STUB_PAGE_ACTIVE + STUB_ACTIVE_BYTES = 779`) pushes
`pushad`/`pushfd`, stores the body slot and the component from the registers
into `g_quiver_slot`/`g_quiver_comp`, calls the zero-argument `DetourQuiver`,
and tests the answer before any pop -- `popad` restores `eax`, so a test after
the pop reads the caller's own register instead of the decision, which is the
bug the first build of this landing shipped -- and then either replays all
seven prologue bytes and `jmp 0x478967`, the stock unequip, or answers `ret 4`
without touching the record or the attachment, and the quiver stays on. Each
path carries its own `popfd`/`popad`. The seven pinned bytes decode to exactly
four instructions, so the resume at `0x478967` is the pin's own proof of the
boundary; `verify_dll.py` re-checks that the landing's prologue slot equals the
client's prologue, that the test sits right after the call, and that the `jne`
lands on the skip's own `popfd`/`popad`/`ret 4`.

The skip is safe in every scenario because of the two facts above: the set path
detaches attachment `0x1a` before it attaches the new model, and an unequip of
a slot with no record is already a no-op the stock function answers with its
own cleanup. All five of the function's return paths are
`pop edi; pop esi; pop ebx; pop ebp; ret 4`, and no caller depends on the
result, so answering `ret 4` from the landing changes nothing the client reads.

`DetourQuiver` answers 1 only when the `sheatheQuiver` control says 1: slot
other than 11 answers 0 without polling, then `!g_ready`, rung `s`, and
`!g_quiver_keep` all answer 0, and the last path tallies `g_quiver_kept` -- the
stats line's `quiver=` figure -- and answers 1. There is no unit gate and no
direction filter: the control is a plain yes-or-no over every unequip of slot
11.

### The control, and what each rung does with it

`sheatheQuiver` is the sixth CVar, appended at the **end** of `k_cvar_names`
(`CVAR_QUIVER 5u`) so the indices of the five before it do not move, default
`"0"` -- opt-in, the stock client hides the quiver until the checkbox is ticked
-- and read in `PollControls` through the `g_cvar_last_quiver` cache like the
others. It has no rung letter, because the mode file cannot carry it: the
install line says which of the three it is at every rung, rung `n` checks the
two pins without hooking, rung `s` hooks but `DetourQuiver` answers 0 before it
reads the control and the stock hide runs whatever the checkbox says, and rungs
`s`, `a` and `f` install the hook and let the control decide.

The addon side is the checkbox `SheatheTestQuiverBox` in the window, the stats
row, `/weapondraw quiver on|off`, and the two key bindings. One fact from
benilla-re (`systems/ui/button.md`) shapes the handler: the 1.12 client toggles
the checked flag **before** running `OnClick`, so the handler reads
`this:GetChecked()` for the new state and reverts the tick with `SetChecked`
when the CVar is absent.

### What has been watched, and what has not

`probe_hooksite.py` gained the function's two pins -- the seven-byte prologue
at `0x478960` and the nineteen-byte slot-11 arm at `0x478a18` -- and a span
sweep of `0x478960` over `0x140` bytes, entry to its `ret 4`; it exits 0 on all
three clients and ends `clients 3  distinct pinned windows 23 of 23`. The pins
were verified byte-identical across all three copies. What has **not** been
watched is the game itself: the proof is the stats' `quiver=` figure moving
while the checkbox is ticked, and a weapon change that takes the pouch off with
the checkbox off and leaves it on with the checkbox ticked.

### The first in-game run, and the bug it exposed

The first in-game run (the Turtle 1.12.1 client, the new DLL and addon, rung f)
reported: the quiver stays, the checkbox cannot turn that off, the quiver hides
after a teleport, reappears when a bow is equipped, and then stays.
`Config.wtf` saved `sheatheUnits "p"` and the note but not `sheatheQuiver` --
the client saves only CVars that differ from their default, so at logout the
quiver control's value was the default `"0"`. The addon's write path was
checked and is correct: `HasCVar` guards `GetCVar` with a pcall, the checkbox's
`OnClick` reads `this:GetChecked()` after the client's own pre-click toggle,
and `QuiverSet` sends `SetCVar("sheatheQuiver", ...)`. The DLL's read path was
checked and is correct -- the same guarded read the `sheatheUnits` note of the
same session proves works.

What was wrong is the landing, and only an in-game run could show it: `popad`
restores `eax`, and the landing tested `eax` *after* the pop window, so
`test eax, eax; jne` read the caller's own `eax` at the unequip call site
instead of `DetourQuiver`'s answer. The skip fired whenever the client's `eax`
happened to be nonzero there and not when it was zero -- the checkbox was never
consulted, and the three symptoms are exactly that: the quiver "stays" because
`eax` was nonzero at the sites exercised, "cannot be turned off" because no
value of the control changes the decision, and the teleport/bow sequence
because those paths reach the hook with different register states. The other
three landings do not carry the bug: `Decide` returns void and their landings
test the flag global, not `eax`. The old `verify_dll.py` check could not catch
it because it checked the buggy shape -- a check that encodes the mistake
cannot find it.

The fix moves the test to sit right after `call DetourQuiver` and gives each
path its own `popfd`/`popad` -- the landing is 48 bytes now, the slot offsets
are unchanged, and `BuildStub` and `verify_dll.py` now check that the test is
adjacent to the call and that the `jne` lands on the skip's own
`popfd`/`popad`/`ret 4`. While the fix was being verified, `verify_dll.py`
caught a smaller mistake of the same kind: this machine's capstone disassembles
`pushad`/`popad` as `pushal`/`popal`, so the image check's expected sequence
has to carry those names.

Two bounded log lines were added so the next run answers its own question
instead of needing one: the first eight refused unequips (one line per refuse,
naming the slot and the keep count) and, once per launch, the first failure to
read the quiver control. Teleport is still open: if the rebuild's hide goes
through `UnequipCharacterSlot` at slot 11, the fixed landing's skip covers it
when the control says 1; if it goes through another path, the hide is stock on
a path this hook does not stand on, and covering it would need a second hook
or a re-equip after the rebuild.

### The crash the fixed landing exposed, and the slot that held an address

The next run crashed -- ERROR #132, ACCESS_VIOLATION -- whenever the checkbox
was off and a ranged-to-melee switch ran the stock unequip, and never when the
checkbox was on. Three reports, three fault addresses: `0x03638C9D` (read of
`0x00000000`), `0x03838C9F` (write of `0xE7596E70`), `0x06C88C9D` (read of
itself). None is in a registered module, the bytes at each fault are data, not
code, and the low sixteen bits are the same in all three: `C9D`/`C9F`. The
registers at the fault -- `EBX=11`, the frame pointer, `[ebp+8]=11`, `esp` one
push below `ebp` -- say the stock run got through the prologue replay and died
on the landing's last instruction, the `E9` jmp.

The run's own log named the landing page: `0x31c0000`, `0x33c0000`,
`0x6810000`. The quiver landing sits at `STUB_PAGE_QUIVER = 0x30B` in the page
(the predicate stub at `0x300`, eleven bytes), and the slot at offset 39 had
been filled with `ADDR_UNEQUIP_RESUME`, `0x478967` -- an address, where an
`E9` jmp's operand is a displacement from the next instruction. The stock run
therefore jumped to `page + 0x30B + 43 + 0x478967`, which for those three
pages is `0x3638C9D`, `0x3838C9D` (the report faults two bytes in, after a
harmless garbage instruction) and `0x6C88C9D` -- the three fault addresses
exactly, and the constant `C9D` is the constant `0x478992` low bits of a
64K-aligned page. The skip path answers `ret 4` and never takes the jmp, which
is why the checkbox on never crashed and the old EAX-buggy landing -- which
refused almost every unequip -- never reached the jmp either: the bug had been
in the table since the first build, masked twice over.

The fix computes the displacement the way the predicate stub's own jmp slot is
computed -- `ADDR_UNEQUIP_RESUME` minus the address just past the jmp -- and
the read-back check now compares the slot against that displacement instead of
the address. The push/ret landings are unaffected: their resume slots are
popped by a `ret`, which wants the address. The lesson the landing's comment
now carries: the four landings that resume by pushing and returning want an
address in the slot, and the one that resumes by jumping wants a distance, and
nothing in the build told them apart until a crash report did.

