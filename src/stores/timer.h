#pragma once
// Global timer state, owned by App (app/app.h) and read by the island, control center and focus timer.
#include <windows.h>

namespace ada {

struct TimerState {
    bool active = false;
    bool paused = false;
    ULONGLONG endTick = 0;
    int remainingMs = 0; // while paused
    int totalMs = 0;
    bool finishedFlash = false;
};

// Pomodoro state. The countdown itself is App::timer (owned == true while it belongs to Focus).
struct FocusState {
    bool breakMode = false;
    int sessions = 0;   // completed focus sessions in the current cycle (0..4)
    bool owned = false;
};

} // namespace ada