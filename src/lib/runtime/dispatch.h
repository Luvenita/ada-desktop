#pragma once
// Thread marshalling helpers.
//  - ui_post: run a callable on the UI thread (thread-safe, non-blocking).
//  - bg_run : run a callable on a background worker thread (COM/WinRT initialised as MTA).
#include <functional>

namespace ada {

void dispatch_init();      // UI thread, once at startup
void dispatch_shutdown();  // UI thread, at exit (joins workers)

void ui_post(std::function<void()> fn);
void bg_run(std::function<void()> fn);
bool on_ui_thread();

// Internal: called by the main loop when the dispatch message arrives.
void dispatch_drain();
unsigned dispatch_message_id();

} // namespace ada
