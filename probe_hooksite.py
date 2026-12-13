#!/usr/bin/env python3
r"""
probe_hooksite.py -- re-check the weapondraw.dll hook sites on a real 1.12.1 client.

weapondraw.dll refuses to patch unless the bytes at its hook addresses match what
benilla-re documented for build 5875, so this script is the build-time sanity
check behind that rule: it prints the prologue, the pinned call window and the
setter call of every function the mod touches, the quiver's entry and its
slot-11 arm, asserts the expected bytes, and proves that all the clients you
point it at carry IDENTICAL .text at the addresses the mod uses (a Turtle-Wow
flavor and a vanilla copy take the same patch because their code is the same).

Usage
    python probe_hooksite.py [<WoW.exe> ...]  (default: the WoW.exe list in
                                              probe_hooksite.local.txt, else the
                                              SHEATHE_PROBE_EXES ';' list)

What it prints
    Per client: imagebase, the .text section map, and for every pinned address
    the raw bytes plus capstone's disassembly, so you can see the instruction
    boundaries and where the 5-byte E9 rel32 cut lands. It also walks each
    hooked function one instruction at a time from its own entry and requires
    each E9 address AND each resume address to be one of those starts, which is
    the other half of the rule: pinning the right bytes at an address that is
    the middle of an instruction is as wrong as pinning the wrong ones. And it
    resolves each site's E8 and requires the call to land on the setter at
    0x611cf0, the same check mod.c makes before it writes anything. The quiver's
    function is checked by its two pins instead of a HOOKS sweep: its entry,
    whose seven bytes prove the resume boundary the five-byte hook leaves behind,
    and its slot-11 arm, whose bytes the pin already carries the E8 that detaches
    the quiver model.

Exit code 0 = every expected byte sequence matched on every client. Non-zero
means one of them is not the build the mod was written for, and the mod would
log a refusal rather than patch it.
"""

import sys
import os
import re
from capstone import Cs, CS_ARCH_X86, CS_MODE_32
import pefile

# Addresses are absolute virtual addresses for a client loaded at its imagebase
# (0x400000 for these exes; there is no ASLR on this PE, so the benilla-re
# convention -- absolute VA, and inside .text the file offset is VA itself --
# applies here unchanged).
SITES = [
    ("watcher of the server's sheathe byte, prologue", 0x604C70, 0x40),
    ("watcher: the pinned pushes, the mov ecx and the call", 0x604CA0, 0x11),
    ("animation reconcile, prologue", 0x5FDF80, 0x30),
    ("reconcile: the pinned pushes, the mov ecx and the call", 0x5FE167, 0x11),
    # the three state-0 (sheathe) setter calls inside the reconcile: same pinned
    # shape as the fallback, but the state is a baked push 0 rather than a
    # register, so their letters are what says whether the sheathe direction
    # animates at all
    ("reconcile: flag-0x4 stow, the pinned pushes and the call", 0x5FDFB1, 0x11),
    ("reconcile: flag-0x10 stow outside the ranged state, pushes and call",
     0x5FE06B, 0x11),
    ("reconcile: flag-0x10 stow in the other states, pushes and call", 0x5FE110,
     0x11),
    # the reconcile's two forced draws: same shape, the third push is push 1
    ("reconcile: melee draw forced by an attack target, pushes and call", 0x5FE0F1,
     0x11),
    ("reconcile: melee draw forced by flag 0x20, pushes and call", 0x5FE133, 0x11),
    # the setter calls the client's play makes: an attack, an attacker-state
    # message, and three places a ranged spell is cast. These are what says
    # whether a remote unit that was told to attack animates its draw
    ("play: melee attack start, pushes and call", 0x5ECD78, 0x11),
    ("play: attacker-state message, pushes and call", 0x625832, 0x11),
    ("play: spell of the casting unit itself, pushes and call", 0x6E5928, 0x11),
    ("play: spell start of another caster, pushes and call", 0x6E78EB, 0x11),
    ("play: ranged cast visual kit, pushes and call", 0x60F344, 0x11),
    ("the sheathe setter 0x611cf0, its refusal gates", 0x611CF0, 0x60),
    ("ApplySheatheChange (the instant half)", 0x611770, 0x30),
    ("AnimateSheatheChange (the animated half)", 0x611B60, 0x40),
    ("the manual toggle (the only instant 0 in the client)", 0x5EB480, 0x40),
    ("OnSheatheEvent ($SHL / $SHR: weapon move + sound)", 0x5FFB10, 0x30),
    ("PlaySheatheSound", 0x458530, 0x30),
    ("IsActivePlayerUnit (the thiscall the page's stub jumps to)", 0x5FA6D0, 0x20),
    # the quiver's function, UnequipCharacterSlot: the entry the mod's E9 stands
    # on -- the five bytes cover the first five of the seven-byte prologue and
    # the resume is the two bytes after them -- and the slot-11 arm inside it,
    # which detaches attachment 0x1a, the quiver model, and clears the record.
    # The function ends at its ret 4 at 0x478a9b, two nops of padding after it.
    ("UnequipCharacterSlot, the entry the quiver hook stands on", 0x478960, 0x30),
    ("UnequipCharacterSlot: the slot-11 arm, detach of attachment 0x1a", 0x478A18,
     0x20),
]

