#pragma once
#include <QString>
#include <cstdint>

// Measures how far the ink is behind the marker. Off unless DIAGRAMS_TRACE names a file to write to; then every
// marker sample, paint and frame gets a line "what,nanoseconds,a,b" (CLOCK_MONOTONIC). tools/latency.py reads it.
namespace Trace {
bool on();
int64_t now();
void add(const char *what, int64_t at, int64_t a = 0, int64_t b = 0);
void write();
void watchPanel();         // notes when the voltages that the driver sends to the panel change ("drive", with how many of the looked-at words are not idle)
void replayMarker();       // writes on the screen by itself: the same strokes every time, through the real marker device
}
