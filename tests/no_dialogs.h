// HEADLESS: a native test never stops for a click. On Windows an abort(), a failed CRT assert or a
// crash would otherwise put up the "Microsoft Visual C++ Runtime Library: Debug Error!" box or the
// Windows Error Reporting dialog and wait for someone at the desktop. Every test executable includes
// this once: before main runs, the abort message and the fault report are off, the CRT's reports go
// to stderr, and Windows shows no error boxes. A failure prints (with the stack, when the build
// has symbols) and exits non-zero.
#pragma once

#ifdef _WIN32
#include <cstdio>
#include <cstdlib>
#include <csignal>
#include <crtdbg.h>

// by hand: windows.h would bring its macros (min, max, near ...) into every test
extern "C" {
__declspec(dllimport) unsigned int __stdcall SetErrorMode(unsigned int mode);
__declspec(dllimport) unsigned short __stdcall RtlCaptureStackBackTrace(unsigned long skip, unsigned long n, void** frames,
                                                                        unsigned long* hash);
__declspec(dllimport) void* __stdcall GetCurrentProcess();
}
struct MmSymbol { unsigned long SizeOfStruct, TypeIndex; unsigned long long Reserved[2]; unsigned long Index, Size;
                  unsigned long long ModBase; unsigned long Flags; unsigned long long Value, Address; unsigned long Register,
                  Scope, Tag, NameLen, MaxNameLen; char Name[1]; };
struct MmLine { unsigned long SizeOfStruct; void* Key; unsigned long LineNumber; char* FileName; unsigned long long Address; };
extern "C" {
__declspec(dllimport) int __stdcall SymInitialize(void* process, const char* path, int invade);
__declspec(dllimport) int __stdcall SymFromAddr(void* process, unsigned long long addr, unsigned long long* disp, MmSymbol* sym);
__declspec(dllimport) int __stdcall SymGetLineFromAddr64(void* process, unsigned long long addr, unsigned long* disp, MmLine* line);
}
#pragma comment(lib, "dbghelp.lib")

namespace mm_test {
inline void print_stack() {
    void* frames[48];
    const unsigned short n = RtlCaptureStackBackTrace(2, 48, frames, nullptr);
    void* proc = GetCurrentProcess();
    SymInitialize(proc, nullptr, 1);
    alignas(8) char buf[sizeof(MmSymbol) + 256] = {};
    MmSymbol* sym = reinterpret_cast<MmSymbol*>(buf);
    for (unsigned short i = 0; i < n; ++i) {
        sym->SizeOfStruct = sizeof(MmSymbol);
        sym->MaxNameLen = 255;
        unsigned long long disp = 0;
        MmLine line{};
        line.SizeOfStruct = sizeof(MmLine);
        unsigned long ld = 0;
        const unsigned long long a = reinterpret_cast<unsigned long long>(frames[i]);
        const bool named = SymFromAddr(proc, a, &disp, sym) != 0;
        if (SymGetLineFromAddr64(proc, a, &ld, &line)) std::fprintf(stderr, "  at %s (%s:%lu)\n", named ? sym->Name : "?", line.FileName, line.LineNumber);
        else std::fprintf(stderr, "  at %s\n", named ? sym->Name : "?");
    }
    std::fflush(stderr);
}
inline void on_abort(int) {
    std::fprintf(stderr, "ABORTED: the stack\n");
    print_stack();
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
inline const bool g_no_dialogs = no_dialogs();
} // namespace mm_test
#endif