# What mod.c verifies at runtime before it writes the E9. Each window is the
# site's whole push sequence plus its `mov ecx,<this>`: 7 bytes where the state
# is a register push and 8 where it is a third push imm8. The hook's 5 bytes are
# inside that window, from its first byte, and the landing's resume is the mov
# ecx two bytes before the call, which the hook never touches.
EXPECT = {
    0x604CA0: bytes.fromhex("6a 00 6a 01 51 8b c8".replace(" ", "")),
    0x5FE167: bytes.fromhex("6a 01 6a 01 50 8b ce".replace(" ", "")),
    # push ebp / mov ebp,esp / mov eax,[ebp+0xc] / mov ecx,[ebp+8]
    0x604C70: bytes.fromhex("55 8b ec 8b 45 0c 8b 4d 08".replace(" ", "")),
    # push ebp / mov ebp,esp / push ecx / push ebx / push esi / push edi
    0x5FDF80: bytes.fromhex("55 8b ec 51 53 56 57 8b f1".replace(" ", "")),
    # the call opcode itself, at both sites: the pinned window ends in a call
    0x604CA7: bytes.fromhex("e8"),
    0x5FE16E: bytes.fromhex("e8"),
    # the three stow sites: their three pushes are three push imm8, 6 bytes, so
    # the 8-byte pinned window starts one byte EARLIER than the hook would at
    # site-7 -- which is not an instruction boundary, and an E9 there would never
    # be fetched, because the push before it is only 2 bytes wide. The hook sits
    # on the site's first push instead: its 5 bytes cover that push, the next one
    # and the opcode of the third, whose immediate byte survives as a byte no
    # instruction start ever reaches. The landing re-executes all three pushes.
    0x5FDFB1: bytes.fromhex("6a 01 6a 01 6a 00 8b ce".replace(" ", "")),
    0x5FE06B: bytes.fromhex("6a 01 6a 01 6a 00 8b ce".replace(" ", "")),
    0x5FE110: bytes.fromhex("6a 01 6a 01 6a 00 8b ce".replace(" ", "")),
    0x5FDFB9: bytes.fromhex("e8"),
    0x5FE073: bytes.fromhex("e8"),
    0x5FE118: bytes.fromhex("e8"),
    # the same eight-byte window at the other seven forced-state sites: the
    # third push carries the state the site bakes, so push 1 is the melee draw
    # and push 2 the ranged one, and the two spell sites reached from another
    # caster's message move edi rather than esi into ecx
    0x5FE0F1: bytes.fromhex("6a 01 6a 01 6a 01 8b ce".replace(" ", "")),
    0x5FE133: bytes.fromhex("6a 01 6a 01 6a 01 8b ce".replace(" ", "")),
    0x5ECD78: bytes.fromhex("6a 01 6a 01 6a 01 8b ce".replace(" ", "")),
    0x625832: bytes.fromhex("6a 01 6a 01 6a 01 8b ce".replace(" ", "")),
    0x6E5928: bytes.fromhex("6a 01 6a 01 6a 02 8b ce".replace(" ", "")),
    0x6E78EB: bytes.fromhex("6a 01 6a 01 6a 02 8b cf".replace(" ", "")),
    0x60F344: bytes.fromhex("6a 01 6a 01 6a 02 8b cf".replace(" ", "")),
    0x5FE0F9: bytes.fromhex("e8"),
    0x5FE13B: bytes.fromhex("e8"),
    0x5ECD80: bytes.fromhex("e8"),
    0x62583A: bytes.fromhex("e8"),
    0x6E5930: bytes.fromhex("e8"),
    0x6E78F3: bytes.fromhex("e8"),
    0x60F34C: bytes.fromhex("e8"),
    # the quiver's two pins, the same bytes mod.c's CheckPins compares: the
    # entry's seven-byte prologue -- push ebp / mov ebp,esp / push ebx /
    # mov ebx,[ebp+8] -- and the slot-11 arm: cmp ebx,0xb, jne past the arm,
    # the model in ecx, attachment 0x1a in edx, the E8 that detaches it, and
    # the first byte of the record's clear. The arm's E8 resolves to the same
    # 0x47a380 on every client that carries these bytes, which is what the pin
    # proves without a second check.
    0x478960: bytes.fromhex("55 8b ec 53 8b 5d 08".replace(" ", "")),
    0x478A18: bytes.fromhex("83 fb 0b 75 1a 8b 4e 38 ba 1a 00 00 00 e8 56 19 00 00 89".replace(" ", "")),
}

