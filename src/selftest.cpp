// Self-checks for workout.h. build.cmd runs this after every build.
#include "workout.h"
#include <stdio.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
static bool near(double a, double b) { return std::fabs(a - b) < 1e-4; }
static void run(Workout& w, double secs, double cadence, double power) {
    for (int i = 0; i < (int)(secs * 4 + 0.5); i++) w.tick(0.25, cadence, power);
}

int main() {
    // Power table, same results as the Dart code
    CHECK(bikePower(0, 10) == 0);
    CHECK(near(bikePower(80, 10), 85.0));
    CHECK(near(bikePower(85, 10), 85.0 + (98.2 - 85.0) / 10 * 5));
    CHECK(near(bikePower(105, 10), 1.05 * 123.5));
    CHECK(near(bikePower(50, 40), 242.0));  // resistance clamps to 32
    CHECK(near(bikeSpeedKmh(80), 30.0));

    {   // warm-up lasts 60 s of pedalling, then main starts
        Workout w;
        run(w, 59.75, 80, 100);
        CHECK(w.phase == Phase::Warmup);
        run(w, 0.25, 80, 100);
        CHECK(w.phase == Phase::Main);
    }
    {   // auto-pause, manual pause, end -> cool-down -> finish
        Workout w;
        w.skip();
        CHECK(w.phase == Phase::Main);
        run(w, 10, 80, 100);
        CHECK(near(w.mainMoving, 10) && w.trace.size() == 10);
        CHECK(near(w.distanceM, 30 / 3.6 * 10));
        run(w, 2.75, 0, 0);
        CHECK(!w.paused());
        run(w, 0.25, 0, 0);
        CHECK(w.paused());
        double m = w.moving;
        run(w, 5, 0, 0);
        CHECK(near(w.moving, m));
        run(w, 1, 80, 100);
        CHECK(!w.paused() && near(w.moving, m + 1));
        w.togglePause();
        run(w, 5, 80, 100);
        CHECK(w.paused() && near(w.moving, m + 1));
        w.togglePause();
        CHECK(!w.paused());
        w.end();
        CHECK(w.phase == Phase::Cooldown);
        w.skip();
        CHECK(w.phase == Phase::Done);
    }
    {   // Resume during auto-pause doesn't stick a manual pause on
        Workout w;
        w.skip();
        run(w, 4, 0, 0);
        CHECK(w.autoPause);
        w.togglePause();
        CHECK(!w.manualPause);
    }
    {   // End during warm-up finishes straight away
        Workout w;
        w.end();
        CHECK(w.phase == Phase::Done && w.endedInWarmup);
    }
    {   // cool-down ends by itself after 60 s
        Workout w;
        w.skip();
        w.end();
        run(w, 60, 80, 50);
        CHECK(w.phase == Phase::Done && !w.endedInWarmup);
    }
    {   // averages cover all moving time
        Workout w;
        w.skip();
        run(w, 10, 80, 100);
        run(w, 10, 60, 50);
        CHECK(near(w.avgPower(), 75) && near(w.avgCadence(), 70) && near(w.maxPower, 100));
    }
    printf(fails ? "%d self-check(s) failed\n" : "All self-checks passed\n", fails);
    return fails != 0;
}
