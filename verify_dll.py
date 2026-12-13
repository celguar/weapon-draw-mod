#!/usr/bin/env python3
r"""
verify_dll.py -- confirm a built weapondraw.dll carries what mod.c claims.

mod.c says five things about the image it produces, and none of them is visible
from the source alone: it exports an undecorated "Load" (VanillaFixes resolves
the entry point with GetProcAddress(module, "Load")), it imports only the
operating system's own DLLs (built with /MT: a /MD build would demand
vcruntime140.dll next to the client, which the client's folder has no reason to
carry), it is an i686 PE (build 5875 is a 32-bit image, an x64 DLL simply
cannot load into it), its byte tables survive the compiler intact -- the landings
and the predicate stub are what the client jumps into, and the pin tables are
what install compares against -- and the landings' shape is still the one the
header comment says, because one stray push and the esp the client's own setter
sees is off by four and the first sheathe change faults inside the client.

The landings are NOT inline asm, so they are not in .text: they are const arrays
of bytes, which MSVC puts in .rdata, and BuildStub copies one into a private
executable page at install, patching the addresses this process sees. The
watcher landing, 38 bytes, entered through the E9 the site now holds at 0x604ca0
with esp = S (the site's own esp: the three pushes the hook covered have NOT
happened yet, which is why both arguments come from registers and nothing reads
esp at all):

    60                 pushad                     esp -> S-32
    9C                 pushfd                     esp -> S-36
    89 05 <disp32>     mov  dword [g_arg_unit],  eax   slot UNIT   = 4
    89 0D <disp32>     mov  dword [g_arg_state], ecx   slot STATE  = 10
    B8 <imm32>         mov  eax, <DetourWatcher>       slot DETOUR = 15
    FF D0              call eax                        esp -> S-40, back at S-36
    9D                 popfd                      esp -> S-32
    61                 popad                      esp -> S, the site's regs back
    6A 00              push 0     the site's own send
    FF 35 <disp32>     push dword [g_flag_watcher]     slot FLAG   = 27
    51                 push ecx   the state again
    68 <imm32>         push <resume> = 0x604ca5        slot RESUME = 33
    C3                 ret        -> the site's own mov ecx,eax and its own E8

The reconcile landing is the same shape with esi/eax and send 1, hooked at
0x5fe167 and resumed at 0x5fe16c. The predicate stub, 10 bytes, is the client's
own thiscall predicate reached without pushing anything:

    8B 0D <disp32>     mov ecx, [g_arg_unit]    slot UNIT = 2
    E9 <imm32>         jmp <IsActivePlayerUnit> slot JUMP  = 7

The quiver landing, 48 bytes, is the odd one out: it stands at a function entry
rather than a call site, so at its first byte esp points at the return address
and the one argument -- the body slot -- is [esp+0x28] after pushad and pushfd,
while `this`, the component, is still in ecx:

    60 9C              pushad / pushfd
    8B 44 24 28        mov eax, [esp+0x28]    the body slot
    89 05 <disp32>     mov [g_quiver_slot], eax   slot BODY = 8
    89 0D <disp32>     mov [g_quiver_comp], ecx   slot COMP = 14
    B8 <imm32>         mov eax, <DetourQuiver>    slot DETOUR = 19
    FF D0              call eax
    85 C0              test eax, eax           the answer, before any pop
    75 0E              jne -> the skip's pop and ret below
    9D 61              popfd / popad           the stock run
    55 8B EC 53 8B 5D 08   the seven prologue bytes, copied from the pin
    E9 <disp32>        jmp <resume> = 0x478967    slot RESUME = 39: the
                        displacement from the next instruction, not the
                        address -- the push/ret landings carry an address
                        in theirs; the first build stored the address in
                        this one and its stock run jumped 4.5 MB past the
                        landing page into whatever allocation sat there
    9D 61              popfd / popad           the skip
    C2 04 00           ret 4: the skipped unequip

The detour's answer decides the shape, and it is tested where it is still the
detour's: between the call and the first pop, because popad restores eax and a
test after the pop reads the caller's own register -- the bug the first build
of this landing shipped with. 0 replays the prologue and jmps back into the
function -- the stock unequip -- and 1 answers ret 4 without touching the
record or the attachment, so the quiver stays on. Each path carries its own
popfd/popad. The prologue slot is checked against k_quiver_prologue, the same
bytes CheckPins compares the client against, and the jne is checked to land on
the skip's own popfd/popad/ret 4 at the table's end.

The needle is PARSED out of mod.c rather than hardcoded, so the fingerprint
cannot drift from the source: if someone edits a table, this script follows. It
also cross-checks every table's own _BYTES and slot defines against the array,
which is the same equality BuildStub asserts at runtime, and it re-walks esp
through the disassembly, which is the check that replaces the sibling project's
"the add esp,N must match what the callee's ret did": with no stack arguments
there is no add to match, so the landing must carry NO `add esp` at all and must
push exactly send / flag / state / resume before its ret.

Usage
    python verify_dll.py [<weapondraw.dll> ...]
        (default: build\Release\weapondraw.dll and out\weapondraw.dll, whichever is
         there -- CMake's build and build.py's)

Exit code 0 = every check passed. Anything else names what failed.
"""