# The functions this mod hooks, and where each hook and resume sits inside
# them: the addresses the E9 gets written at and the address it returns to. A
# hook is only legal on an instruction start, because control reaches the site
# one whole instruction at a time and an E9 written in the middle of one is
# never fetched. Where the site's pushes are a register form they fill exactly
# 5 bytes and the hook is the whole sequence; where they are three push imm8
# they fill 6, so the hook starts on the site's FIRST push and covers the third
# push's opcode, leaving that push's immediate byte as a byte no instruction
# start ever reaches. Either way the resume is the site's `mov ecx,<this>`, two
# bytes before its call.
HOOKS = [
    # (function, window to sweep, (hook, resume, call) for that function)
    (0x604C70, 0x60, (0x604CA0, 0x604CA5, 0x604CA7)),
    (0x5FDF80, 0x230, (0x5FE167, 0x5FE16C, 0x5FE16E)),
    (0x5FDF80, 0x230, (0x5FDFB1, 0x5FDFB7, 0x5FDFB9)),
    (0x5FDF80, 0x230, (0x5FE06B, 0x5FE071, 0x5FE073)),
    (0x5FDF80, 0x230, (0x5FE110, 0x5FE116, 0x5FE118)),
    (0x5FDF80, 0x230, (0x5FE0F1, 0x5FE0F7, 0x5FE0F9)),
    (0x5FDF80, 0x230, (0x5FE133, 0x5FE139, 0x5FE13B)),
    # the play's sites, swept from the ret that ends the function before them:
    # a ret is an instruction end the loader and the processor both agree on, so
    # what is one instruction start in that walk is one in the function's own
    (0x5ECCCE, 0x140, (0x5ECD78, 0x5ECD7E, 0x5ECD80)),
    (0x625518, 0x400, (0x625832, 0x625838, 0x62583A)),
    (0x6E5784, 0x300, (0x6E5928, 0x6E592E, 0x6E5930)),
    (0x6E748A, 0x500, (0x6E78EB, 0x6E78F1, 0x6E78F3)),
    (0x60ECF6, 0x700, (0x60F344, 0x60F34A, 0x60F34C)),
]

# The setter both sites call: mod.c resolves every site's E8 and refuses a site
# whose call lands anywhere else.
SETTER = 0x611CF0

# Which clients to read when the command line names none is a fact about the
# machine, not about this project: the pinned windows and the instruction
# boundaries below are the contract, and any 1.12.1 client that carries them
# takes the same patch. So no game folder is spelled out in this file. The
# clients come, by precedence, from the command line, then LOCAL_EXES (one
# WoW.exe per line, a leading # comments), then ENV_EXES as a ';' list.
LOCAL_EXES = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                          "probe_hooksite.local.txt")
ENV_EXES = "SHEATHE_PROBE_EXES"


