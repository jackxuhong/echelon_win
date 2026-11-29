// Workout logic and bike calculations. No Windows dependencies, so selftest.cpp can check it.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

// Echelon power table ported from free_ride/lib/services/echelon_power_table.dart:
// watts by [resistance 0..32][cadence / 10], interpolated inside each 10 rpm step.
inline double bikePower(double cadence, int resistance) {
    static const float T[33][11] = {
        {0, 1.0f, 2.2f, 4.8f, 9.5f, 13.6f, 16.7f, 22.6f, 26.3f, 29.2f, 47.0f},
        {0, 1.0f, 2.2f, 4.8f, 9.5f, 13.6f, 16.7f, 22.6f, 26.3f, 29.2f, 47.0f},
        {0, 1.3f, 3.0f, 5.4f, 10.4f, 14.5f, 18.5f, 24.6f, 27.6f, 33.5f, 49.5f},
        {0, 1.5f, 3.7f, 6.0f, 11.3f, 16.3f, 21.3f, 28.0f, 33.0f, 38.0f, 54.0f},
        {0, 1.7f, 4.5f, 7.2f, 12.8f, 18.7f, 25.2f, 32.6f, 39.0f, 45.2f, 61.2f},
        {0, 2.0f, 5.2f, 8.8f, 14.9f, 21.7f, 29.2f, 37.8f, 45.0f, 54.0f, 71.2f},
        {0, 2.2f, 6.0f, 10.4f, 17.0f, 24.7f, 33.1f, 43.0f, 51.2f, 62.7f, 81.3f},
        {0, 2.5f, 6.7f, 12.0f, 19.1f, 27.7f, 37.1f, 48.2f, 57.8f, 71.5f, 91.5f},
        {0, 2.7f, 7.5f, 13.6f, 21.2f, 30.7f, 41.0f, 53.4f, 64.8f, 80.3f, 101.8f},
        {0, 3.0f, 8.2f, 15.2f, 23.3f, 33.7f, 45.0f, 58.6f, 71.8f, 89.0f, 108.2f},
        {0, 3.2f, 10.4f, 24.0f, 36.6f, 42.5f, 56.3f, 74.0f, 85.0f, 98.2f, 123.5f},
        {0, 3.5f, 10.9f, 25.1f, 38.5f, 47.6f, 65.4f, 83.0f, 93.0f, 114.8f, 136.8f},
        {0, 3.7f, 11.5f, 26.0f, 41.0f, 53.2f, 71.6f, 90.0f, 100.0f, 121.7f, 149.2f},
        {0, 4.0f, 12.1f, 27.5f, 43.6f, 56.0f, 82.3f, 101.0f, 113.6f, 143.0f, 162.8f},
        {0, 4.2f, 12.7f, 29.7f, 46.7f, 64.2f, 87.9f, 109.2f, 128.9f, 154.0f, 172.3f},
        {0, 4.5f, 13.7f, 32.0f, 50.0f, 71.8f, 95.6f, 113.8f, 135.6f, 165.0f, 185.0f},
        {0, 4.7f, 14.9f, 34.5f, 54.2f, 77.0f, 100.7f, 127.0f, 147.6f, 180.0f, 200.0f},
        {0, 5.0f, 15.8f, 36.5f, 58.3f, 83.4f, 110.1f, 136.0f, 168.1f, 196.0f, 213.5f},
        {0, 5.6f, 17.0f, 39.5f, 64.3f, 88.8f, 123.4f, 154.0f, 182.0f, 210.0f, 235.0f},
        {0, 6.1f, 18.2f, 44.0f, 70.7f, 99.9f, 133.3f, 166.0f, 198.0f, 230.0f, 253.5f},
        {0, 6.8f, 19.4f, 49.0f, 79.0f, 108.8f, 147.2f, 185.0f, 217.0f, 255.2f, 278.0f},
        {0, 7.6f, 22.0f, 54.8f, 88.0f, 127.0f, 167.0f, 212.0f, 244.0f, 287.0f, 305.0f},
        {0, 8.7f, 26.0f, 62.0f, 100.0f, 145.0f, 190.0f, 242.0f, 281.0f, 315.1f, 350.0f},
        {0, 9.2f, 30.0f, 71.0f, 114.4f, 161.6f, 215.1f, 275.1f, 317.0f, 358.5f, 390.0f},
        {0, 9.8f, 36.0f, 82.5f, 134.5f, 195.3f, 252.5f, 313.7f, 360.0f, 420.3f, 460.0f},
        {0, 10.5f, 43.0f, 95.0f, 157.1f, 228.4f, 300.1f, 374.1f, 403.8f, 487.8f, 540.0f},
        {0, 12.5f, 48.0f, 99.3f, 162.2f, 232.9f, 310.4f, 400.3f, 435.5f, 530.5f, 589.0f},
        {0, 13.0f, 53.0f, 102.0f, 170.3f, 242.0f, 320.0f, 427.9f, 475.2f, 570.0f, 625.0f},
        {0, 13.0f, 53.0f, 102.0f, 170.3f, 242.0f, 320.0f, 427.9f, 475.2f, 570.0f, 625.0f},
        {0, 13.0f, 53.0f, 102.0f, 170.3f, 242.0f, 320.0f, 427.9f, 475.2f, 570.0f, 625.0f},
        {0, 13.0f, 53.0f, 102.0f, 170.3f, 242.0f, 320.0f, 427.9f, 475.2f, 570.0f, 625.0f},
        {0, 13.0f, 53.0f, 102.0f, 170.3f, 242.0f, 320.0f, 427.9f, 475.2f, 570.0f, 625.0f},
        {0, 13.0f, 53.0f, 102.0f, 170.3f, 242.0f, 320.0f, 427.9f, 475.2f, 570.0f, 625.0f},
    };
    if (cadence <= 0) return 0;
    const float* w = T[std::clamp(resistance, 0, 32)];
    int step = (int)(cadence / 10);
    if (step >= 10) return cadence / 100.0 * w[10];
    return w[step] + (w[step + 1] - w[step]) / 10.0 * std::fmod(cadence, 10.0);
}

