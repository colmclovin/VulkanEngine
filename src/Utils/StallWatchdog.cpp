// StallWatchdog.cpp
#include "StallWatchdog.h"

#if defined(_WIN32) && defined(_DEBUG)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dbghelp.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#pragma comment(lib, "dbghelp.lib")

namespace {
    constexpr int64_t STALL_MS = 3000;     // main loop silent this long = stalled
    constexpr int MAX_FRAMES = 48;

    std::atomic<int64_t> g_LastBeatMs{ 0 };
    std::atomic<bool> g_Started{ false };
    HANDLE g_MainThread = nullptr;

    int64_t NowMs() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    void DumpMainThreadStack(int64_t stalledMs) {
        HANDLE process = GetCurrentProcess();
        DWORD64 addresses[MAX_FRAMES];
        int count = 0;

        // Only walk while the thread is suspended; symbol lookup and printing happen after it resumes, so we
        // never wait on a lock (heap, stdout) that the frozen thread might be holding.
        if (SuspendThread(g_MainThread) == static_cast<DWORD>(-1)) return;
        CONTEXT ctx{};
        ctx.ContextFlags = CONTEXT_FULL;
        if (GetThreadContext(g_MainThread, &ctx)) {
            STACKFRAME64 frame{};
            frame.AddrPC.Offset = ctx.Rip;
            frame.AddrPC.Mode = AddrModeFlat;
            frame.AddrFrame.Offset = ctx.Rbp;
            frame.AddrFrame.Mode = AddrModeFlat;
            frame.AddrStack.Offset = ctx.Rsp;
            frame.AddrStack.Mode = AddrModeFlat;
            while (count < MAX_FRAMES &&
                   StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, g_MainThread, &frame, &ctx, nullptr,
                               SymFunctionTableAccess64, SymGetModuleBase64, nullptr) &&
                   frame.AddrPC.Offset != 0) {
                addresses[count++] = frame.AddrPC.Offset;
            }
        }
        ResumeThread(g_MainThread);

        std::printf("\n[StallWatchdog] main loop stuck for %.1f s. Main thread call stack:\n", stalledMs / 1000.0);
        for (int i = 0; i < count; i++) {
            alignas(SYMBOL_INFO) char symBuf[sizeof(SYMBOL_INFO) + 256];
            SYMBOL_INFO *sym = reinterpret_cast<SYMBOL_INFO *>(symBuf);
            sym->SizeOfStruct = sizeof(SYMBOL_INFO);
            sym->MaxNameLen = 255;
            DWORD64 symDisp = 0;
            const char *name = SymFromAddr(process, addresses[i], &symDisp, sym) ? sym->Name : "?";

            char module[MAX_PATH] = "?";
            DWORD64 base = SymGetModuleBase64(process, addresses[i]);
            if (base) {
                char path[MAX_PATH];
                if (GetModuleFileNameA(reinterpret_cast<HMODULE>(base), path, MAX_PATH)) {
                    const char *slash = std::strrchr(path, '\\');
                    std::snprintf(module, sizeof(module), "%s", slash ? slash + 1 : path);
                }
            }

            IMAGEHLP_LINE64 line{};
            line.SizeOfStruct = sizeof(line);
            DWORD lineDisp = 0;
            if (SymGetLineFromAddr64(process, addresses[i], &lineDisp, &line))
                std::printf("  #%-2d %s!%s  (%s:%lu)\n", i, module, name, line.FileName, line.LineNumber);
            else
                std::printf("  #%-2d %s!%s\n", i, module, name);
        }
        std::printf("[StallWatchdog] end of stack\n\n");
        std::fflush(stdout);
    }

    void WatchLoop() {
        SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
        SymInitialize(GetCurrentProcess(), nullptr, TRUE);   // load symbols up front, not while the thread is frozen

        bool reported = false;
        while (true) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            int64_t silent = NowMs() - g_LastBeatMs.load();
            if (silent < STALL_MS) {
                reported = false;   // recovered: report the next stall too
                continue;
            }
            if (!reported) {
                DumpMainThreadStack(silent);
                reported = true;
            }
        }
    }
}

void StallWatchdog::Heartbeat() {
    g_LastBeatMs.store(NowMs());
    if (g_Started.exchange(true)) return;

    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_MainThread,
                    THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0);
    std::thread(WatchLoop).detach();
}

#else
void StallWatchdog::Heartbeat() {}
#endif
