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

`python probe_hooksite.py`, both copies, exit 0:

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
- the whole `.text` of the two copies is compared, and the only difference is one
  byte in `0x3fe000` at `0x5b2122`, `9e` against `bc`. The watcher, the reconcile,
  the setter, the toggle, `OnSheatheEvent 0x5ffb10` and `PlaySheatheSound
  0x458530` are clean of it, so everything that decides the outcome is identical
  between the two.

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