inline double bikeSpeedKmh(double cadence) { return cadence * 0.375; }

// ACSM leg-cycling equation.
inline double kcalPerMin(double watts, double kg) { return (11.0 * watts + 7 * kg) / 200; }

// Zones 1-5 at 50/60/70/80/90% of max heart rate (220 - age). 0 = below zone 1, or unknown.
inline int hrZone(int hr, int age) {
    if (hr <= 0 || age <= 0) return 0;
    double pct = hr / (220.0 - age);
    return pct >= 0.9 ? 5 : pct >= 0.8 ? 4 : pct >= 0.7 ? 3 : pct >= 0.6 ? 2 : pct >= 0.5 ? 1 : 0;
}

// ---- preset programs. Resistance programs are a list of equal-length steps over the chosen length.
enum class Program { Hills, Intervals, Pyramid, FatBurn, Cardio };
inline bool isHrProgram(Program p) { return p == Program::FatBurn || p == Program::Cardio; }
inline int programSteps(Program p, int minutes) { return p == Program::Pyramid ? 15 : minutes; }
inline double stepSecs(Program p, int minutes) { return minutes * 60.0 / programSteps(p, minutes); }
inline int stepLevel(Program p, int i) {
    static const int hills[10] = { 6, 8, 10, 12, 14, 16, 14, 12, 10, 8 };  // one per minute, repeating
    if (p == Program::Hills) return hills[i % 10];
    if (p == Program::Intervals) return i % 3 == 2 ? 18 : 6;                // 2 min easy, 1 min hard
    return i <= 7 ? 6 + 2 * i : 20 - 2 * (i - 7);                          // Pyramid: 6 to 20 by 2 and back
}
inline int programStep(Program p, double t, int minutes) { return std::min(programSteps(p, minutes) - 1, (int)(t / stepSecs(p, minutes))); }
inline int programLevel(Program p, double t, int minutes) { return stepLevel(p, programStep(p, t, minutes)); }
// Seconds from t until the level next changes, or until the program ends if it doesn't.
inline double nextChange(Program p, double t, int minutes) {
    int n = programSteps(p, minutes), i = programStep(p, t, minutes), k = i + 1;
    while (k < n && stepLevel(p, k) == stepLevel(p, i)) k++;
    return k * stepSecs(p, minutes) - t;
}
// Heart-rate programs' target as a fraction of max heart rate.
inline double hrTargetLo(Program p) { return p == Program::FatBurn ? 0.6 : 0.7; }

// Steers resistance to hold heart rate between lo and hi. Tick it only while the main part is moving.
struct HrSteer {
    static constexpr int kStart = 6, kMax = 24;
    enum Prompt { NONE, PEDAL_FASTER, EASE_OFF, LOST };
    int level = kStart;
    double sinceAdjust = 0, belowFor = 0;
    Prompt prompt = NONE;
    void tick(double dt, int hr, int lo, int hi, double cadence) {
        if (hr <= 0) { prompt = LOST; return; }  // resistance holds until the monitor is back
        belowFor = hr < lo ? belowFor + dt : 0;
        if ((sinceAdjust += dt) >= 30) {
            sinceAdjust -= 30;
            if (hr < lo) level = std::min(level + 1, kMax);
            else if (hr > hi) level = std::max(level - 1, 1);
        }
        prompt = hr < lo && ((belowFor >= 120 && level == kMax) || cadence < 60) ? PEDAL_FASTER
               : hr > hi && level == 1                                         ? EASE_OFF
                                                                               : NONE;
    }
};