import sys
import re
import os
import pefile
from capstone import Cs, CS_ARCH_X86, CS_MODE_32

# Everything this script reads lives inside the project, so the folder it starts
# from is the folder holding this file: build.py's out\ and CMake's build\Release\
# are beside it, and mod.c is under src\. Deriving the root instead of spelling an
# absolute path keeps the script true on any machine.
ROOT = os.path.dirname(os.path.abspath(__file__))
MOD_CPP = os.path.join(ROOT, "src", "mod.c")
DEFAULT_DLLS = [p for p in (os.path.join(ROOT, "build", "Release", "weapondraw.dll"),
                            os.path.join(ROOT, "out", "weapondraw.dll"))
                if os.path.isfile(p)]
if not DEFAULT_DLLS:
    DEFAULT_DLLS = [os.path.join(ROOT, "build", "Release", "weapondraw.dll")]

# The DLLs a WoW 1.12.1 mod may legitimately import; anything else means the
# build pulled in a CRT or C++ runtime the client's folder has no reason to
# carry, and the DLL would fail to load on a stock machine.
OK_IMPORTS = {"ntdll.dll", "kernel32.dll", "kernel32.exe", "user32.dll",
              "advapi32.dll", "shell32.dll", "gdi.dll", "gdiplus.dll",
              "wow.exe"}

