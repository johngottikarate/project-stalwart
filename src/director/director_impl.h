// director_impl.h - sw::Director::Impl, shared by director.cpp and tools/directortest.cpp
// (the test inspects shot and input-mode state directly). Not part of the cross-track contract.
#pragma once
#include "interfaces.h"
#include <string>
#include <vector>

namespace sw {

struct DirectorShot
{
    std::string name;                 // section name without "shot."
    float  duration = 10.0f;          // seconds of scene time
    float3 from{}, to{};              // camera position at start / end
    float3 lookFrom{}, lookTo{};      // aim point at start / end
    float  fov = 50.0f, fovTo = 50.0f;            // vertical degrees
    float  fogScale = 1.0f, fogScaleTo = 1.0f;    // multiplier on [fog] density
    float  heroOnAt = -1.0f;          // shot-local seconds; < 0: the hero window stays dark
    int    flickerChannel = -1;       // channel that runs "agitated" during this shot; -1 none
    float  drift = 1.0f;              // hand-held drift multiplier
};

struct Director::Impl
{
    // ---- loaded data
    std::vector<DirectorShot> shots;
    double totalDuration = 0.0;
    int    startShot = 0;
    float  ageStart = 0.65f, ageRate = 0.0f;
    bool   ageResetOnLoop = true;
    bool   loop = true;
    float  freeFov = 60.0f;
    float  freeSpeed = 4.0f;          // m/s, x4 with shift
    float  mouseDegPerPixel = 0.12f;
    float  driftMeters = 0.035f;      // hand-held drift amplitude at drift = 1
    float  driftDegrees = 0.25f;
    float  padLookDegPerS = 110.0f;   // right stick full deflection: yaw rate (deg/s)
    float  padLookPitchScale = 0.8f;  // pitch rate = yaw rate x this
    bool   padInvertY = false;
    bool   padAutoFreeRoam = true;    // holding a stick enters free-roam from the shot camera
    float  padSmoothTime = 0.08f;     // exponential smoothing time constant for analog move/look (s)
    float  padAutoThreshold = 0.5f;   // stick magnitude that counts as "moving"
    float  padAutoHold = 0.3f;        // seconds it must be held
    int    unresolvedMarkers = 0;     // count of marker names that fell back (diagnostics/tests)

    // ---- timeline state (all event and flicker values derive from these)
    double sceneTime = 0.0;           // advances with clamped real dt unless paused
    double shotStart = 0.0;           // scene time at which the current shot began
    double loopStart = 0.0;           // scene time at which the current pass of the loop began
    int    shot = 0;
    bool   paused = false;

    // ---- interactive state
    double liveTime = 0.0;            // clamped real time, never paused (manual hero ramp)
    float  ageUser = 0.0f;            // [ ] adjustment
    int    heroManual = -1;           // -1 scripted, 0 forced off, 1 forced on (H)
    double heroManualAt = 0.0;        // liveTime of the last H press
    float  heroManualFrom = 0.0f;     // level when H turned it off

    bool   freeRoam = false;
    float3 freePos{};
    float  freeYaw = 0.0f, freePitch = 0.0f;  // radians; yaw 0 looks along +Z, positive yaw turns toward +X
    float  freeFovNow = 60.0f;

    // ---- controller state (reset by Seek, N/B and on entering free-roam)
    float  padMoveX = 0.0f, padMoveY = 0.0f, padRise = 0.0f;   // smoothed left stick / triggers
    float  padLookX = 0.0f, padLookY = 0.0f;                   // smoothed right stick
    double padHeld = 0.0;             // seconds a stick has been past padAutoThreshold outside free-roam

    // ---- helpers
    double ShotTime() const;          // local time in the current shot, clamped to its duration
    float  ShotEase() const;          // smootherstep(shotTime / duration)
    CameraState TimelineCamera() const;
    float  ScriptedHero() const;
    void   SeekTo(int shotIndex, double shotTime);
    void   AdvanceShots();
    void   JumpShot(int delta);
    void   EnterFreeRoam();           // free camera starts at the current shot camera
    void   ResetPad();
};

} // namespace sw