enum class Phase { Warmup, Main, Cooldown, Done };

// One per second of moving time; its index is the time in seconds. hr 0 = none.
struct Sample {
    float cadence, power, distanceM;
    Phase phase;
    int resistance, hr;
    bool hasEle = false;  // routes only
    float ele = 0, grade = 0;
};

struct Workout {
    static constexpr double kWarmup = 60, kCooldown = 60, kAutoPause = 3;
    static constexpr double kMinMainToSave = 60;

    int age = 0;          // from the profile, 0 = not set: no zones
    double weightKg = 0;  // from the profile, 0 = not set: no calories
    double kcal = 0, hrSum = 0, hrSecs = 0, maxHr = 0, zoneSecs[6] = {};  // zoneSecs[0] = below zone 1
    double avgHr() const { return hrSecs > 0 ? hrSum / hrSecs : 0; }
    double mainLength = 0;   // presets: seconds of pedalling after which the main part ends by itself
    double routeLength = 0;  // routes: metres after which the main part ends by itself
    double mainDistM = 0;    // distance ridden in the main part: the position along a route
    bool endedEarly() const { return (mainLength > 0 && mainMoving < mainLength) || (routeLength > 0 && mainDistM < routeLength); }

    Phase phase = Phase::Warmup;
    double phaseLeft = kWarmup;  // seconds left in warm-up or cool-down
    bool manualPause = false, autoPause = false, endedInWarmup = false;
    double stillFor = 0;  // seconds at cadence 0
    double elapsed = 0;   // wall time including pauses
    double moving = 0, mainMoving = 0, distanceM = 0, energyJ = 0, cadenceSecs = 0, maxPower = 0, maxCadence = 0;
    std::vector<Sample> samples;
    double sampleAcc = 0;

    bool paused() const { return manualPause || autoPause; }
    bool worthSaving() const { return !endedInWarmup && mainMoving >= kMinMainToSave; }
    double avgPower() const { return moving > 0 ? energyJ / moving : 0; }
    double avgCadence() const { return moving > 0 ? cadenceSecs / moving : 0; }
    double avgSpeedKmh() const { return moving > 0 ? distanceM / moving * 3.6 : 0; }

    void tick(double dt, double cadence, double power, int resistance = 0, int hr = 0) {
        if (phase == Phase::Done) return;
        elapsed += dt;
        stillFor = cadence > 0 ? 0 : stillFor + dt;
        autoPause = stillFor >= kAutoPause;
        if (paused()) return;
        moving += dt;
        distanceM += bikeSpeedKmh(cadence) / 3.6 * dt;
        energyJ += power * dt;
        cadenceSecs += cadence * dt;
        maxPower = std::max(maxPower, power);
        maxCadence = std::max(maxCadence, cadence);
        if (weightKg > 0) kcal += kcalPerMin(power, weightKg) * dt / 60;
        if (hr > 0) {
            hrSum += hr * dt;
            hrSecs += dt;
            maxHr = std::max(maxHr, (double)hr);
            if (age > 0) zoneSecs[hrZone(hr, age)] += dt;
        }
        for (sampleAcc += dt; sampleAcc >= 1; sampleAcc -= 1)
            samples.push_back({ (float)cadence, (float)power, (float)distanceM, phase, resistance, hr });
        if (phase == Phase::Main) {
            mainDistM += bikeSpeedKmh(cadence) / 3.6 * dt;
            if (((mainMoving += dt) >= mainLength && mainLength > 0) || (routeLength > 0 && mainDistM >= routeLength)) next();
        } else if ((phaseLeft -= dt) <= 0) {
            next();
        }
    }
    void next() {
        manualPause = false;
        if (phase == Phase::Warmup) phase = Phase::Main;
        else if (phase == Phase::Main) { phase = Phase::Cooldown; phaseLeft = kCooldown; }
        else phase = Phase::Done;
    }
    void skip() { if (phase == Phase::Warmup || phase == Phase::Cooldown) next(); }  // Skip warm-up / Finish
    void end() {
        if (phase == Phase::Warmup) { endedInWarmup = true; phase = Phase::Done; }
        else if (phase != Phase::Done) next();
    }
    // Resume clears only the manual pause; an auto-pause still waits for pedalling.
    void togglePause() { manualPause = !paused(); }
};