def default_exes():
    """The machine's own client copies: LOCAL_EXES if it is there, else ENV_EXES."""
    hit = []
    if os.path.isfile(LOCAL_EXES):
        with open(LOCAL_EXES, "r", encoding="utf-8", errors="replace") as fh:
            for line in fh:
                line = line.strip()
                if line and not line.startswith("#"):
                    hit.append(line.strip('"'))
    if not hit:
        for piece in os.environ.get(ENV_EXES, "").split(";"):
            piece = piece.strip().strip('"')
            if piece:
                hit.append(piece)
    return hit


def whole_text(pe, data):
    """A client's whole .text, as (first absolute address, bytes)."""
    for sec in pe.sections:
        if sec.Name.rstrip(b"\0") == b".text":
            return (pe.OPTIONAL_HEADER.ImageBase + sec.VirtualAddress,
                    data[sec.PointerToRawData:sec.PointerToRawData + sec.SizeOfRawData])
    return None


# the functions weapondraw.dll reads or writes near, used only to say whether two
# copies of the client differ anywhere a patch would care about. The quiver's
# span is the whole function, entry to its ret 4 plus the two padding nops: the
# next function starts at 0x478aa0, one byte past the span.
SPANS = [(0x604C70, 0x600), (0x5FDF80, 0x400), (SETTER, 0x200),
         (0x5FFB10, 0x200), (0x458530, 0x200), (0x5FA6D0, 0x200),
         (0x5ECCCE, 0x140), (0x625518, 0x400), (0x6E5784, 0x300),
         (0x6E748A, 0x500), (0x60ECF6, 0x700), (0x478960, 0x140)]


def read_at(pe, data, va, length):
    """Raw bytes at a virtual address, and the section that really owns it.

    pefile reports a section's VirtualAddress relative to the imagebase, so the
    absolute address the caller names is put into that space before the
    comparison: comparing an absolute 0x604c70 against a relative 0x1000 makes
    .data the first section that "contains" a .text address, which is a wrong
    label the offset arithmetic then papers over.
    """
    rel = va - pe.OPTIONAL_HEADER.ImageBase
    for sec in pe.sections:
        if sec.VirtualAddress <= rel < sec.VirtualAddress + max(sec.SizeOfRawData,
                                                               sec.Misc_VirtualSize):
            off = rel - sec.VirtualAddress + sec.PointerToRawData
            return data[off:off + length], sec
    raise SystemExit("address %#x is not inside any section" % va)


