// signals.h - deterministic 1D signals for the Director (director track).
// Every function here is a pure function of its arguments: same time in, same value out.
// That is what makes Seek() reproducible for screenshots.
#pragma once
#include <cstdint>

namespace sw::sig {

// Integer hash of (cell, seed) to [0, 1).
float Hash01(int64_t cell, uint32_t seed);

// Smooth value noise in [-1, 1], C2-continuous (smootherstep between lattice values).
float Noise(double t, uint32_t seed);

// Two-octave noise in about [-1, 1], used for the hand-held camera drift.
float Drift(double t, uint32_t seed);

// Ken Perlin's smootherstep on [0, 1] (input clamped).
float Smootherstep(float x);

// Stairwell fluorescent tube, 0..1. agitated = irregular stutters and dropouts (the stairwell
// shot); calm = steady 1 with rare short blinks.
float TubeFlicker(double t, bool agitated);

// Sodium street lamp hum: slow, subtle, 0.93..1.
float SodiumHum(double t, bool agitated);

// Television glow through a window: piecewise levels 0.2..1 changing a few times a second.
float TvFlicker(double t);

// An old incandescent bulb being switched on: two quick stutters, then a warm-up to a steady 1
// by about 0.6 s. sinceOn < 0 returns 0.
float BulbOn(double sinceOn);

// The same bulb switched off at level `from`: a fast filament fade to 0.
float BulbOff(double sinceOff, float from);

} // namespace sw::sig
