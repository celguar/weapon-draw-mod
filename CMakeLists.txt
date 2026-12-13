# weapondraw.dll -- the 1.12.1 client's sheathe animation and sound for other
# players, as described in README.md. The only supported configuration is 32-bit.
cmake_minimum_required(VERSION 3.10)

# Only C: src/mod.c is C written around the client's thiscall/__cdecl layouts,
# and weapondraw.def exports the undecorated `Load` that VanillaFixes resolves with
# GetProcAddress(module, "Load"). A C++ build of the same file mangles that
# name, so the language comes from the file extension and the flags below, and
# a configure that silently picked C++ would be a different program.
project(weapondraw LANGUAGES C)

# WoW.exe is 32-bit, so the injected DLL must be 32-bit: there is no valid
# 64-bit configure of this project. Fail at configure time rather than let one
# through -- an IDE that configures on its own can otherwise produce a DLL that
# simply fails to load in the client, with no message here to point back at.
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR
        "weapondraw builds 32-bit only. This configure uses ${CMAKE_SIZEOF_VOID_P}-byte"
        " pointers. Delete the build directory, because CMake cannot switch platform in"
        " place, then configure with `cmake --preset win32` or `cmake -B build -A Win32`.")
endif()

# The static CRT, so the DLL imports only the operating system's own DLLs: the
# client's folder has no reason to carry vcruntime or ucrt DLLs beside it.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

# The .def is listed as a source, so CMake emits a quoted /DEF on the link on
# every generator and relinks when the export list changes: keeping the exports
# as a source rather than a linker flag means they cannot drift apart silently.
add_library(weapondraw SHARED
            src/mod.c
            weapondraw.def)

# /MT asks for the static CRT, /TC states the language (the extension already
# says it, and repeating it here keeps a generator that rewrites its own flags
# from quietly choosing C++), and /D_CRT_SECURE_NO_WARNINGS is the CRT's own
# deprecation nagging off: the file asks for fopen and friends by name, which is
# what the sibling build does too, and build.py sets the same flag.
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} /TC /MT /D_CRT_SECURE_NO_WARNINGS")
set(CMAKE_C_FLAGS_RELEASE "/O2 /DNDEBUG /TC /MT /D_CRT_SECURE_NO_WARNINGS")

# /NODEFAULTLIB:MSVCRT is the partner of the static-CRT request above; /MAP is
# here so a shipped DLL can be cited by offset the way its own log lines cite
# the client's addresses; /INCREMENTAL:NO is what keeps the landing's target
# reachable from a plain E9 rel32.
set(CMAKE_SHARED_LINKER_FLAGS "/NODEFAULTLIB:MSVCRT /MAP /INCREMENTAL:NO")