def main(argv):
    exes = argv or default_exes()
    if not exes:
        print("no clients to probe: name them on the command line (python probe_hooksite.py"
              " <WoW.exe> ...), or put one WoW.exe per line in 'probe_hooksite.local.txt'"
              " beside this script, or set SHEATHE_PROBE_EXES as a ';' separated list")
        return 1
    md = Cs(CS_ARCH_X86, CS_MODE_32)
    texts = {}
    whole = {}
    bad = 0
    for path in exes:
        pe = pefile.PE(path)
        exe_bytes = open(path, "rb").read()
        # what the client says it is. Information only: weapondraw.dll decides by
        # the pinned bytes, and a client that agrees with them takes the patch
        # whatever its banner says.
        banner = re.findall(rb"Build \d{3,5} \([^)]*\)", exe_bytes)
        print("== %s  imagebase %#x  banner %s"
              % (path, pe.OPTIONAL_HEADER.ImageBase,
                 (banner[0].decode("ascii", "replace") if banner else "none found")))
        whole[path] = whole_text(pe, exe_bytes)
        for name, va, length in SITES:
            data, sec = read_at(pe, exe_bytes, va, length)
            texts[(name, va)] = data
            print("   %#x  %s  sec %s" % (va, name, sec.Name.rstrip(b"\0").decode()))
            print("     bytes: %s" % " ".join("%02x" % b for b in data))
            for ins in md.disasm(data, va):
                print("     %#010x: %-22s %s %s" % (ins.address, ins.bytes.hex(),
                                                    ins.mnemonic, ins.op_str))
        for va, want in EXPECT.items():
            got, _ = read_at(pe, exe_bytes, va, len(want))
            if got != want:
                bad += 1
                print("   MISMATCH at %#x: want %s got %s" % (va, want.hex(), got.hex()))
        # the other half of what a hook needs: not the bytes but the BOUNDARIES.
        # Every address this mod puts an E9 at, and every address it resumes at,
        # has to be where the client itself starts an instruction -- a resume in
        # the middle of an operand is a silent wrong program that crashes later.
        for fn, span, need in HOOKS:
            win, _ = read_at(pe, exe_bytes, fn, span)
            starts = set()
            for ins in md.disasm(win, fn):
                starts.add(ins.address)
            print("   instruction starts from %#x over %#x bytes: %s"
                  % (fn, span, " ".join("%#x" % v for v in sorted(starts))))
            hook_at, resume_at, call_at = need
            for va, why in ((hook_at, "E9 store"), (resume_at, "landing resume"),
                            (call_at, "the client's own call")):
                if va not in starts:
                    bad += 1
                    print("   %s of %#x is NOT an instruction start here: an E9 or a"
                          " resume there would run the middle of an instruction" % (why, va))
            # the pin and the hook are one fact, not two: the pinned window ends
            # at the call, its last two bytes are the mov the landing resumes at,
            # and nothing between the hook's fifth byte and that mov is an
            # instruction start -- on those sites it is the third push's
            # immediate, a byte the hook leaves behind and no instruction
            # boundary ever reaches, which is why the landing pushes the three
            # arguments again itself.
            pin = EXPECT.get(hook_at)
            if pin is not None:
                if hook_at + len(pin) != call_at:
                    bad += 1
                    print("   the %d-byte pin at %#x does not end at the call at %#x"
                          % (len(pin), hook_at, call_at))
                if resume_at != call_at - 2:
                    bad += 1
                    print("   the resume at %#x is not two bytes before the call at %#x"
                          % (resume_at, call_at))
                for probe in range(hook_at + 5, resume_at):
                    if probe in starts:
                        bad += 1
                        print("   %#x is an instruction start inside the hook's own"
                              " window: the landing would reach bytes the hook"
                              " already replaced" % probe)
            # the call the resume runs: mod.c resolves the rel32 and compares it
            # against the setter, and refuses the site when they disagree.
            raw, _ = read_at(pe, exe_bytes, call_at, 5)
            if raw[:1] == b"\xe8":
                rel = int.from_bytes(raw[1:5], "little", signed=True)
                target = (call_at + 5 + rel) & 0xFFFFFFFF
                if target != SETTER:
                    bad += 1
                    print("   the call at %#x resolves to %#x, not the setter at %#x"
                          % (call_at, target, SETTER))
            else:
                bad += 1
                print("   the byte at %#x is %s, not e8" % (call_at, raw[:1].hex()))
    # the whole point of the check: the mod pins bytes, not client versions, so
    # any two clients whose pinned windows agree take the same patch
    uniq = set(texts.values())
    print("clients %d  distinct pinned windows %d of %d" % (len(exes), len(uniq), len(texts)))
    # and more than the pinned windows: the whole .text, so a reader can see how
    # far apart two copies are and whether that spread touches anything here.
    for path in exes[1:]:
        a, b = whole[exes[0]], whole[path]
        if a is None or b is None:
            print("   %s has no .text section to compare" % path)
            continue
        if a[0] != b[0] or len(a[1]) != len(b[1]):
            bad += 1
            print("   %s's .text starts at %#x for %d bytes, the first client's at %#x for"
                  " %d: the two clients are not the same layout"
                  % (path, b[0], len(b[1]), a[0], len(a[1])))
            continue
        runs = []
        for i in range(len(a[1])):
            if a[1][i] != b[1][i]:
                if runs and i == runs[-1][1]:
                    runs[-1][1] = i + 1
                else:
                    runs.append([i, i + 1])
        print("   %s: .text differs from %s in %d run(s)"
              % (path, exes[0], len(runs)))
        for r in runs[:20]:
            print("     %#x..%#x  first client %s   this one %s"
                  % (a[0] + r[0], a[0] + r[1],
                     " ".join("%02x" % x for x in a[1][r[0]:min(r[1], r[0] + 8)]),
                     " ".join("%02x" % x for x in b[1][r[0]:min(r[1], r[0] + 8)])))
        for lo, span in SPANS:
            inside = [r for r in runs if lo <= a[0] + r[0] < lo + span]
            if inside:
                bad += 1
                print("     a difference falls inside %#x..%#x, a function this mod reads:"
                      " the two clients are not the same code there"
                      % (lo, lo + span))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
