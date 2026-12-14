// Bliss Engine — HEADLESS: a native engine executable never stops for a click (2026-11-27).
//
// On Windows, an abort(), a failed CRT assert or a crash in a debug build puts up the "Microsoft
// Visual C++ Runtime Library: Debug Error! abort() has been called" box, or the Windows Error
// Reporting dialog, and waits for someone at the desktop. A headless run (CI, another session's
// sweep, a test left running overnight) then hangs on a dialog nobody sees. Every native engine
// executable (bliss_tests, bliss_smoke, a game's CI build of the smoke) includes this once, and
// before main runs:
//   * the abort message box and the fault report are off (_set_abort_behavior);
//   * the CRT's warnings, errors and asserts are reported to stderr, never to a window;
//   * Windows shows no critical-error, crash or open-file boxes (SetErrorMode);
//   * an abort prints the reason (the stack, when the build has symbols) and exits non-zero (3).
// A game's own native test executables can include this header (or copy it) for the same
// behaviour. Nothing changes off Windows or in the web build.
#pragma once

#if defined(_WIN32) && !defined(__MINGW32__)
#include <cstdio>
#include <cstdlib>
#include <csignal>
#include <crtdbg.h>

// declared by hand: windows.h would bring its macros (min, max, near, ...) into the engine
extern "C" {
__declspec(dllimport) unsigned int __stdcall SetErrorMode(unsigned int mode);
__declspec(dllimport) unsigned short __stdcall RtlCaptureStackBackTrace(unsigned long skip, unsigned long n, void** frames,
                                                                        unsigned long* hash);
__declspec(dllimport) void* __stdcall GetCurrentProcess();
}
namespace bliss_headless {
struct Symbol { unsigned long SizeOfStruct, TypeIndex; unsigned long long Reserved[2]; unsigned long Index, Size;
                unsigned long long ModBase; unsigned long Flags; unsigned long long Value, Address; unsigned long Register,
                Scope, Tag, NameLen, MaxNameLen; char Name[1]; };
struct Line { unsigned long SizeOfStruct; void* Key; unsigned long LineNumber; char* FileName; unsigned long long Address; };
}
extern "C" {
__declspec(dllimport) int __stdcall SymInitialize(void* process, const char* path, int invade);
__declspec(dllimport) int __stdcall SymFromAddr(void* process, unsigned long long addr, unsigned long long* disp,
                                                bliss_headless::Symbol* sym);
__declspec(dllimport) int __stdcall SymGetLineFromAddr64(void* process, unsigned long long addr, unsigned long* disp,
                                                         bliss_headless::Line* line);
}
#pragma comment(lib, "dbghelp.lib")

namespace bliss_headless {
inline void print_stack() {
    void* frames[48];
    const unsigned short n = RtlCaptureStackBackTrace(2, 48, frames, nullptr);
    void* proc = GetCurrentProcess();
    SymInitialize(proc, nullptr, 1);
    alignas(8) char buf[sizeof(Symbol) + 256] = {};
    Symbol* sym = reinterpret_cast<Symbol*>(buf);
    for (unsigned short i = 0; i < n; ++i) {
        sym->SizeOfStruct = sizeof(Symbol);
        sym->MaxNameLen = 255;
        unsigned long long disp = 0;
        Line line{};
        line.SizeOfStruct = sizeof(Line);
        unsigned long ld = 0;
        const unsigned long long a = reinterpret_cast<unsigned long long>(frames[i]);
        const bool named = SymFromAddr(proc, a, &disp, sym) != 0;
        if (SymGetLineFromAddr64(proc, a, &ld, &line))
            std::fprintf(stderr, "  at %s (%s:%lu)\n", named ? sym->Name : "?", line.FileName, line.LineNumber);
        else
            std::fprintf(stderr, "  at %s\n", named ? sym->Name : "?");
    }
    std::fflush(stderr);
}
inline void on_abort(int) {
    std::fprintf(stderr, "ABORTED (abort() was called; no dialog): the stack\n");
    print_stack();
    std::fflush(stdout);
    std::_Exit(3);
}
inline bool no_dialogs() {
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    const int kinds[3] = { _CRT_WARN, _CRT_ERROR, _CRT_ASSERT };
    for (int kind : kinds) {
        _CrtSetReportMode(kind, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(kind, _CRTDBG_FILE_STDERR);
    }
    SetErrorMode(0x0001u | 0x0002u | 0x8000u);   // SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX
    std::signal(SIGABRT, on_abort);
    return true;
}
// before main: one per executable (an inline variable is initialised once, whoever includes it)
inline const bool g_no_dialogs = no_dialogs();
}  // namespace bliss_headless
#endif
