#pragma once

// -headless-tick: keeps the OS from throttling the game's timers while no window is visible.
// See docs/tech/debug-interface.md#headless-tick.
namespace HeadlessActivity {

#if defined(__APPLE__)
// Takes a process activity assertion once (no App Nap, no timer coalescing). It is held until the game exits.
void begin();
#else
inline void begin() {}
#endif

  } // namespace HeadlessActivity
