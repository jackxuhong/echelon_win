// Profiles and saved workouts, as plain files under Data\ (one folder per profile, one CSV per workout).
#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include "workout.h"

struct Profile {
    std::wstring name;
    int age = 0, weight = 0;  // 0 = not set
    std::wstring email;
    int workouts = 0;  // saved workout count, filled by loadProfiles
};

// Summary of one saved workout, read from the top of its CSV.
struct Saved {
    std::wstring file;  // full path
    SYSTEMTIME start = {};
    std::wstring mode;  // display title: "Free ride", or the program and length, e.g. "Hills · 30 min"
    double total = 0, moving = 0, distanceM = 0, avgSpeed = 0, maxSpeed = 0, avgPower = 0, maxPower = 0, avgCadence = 0;
    double kcal = 0, avgHr = 0, maxHr = 0, zoneSecs[6] = {};  // 0 = not recorded
};

void storeInit(const std::wstring& dataDir);
std::vector<Profile> loadProfiles();  // sorted by name
// Returns an error message and the field it's about (0 name, 1 email, 2 age, 3 weight), or empty if the profile
// can be saved. p.name must already be trimmed. oldName is empty for a new profile.
std::wstring checkProfile(const Profile& p, const std::wstring& oldName, const std::vector<Profile>& all, int* field);
bool saveProfile(const Profile& p, const std::wstring& oldName);  // renames the folder if the name changed
bool deleteProfile(const std::wstring& name);                     // and all its workouts
// mode: "Free ride", "Preset" or "Route"; program: the preset's or route's name, or empty.
bool saveWorkout(const std::wstring& profile, const SYSTEMTIME& start, const wchar_t* mode, const wchar_t* program, const Workout& w);
std::vector<Saved> listWorkouts(const std::wstring& profile);  // newest first
std::vector<Sample> loadSamples(const std::wstring& file);
