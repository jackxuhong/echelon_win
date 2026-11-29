// Self-checks for workout.h and store.cpp. build.cmd runs this after every build.
#include "workout.h"
#include "store.h"
#include <stdio.h>
#include <filesystem>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
static bool approx(double a, double b) { return std::fabs(a - b) < 1e-4; }
static void run(Workout& w, double secs, double cadence, double power) {
    for (int i = 0; i < (int)(secs * 4 + 0.5); i++) w.tick(0.25, cadence, power);
}

int main() {
    // Power table, same results as the Dart code
    CHECK(bikePower(0, 10) == 0);
    CHECK(approx(bikePower(80, 10), 85.0));
    CHECK(approx(bikePower(85, 10), 85.0 + (98.2 - 85.0) / 10 * 5));
    CHECK(approx(bikePower(105, 10), 1.05 * 123.5));
    CHECK(approx(bikePower(50, 40), 242.0));  // resistance clamps to 32
    CHECK(approx(bikeSpeedKmh(80), 30.0));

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
        CHECK(approx(w.mainMoving, 10) && w.samples.size() == 10 && w.samples[9].phase == Phase::Main);
        CHECK(approx(w.distanceM, 30 / 3.6 * 10));
        run(w, 2.75, 0, 0);
        CHECK(!w.paused());
        run(w, 0.25, 0, 0);
        CHECK(w.paused());
        double m = w.moving;
        run(w, 5, 0, 0);
        CHECK(approx(w.moving, m));
        run(w, 1, 80, 100);
        CHECK(!w.paused() && approx(w.moving, m + 1));
        w.togglePause();
        run(w, 5, 80, 100);
        CHECK(w.paused() && approx(w.moving, m + 1));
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
        CHECK(approx(w.avgPower(), 75) && approx(w.avgCadence(), 70) && approx(w.maxPower, 100));
    }
    {   // saved only with 5:00 of main-part pedalling; warm-up time doesn't count
        Workout w;
        run(w, 60, 80, 100);
        run(w, 299, 80, 100);
        CHECK(!w.worthSaving());
        run(w, 1, 80, 100);
        CHECK(w.worthSaving());
        Workout e;
        e.end();
        CHECK(!e.worthSaving());
    }
    {   // profiles and workouts round-trip through files in a temp folder
        wchar_t tmp[MAX_PATH];
        GetTempPathW(MAX_PATH, tmp);
        std::wstring root = std::wstring(tmp) + L"ex5-selftest";
        std::filesystem::remove_all(root);
        storeInit(root);
        CHECK(loadProfiles().empty());
        int field;
        Profile p;
        p.name = L"Alex"; p.age = 38; p.weight = 75; p.email = L"a@b.c";
        CHECK(checkProfile(p, L"", {}, &field).empty() && field == -1);
        CHECK(saveProfile(p, L""));
        auto all = loadProfiles();
        CHECK(all.size() == 1 && all[0].name == L"Alex" && all[0].age == 38 && all[0].weight == 75 && all[0].email == L"a@b.c");
        Profile q = p;
        q.name = L"alex";
        CHECK(!checkProfile(q, L"", all, &field).empty() && field == 0);  // names are unique, ignoring case
        CHECK(checkProfile(q, L"Alex", all, &field).empty());             // but a profile can change its own case
        q.name = L"guest";
        CHECK(!checkProfile(q, L"", all, &field).empty() && field == 0);
        q.name = L"A/B";
        CHECK(!checkProfile(q, L"", all, &field).empty() && field == 0);
        q.name = L"Sam"; q.age = 9;
        CHECK(!checkProfile(q, L"", all, &field).empty() && field == 2);
        q.age = 0; q.weight = 201;
        CHECK(!checkProfile(q, L"", all, &field).empty() && field == 3);

        Workout w;
        run(w, 60, 80, 100);
        run(w, 300, 90, 150);
        w.end();
        run(w, 60, 70, 60);
        SYSTEMTIME s = { 2026, 11, 0, 28, 18, 30, 5, 0 };
        CHECK(saveWorkout(L"Alex", s, L"Free ride", w));
        CHECK(!saveWorkout(L"Alex", s, L"Free ride", w));  // never overwrites
        s.wHour = 7;
        CHECK(saveWorkout(L"Alex", s, L"Free ride", w));
        auto list = listWorkouts(L"Alex");
        CHECK(list.size() == 2 && list[0].start.wHour == 18 && list[1].start.wHour == 7);  // newest first
        CHECK(list[0].mode == L"Free ride" && list[0].start.wDayOfWeek == 6 && approx(list[0].moving, 420));
        CHECK(std::fabs(list[0].distanceM - w.distanceM) < 1 && approx(list[0].avgPower, std::round(w.avgPower())));
        auto smp = loadSamples(list[0].file);
        CHECK(smp.size() == 420 && smp[0].phase == Phase::Warmup && smp[60].phase == Phase::Main && smp[419].phase == Phase::Cooldown);
        CHECK(approx(smp[100].power, 150) && smp[100].cadence == 90);

        p.name = L"Alexandra";  // rename keeps the workouts
        CHECK(saveProfile(p, L"Alex"));
        all = loadProfiles();
        CHECK(all.size() == 1 && all[0].name == L"Alexandra" && all[0].workouts == 2);
        CHECK(deleteProfile(L"Alexandra") && loadProfiles().empty());
        CHECK(!deleteProfile(L"") && !deleteProfile(L".."));
        std::filesystem::remove_all(root);
    }
    printf(fails ? "%d self-check(s) failed\n" : "All self-checks passed\n", fails);
    return fails != 0;
}
