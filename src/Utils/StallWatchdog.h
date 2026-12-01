// StallWatchdog.h
#pragma once

// Debugging aid for freezes: a background thread that watches the main loop. If the main loop stops calling
// Heartbeat() for a few seconds, it prints the main thread's call stack (function, file, line) to the console,
// so a lock-up shows exactly where it is stuck. Windows Debug builds only; a no-op in Release.
namespace StallWatchdog {
    // Call from the main thread once per main-loop iteration. The first call starts the watchdog and
    // remembers the calling thread as the one to watch.
    void Heartbeat();
}
