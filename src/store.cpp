#include "store.h"
#include <stdio.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>

namespace fs = std::filesystem;
using std::wstring;

static fs::path g_root;

void storeInit(const wstring& dataDir) { g_root = dataDir; }

static bool same(const wstring& a, const wstring& b) { return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL; }

static bool readLine(FILE* f, wstring& s) {
    wchar_t b[1024];
    if (!fgetws(b, 1024, f)) return false;
    s = b;
    while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r')) s.pop_back();
    return true;
}

static std::vector<wstring> split(const wstring& s, wchar_t sep) {
    std::vector<wstring> v;
    for (size_t a = 0;;) {
        size_t b = s.find(sep, a);
        v.push_back(s.substr(a, b == wstring::npos ? b : b - a));
        if (b == wstring::npos) return v;
        a = b + 1;
    }
}

// Reads "key<sep>value" lines until a blank line or the end of the file.
static std::map<wstring, wstring> readKeys(FILE* f, wchar_t sep) {
    std::map<wstring, wstring> m;
    wstring s;
    while (readLine(f, s) && !s.empty()) {
        size_t i = s.find(sep);
        if (i != wstring::npos) m[s.substr(0, i)] = s.substr(i + 1);
    }
    return m;
}

std::vector<Profile> loadProfiles() {
    std::vector<Profile> out;
    std::error_code ec;
    for (auto& d : fs::directory_iterator(g_root, ec)) {
        FILE* f = _wfopen((d.path() / L"profile.txt").c_str(), L"r, ccs=UTF-8");
        if (!f) continue;
        auto k = readKeys(f, L'=');
        fclose(f);
        Profile p;
        p.name = d.path().filename().wstring();
        p.age = _wtoi(k[L"age"].c_str());
        p.weight = _wtoi(k[L"weight"].c_str());
        p.email = k[L"email"];
        for (auto& w : fs::directory_iterator(d.path(), ec)) p.workouts += w.path().extension() == L".csv";
        out.push_back(p);
    }
    // Oldest first, then by name; no age (0) goes last.
    std::sort(out.begin(), out.end(), [](const Profile& a, const Profile& b) {
        return a.age != b.age ? a.age > b.age : _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    return out;
}

wstring checkProfile(const Profile& p, const wstring& oldName, const std::vector<Profile>& all, int* field) {
    const wstring& n = p.name;
    *field = 0;
    if (n.empty()) return L"Enter a name";
    if (n.size() > 24) return L"Names can be up to 24 characters";
    // The name is also the folder name, so it follows Windows file-name rules.
    if (n.find_first_of(L"\\/:*?\"<>|") != wstring::npos || std::any_of(n.begin(), n.end(), [](wchar_t c) { return c < 32; }))
        return L"Names can't contain \\ / : * ? \" < > |";
    if (n.front() == L' ' || n.back() == L' ' || n.back() == L'.') return L"Names can't start with a space or end with a space or dot";
    if (same(n, L"Guest")) return L"Guest is the built-in profile, pick another name";
    for (auto& o : all)
        if (same(o.name, n) && !same(o.name, oldName)) return L"There's already a profile called " + o.name;
    *field = 1;
    if (!p.email.empty() && p.email.find(L'@') == wstring::npos) return L"That doesn't look like an email address";
    *field = 2;
    if (p.age && (p.age < 10 || p.age > 99)) return L"Age must be 10 to 99";
    *field = 3;
    if (p.weight && (p.weight < 30 || p.weight > 200)) return L"Weight must be 30 to 200 kg";
    *field = -1;
    return L"";
}

bool saveProfile(const Profile& p, const wstring& oldName) {
    std::error_code ec;
    fs::path dir = g_root / p.name;
    if (!oldName.empty() && oldName != p.name) {
        fs::rename(g_root / oldName, dir, ec);
        if (ec) return false;
    }
    fs::create_directories(dir, ec);
    if (!fs::is_directory(dir, ec)) return false;
    FILE* f = _wfopen((dir / L"profile.txt").c_str(), L"w, ccs=UTF-8");
    if (!f) return false;
    fwprintf(f, L"age=%ls\nweight=%ls\nemail=%ls\n", p.age ? std::to_wstring(p.age).c_str() : L"",
             p.weight ? std::to_wstring(p.weight).c_str() : L"", p.email.c_str());
    return fclose(f) == 0;
}

bool deleteProfile(const wstring& name) {
    // never let a bad name resolve to Data itself or outside it
    if (name.empty() || name == L"." || name == L".." || name.find_first_of(L"\\/:") != wstring::npos) return false;
    std::error_code ec;
    fs::remove_all(g_root / name, ec);
    return !ec;
}

static const wchar_t* phaseName(Phase p) { return p == Phase::Warmup ? L"warmup" : p == Phase::Main ? L"main" : L"cooldown"; }

bool saveWorkout(const wstring& profile, const SYSTEMTIME& s, const wchar_t* mode, const wchar_t* program, const Workout& w) {
    wchar_t name[32];
    swprintf(name, 32, L"%04d-%02d-%02d_%02d-%02d.csv", s.wYear, s.wMonth, s.wDay, s.wHour, s.wMinute);
    FILE* f = _wfopen((g_root / profile / name).c_str(), L"wx, ccs=UTF-8");  // x: never overwrite an existing workout
    if (!f) return false;
    fwprintf(f, L"start,%04d-%02d-%02d %02d:%02d:%02d\nmode,%ls\n", s.wYear, s.wMonth, s.wDay, s.wHour, s.wMinute, s.wSecond, mode);
    if (*program && w.routeLength > 0) fwprintf(f, L"route,%ls\nroute_km,%.2f\n", program, w.routeLength / 1000);
    else if (*program) fwprintf(f, L"program,%ls\nlength_min,%.0f\n", program, w.mainLength / 60);
    fwprintf(f, L"total_s,%.0f\nmoving_s,%.0f\ndistance_km,%.3f\navg_speed_kmh,%.1f\nmax_speed_kmh,%.1f\n", w.elapsed, w.moving,
             w.distanceM / 1000, w.avgSpeedKmh(), bikeSpeedKmh(w.maxCadence));
    fwprintf(f, L"avg_power_w,%.0f\nmax_power_w,%.0f\navg_cadence_rpm,%.0f\n", w.avgPower(), w.maxPower, w.avgCadence());
    // Values a workout didn't record (no weight, monitor or age) are left empty.
    auto opt = [](bool has, double v) { return has ? std::to_wstring((long long)std::llround(v)) : wstring(); };
    bool zones = w.age > 0 && w.hrSecs > 0;
    fwprintf(f, L"calories_kcal,%ls\navg_hr_bpm,%ls\nmax_hr_bpm,%ls\n", opt(w.weightKg > 0, w.kcal).c_str(), opt(w.hrSecs > 0, w.avgHr()).c_str(),
             opt(w.hrSecs > 0, w.maxHr).c_str());
    fwprintf(f, L"below_zones_s,%ls\n", opt(zones, w.zoneSecs[0]).c_str());
    for (int z = 1; z <= 5; z++) fwprintf(f, L"zone%d_s,%ls\n", z, opt(zones, w.zoneSecs[z]).c_str());
    fwprintf(f, L"ended,%ls\n\n", w.endedEarly() ? L"early" : L"completed");
    fwprintf(f, L"time_s,phase,cadence_rpm,speed_kmh,power_w,resistance,heart_rate_bpm,distance_km,elevation_m,grade_pct\n");
    for (size_t i = 0; i < w.samples.size(); i++) {
        const Sample& x = w.samples[i];
        fwprintf(f, L"%zu,%ls,%.0f,%.1f,%.0f,%d,%ls,%.3f,", i, phaseName(x.phase), x.cadence, bikeSpeedKmh(x.cadence), x.power,
                 x.resistance, opt(x.hr > 0, x.hr).c_str(), x.distanceM / 1000);
        if (x.hasEle) fwprintf(f, L"%.1f,%.1f\n", x.ele, x.grade * 100);
        else fwprintf(f, L",\n");
    }
    return fclose(f) == 0;
}

std::vector<Saved> listWorkouts(const wstring& profile) {
    std::vector<Saved> out;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(g_root / profile, ec)) {
        if (e.path().extension() != L".csv") continue;
        FILE* f = _wfopen(e.path().c_str(), L"r, ccs=UTF-8");
        if (!f) continue;
        auto k = readKeys(f, L',');
        fclose(f);
        Saved v;
        v.file = e.path().wstring();
        v.mode = !k[L"program"].empty() ? k[L"program"] + L" · " + k[L"length_min"] + L" min" : !k[L"route"].empty() ? k[L"route"] : k[L"mode"];
        if (k[L"mode"].empty() || swscanf(k[L"start"].c_str(), L"%hu-%hu-%hu %hu:%hu:%hu", &v.start.wYear, &v.start.wMonth, &v.start.wDay,
                                      &v.start.wHour, &v.start.wMinute, &v.start.wSecond) != 6)
            continue;  // not one of ours
        FILETIME ft;  // fills in the weekday
        SystemTimeToFileTime(&v.start, &ft);
        FileTimeToSystemTime(&ft, &v.start);
        v.total = _wtof(k[L"total_s"].c_str());
        v.moving = _wtof(k[L"moving_s"].c_str());
        v.distanceM = _wtof(k[L"distance_km"].c_str()) * 1000;
        v.avgSpeed = _wtof(k[L"avg_speed_kmh"].c_str());
        v.maxSpeed = _wtof(k[L"max_speed_kmh"].c_str());
        v.avgPower = _wtof(k[L"avg_power_w"].c_str());
        v.maxPower = _wtof(k[L"max_power_w"].c_str());
        v.avgCadence = _wtof(k[L"avg_cadence_rpm"].c_str());
        v.kcal = _wtof(k[L"calories_kcal"].c_str());
        v.avgHr = _wtof(k[L"avg_hr_bpm"].c_str());
        v.maxHr = _wtof(k[L"max_hr_bpm"].c_str());
        v.zoneSecs[0] = _wtof(k[L"below_zones_s"].c_str());
        for (int z = 1; z <= 5; z++) v.zoneSecs[z] = _wtof(k[L"zone" + std::to_wstring(z) + L"_s"].c_str());
        out.push_back(v);
    }
    std::sort(out.begin(), out.end(), [](const Saved& a, const Saved& b) { return a.file > b.file; });  // names sort by date
    return out;
}

std::vector<Sample> loadSamples(const wstring& file) {
    std::vector<Sample> out;
    FILE* f = _wfopen(file.c_str(), L"r, ccs=UTF-8");
    if (!f) return out;
    readKeys(f, L',');  // skip the summary
    wstring s;
    readLine(f, s);  // column names
    while (readLine(f, s)) {
        auto c = split(s, L',');
        if (c.size() < 8) continue;
        Phase p = c[1] == L"warmup" ? Phase::Warmup : c[1] == L"main" ? Phase::Main : Phase::Cooldown;
        Sample x = { (float)_wtof(c[2].c_str()), (float)_wtof(c[4].c_str()), (float)(_wtof(c[7].c_str()) * 1000), p, _wtoi(c[5].c_str()),
                     _wtoi(c[6].c_str()) };
        if (c.size() >= 10 && !c[8].empty()) {  // routes; files from before step 5 have 8 columns
            x.hasEle = true;
            x.ele = (float)_wtof(c[8].c_str());
            x.grade = (float)_wtof(c[9].c_str()) / 100;
        }
        out.push_back(x);
    }
    fclose(f);
    return out;
}