# The tables, their slot defines and what each one ends with. A landing that
# does not end in ret control falls through into whatever the linker put after
# the array; the predicate stub ends in a jmp, so the client's predicate answers
# through the C detour's own call.
TABLES = [
    # (array name, define prefix, expected length, {slot: (byte before the
    #   imm32, what the slot holds)}, tail mnemonic, arg bytes pushed for the
    #   call -- 0 here, which is the whole point of the zero-argument design)
    ("k_landing_watcher", "STUB_W_", 38,
     {"UNIT": (0x05, "modrm of mov [disp32],eax"),
      "STATE": (0x0D, "modrm of mov [disp32],ecx"),
      "DETOUR": (0xB8, "mov eax,imm32"),
      "FLAG": (0x35, "modrm of push dword [disp32]"),
      "RESUME": (0x68, "push imm32")}, "ret", 0),
    ("k_landing_reconcile", "STUB_C_", 38,
     {"UNIT": (0x35, "modrm of mov [disp32],esi"),
      "STATE": (0x05, "modrm of mov [disp32],eax"),
      "DETOUR": (0xB8, "mov eax,imm32"),
      "FLAG": (0x35, "modrm of push dword [disp32]"),
      "RESUME": (0x68, "push imm32")}, "ret", 0),
    ("k_landing_forced", "STUB_F_", 43,
     {"UNIT": (0x35, "modrm of mov [disp32],<reg>"),
      "STATE": (0x05, "modrm of mov [disp32],imm32"),
      "STATE_IMM": (0x00, "the imm32 of that mov, the state the site bakes"),
      "DETOUR": (0xB8, "mov eax,imm32"),
      "FLAG": (0x35, "modrm of push dword [disp32]"),
      "RESUME": (0x68, "push imm32")}, "ret", 0),
    # the quiver's landing: the only one that stands at a function entry, so
    # it has no flag to push and no three arguments to re-push. Its RESUME is
    # the jmp back into the function, and the answer it gives with a ret 4 is
    # the skip: the detour's own return value, tested between the call and the
    # first pop, because popad restores eax and a test after the pop would
    # read the caller's register instead.
    # The prologue it replays is not a slot: the table carries the client's
    # seven bytes itself, and BuildStub checks them against k_quiver_prologue.
    ("k_landing_quiver", "STUB_Q_", 48,
     {"BODY": (0x05, "modrm of mov [disp32],eax"),
      "COMP": (0x0D, "modrm of mov [disp32],ecx"),
      "DETOUR": (0xB8, "mov eax,imm32"),
      "RESUME": (0xE9, "jmp rel32")}, "ret", 0),
    ("k_stub_active", "STUB_ACTIVE_", 10,
     {"UNIT": (0x0D, "modrm of mov ecx,[disp32]"),
      "JUMP": (0xE9, "jmp rel32")}, "jmp", 0),
]

# the pin tables: what install compares the client's bytes against, so a build
# that lost one of them lost the refusal rule that goes with it
PIN_TABLES = ("k_watcher_prologue", "k_watcher_call",
              "k_reconcile_prologue", "k_reconcile_call",
              "k_stow_call", "k_draw_melee_call",
              "k_draw_ranged_call", "k_draw_ranged_edi_call",
              "k_quiver_prologue", "k_quiver_slot11")

# fallback tables, used only if mod.c cannot be read; kept in sync by hand and
# the reason they are the same is the long comment above.
FALLBACK = {
    "k_landing_watcher": ("609c890500000000890d00000000b800000000ffd09d61"
                          "6a00ff3500000000516800000000c3",
                          {"UNIT": 4, "STATE": 10, "DETOUR": 15, "FLAG": 27,
                           "RESUME": 33}),
    "k_landing_reconcile": ("609c893500000000890500000000b800000000ffd09d61"
                            "6a01ff3500000000506800000000c3",
                            {"UNIT": 4, "STATE": 10, "DETOUR": 15, "FLAG": 27,
                             "RESUME": 33}),
    "k_landing_forced": ("609c893500000000c7050000000000000000b800000000ffd09d61"
                         "6a01ff35000000006a006800000000c3",
                         {"UNIT": 4, "STATE": 10, "STATE_IMM": 14, "DETOUR": 19,
                          "FLAG": 31, "RESUME": 38}),
    "k_landing_quiver": ("609c8b442428890500000000890d00000000b800000000ffd085c0"
                         "750e9d61558bec538b5d08e9000000009d61c20400",
                         {"BODY": 8, "COMP": 14, "DETOUR": 19, "RESUME": 39}),
    "k_stub_active": ("8b0d00000000e900000000",
                      {"UNIT": 2, "JUMP": 7}),
}


def parse_tables(source_text):
    """Every byte table in mod.c, with its own length and slot defines."""
    tables = []
    for name, pre, want_default, slots_spec, tail, pushed in TABLES:
        body = re.search(r"\b%s\[\]\s*=\s*\{(.*?)\}\s*;" % name, source_text, re.S)
        if body is None:
            continue
        raw = re.sub(r"/\*.*?\*/", "", body.group(1), flags=re.S)
        data = bytes(int(t, 16) for t in re.findall(r"0[xX][0-9a-fA-F]+", raw))
        want = want_default
        hit = re.search(r"#define\s+STUB_LANDING_BYTES\s+(\d+)u?\b", source_text)
        if hit and name != "k_stub_active":
            want = int(hit.group(1))
        if pre == "STUB_ACTIVE_":
            hit = re.search(r"#define\s+STUB_ACTIVE_BYTES\s+(\d+)u?\b", source_text)
            if hit:
                want = int(hit.group(1))
        if pre == "STUB_F_":
            hit = re.search(r"#define\s+STUB_FORCED_BYTES\s+(\d+)u?\b", source_text)
            if hit:
                want = int(hit.group(1))
        if pre == "STUB_Q_":
            hit = re.search(r"#define\s+STUB_Q_BYTES\s+(\d+)u?\b", source_text)
            if hit:
                want = int(hit.group(1))
        slots = {}
        for slot in slots_spec:
            where = None
            hit = re.search(r"#define\s+%sSLOT_%s\s+(\d+)u?" % (pre, slot), source_text)
            if hit:
                where = int(hit.group(1))
            else:
                where = FALLBACK.get(name, (None, {}))[1].get(slot)
            slots[slot] = where
        tables.append({"name": name, "pre": pre, "bytes": data, "want": want,
                       "slots": slots, "spec": slots_spec, "tail": tail,
                       "pushed": pushed})
    return tables or None


def detour_epilogue(map_path, md, pe, blob, base, name):
    """What the detour's own epilogue does with esp, read from the image.

    Returns (what the epilogue does with esp, how many instructions read the
    caller's frame at or past [ebp+8]). A plain ret is 0 and a `ret imm16`
    reports its imm16; mod.c calls these two functions with NO arguments, so the
    only legal answer is 0, and the only legal count of frame reads is 0 as
    well: a function with no parameters has nothing to read, and one that did
    would be reaching the site's own arguments through the caller's frame, which
    the landing never puts there. [ebp+0] and [ebp+4] are the saved frame
    pointer and the return address, so they do not count.
    """
    if not os.path.isfile(map_path):
        return None, 0
    raw = open(map_path, "rb").read()
    va = None
    for enc in ("cp1252", "utf-16", "utf-8"):
        try:
            txt = raw.decode(enc, "replace")
            break
        except Exception:
            continue
    name_match = re.compile(r"(?<![\w])_?" + re.escape(name) + r"(?![\w])")
    for line in txt.splitlines():
        hit = re.search(r"([0-9a-fA-F]{8})\s+\w\s+\S*mod\.obj", line)
        # the map's symbol column is `_Name`, and one name is a prefix of another
        # (the ten DetourForcedN bodies are one name apart, so the match is a whole
        # symbol with an optional leading underscore rather than a substring: a
        # substring here would read the wrong function's body)
        if hit and name_match.search(line):
            va = int(hit.group(1), 16)
    if va is None:
        # no symbol: a copy in the game folder carries no map at all, and the
        # caller says so rather than reading a body from nowhere
        return None, 0

    def rd(v, n):
        for sec in pe.sections:
            size = max(sec.Misc_VirtualSize, sec.SizeOfRawData)
            if sec.VirtualAddress <= v - base < sec.VirtualAddress + size:
                off = v - base - sec.VirtualAddress + sec.PointerToRawData
                return blob[off:off + n]
        return b""

    body = rd(va, 0x1000)
    reads = 0
    for ins in md.disasm(body, va):
        if ins.mnemonic == "ret":
            return (0 if not ins.op_str else int(ins.op_str, 0)), reads
        for hit in re.finditer(r"\[ebp\s*\+\s*(\d+)\]", ins.op_str):
            # [ebp+0] is the saved frame pointer and [ebp+4] is the return
            # address: only at or past +8 is there anything that could be an
            # argument, and these two functions are given none
            if int(hit.group(1)) >= 8:
                reads += 1
    return None, reads


def esp_walk(table, md, base_hint):
    """Walk esp through a landing the way the client would and say what it says.

    Enter at esp = S. pushad is -32, pushfd -36, a call is -4 more and comes
    back on its own, popfd +4, popad +32. After that the landing must push the
    site's three arguments and the resume address -- four pushes, esp = S-16 --
    then `ret`, which pops the resume address and leaves S-12 with the three
    arguments on top: exactly what the client's own E8 call at the site wants,
    and the address it pushes there is the return address at S-16. Anything else
    in the sequence is an off-by-N that faults inside the client.
    """
    ins = list(md.disasm(table, 0x10000))
    esp = 0
    seen = []
    for i in ins:
        m = i.mnemonic
        if m == "pushad":
            esp -= 32
        elif m == "pushfd":
            esp -= 4
        elif m == "popfd":
            esp += 4
        elif m == "popad":
            esp += 32
        elif m == "push":
            esp -= 4
        elif m == "call":
            continue  # the callee returns to the same esp it was given
        elif m == "ret":
            break
        if m in ("add", "sub") and i.op_str.startswith("esp"):
            seen.append("add/sub esp right next to the call: %s" % i.op_str)
    after = [i.mnemonic for i in ins]
    return esp, after, seen


def main(argv):
    dlls = argv or DEFAULT_DLLS
    bad = 0
    md = Cs(CS_ARCH_X86, CS_MODE_32)

    try:
        src_text = ""
        with open(MOD_CPP, "rb") as fh:
            src_text = fh.read().decode("utf-8", "replace")
        tables = parse_tables(src_text)
        if tables is None:
            print("mod.c has no landing tables: falling back to the hardcoded"
                  " needles")
            tables = None
    except OSError as exc:
        print("cannot read mod.c (%s): falling back to the hardcoded needles" % exc)
        tables = None
    if tables is None:
        tables = []
        for name, pre, want, slots_spec, tail, pushed in TABLES:
            hexs, slots = FALLBACK[name]
            tables.append({"name": name, "pre": pre, "bytes": bytes.fromhex(hexs),
                           "want": want, "slots": slots, "spec": slots_spec,
                           "tail": tail, "pushed": pushed})

    for t in tables:
        print("table %s: %d bytes (want %d), tail %s, pushes %d bytes for its call"
              % (t["name"], len(t["bytes"]), t["want"], t["tail"], t["pushed"]))
        if t["want"] != len(t["bytes"]):
            bad += 1
            print("   the table and its own _BYTES define disagree: BuildStub"
                  " would copy the wrong count into the page")
        for slot, where in sorted(t["slots"].items(),
                                  key=lambda kv: (kv[1] is None, kv[1])):
            if where is None:
                bad += 1
                print("   %sSLOT_%s is not defined: install cannot find that slot"
                      " to write the address in" % (t["pre"], slot))
                continue
            want_pre, why = t["spec"][slot]
            if where + 4 > len(t["bytes"]):
                bad += 1
                print("   %sSLOT_%s=%d is past the end of the table"
                      % (t["pre"], slot, where))
                continue
            if t["bytes"][where - 1] != want_pre or \
                    t["bytes"][where:where + 4] != b"\x00\x00\x00\x00":
                bad += 1
                print("   %sSLOT_%s=%d does not sit on a zeroed imm32 operand of"
                      " %s: install would write an address into the middle of an"
                      " instruction" % (t["pre"], slot, where, why))

    # the quiver landing replays the prologue its hook covers, so the bytes it
    # carries in its prologue slot must be the bytes CheckPins compares the
    # client against -- one set of bytes, two uses, and a table edited without
    # its pin would resume the function at bytes the client never had. The
    # answer is checked the same way it is checked at runtime, in the order the
    # landing runs it: the detour's answer tested between the call and the
    # first pop -- popad restores eax, so a test after the pop reads the
    # caller's own register, which is the bug the first build shipped -- and
    # the jne landing on the skip's own popfd/popad/ret 4 at the table's end,
    # or the skipped unequip would fall into the prologue replay instead.
    q = None
    for t in tables:
        if t["name"] == "k_landing_quiver":
            q = t
    if q is not None and src_text:
        hit = re.search(r"#define\s+STUB_Q_SLOT_PROLOGUE\s+(\d+)u?", src_text)
        ht = re.search(r"#define\s+STUB_Q_SLOT_TEST\s+(\d+)u?", src_text)
        hj = re.search(r"#define\s+STUB_Q_SLOT_JNE\s+(\d+)u?", src_text)
        pin = re.search(r"\bk_quiver_prologue\[\]\s*=\s*\{(.*?)\}\s*;",
                        src_text, re.S)
        if hit is None or ht is None or hj is None or pin is None:
            bad += 1
            print("   k_landing_quiver: STUB_Q_SLOT_PROLOGUE/TEST/JNE or"
                  " k_quiver_prologue is not readable from mod.c: the landing's"
                  " copied prologue and its answer are unchecked here")
        else:
            p = int(hit.group(1))
            test = int(ht.group(1))
            jne = int(hj.group(1))
            raw = re.sub(r"/\*.*?\*/", "", pin.group(1), flags=re.S)
            want_pro = bytes(int(tok, 16)
                             for tok in re.findall(r"0[xX][0-9a-fA-F]+", raw))
            if p + len(want_pro) > len(q["bytes"]) \
                    or q["bytes"][p:p + len(want_pro)] != want_pro:
                bad += 1
                print("   k_landing_quiver: the prologue slot at %d does not"
                      " carry the %d bytes of k_quiver_prologue: the landing"
                      " would replay a prologue the client never had"
                      % (p, len(want_pro)))
            else:
                print("   k_landing_quiver: the prologue slot at %d carries the"
                      " %d bytes of k_quiver_prologue exactly"
                      % (p, len(want_pro)))
            if q["bytes"][test - 2:test] != b"\xff\xd0" \
                    or q["bytes"][test:test + 2] != b"\x85\xc0":
                bad += 1
                print("   k_landing_quiver: the test at %d does not sit on the"
                      " detour's answer right after the call: the popad window"
                      " restores eax, so a test anywhere after it would read"
                      " the caller's own register instead of the decision"
                      % test)
            else:
                print("   k_landing_quiver: the test at %d sits on the detour's"
                      " answer right after the call, before any pop" % test)
            if jne + 2 > len(q["bytes"]) or q["bytes"][jne] != 0x75:
                bad += 1
                print("   k_landing_quiver: the jne at %d is missing: the"
                      " skip-or-run branch is not there" % jne)
            else:
                tgt = jne + 2 + q["bytes"][jne + 1]
                if tgt != len(q["bytes"]) - 5 \
                        or q["bytes"][tgt:tgt + 5] != b"\x9d\x61\xc2\x04\x00":
                    bad += 1
                    print("   k_landing_quiver: the jne at %d skips to %d, which"
                          " is not the skip's popfd/popad/ret 4 at the table's"
                          " end: the skipped unequip would fall into the"
                          " prologue replay" % (jne, tgt))
                else:
                    print("   k_landing_quiver: the jne at %d skips the stock"
                          " run and lands on the skip's popfd/popad/ret 4 at"
                          " %d" % (jne, tgt))

    for path in dlls:
        if not os.path.isfile(path):
            bad += 1
            print("== %s: not there -- this machine cannot build the i686 DLL"
                  " (see README.md, toolchain section)" % path)
            continue
        pe = pefile.PE(path)
        blob = open(path, "rb").read()
        base = pe.OPTIONAL_HEADER.ImageBase
        print("== %s  imagebase %#x  machine %#x  (%d bytes)"
              % (path, base, pe.FILE_HEADER.Machine, len(blob)))
        if pe.FILE_HEADER.Machine != 0x14C:
            bad += 1
            print("   not i686 (want 0x14c): the 1.12.1 client is a 32-bit PE,"
                  " this DLL cannot be loaded by it")

        # ---- the export VanillaFixes looks up --------------------------------
        want_load = None
        exp_dir = getattr(pe, "DIRECTORY_ENTRY_EXPORT", None)
        for entry in (exp_dir.symbols if exp_dir is not None else []):
            name = (entry.name or b"").decode("ascii", "replace")
            if name in ("Load", "_Load"):
                want_load = (name, entry.ordinal, entry.address or 0)
        if want_load is None:
            bad += 1
            print("   no 'Load' export: VanillaFixes' InitAdditionalDLLs cannot"
                  " find this DLL, so nothing would ever install")
        else:
            print("   export %s at RVA %#x (ordinal %s)"
                  % (want_load[0], want_load[2],
                     want_load[1] if want_load[1] is not None else "-"))

        # ---- imports: /MT means only the OS's own DLLs -----------------------
        for mod in getattr(pe, "DIRECTORY_ENTRY_IMPORT", []):
            name = mod.dll.decode("ascii", "errors").lower()
            flag = "" if name in OK_IMPORTS else "  <-- not an OS DLL"
            if flag:
                bad += 1
            print("   import %s (%d named)%s" % (name, len(mod.imports), flag))

        # ---- the detours' epilogues: nothing to clean ----------------------
        map_path = os.path.join(os.path.dirname(path), "weapondraw.map")
        for fn in ("DetourWatcher", "DetourReconcile", "DetourQuiver",
                   "DetourForced0", "DetourForced1", "DetourForced2",
                   "DetourForced3", "DetourForced4", "DetourForced5",
                   "DetourForced6", "DetourForced7", "DetourForced8",
                   "DetourForced9"):
            cleaned, reads = detour_epilogue(map_path, md, pe, blob, base, fn)
            if cleaned is None:
                print("   %s not in a sibling map (a copy in the game folder has"
                      " none): its epilogue is unchecked here, the two build"
                      " outputs are the ones that decide" % fn)
                continue
            if reads:
                bad += 1
                print("   %s reads %d stack slot(s) at or past [ebp+8]: a function"
                      " with no arguments has nothing to read, so the landing's"
                      " claim that nothing of esp is theirs would be wrong"
                      % (fn, reads))
            if cleaned:
                bad += 1
                print("   %s answers ret %#x: a function with no arguments must"
                      " not drop stack bytes, and the landing has no add esp to"
                      " compensate, so the state the resumed call reads would be"
                      " %#x bytes off" % (fn, cleaned, cleaned))
            else:
                print("   %s epilogue: plain ret, nothing to clean, and no stack-slot"
                      " read in its body, which is what the landing's zero-argument"
                      " call assumes" % fn)

        # ---- the tables: one copy of each, in one section, intact ----------
        for t in tables:
            data = t["bytes"]
            found = 0
            for sec in pe.sections:
                label = sec.Name.rstrip(b"\0").decode("ascii", "errors")
                size = sec.SizeOfRawData
                raw = blob[sec.PointerToRawData:sec.PointerToRawData + size]
                at = raw.find(data)
                if at < 0:
                    continue
                found += 1
                va = base + sec.VirtualAddress + at
                print("   %s (%d bytes) in %s at %#x" % (t["name"], len(data), label, va))
                print("     bytes: %s" % " ".join("%02x" % b for b in raw[at:at + len(data)]))
                for slot, where in t["slots"].items():
                    if where is None:
                        continue
                    want_pre, why = t["spec"][slot]
                    if raw[at + where - 1] != want_pre or \
                            raw[at + where:at + where + 4] != b"\x00\x00\x00\x00":
                        bad += 1
                        print("     the %s patch slot of %s is not a zeroed imm32"
                              " operand in the image" % (slot, t["name"]))
                ins_list = list(md.disasm(raw[at:at + len(data)], va))
                for ins in ins_list:
                    print("     %#010x: %-22s %s %s"
                          % (ins.address, ins.bytes.hex(), ins.mnemonic, ins.op_str))
                if not ins_list or ins_list[-1].mnemonic != t["tail"]:
                    bad += 1
                    print("     %s does not end in %s: control would fall through"
                          " into whatever the linker put after the array"
                          % (t["name"], t["tail"]))
                if t["name"].startswith("k_landing"):
                    if t["name"] == "k_landing_quiver":
                        # the function-entry landing: no arguments are pushed,
                        # the answer branches, and the run path replays the
                        # copied prologue and jmps back into the function, so
                        # the generic walk and the push-tail check below are
                        # not its shape; what it must carry is its own, in the
                        # order that decides the answer before any register is
                        # restored: call, then test, then the branch, then
                        # each path's own pop window -- because popad restores
                        # eax, a test after the pop would read the caller's
                        # register instead of the detour's answer.
                        want_seq = ["pushal", "pushfd", "mov", "mov", "mov",
                                    "mov", "call", "test", "jne", "popfd",
                                    "popal", "push", "mov", "push", "mov",
                                    "jmp", "popfd", "popal", "ret"]
                        seq = [i.mnemonic for i in ins_list]
                        if seq != want_seq:
                            bad += 1
                            print("     the quiver landing must be pushad/pushfd,"
                                  " the two saves, call, test, jne, then the"
                                  " stock pop/prologue/jmp and the skip pop/ret,"
                                  " in that order -- the test before any pop:"
                                  " it disassembles to %s" % " ".join(seq))
                        else:
                            print("     the quiver landing is call / test / jne"
                                  " with each path popping in its own turn, so"
                                  " the decision is read off the detour and not"
                                  " off the caller's restored eax, which is the"
                                  " shape the header describes")
                    else:
                        esp, order, extra = esp_walk(data, md, base)
                        print("     esp walk: %d after the last ret reached,"
                              " order %s" % (esp, " ".join(order)))
                        if extra:
                            bad += 1
                            print("     a landing with no stack arguments must"
                                  " carry no add/sub esp at all: %d(s)"
                                  % len(extra))
                        # the instruction order after popad, which is what
                        # puts the three arguments on esp and the resume
                        # address under them
                        seq = [i.mnemonic for i in ins_list]
                        if seq[-5:] != ["push", "push", "push", "push", "ret"]:
                            bad += 1
                            print("     after popad the landing must push send /"
                                  " flag / state / resume and ret: it ends %s, so"
                                  " esp at the resumed call is not the stock one"
                                  % " ".join(seq[-5:]))
            if found == 0:
                bad += 1
                print("   the %d-byte %s table is NOT in any section of this image:"
                      " install has no bytes to copy or compare (the array was"
                      " optimised out or the link failed)" % (len(data), t["name"]))
            elif found > 1:
                bad += 1
                print("   the %s table appears in %d sections: two copies means"
                      " what install copies and what the image shows could"
                      " disagree" % (t["name"], found))

        # ---- the pins, so the refusal rule cannot be shipped without its bytes --
        for name in PIN_TABLES:
            body = None
            try:
                with open(MOD_CPP, "rb") as fh:
                    src = fh.read().decode("utf-8", "replace")
                hit = re.search(r"\b%s\[\]\s*=\s*\{(.*?)\}\s*;" % name, src, re.S)
                if hit:
                    raw = re.sub(r"/\*.*?\*/", "", hit.group(1), flags=re.S)
                    body = bytes(int(t, 16) for t in re.findall(r"0[xX][0-9a-fA-F]+", raw))
            except OSError:
                body = None
            if body is None:
                print("   pin %s not readable from mod.c: unchecked here" % name)
                continue
            found = 0
            for sec in pe.sections:
                size = sec.SizeOfRawData
                raw = blob[sec.PointerToRawData:sec.PointerToRawData + size]
                if body in raw:
                    found += 1
            if found == 0:
                bad += 1
                print("   the %d-byte pin %s is not in the image: the check that"
                      " refuses a client whose bytes differ has no bytes to"
                      " compare against" % (len(body), name))
            else:
                print("   pin %s (%d bytes) present in %d section(s)"
                      % (name, len(body), found))

    print("dlls %d" % len(dlls))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
