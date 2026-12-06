// Echelon Console: full-screen Direct2D workout console for the Echelon EX-5 on Windows 8.1.
// Everything is drawn in a fixed 1366x768 design space and scaled to the window, so it stays vector-sharp.
//   --sim             fake a pedalling bike (space bar toggles pedalling)
//   --window          run in a 1366x768 window instead of full screen
//   --data DIR        keep profiles and workouts in DIR instead of Data\ next to the exe
//   --shot NAME FILE [W H]  draw one screen to a PNG and exit. NAME: home, home-nobike, home-profiles, home-exit, form,
//                     form-confirm, warmup, main, paused, cooldown, summary, summary-saved, history, presets,
//                     presets-hr, preset-hills, preset-fatburn, summary-preset, routes, route, summary-route (these use
//                     the GPX files in Routes\); add -alex to a workout one to ride as
//                     the sample profile (age and weight set)
//                     (the profile ones add sample profiles to an empty data folder)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <filesystem>
#include <map>
#include <string>
#include <vector>
#include "bike.h"
#include "route.h"
#include "store.h"
#include "update.h"
#include "version.h"  // written by build.cmd from VERSION
#include "workout.h"
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

using Microsoft::WRL::ComPtr;
using std::wstring;

// ---- palette (console is dark-only, high contrast for mid-ride reading)
enum : UINT32 { BG = 0x0E1417, PANEL = 0x172127, LINE = 0x26333A, FG = 0xEEF3F4, MUTE = 0x8798A0,
                ACC = 0xFFB547, ACC_INK = 0x241703, OK = 0x5FD38D, BAD = 0xFF6159 };
static const UINT32 kZone[6] = { LINE, 0x8AA7B6, 0x4FA3FF, 0x5FD38D, 0xFFB547, 0xFF6159 };  // [0] = below zone 1
static const float W = 1366, H = 768;
static const float BAR = 100, TOP = BAR + 16;  // top bar height; where screen content starts
static const DWRITE_FONT_WEIGHT REG = DWRITE_FONT_WEIGHT_NORMAL, MED = DWRITE_FONT_WEIGHT_MEDIUM, SEMI = DWRITE_FONT_WEIGHT_SEMI_BOLD;

// ---- Direct2D state
static ComPtr<ID2D1Factory> g_d2d;
static ComPtr<IDWriteFactory> g_dw;
static ComPtr<ID2D1StrokeStyle> g_round;
static ComPtr<ID2D1HwndRenderTarget> g_hwndRt;
static ID2D1RenderTarget* R;  // target being drawn
static ComPtr<ID2D1SolidColorBrush> g_br, g_br2;
static std::map<unsigned long long, ComPtr<IDWriteTextFormat>> g_fmts;
static float g_alpha = 1, g_scale = 1, g_ox = 0, g_oy = 0;

// ---- app state
enum Screen { HOME, RIDE, SUMMARY, FORM, HISTORY, PRESETS, ROUTES };
enum Btn { B_NONE, B_EXIT, B_FREE, B_SKIP, B_PAUSE, B_END, B_MINUS, B_PLUS, B_DONE, B_NEW, B_HISTORY, B_SAVE, B_CANCEL,
           B_DELETE, B_DEL_YES, B_DEL_NO, B_VIEW, B_BACK, B_PRESETS, B_START, B_EXIT_YES, B_EXIT_NO, B_ROUTES, B_RIDE_ROUTE,
           B_UPD_YES, B_UPD_NO,
           B_PROFILE = 100,  // + 0 for Guest, + 1 + index for a profile
           B_EDIT = 200,     // + profile index
           B_PROG = 300,     // + Program
           B_LEN = 400,      // + index into kLengths
           B_ROW = 1000,     // + history row
           B_RROW = 2000 };  // + route row
struct Hit { D2D1_RECT_F r; int id; };
static std::vector<Hit> g_hits;
static int g_pressed = B_NONE;
static Screen g_screen = HOME;
static Workout g_wk;
static SYSTEMTIME g_start;
static bool g_sim;
static HWND g_hwnd;

static const int kMaxProfiles = 12;  // two rows of 7 tiles, with Guest and New profile
static std::vector<Profile> g_profiles;
static int g_sel = -1;  // -1 = Guest
static wstring g_saveNote;
static bool g_saved;

// profile form
static int g_editing;  // profile index, -1 for a new one
static HWND g_edits[4];  // name, email, age, weight
static HFONT g_editFont;
static HBRUSH g_panelBrush;
static wstring g_formErr;
static int g_formErrField = -1;
static bool g_confirm;
static bool g_confirmExit;  // home screen's Exit asks first
static bool g_updateIgnored;  // Ignore hides the update offer until the next start

// history
static std::vector<Saved> g_hist;
static std::vector<Sample> g_histSamples;
static int g_histSel = -1;
static float g_scroll, g_scrollMax, g_dragY, g_dragScroll;
static bool g_dragging;

// presets
static const wchar_t* kProgName[5] = { L"Hills", L"Intervals", L"Pyramid", L"Fat burn", L"Cardio" };
static const int kLengths[3] = { 20, 30, 45 };
static bool g_preset;  // the current ride is a preset
static Program g_prog = Program::Hills;
static int g_len = 30;  // minutes
static int g_offset;    // resistance programs: levels added; heart-rate programs: bpm added to the target
static HrSteer g_steer;
static int g_sentLevel;
static ULONGLONG g_sentAt;

// routes
static wstring g_routesDir;  // Routes\ next to the exe
static std::vector<Route> g_routes;
static int g_routeSel;
static bool g_route;  // the current ride is a route
static Route g_rt;    // the route being ridden
static int g_routeBase;  // level the road asks for, before the offset; changes at most every 5 s
static ULONGLONG g_routeAt;

// The bike and heart-rate monitor are connected only while a workout is being picked or ridden, so both can sleep
// the rest of the time.
static bool bikeNeeded() { return g_screen == RIDE || g_screen == PRESETS || g_screen == ROUTES; }
static const Profile* cur() { return g_sel >= 0 ? &g_profiles[g_sel] : nullptr; }
static wstring curName() { return cur() ? cur()->name : L"Guest"; }
static void reloadProfiles(wstring select) {  // by value: callers often pass a name from g_profiles itself
    g_profiles = loadProfiles();
    g_sel = -1;
    for (int i = 0; i < (int)g_profiles.size(); i++)
        if (g_profiles[i].name == select) g_sel = i;
}

// ---- drawing helpers
static D2D1_RECT_F rc(float l, float t, float r, float b) { return D2D1::RectF(l, t, r, b); }
static D2D1_RECT_F inset(D2D1_RECT_F r, float d) { return rc(r.left + d, r.top + d, r.right - d, r.bottom - d); }
static ID2D1SolidColorBrush* br(UINT32 c) { g_br->SetColor(D2D1::ColorF(c, g_alpha)); return g_br.Get(); }
static void fill(D2D1_RECT_F r, UINT32 c, float rad = 0) { R->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), br(c)); }
static void outline(D2D1_RECT_F r, UINT32 c, float rad, float w) { R->DrawRoundedRectangle(D2D1::RoundedRect(inset(r, w / 2), rad, rad), br(c), w); }

static IDWriteTextFormat* fmt(float size, DWRITE_FONT_WEIGHT w, int align, int valign) {
    auto& f = g_fmts[((unsigned long long)(size * 10) << 20) | ((unsigned)w << 4) | (align << 2) | valign];
    if (!f) {
        g_dw->CreateTextFormat(L"Segoe UI", nullptr, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", &f);
        f->SetTextAlignment(align == 0 ? DWRITE_TEXT_ALIGNMENT_LEADING : align == 1 ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_TRAILING);
        f->SetParagraphAlignment(valign == 0 ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR : valign == 1 ? DWRITE_PARAGRAPH_ALIGNMENT_CENTER : DWRITE_PARAGRAPH_ALIGNMENT_FAR);
        f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TRIMMING trim = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };  // long names end in "…"
        ComPtr<IDWriteInlineObject> dots;
        g_dw->CreateEllipsisTrimmingSign(f.Get(), &dots);
        f->SetTrimming(&trim, dots.Get());
    }
    return f.Get();
}
// align: 0 left, 1 centre, 2 right; valign: 0 top, 1 centre, 2 bottom
static void text(const wstring& s, D2D1_RECT_F r, float size, UINT32 c, DWRITE_FONT_WEIGHT w = REG, int align = 0, int valign = 1) {
    R->DrawText(s.c_str(), (UINT32)s.size(), fmt(size, w, align, valign), r, br(c));
}
static float textWidth(const wstring& s, float size, DWRITE_FONT_WEIGHT w) {
    ComPtr<IDWriteTextLayout> l;
    g_dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), fmt(size, w, 0, 1), 4000, 200, &l);
    DWRITE_TEXT_METRICS m;
    l->GetMetrics(&m);
    return m.widthIncludingTrailingWhitespace;
}
// A big number with a smaller grey unit on the same baseline, e.g. "186 W".
static void value(const wstring& v, const wstring& unit, D2D1_RECT_F r, float size, int align = 0) {
    wstring s = unit.empty() ? v : v + L" " + unit;
    ComPtr<IDWriteTextLayout> l;
    g_dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), fmt(size, SEMI, align, 2), r.right - r.left, r.bottom - r.top, &l);
    if (!unit.empty()) {
        DWRITE_TEXT_RANGE u = { (UINT32)v.size(), (UINT32)(s.size() - v.size()) };
        l->SetFontSize(size * 0.3f, u);
        l->SetFontWeight(MED, u);
        g_br2->SetColor(D2D1::ColorF(MUTE, g_alpha));
        l->SetDrawingEffect(g_br2.Get(), u);
    }
    R->DrawTextLayout(D2D1::Point2F(r.left, r.top), l.Get(), br(FG));
}
static void polyline(const std::vector<D2D1_POINT_2F>& p, UINT32 c, float w) {
    if (p.size() < 2) return;
    ComPtr<ID2D1PathGeometry> g;
    ComPtr<ID2D1GeometrySink> s;
    g_d2d->CreatePathGeometry(&g);
    g->Open(&s);
    s->BeginFigure(p[0], D2D1_FIGURE_BEGIN_HOLLOW);
    s->AddLines(p.data() + 1, (UINT32)p.size() - 1);
    s->EndFigure(D2D1_FIGURE_END_OPEN);
    s->Close();
    R->DrawGeometry(g.Get(), br(c), w, g_round.Get());
}
static wstring num(double v, int decimals = 0) { wchar_t b[32]; swprintf(b, 32, L"%.*f", decimals, v); return b; }
static wstring clock(double secs) {
    int t = (int)secs;
    wchar_t b[32];
    if (t >= 3600) swprintf(b, 32, L"%d:%02d:%02d", t / 3600, t / 60 % 60, t % 60);
    else swprintf(b, 32, L"%d:%02d", t / 60, t % 60);
    return b;
}
// "Sat 28 Nov · 18:25", or with the year "Sat 28 Nov 2026, 18:25"
static wstring when(const SYSTEMTIME& t, bool year) {
    wchar_t d[64], tm[16];
    GetDateFormatW(LOCALE_USER_DEFAULT, 0, &t, year ? L"ddd d MMM yyyy" : L"ddd d MMM", d, 64);
    GetTimeFormatW(LOCALE_USER_DEFAULT, 0, &t, L"HH':'mm", tm, 16);
    return wstring(d) + (year ? L", " : L" · ") + tm;
}
static wstring workoutCount(size_t n) { return n == 0 ? L"No workouts yet" : n == 1 ? L"1 workout" : std::to_wstring(n) + L" workouts"; }

// Registers a touch target and lightens it while pressed.
static void hit(int id, D2D1_RECT_F r, float rad) {
    g_hits.push_back({ r, id });
    if (g_pressed == id) { g_br->SetColor(D2D1::ColorF(0xFFFFFF, 0.1f)); R->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), g_br.Get()); }
}

enum { ST_NORMAL, ST_ACCENT, ST_GHOST, ST_DANGER };
static void button(int id, D2D1_RECT_F r, const wstring& label, int style, bool enabled = true, float size = 26) {
    float a = g_alpha;
    if (!enabled) g_alpha = a * 0.35f;
    if (style == ST_GHOST) outline(r, LINE, 11, 2);
    else fill(r, style == ST_ACCENT ? ACC : style == ST_DANGER ? BAD : LINE, 11);
    if (enabled) hit(id, r, 11);
    text(label, r, size, style == ST_ACCENT || style == ST_DANGER ? ACC_INK : FG, SEMI, 1, 1);
    g_alpha = a;
}
static void label(const wstring& s, D2D1_RECT_F r, UINT32 c = MUTE) { text(s, r, 18, c, MED, 0, 0); }
// A stat tile. `note` goes top right: grey text, or a coloured pill if `pill` is set.
static void tile(D2D1_RECT_F r, const wstring& name, const wstring& v, const wstring& unit, float size = 87,
                 const wstring& note = L"", UINT32 pill = 0) {
    fill(r, PANEL, 11);
    label(name, rc(r.left + 19, r.top + 14, r.right - 19, r.top + 40));
    value(v, unit, rc(r.left + 19, r.top + 40, r.right - 19, r.bottom - 10), size);
    if (note.empty()) return;
    if (!pill) { text(note, rc(r.left + 150, r.top + 14, r.right - 19, r.top + 40), 18, MUTE, MED, 2, 0); return; }
    float w = textWidth(note, 18, SEMI) + 20;
    D2D1_RECT_F p = rc(r.right - 19 - w, r.top + 11, r.right - 19, r.top + 39);
    fill(p, pill, 5);
    text(note, p, 18, BG, SEMI, 1, 1);
}
static void badge(const wstring& s, float x, float y, UINT32 bg, UINT32 fg) {
    float w = textWidth(s, 19, SEMI) + 28;
    fill(rc(x, y, x + w, y + 32), bg, 5);
    text(s, rc(x, y, x + w, y + 32), 19, fg, SEMI, 1, 1);
}

// A status chip ending at `right`; returns where the next one should end.
static float chip(float right, const wstring& s, UINT32 dot) {
    float w = textWidth(s, 32, MED) + 82;
    D2D1_RECT_F c = rc(right - w, BAR / 2 - 30, right, BAR / 2 + 30);
    fill(c, PANEL, 30);
    outline(c, LINE, 30, 1.5f);
    R->FillEllipse(D2D1::Ellipse(D2D1::Point2F(c.left + 32, BAR / 2), 10, 10), br(dot));
    text(s, rc(c.left + 54, c.top, c.right, c.bottom), 32, FG, MED);
    return c.left - 14;
}

// Top bar: title, a Warm-up / Cool-down pill (nothing in the main part), then [note] [HR chip] [bike chip] [clock]
// ending at `right`. Callers put their own buttons to the right of that. Sized to be read from the saddle.
static void topBar(const wstring& title, int phase, float right = W - 27, bool status = true, const wstring& note = L"") {
    fill(rc(0, BAR - 1, W, BAR), LINE);
    text(title, rc(27, 0, 700, BAR), 36, FG, SEMI);
    if (phase == (int)Phase::Warmup || phase == (int)Phase::Cooldown) {
        const wchar_t* name = phase == (int)Phase::Warmup ? L"Warm-up" : L"Cool-down";
        float x = 27 + textWidth(title, 36, SEMI) + 24, w = textWidth(name, 28, SEMI) + 32;
        D2D1_RECT_F p = rc(x, BAR / 2 - 25, x + w, BAR / 2 + 25);
        fill(p, ACC, 8);
        text(name, p, 28, ACC_INK, SEMI, 1, 1);
    }
    if (!status) return;
    float x = right;
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t hm[8];
    swprintf(hm, 8, L"%02d:%02d", t.wHour, t.wMinute);
    text(hm, rc(x - 120, 0, x, BAR), 36, FG, REG, 2);
    x -= 136;
    if (!bikeNeeded()) return;  // not connected on purpose: nothing to report
    BikeData b = bikeRead();
    // During a ride the bar is crowded, so the bike chip shrinks to "Bike"; its dot still says connected or not.
    wstring bike = phase >= 0 ? L"Bike" : b.connected ? (g_sim ? L"Bike (simulated)" : L"Bike connected") : L"Connecting to bike…";
    x = chip(x, bike, b.connected ? OK : BAD);
    int hr = heartRate();
    x = chip(x, hr ? L"HR " + num(hr) : L"HR --", hr ? OK : LINE);  // the monitor is optional, so no red
    if (!note.empty()) text(note, rc(x - 360, 0, x - 12, BAR), 40, FG, SEMI, 2);
}
// A button at the right end of the top bar; returns where the status should end.
static float barButton(int id, const wstring& s, int style = ST_GHOST) {
    float w = textWidth(s, 28, SEMI) + 60;
    button(id, rc(W - 27 - w, BAR / 2 - 30, W - 27, BAR / 2 + 30), s, style, true, 28);
    return W - 27 - w - 24;
}

// A modal Cancel / yes dialog over the dimmed screen. Draw it last: it drops the screen's touch targets.
// noId B_NONE: no buttons, for a wait.
static void dialog(const wstring& title, const wstring& body, int noId, int yesId, const wstring& yes, int yesStyle,
                   const wstring& no = L"Cancel") {
    g_hits.clear();
    float a = g_alpha;
    g_alpha = 0.85f;
    fill(rc(0, 0, W, H), BG);
    g_alpha = a;
    D2D1_RECT_F d = rc(W / 2 - 340, 210, W / 2 + 340, 480);
    fill(d, PANEL, 16);
    outline(d, LINE, 16, 2);
    text(title, rc(d.left + 40, d.top + 30, d.right - 40, d.top + 84), 34, FG, SEMI);
    text(body, rc(d.left + 40, d.top + 90, d.right - 40, d.top + 124), 22, MUTE);
    if (noId == B_NONE) return;
    button(noId, rc(d.left + 40, d.bottom - 110, d.left + 320, d.bottom - 36), no, ST_NORMAL);
    button(yesId, rc(d.right - 320, d.bottom - 110, d.right - 40, d.bottom - 36), yes, yesStyle);
}

// ---- presets
static wstring km(double m) { return num(m / 1000, 1) + L" km"; }
static wstring rideTitle() {
    return g_route ? g_rt.name + L" · " + km(g_rt.length()) : g_preset ? kProgName[(int)g_prog] + wstring(L" · ") + num(g_len) + L" min" : L"Free ride";
}
// A route's elevation as columns, the part before `done` metres in amber. Flat routes get at least 20 m of height so
// they don't look mountainous.
static void elevation(const Route& r, D2D1_RECT_F c, double done) {
    double lo = *std::min_element(r.ele.begin(), r.ele.end()), hi = *std::max_element(r.ele.begin(), r.ele.end());
    double top = lo + std::max(hi - lo, 20.0), base = lo - (top - lo) * 0.15;
    int n = std::max(1, (int)((c.right - c.left) / 5));
    float cw = (c.right - c.left) / n;
    for (int i = 0; i < n; i++) {
        double d = (i + 0.5) / n * r.length();
        float h = (float)((r.eleAt(d) - base) / (top - base)) * (c.bottom - c.top);
        fill(rc(c.left + i * cw + 0.5f, c.bottom - h, c.left + (i + 1) * cw - 0.5f, c.bottom), d <= done ? ACC : LINE);
    }
}
static wstring signedNum(int v) { return (v > 0 ? L"+" : v < 0 ? L"−" : L"") + num(std::abs(v)); }
// A heart-rate program's target for this age, in bpm, moved by shift.
static void hrTarget(Program p, int age, int shift, int* lo, int* hi) {
    double m = 220.0 - age;
    *lo = (int)std::lround(m * hrTargetLo(p)) + shift;
    *hi = (int)std::lround(m * (hrTargetLo(p) + 0.1)) + shift;
}
static wstring hrRange(int lo, int hi) { return num(lo) + L"–" + num(hi) + L" bpm"; }
// Why a program can't start now, or empty.
static wstring progBlocked(Program p) {
    if (!isHrProgram(p)) return L"";
    if (!cur() || !cur()->age) return L"Needs an age in the profile";
    if (!heartRate()) return L"Needs a heart-rate monitor";
    return L"";
}
// The resistance the running preset wants now.
static int programWant() {
    if (isHrProgram(g_prog)) return g_steer.level;
    return std::clamp(programLevel(g_prog, g_wk.mainMoving, g_len) + g_offset, 1, 32);
}

// ---- screens
static void drawHome() {
    topBar(L"Echelon Console", -1, barButton(B_EXIT, L"Exit"));
    float vx = 27 + textWidth(L"Echelon Console", 36, SEMI) + 16;
    text(L"v" APP_VERSION, rc(vx, 0, vx + 200, BAR), 24, MUTE);
    label(L"WHO'S RIDING?", rc(41, TOP + 4, 600, TOP + 32));
    // Tiles: Guest, the profiles, New profile; 7 to a row, wrapping to a second row.
    const int perRow = 7;
    int n = (int)g_profiles.size(), tiles = 1 + n + (n < kMaxProfiles), cols = std::min(tiles, perRow);
    const float gap = 12, th = 106, tw = std::min(220.f, (W - 82 - gap * (cols - 1)) / cols);
    const float bot = TOP + 34 + (tiles + perRow - 1) / perRow * (th + gap) - gap;
    for (int i = -1; i < tiles - 1; i++) {
        float x = 41 + (i + 1) % perRow * (tw + gap), y = TOP + 34 + (i + 1) / perRow * (th + gap);
        D2D1_RECT_F r = rc(x, y, x + tw, y + th);
        if (i == n) {  // New profile
            outline(r, LINE, 14, 2);
            hit(B_NEW, r, 14);
            text(L"+", rc(r.left, y + 10, r.right, y + 66), 44, MUTE, REG, 1, 1);
            text(L"New profile", rc(r.left, y + 62, r.right, r.bottom - 10), 20, MUTE, MED, 1, 1);
            continue;
        }
        fill(r, PANEL, 14);
        hit(B_PROFILE + 1 + i, r, 14);
        if (i == g_sel) outline(r, ACC, 14, 2.5f);
        text(i < 0 ? L"Guest" : g_profiles[i].name, rc(r.left + 20, y, r.right - 14, i < 0 ? r.bottom : y + 66), 30, FG, SEMI);
        if (i >= 0) {
            D2D1_RECT_F e = rc(r.left, y + 64, r.right, r.bottom);
            fill(rc(r.left + 16, e.top, r.right - 16, e.top + 1.5f), LINE);
            hit(B_EDIT + i, e, 14);
            text(L"Edit", e, 20, MUTE, MED, 1, 1);
        }
    }

    struct Mode { const wchar_t* name; wstring sub; bool enabled; int id; std::vector<D2D1_POINT_2F> icon; };
    std::vector<D2D1_POINT_2F> wave;
    for (int i = 0; i <= 30; i++) wave.push_back({ 5 + 3.0f * i, 36 - 18 * sinf(3.14159f * i / 30 * 1.3f) + 4 * sinf(i * 0.9f) });
    std::vector<Mode> modes = {
        { L"Free ride", L"You set the resistance", true, B_FREE, { { 5, 40 }, { 95, 40 } } },
        { L"Presets", L"Programs of 20 to 45 min", true, B_PRESETS,
          { { 5, 42 }, { 20, 42 }, { 20, 30 }, { 35, 30 }, { 35, 14 }, { 50, 14 }, { 50, 30 }, { 65, 30 }, { 65, 22 }, { 80, 22 }, { 80, 42 }, { 95, 42 } } },
        { L"Routes", cur() && cur()->weight ? L"Ride a GPX route" : L"Needs a profile with weight", cur() && cur()->weight, B_ROUTES, wave },
    };
    if (cur()) modes.push_back({ L"History", workoutCount(cur()->workouts), true, B_HISTORY, {} });
    float mgap = 19, w = (W - 82 - (modes.size() - 1) * mgap) / modes.size();
    for (size_t i = 0; i < modes.size(); i++) {
        D2D1_RECT_F r = rc(41 + i * (w + mgap), bot + 20, 41 + i * (w + mgap) + w, 727);
        float a = g_alpha;
        if (!modes[i].enabled) g_alpha = 0.4f;
        fill(r, PANEL, 16);
        if (modes[i].enabled) hit(modes[i].id, r, 16);
        // Icons are drawn in a 100x50 box, as wide as fits above the name; two rows of profiles make them smaller.
        float iw = std::min({ r.right - r.left - 54, 300.f, (r.bottom - r.top - 190) * 2 }), ix = r.left + 27, iy = r.top + 40;
        std::vector<D2D1_POINT_2F> p;
        for (auto& q : modes[i].icon) p.push_back({ ix + q.x / 100 * iw, iy + q.y / 100 * iw });
        polyline(p, ACC, 8);
        if (modes[i].icon.empty()) {  // History: bars
            const float bars[4][2] = { { 8, 30 }, { 28, 18 }, { 48, 24 }, { 68, 10 } };
            for (auto& q : bars) fill(rc(ix + q[0] / 100 * iw, iy + q[1] / 100 * iw, ix + (q[0] + 12) / 100 * iw, iy + 0.44f * iw), ACC, 3);
        }
        text(modes[i].name, rc(r.left + 27, r.bottom - 124, r.right - 27, r.bottom - 66), 46, FG, SEMI);
        text(modes[i].sub, rc(r.left + 27, r.bottom - 64, r.right - 27, r.bottom - 30), 20, modes[i].enabled ? MUTE : FG);
        g_alpha = a;
    }
    Update u = updateState();
    if (g_confirmExit) dialog(L"Exit Echelon Console?", L"This closes the app and goes back to Windows.", B_EXIT_NO, B_EXIT_YES, L"Exit", ST_ACCENT);
    else if (u == Update::Available && !g_updateIgnored)
        dialog(L"Update available", L"Version " + updateVersion() + L" is ready to install. You have " APP_VERSION L".",
               B_UPD_NO, B_UPD_YES, L"Upgrade", ST_ACCENT, L"Ignore");
    else if (u == Update::Failed && !g_updateIgnored)
        dialog(L"Update failed", updateError(), B_UPD_NO, B_UPD_YES, L"Try again", ST_ACCENT, L"Ignore");
    else if (u == Update::Downloading || u == Update::Installing)
        dialog(L"Updating to " + updateVersion() + L"…", L"The app restarts by itself when it's done.", B_NONE, B_NONE, L"", 0);
}

static void drawRide() {
    BikeData b = bikeRead();
    bool warm = g_wk.phase == Phase::Warmup, cool = g_wk.phase == Phase::Cooldown;
    bool inMain = g_wk.phase == Phase::Main, hrProg = g_preset && isHrProgram(g_prog);
    int lo = 0, hi = 0;
    if (hrProg) hrTarget(g_prog, g_wk.age, g_offset, &lo, &hi);
    topBar(rideTitle(), (int)g_wk.phase, W - 27, true,  // "Time": not the wall clock
           g_preset && inMain ? clock(g_wk.mainMoving) + L" / " + clock(g_len * 60) : L"Time " + clock(g_wk.moving));

    const float L = 27, T = BAR + 14, Rr = W - 27, B = H - 20, gap = 14, side = 246, strip = 182;
    float cw = (Rr - L - side - 3 * gap) / 3, rh = (B - T - strip - 2 * gap) / 2;
    auto cell = [&](int c, int r) { return rc(L + c * (cw + gap), T + r * (rh + gap), L + c * (cw + gap) + cw, T + r * (rh + gap) + rh); };
    tile(cell(0, 0), L"POWER", num(bikePower(b.cadence, b.resistance)), L"W");
    tile(cell(1, 0), L"CADENCE", num(b.cadence), L"rpm");
    double pos = std::min(g_wk.mainDistM, g_rt.length());  // routes: where we are
    if (g_route) tile(cell(2, 0), L"GRADE", num(g_rt.gradeAt(pos) * 100, 1), L"%");
    else tile(cell(2, 0), L"SPEED", num(bikeSpeedKmh(b.cadence), 1), L"km/h");
    int hr = heartRate(), z = hrZone(hr, g_wk.age);
    tile(cell(0, 1), L"HEART RATE", hr ? num(hr) : L"--", hr ? L"bpm" : L"", 87,
         !hr ? L"No monitor" : !g_wk.age ? L"Add age for zones" : z ? L"Zone " + num(z) : L"Below zones", z ? kZone[z] : 0);
    if (g_route) {  // grade and elevation take the place of speed and calories, as in the mockup
        tile(cell(1, 1), L"DISTANCE LEFT", num((g_rt.length() - pos) / 1000, 2), L"km");
        tile(cell(2, 1), L"ELEVATION", num(g_rt.eleAt(pos)), L"m");
    } else {
        tile(cell(1, 1), L"DISTANCE", num(g_wk.distanceM / 1000, 2), L"km");
        bool kg = g_wk.weightKg > 0;
        tile(cell(2, 1), L"CALORIES", kg ? num(g_wk.kcal) : L"--", kg ? L"kcal" : L"", 87, kg ? L"" : L"Needs a weight");
    }

    // resistance column
    D2D1_RECT_F res = rc(Rr - side, T, Rr, T + 2 * rh + gap);
    fill(res, PANEL, 11);
    label(L"RESISTANCE", rc(res.left + 19, res.top + 14, res.right, res.top + 40));
    text(b.resistance ? num(b.resistance) : L"--", rc(res.left, res.top + 60, res.right, res.top + 240), 110, FG, SEMI, 1, 1);
    wstring sub = warm || cool ? L"Held at 1" : g_route ? L"From terrain · offset " + signedNum(g_offset) : !g_preset ? L"of 32"
                : hrProg ? L"Set by heart rate" : L"Program " + num(programLevel(g_prog, g_wk.mainMoving, g_len)) + L" · offset " + signedNum(g_offset);
    text(sub, rc(res.left, res.top + 240, res.right, res.top + 280), 20, warm || cool ? ACC : MUTE, MED, 1, 1);
    if (hrProg && inMain) text(L"− / + move target 5 bpm", rc(res.left, res.top + 274, res.right, res.top + 304), 17, MUTE, REG, 1, 1);
    bool canAdjust = inMain && b.connected;
    // Free ride: − / + change the level. Resistance programs and routes: shift every level. Heart-rate programs: move the target.
    bool freeRide = !g_preset && !g_route;
    bool canDown = freeRide ? b.resistance > 1 : hrProg ? g_offset > -20 : g_offset > -10;
    bool canUp = freeRide ? b.resistance < 32 : hrProg ? g_offset < 20 : g_offset < 10;
    float bw = (side - 19 * 2 - 12) / 2;
    button(B_MINUS, rc(res.left + 19, res.bottom - 110, res.left + 19 + bw, res.bottom - 19), L"−", ST_NORMAL, canAdjust && canDown, 60);
    button(B_PLUS, rc(res.right - 19 - bw, res.bottom - 110, res.right - 19, res.bottom - 19), L"+", ST_NORMAL, canAdjust && canUp, 60);

    // bottom strip: warm-up / cool-down countdown, or the power chart
    D2D1_RECT_F st = rc(L, B - strip, L + 3 * cw + 2 * gap, B);
    const wchar_t* pauseMsg = g_wk.manualPause ? L"Paused · tap Resume to continue" : L"Paused · start pedalling to resume";
    if (warm || cool) {
        fill(st, PANEL, 11);
        outline(st, ACC, 11, 2.5f);
        text(clock(std::ceil(g_wk.phaseLeft)), rc(st.left + 32, st.top, st.left + 260, st.bottom), 87, ACC, SEMI);
        text(warm ? L"Warming up" : L"Cooling down", rc(st.left + 270, st.top + 46, st.right - 300, st.top + 92), 33, FG, SEMI);
        text(g_wk.paused() ? pauseMsg : warm ? L"Resistance stays at 1 for the first minute." : L"Resistance stays at 1. Tap Finish when you're done.",
             rc(st.left + 270, st.top + 96, st.right - 300, st.top + 140), 22, g_wk.paused() ? ACC : MUTE);
        button(B_SKIP, rc(st.right - 280, st.top + 58, st.right - 32, st.bottom - 58), warm ? L"Skip warm-up" : L"Finish", ST_ACCENT);
    } else {
        fill(st, PANEL, 11);
        D2D1_RECT_F plot = rc(st.left + 19, st.top + 48, st.right - 19, st.bottom - 16);
        float pw = plot.right - plot.left, ph = plot.bottom - plot.top;
        double t = g_wk.mainMoving, len = g_len * 60.0;
        const auto& sm = g_wk.samples;
        size_t first = sm.size();  // the main part's samples are the last ones
        while (first > 0 && sm[first - 1].phase == Phase::Main) first--;
        if (g_route) {  // the whole route, ridden part in amber, a marker for now
            label(L"ELEVATION · " + num(pos / 1000, 1) + L" of " + km(g_rt.length()) + L" · +" + num(g_rt.gain) + L" m total",
                  rc(st.left + 19, st.top + 14, st.right, st.top + 40));
            elevation(g_rt, plot, pos);
            float mx = plot.left + (float)(pos / g_rt.length()) * pw;
            fill(rc(mx - 2, plot.top, mx + 2, plot.bottom), FG);
        } else if (g_preset && !hrProg) {  // the program's levels with the offset applied, done steps in amber
            double left = nextChange(g_prog, t, g_len);
            label((t + left >= len - 0.5 ? L"PROGRAM · ENDS IN " : L"PROGRAM · NEXT STEP IN ") + clock(std::ceil(left)),
                  rc(st.left + 19, st.top + 14, st.right, st.top + 40));
            int n = programSteps(g_prog, g_len), now = programStep(g_prog, t, g_len);
            for (int i = 0; i < n; i++) {
                float bh = std::clamp(stepLevel(g_prog, i) + g_offset, 1, 32) / 32.f * ph;
                fill(rc(plot.left + i * pw / n + 1.5f, plot.bottom - bh, plot.left + (i + 1) * pw / n - 1.5f, plot.bottom), i <= now ? ACC : LINE, 2);
            }
        } else if (hrProg) {  // heart rate over the whole program against the target band
            label(L"HEART RATE VS TARGET · " + hrRange(lo, hi), rc(st.left + 19, st.top + 14, st.right, st.top + 40));
            auto y = [&](float bpm) { return plot.bottom - (std::clamp(bpm, 70.f, 190.f) - 70) / 120 * ph; };
            float a = g_alpha;
            g_alpha = 0.3f;
            fill(rc(plot.left, y((float)hi), plot.right, y((float)lo)), kZone[g_prog == Program::FatBurn ? 2 : 3]);
            g_alpha = a;
            std::vector<D2D1_POINT_2F> p;
            size_t step = std::max<size_t>(1, (sm.size() - first) / 600);
            for (size_t i = first; i < sm.size(); i += step) {
                if (sm[i].hr) p.push_back({ plot.left + (float)((i - first) / len) * pw, y((float)sm[i].hr) });
                if (!sm[i].hr || i + step >= sm.size()) { polyline(p, BAD, 3); p.clear(); }
            }
        } else {  // free ride: the last 10 minutes of power
            label(L"POWER · LAST 10 MINUTES", rc(st.left + 19, st.top + 14, st.right, st.top + 40));
            first = std::max(first, sm.size() - std::min<size_t>(sm.size(), 600));
            size_t n = sm.size() - first;
            float top = 150;
            for (size_t i = first; i < sm.size(); i++) top = std::max(top, sm[i].power * 1.15f);
            std::vector<D2D1_POINT_2F> p;
            for (size_t i = 0; i < n; i++)
                p.push_back({ plot.right - (n - 1 - i) * pw / 599, plot.bottom - sm[first + i].power / top * ph });
            polyline(p, ACC, 3);
        }
        if (g_preset) {  // marker for now
            float mx = plot.left + (float)(std::min(t, len) / len) * pw;
            fill(rc(mx - 2, plot.top, mx + 2, plot.bottom), FG);
        }
        if (g_wk.paused()) {
            fill(rc(st.left + 1, st.top + 1, st.right - 1, st.bottom - 1), PANEL, 11);
            text(pauseMsg, st, 33, ACC, SEMI, 1, 1);
        }
    }
    float ch = (strip - 12) / 2;
    button(B_PAUSE, rc(Rr - side, B - strip, Rr, B - strip + ch), g_wk.paused() ? L"Resume" : L"Pause", g_wk.paused() ? ST_ACCENT : ST_NORMAL);
    button(B_END, rc(Rr - side, B - ch, Rr, B), L"End", ST_GHOST);

    // heart-rate program prompt, over the top of the tiles
    if (!hrProg || !inMain || g_wk.paused() || g_steer.prompt == HrSteer::NONE) return;
    wstring head = L"Heart rate below target", more = L"Pedal faster to reach " + hrRange(lo, hi);
    if (g_steer.prompt == HrSteer::EASE_OFF) { head = L"Heart rate above target"; more = L"Ease off to get back to " + hrRange(lo, hi); }
    if (g_steer.prompt == HrSteer::LOST) { head = L"Heart-rate monitor lost"; more = L"Resistance holds at " + num(g_steer.level) + L" until it's back"; }
    D2D1_RECT_F bn = rc(L, T - 6, Rr, T + 50);
    fill(bn, ACC, 11);
    text(head, rc(bn.left + 24, bn.top, bn.right, bn.bottom), 26, ACC_INK, SEMI);
    float hx = bn.left + 24 + textWidth(head, 26, SEMI) + 20;
    text(more, rc(hx, bn.top, bn.right - 24, bn.bottom), 21, ACC_INK, MED);
}

// Time-in-zones bar with a legend under it, or the reason there isn't one.
static void zoneBar(D2D1_RECT_F r, const double secs[6], bool has) {
    label(L"TIME IN ZONES", rc(r.left, r.top, r.right, r.top + 26));
    D2D1_RECT_F bar = rc(r.left, r.top + 34, r.right, r.top + 70);
    if (!has) { text(L"Needs a heart-rate monitor and an age in the profile", bar, 20, MUTE); return; }
    double total = 0;
    for (int z = 0; z < 6; z++) total += secs[z];
    float x = bar.left, lx = r.left;
    for (int z = 0; z < 6; z++) {
        float w = total > 0 ? (float)(secs[z] / total) * (bar.right - bar.left) : 0;
        fill(rc(x, bar.top, x + w, bar.bottom), kZone[z]);
        x += w;
        if (z == 0 && secs[0] < 1) continue;  // "Below" only when there was time below zone 1
        wstring s = (z ? L"Z" + num(z) : wstring(L"Below")) + L" " + clock(secs[z]);
        fill(rc(lx, bar.bottom + 19, lx + 16, bar.bottom + 35), kZone[z], 3);
        text(s, rc(lx + 23, bar.bottom + 12, lx + 200, bar.bottom + 42), 18, MUTE);
        lx += 23 + textWidth(s, 18, REG) + 20;
    }
}

static void drawSummary() {
    topBar(g_wk.endedInWarmup ? L"Workout ended" : L"Workout complete", -1);
    wstring title = rideTitle();
    text(title, rc(41, TOP - 4, 600, TOP + 52), 44, FG, SEMI, 0, 1);
    float x = 41 + textWidth(title, 44, SEMI) + 24;
    wstring w = curName() + L" · " + when(g_start, true);
    text(w, rc(x, TOP - 4, x + 600, TOP + 52), 23, MUTE);
    x += textWidth(w, 23, REG) + 24;
    badge(g_saveNote, x, TOP + 8, g_saved ? OK : LINE, g_saved ? ACC_INK : FG);

    const float gap = 14, top = TOP + 64, bot = 568, cw = (W - 82 - 3 * gap) / 4, rh = (bot - top - gap) / 2;
    auto cell = [&](int c, int r) { return rc(41 + c * (cw + gap), top + r * (rh + gap), 41 + c * (cw + gap) + cw, top + r * (rh + gap) + rh); };
    bool kg = g_wk.weightKg > 0, hr = g_wk.hrSecs > 0;
    tile(cell(0, 0), L"DURATION", clock(g_wk.moving), L"", 64);
    tile(cell(1, 0), L"DISTANCE", num(g_wk.distanceM / 1000, 2), L"km", 64);
    tile(cell(2, 0), L"CALORIES", kg ? num(g_wk.kcal) : L"--", kg ? L"kcal" : L"", 64, kg ? L"" : L"Needs a weight");
    tile(cell(3, 0), L"AVG SPEED", num(g_wk.avgSpeedKmh(), 1), L"km/h", 64);
    tile(cell(0, 1), L"AVG CADENCE", num(g_wk.avgCadence()), L"rpm", 64);
    tile(cell(1, 1), L"AVG / MAX POWER", num(g_wk.avgPower()), L"/ " + num(g_wk.maxPower) + L" W", 64);
    tile(cell(2, 1), L"AVG / MAX HR", hr ? num(g_wk.avgHr()) : L"--", hr ? L"/ " + num(g_wk.maxHr) + L" bpm" : L"", 64);
    if (g_preset || g_route) tile(cell(3, 1), L"ENDED", g_wk.endedEarly() ? L"Early" : L"Completed", L"", 44);
    else tile(cell(3, 1), L"MAX SPEED", num(bikeSpeedKmh(g_wk.maxCadence), 1), L"km/h", 64);
    zoneBar(rc(41, 588, W - 41 - 584, 740), g_wk.zoneSecs, g_wk.age > 0 && hr);
    if (g_saved) button(B_VIEW, rc(W - 41 - 240 - 20 - 300, 664, W - 41 - 260, 740), L"View in history", ST_GHOST, true, 26);
    button(B_DONE, rc(W - 41 - 240, 664, W - 41, 740), L"Done", ST_ACCENT, true, 30);
}

// Profile form. The text boxes are real Windows edit controls (so the touch keyboard works) placed over these boxes.
// Everything sits in the top half so the touch keyboard doesn't cover it.
static D2D1_RECT_F fieldBox(int i) { float x = i % 2 ? 703.f : 41.f, y = i < 2 ? TOP + 36 : TOP + 186; return rc(x, y, x + 622, y + 64); }
static void drawForm() {
    topBar(g_editing >= 0 ? L"Edit profile" : L"New profile", -1, 0, false);
    float x = W - 27, y0 = BAR / 2 - 30, y1 = BAR / 2 + 30;
    button(B_SAVE, rc(x - 150, y0, x, y1), L"Save", ST_ACCENT, true, 28);
    button(B_CANCEL, rc(x - 314, y0, x - 164, y1), L"Cancel", ST_GHOST, true, 28);
    if (g_editing >= 0) button(B_DELETE, rc(x - 568, y0, x - 328, y1), L"Delete profile", ST_GHOST, true, 28);
    static const wchar_t* names[] = { L"Name *", L"Email", L"Age", L"Weight (kg)" };
    static const wchar_t* hints[] = { L"Up to 24 characters", L"Saved for emailing summaries in a later version.",
                                      L"Turns on heart-rate zones and programs.", L"Turns on calories and routes." };
    HWND focus = GetFocus();
    for (int i = 0; i < 4; i++) {
        D2D1_RECT_F b = fieldBox(i);
        bool err = i == g_formErrField;
        label(names[i], rc(b.left, b.top - 30, b.right, b.top - 4));
        fill(b, PANEL, 9);
        outline(b, err ? BAD : focus && focus == g_edits[i] ? ACC : LINE, 9, 2);
        text(err ? g_formErr : hints[i], rc(b.left, b.bottom + 6, b.right, b.bottom + 34), 18, err ? BAD : MUTE);
    }
    if (!g_confirm) return;
    int n = g_profiles[g_editing].workouts;
    dialog(L"Delete " + g_profiles[g_editing].name + L"?",
           n ? L"This also deletes " + workoutCount(n) + L". It can't be undone." : wstring(L"It has no saved workouts."),
           B_DEL_NO, B_DEL_YES, L"Delete", ST_DANGER);
}

static const D2D1_RECT_F kList = { 27, BAR + 14, 540, H - 20 };
static void drawHistory() {
    topBar(L"History", -1, barButton(B_BACK, L"Back"));
    float x = 27 + textWidth(L"History", 36, SEMI) + 20;
    text(curName() + L" · " + workoutCount(g_hist.size()), rc(x, 0, x + 360, BAR), 28, MUTE);

    const float rowH = 100, rowGap = 10;
    g_scrollMax = std::max(0.f, g_hist.size() * (rowH + rowGap) - rowGap - (kList.bottom - kList.top));
    g_scroll = std::clamp(g_scroll, 0.f, g_scrollMax);
    R->PushAxisAlignedClip(kList, D2D1_ANTIALIAS_MODE_ALIASED);
    for (size_t i = 0; i < g_hist.size(); i++) {
        float y = kList.top + i * (rowH + rowGap) - g_scroll;
        if (y > kList.bottom || y + rowH < kList.top) continue;
        D2D1_RECT_F r = rc(kList.left, y, kList.right, y + rowH);
        const Saved& s = g_hist[i];
        fill(r, PANEL, 11);
        hit(B_ROW + (int)i, rc(r.left, std::max(r.top, kList.top), r.right, std::min(r.bottom, kList.bottom)), 11);
        if ((int)i == g_histSel) outline(r, ACC, 11, 2.5f);
        text(s.mode, rc(r.left + 20, y + 12, r.right - 150, y + 52), 26, FG, SEMI);
        text(clock(s.moving), rc(r.right - 150, y + 12, r.right - 20, y + 52), 26, FG, SEMI, 2);
        text(when(s.start, false), rc(r.left + 20, y + 54, r.right - 250, y + 88), 20, MUTE);
        text(num(s.distanceM / 1000, 1) + L" km" + (s.kcal > 0 ? L" · " + num(s.kcal) + L" kcal" : L""),
             rc(r.right - 250, y + 54, r.right - 20, y + 88), 20, MUTE, REG, 2);
    }
    R->PopAxisAlignedClip();

    D2D1_RECT_F p = rc(560, kList.top, W - 27, kList.bottom);
    fill(p, PANEL, 11);
    if (g_histSel < 0) {
        text(L"No saved workouts yet", rc(p.left, p.top, p.right, p.top + 340), 30, FG, SEMI, 1, 2);
        text(L"Workouts with " + clock(Workout::kMinMainToSave) + L" or more of pedalling after the warm-up are saved here.", rc(p.left, p.top + 350, p.right, p.top + 390), 21, MUTE, REG, 1, 0);
        return;
    }
    const Saved& s = g_hist[g_histSel];
    text(s.mode, rc(p.left + 28, p.top + 18, p.right - 28, p.top + 66), 34, FG, SEMI);
    wstring line = when(s.start, true) + L" · " + clock(s.moving) + L" · " + num(s.distanceM / 1000, 2) + L" km · " + num(s.avgPower) + L" W avg";
    if (s.avgHr > 0) line += L" · " + num(s.avgHr) + L" bpm avg";
    if (s.kcal > 0) line += L" · " + num(s.kcal) + L" kcal";
    text(line, rc(p.left + 28, p.top + 70, p.right - 28, p.top + 102), 21, MUTE);
    D2D1_RECT_F c = rc(p.left + 28, p.top + 150, p.right - 28, p.bottom - 64);
    label(L"POWER · max " + num(s.maxPower) + L" W" + (s.maxHr > 0 ? L"   HEART RATE · max " + num(s.maxHr) + L" bpm" : L""),
          rc(c.left, c.top - 32, c.right, c.top - 6));
    const auto& sm = g_histSamples;
    if (sm.size() >= 2) {
        float top = 150, hrTop = 180, cw = c.right - c.left, chh = c.bottom - c.top;
        for (auto& v : sm) { top = std::max(top, v.power * 1.15f); hrTop = std::max(hrTop, v.hr * 1.1f); }
        auto px = [&](size_t i) { return c.left + i * cw / sm.size(); };
        for (size_t a = 0, i = 1; i <= sm.size(); i++)  // shade warm-up and cool-down
            if (i == sm.size() || sm[i].phase != sm[a].phase) {
                if (sm[a].phase != Phase::Main) fill(rc(px(a), c.top, px(i), c.bottom), LINE);
                a = i;
            }
        if (std::any_of(sm.begin(), sm.end(), [](const Sample& v) { return v.hasEle; })) {  // routes: elevation behind, own scale
            float lo = 1e9f, hi = -1e9f;
            for (auto& v : sm) if (v.hasEle) { lo = std::min(lo, v.ele); hi = std::max(hi, v.ele); }
            float span = std::max(hi - lo, 20.f);
            std::vector<D2D1_POINT_2F> e;
            for (size_t i = 0; i < sm.size(); i += std::max<size_t>(1, sm.size() / 400))
                if (sm[i].hasEle) e.push_back({ px(i), c.bottom - (sm[i].ele - lo) / span * chh * 0.8f });
            polyline(e, MUTE, 2);
        }
        // One averaged point every 2 px. Heart rate is scaled from 40 bpm, and breaks where the monitor had no data.
        std::vector<D2D1_POINT_2F> pts, hr;
        size_t buckets = (size_t)(cw / 2);
        for (size_t b = 0; b < buckets; b++) {
            size_t i0 = b * sm.size() / buckets, i1 = std::max(i0 + 1, (b + 1) * sm.size() / buckets);
            double sum = 0, hsum = 0;
            int hn = 0;
            for (size_t i = i0; i < i1; i++) { sum += sm[i].power; if (sm[i].hr) { hsum += sm[i].hr; hn++; } }
            float bx = c.left + (b + 0.5f) * cw / buckets;
            pts.push_back({ bx, c.bottom - (float)(sum / (i1 - i0)) / top * chh });
            if (hn) hr.push_back({ bx, c.bottom - ((float)(hsum / hn) - 40) / (hrTop - 40) * chh });
            if (!hn || b + 1 == buckets) { polyline(hr, BAD, 3); hr.clear(); }
        }
        polyline(pts, ACC, 3);
    }
    float lx = c.left;
    auto legend = [&](UINT32 col, const wchar_t* s) {
        fill(rc(lx, c.bottom + 26, lx + 18, c.bottom + 44), col, 3);
        text(s, rc(lx + 28, c.bottom + 20, lx + 400, c.bottom + 50), 19, MUTE);
        lx += 28 + textWidth(s, 19, REG) + 28;
    };
    legend(ACC, L"Power");
    if (s.maxHr > 0) legend(BAD, L"Heart rate");
    if (std::any_of(sm.begin(), sm.end(), [](const Sample& v) { return v.hasEle; })) legend(MUTE, L"Elevation");
    legend(LINE, L"Warm-up / cool-down");
}

// Preset picker: programs on the left, the chosen one's details, length and Start on the right.
static void drawPresets() {
    topBar(L"Presets", -1, barButton(B_BACK, L"Back"));
    float x = 27 + textWidth(L"Presets", 36, SEMI) + 20;
    text(curName(), rc(x, 0, x + 300, BAR), 28, MUTE);
    int age = cur() ? cur()->age : 0, lo = 0, hi = 0;
    for (int i = 0; i < 5; i++) {
        Program p = (Program)i;
        wstring why = progBlocked(p), sub = why;
        if (sub.empty()) {
            const wchar_t* subs[3] = { L"Repeating 10-minute climbs", L"2 min easy · 1 min hard", L"Up to 20 and back" };
            if (isHrProgram(p)) hrTarget(p, age, 0, &lo, &hi);
            sub = isHrProgram(p) ? (p == Program::FatBurn ? L"Zone 2 · " : L"Zone 3 · ") + hrRange(lo, hi) : subs[i];
        }
        D2D1_RECT_F r = rc(27, kList.top + i * 122.f, 540, kList.top + i * 122.f + 112);
        float a = g_alpha;
        if (!why.empty()) g_alpha = 0.45f;
        fill(r, PANEL, 11);
        hit(B_PROG + i, r, 11);
        if (p == g_prog) outline(r, ACC, 11, 2.5f);
        text(kProgName[i], rc(r.left + 22, r.top + 14, r.right - 150, r.top + 56), 28, FG, SEMI);
        badge(isHrProgram(p) ? L"Heart rate" : L"Resistance", r.right - 22 - textWidth(isHrProgram(p) ? L"Heart rate" : L"Resistance", 19, SEMI) - 28,
              r.top + 18, LINE, MUTE);
        text(sub, rc(r.left + 22, r.top + 60, r.right - 22, r.top + 96), 21, MUTE);
        g_alpha = a;
    }

    D2D1_RECT_F pn = rc(560, kList.top, W - 27, kList.bottom);
    fill(pn, PANEL, 11);
    bool hrp = isHrProgram(g_prog);
    if (hrp) hrTarget(g_prog, age, 0, &lo, &hi);
    const wchar_t* line1[5] = { L"Climbs from level 6 to 16 and back, one step per minute.", L"2 minutes easy at level 6, then 1 minute hard at 18, repeated.",
                                L"Equal steps from level 6 up to 20 by 2, then back down.", L"Raises or lowers resistance every 30 s to hold your heart rate",
                                L"Raises or lowers resistance every 30 s to hold your heart rate" };
    text(kProgName[(int)g_prog], rc(pn.left + 28, pn.top + 18, pn.right - 28, pn.top + 66), 34, FG, SEMI);
    text(line1[(int)g_prog], rc(pn.left + 28, pn.top + 72, pn.right - 28, pn.top + 102), 21, MUTE);
    text(hrp ? (age ? L"in " + hrRange(lo, hi) + L". − / + during the ride move the target by 5 bpm." : wstring(L"in the target zone for your age."))
             : wstring(L"Use − / + during the ride to shift every level."),
         rc(pn.left + 28, pn.top + 102, pn.right - 28, pn.top + 132), 21, MUTE);

    D2D1_RECT_F c = rc(pn.left + 28, pn.top + 170, pn.right - 28, pn.top + 440);
    float cw = c.right - c.left, ch = c.bottom - c.top;
    if (!hrp) {  // the levels over the chosen length
        int n = programSteps(g_prog, g_len);
        for (int i = 0; i < n; i++) {
            float bh = stepLevel(g_prog, i) / 32.f * ch;
            fill(rc(c.left + i * cw / n + 1.5f, c.bottom - bh, c.left + (i + 1) * cw / n - 1.5f, c.bottom), ACC, 2);
        }
    } else if (age) {  // the target band on a 70-190 bpm scale
        auto y = [&](float bpm) { return c.bottom - (bpm - 70) / 120 * ch; };
        float a = g_alpha;
        g_alpha = 0.3f;
        fill(rc(c.left, y((float)hi), c.right, y((float)lo)), kZone[g_prog == Program::FatBurn ? 2 : 3], 6);
        g_alpha = a;
        text(L"Target " + hrRange(lo, hi), rc(c.left, y((float)hi), c.right, y((float)lo)), 24, FG, SEMI, 1, 1);
    }
    fill(rc(c.left, c.bottom, c.right, c.bottom + 1.5f), LINE);

    label(L"LENGTH", rc(pn.left + 28, pn.bottom - 132, pn.right, pn.bottom - 106));
    for (int i = 0; i < 3; i++) {
        D2D1_RECT_F r = rc(pn.left + 28 + i * 152.f, pn.bottom - 100, pn.left + 28 + i * 152.f + 140, pn.bottom - 28);
        button(B_LEN + i, r, num(kLengths[i]) + L" min", ST_NORMAL, true, 24);
        if (kLengths[i] == g_len) outline(r, ACC, 11, 2.5f);
    }
    BikeData b = bikeRead();
    wstring why = progBlocked(g_prog);
    if (why.empty() && !b.connected) why = L"Connecting to the bike…";
    D2D1_RECT_F go = rc(pn.right - 28 - 240, pn.bottom - 100, pn.right - 28, pn.bottom - 28);
    button(B_START, go, L"Start", ST_ACCENT, why.empty(), 30);
    if (!why.empty()) text(why, rc(go.left - 400, go.top - 40, go.right, go.top - 8), 20, FG, REG, 2);
}

// Route picker: GPX files from the Routes folder on the left (drag to scroll), the chosen one on the right.
static void drawRoutes() {
    topBar(L"Routes", -1, barButton(B_BACK, L"Back"));
    float x = 27 + textWidth(L"Routes", 36, SEMI) + 20;
    text(curName(), rc(x, 0, x + 300, BAR), 28, MUTE);
    D2D1_RECT_F pn = rc(560, kList.top, W - 27, kList.bottom);
    if (g_routes.empty()) {
        fill(rc(kList.left, kList.top, pn.right, kList.bottom), PANEL, 11);
        text(L"No routes yet", rc(0, kList.top, W, kList.top + 280), 34, FG, SEMI, 1, 2);
        text(L"Copy GPX files with elevation into this folder, then open Routes again:", rc(0, kList.top + 300, W, kList.top + 336), 22, MUTE, REG, 1, 1);
        text(g_routesDir, rc(60, kList.top + 344, W - 60, kList.top + 384), 22, FG, MED, 1, 1);
        return;
    }
    const float rowH = 100, rowGap = 10;
    g_scrollMax = std::max(0.f, g_routes.size() * (rowH + rowGap) - rowGap - (kList.bottom - kList.top));
    g_scroll = std::clamp(g_scroll, 0.f, g_scrollMax);
    R->PushAxisAlignedClip(kList, D2D1_ANTIALIAS_MODE_ALIASED);
    for (size_t i = 0; i < g_routes.size(); i++) {
        float y = kList.top + i * (rowH + rowGap) - g_scroll;
        if (y > kList.bottom || y + rowH < kList.top) continue;
        const Route& r = g_routes[i];
        D2D1_RECT_F row = rc(kList.left, y, kList.right, y + rowH);
        float a = g_alpha;
        if (!r.hasEle) g_alpha = 0.45f;
        fill(row, PANEL, 11);
        hit(B_RROW + (int)i, rc(row.left, std::max(row.top, kList.top), row.right, std::min(row.bottom, kList.bottom)), 11);
        if ((int)i == g_routeSel) outline(row, ACC, 11, 2.5f);
        text(r.name, rc(row.left + 20, y + 12, row.right - 170, y + 52), 26, FG, SEMI);
        text(r.hasEle ? km(r.length()) + L" · +" + num(r.gain) + L" m" : L"No elevation data", rc(row.left + 20, y + 54, row.right - 170, y + 88), 20, MUTE);
        if (r.hasEle) elevation(r, rc(row.right - 160, y + 20, row.right - 20, y + rowH - 20), r.length());
        g_alpha = a;
    }
    R->PopAxisAlignedClip();

    const Route& r = g_routes[g_routeSel];
    fill(pn, PANEL, 11);
    text(r.name, rc(pn.left + 28, pn.top + 18, pn.right - 28, pn.top + 66), 34, FG, SEMI);
    text(km(r.length()) + (r.hasEle ? L" · +" + num(r.gain) + L" m climb" : wstring()) + L" · " +
         std::filesystem::path(r.file).filename().wstring(), rc(pn.left + 28, pn.top + 72, pn.right - 28, pn.top + 102), 21, MUTE);
    text(L"Resistance follows the slope ahead. Use − / + during the ride to shift it.", rc(pn.left + 28, pn.top + 102, pn.right - 28, pn.top + 132), 21, MUTE);
    D2D1_RECT_F c = rc(pn.left + 28, pn.top + 170, pn.right - 28, pn.bottom - 140);
    if (r.hasEle) elevation(r, c, r.length());
    else text(L"This file has no elevation data, so it can't set resistance.", c, 22, FG, REG, 1, 1);
    fill(rc(c.left, c.bottom, c.right, c.bottom + 1.5f), LINE);
    BikeData b = bikeRead();
    wstring why = !r.hasEle ? L"No elevation data" : !b.connected ? L"Connecting to the bike…" : L"";
    D2D1_RECT_F go = rc(pn.right - 28 - 240, pn.bottom - 100, pn.right - 28, pn.bottom - 28);
    button(B_RIDE_ROUTE, go, L"Start", ST_ACCENT, why.empty(), 30);
    if (!why.empty()) text(why, rc(go.left - 400, go.top - 40, go.right, go.top - 8), 20, FG, REG, 2);
}

// Sets the design-space-to-window scaling; non-16:9 screens get plain bars.
static void layout(float w, float h) {
    // shortcut: non-16:9 screens get plain bars at the sides or top; add a second layout if a 4:3 screen ever matters
    g_scale = std::min(w / W, h / H);
    g_ox = (w - W * g_scale) / 2;
    g_oy = (h - H * g_scale) / 2;
}
// Draws the current screen into R, scaled to a w x h target.
static void draw(float w, float h) {
    g_hits.clear();
    R->SetTransform(D2D1::Matrix3x2F::Identity());
    R->Clear(D2D1::ColorF(BG));
    layout(w, h);
    R->SetTransform(D2D1::Matrix3x2F::Scale(g_scale, g_scale) * D2D1::Matrix3x2F::Translation(g_ox, g_oy));
    switch (g_screen) {
    case HOME: drawHome(); break;
    case RIDE: drawRide(); break;
    case SUMMARY: drawSummary(); break;
    case FORM: drawForm(); break;
    case HISTORY: drawHistory(); break;
    case PRESETS: drawPresets(); break;
    case ROUTES: drawRoutes(); break;
    }
}

static void makeBrushes(ID2D1RenderTarget* rt) {
    R = rt;
    rt->CreateSolidColorBrush(D2D1::ColorF(FG), g_br.ReleaseAndGetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(FG), g_br2.ReleaseAndGetAddressOf());
}

// ---- profile form control
// Windows 8.1 doesn't raise the touch keyboard for desktop apps by itself, so start it when a box gets focus.
static void showTouchKeyboard() {
    wchar_t dir[MAX_PATH];
    if (!GetEnvironmentVariableW(L"CommonProgramW6432", dir, MAX_PATH)) GetEnvironmentVariableW(L"CommonProgramFiles", dir, MAX_PATH);
    ShellExecuteW(nullptr, L"open", (wstring(dir) + L"\\microsoft shared\\ink\\TabTip.exe").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
static void hideTouchKeyboard() {
    if (HWND k = FindWindowW(L"IPTip_Main_Window", nullptr)) PostMessageW(k, WM_SYSCOMMAND, SC_CLOSE, 0);
}
static COLORREF cref(UINT32 c) { return RGB(c >> 16, (c >> 8) & 255, c & 255); }
static void placeEdits() {
    if (!g_edits[0]) return;
    HFONT f = CreateFontW(-(int)(26 * g_scale + 0.5f), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    for (int i = 0; i < 4; i++) {
        D2D1_RECT_F b = inset(fieldBox(i), 14);
        MoveWindow(g_edits[i], (int)(g_ox + b.left * g_scale), (int)(g_oy + b.top * g_scale), (int)((b.right - b.left) * g_scale),
                   (int)((b.bottom - b.top) * g_scale), TRUE);
        SendMessageW(g_edits[i], WM_SETFONT, (WPARAM)f, TRUE);
    }
    if (g_editFont) DeleteObject(g_editFont);
    g_editFont = f;
}
static void showEdits(bool on) { for (HWND e : g_edits) ShowWindow(e, on ? SW_SHOW : SW_HIDE); }
static void openForm(int idx) {
    g_editing = idx;
    g_formErr.clear();
    g_formErrField = -1;
    g_confirm = false;
    g_screen = FORM;
    Profile p = idx >= 0 ? g_profiles[idx] : Profile();
    wstring vals[4] = { p.name, p.email, p.age ? std::to_wstring(p.age) : L"", p.weight ? std::to_wstring(p.weight) : L"" };
    const int limits[4] = { 24, 100, 2, 3 };
    for (int i = 0; i < 4; i++) {
        g_edits[i] = CreateWindowExW(0, L"EDIT", vals[i].c_str(), WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | (i >= 2 ? ES_NUMBER : 0),
                                     0, 0, 0, 0, g_hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
        SendMessageW(g_edits[i], EM_SETLIMITTEXT, limits[i], 0);
    }
    placeEdits();
    if (idx < 0 && g_edits[0]) SetFocus(g_edits[0]);
}
static void closeForm() {
    for (HWND& e : g_edits) { DestroyWindow(e); e = nullptr; }
    hideTouchKeyboard();
    SetFocus(g_hwnd);
    g_screen = HOME;
}
static wstring editText(int i) {
    wchar_t b[128] = {};
    GetWindowTextW(g_edits[i], b, 128);
    wstring s = b;
    s.erase(0, s.find_first_not_of(L' '));
    s.erase(s.find_last_not_of(L' ') + 1);
    return s;
}
static void saveForm() {
    Profile p;
    p.name = editText(0);
    p.email = editText(1);
    p.age = _wtoi(editText(2).c_str());
    p.weight = _wtoi(editText(3).c_str());
    wstring old = g_editing >= 0 ? g_profiles[g_editing].name : L"";
    g_formErr = checkProfile(p, old, g_profiles, &g_formErrField);
    if (g_formErr.empty() && !saveProfile(p, old)) {
        g_formErr = L"Couldn't save. Try another name, and check the Data folder isn't open elsewhere.";
        g_formErrField = 0;
    }
    if (!g_formErr.empty()) return;
    closeForm();
    reloadProfiles(p.name);
}
static void confirmDelete(bool yes) {
    g_confirm = false;
    if (!yes) { showEdits(true); return; }
    wstring name = g_profiles[g_editing].name, keep = curName();
    if (!deleteProfile(name)) {
        showEdits(true);
        g_formErr = L"Couldn't delete. Check the Data folder isn't open elsewhere.";
        g_formErrField = 0;
        reloadProfiles(keep);  // part of it may be gone
        return;
    }
    closeForm();
    reloadProfiles(keep);
}

// ---- history control
static void selectRow(int i) {
    g_histSel = i;
    g_histSamples = i >= 0 ? loadSamples(g_hist[i].file) : std::vector<Sample>();
}
static void openHistory() {
    g_hist = listWorkouts(curName());
    g_scroll = 0;
    selectRow(g_hist.empty() ? -1 : 0);
    g_screen = HISTORY;
}

// ---- workout control
static void keepAwake(bool on) { SetThreadExecutionState(ES_CONTINUOUS | (on ? ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED : 0)); }

static void startWorkout(bool preset, bool route = false) {
    g_wk = Workout();
    if (cur()) { g_wk.age = cur()->age; g_wk.weightKg = cur()->weight; }
    g_preset = preset;
    g_route = route;
    if (route) g_rt = g_routes[g_routeSel];
    g_wk.mainLength = preset ? g_len * 60 : 0;
    g_wk.routeLength = route ? g_rt.length() : 0;
    g_routeAt = 0;
    g_offset = 0;
    g_steer = HrSteer();
    g_sentLevel = 0;
    GetLocalTime(&g_start);
    bikeSetResistance(1);
    g_screen = RIDE;
    keepAwake(true);
}
// Sends the preset's level when it changes, and again every 3 s while the bike reports a different one (it
// reconnected, or someone pressed the bike's own buttons): during a preset the program is in charge.
static void steerBike(int want, const BikeData& b) {
    ULONGLONG now = GetTickCount64();
    if (want != g_sentLevel || (b.connected && b.resistance && b.resistance != want && now > g_sentAt + 3000)) {
        bikeSetResistance(want);
        g_sentLevel = want;
        g_sentAt = now;
    }
}
static void finishWorkout() {
    g_saved = false;
    if (g_wk.endedInWarmup) g_saveNote = L"Not saved · ended during warm-up";
    else if (!cur()) g_saveNote = L"Not saved · Guest workouts aren't saved";
    else if (!g_wk.worthSaving()) g_saveNote = L"Not saved · main part under " + clock(Workout::kMinMainToSave);
    else if (!saveWorkout(cur()->name, g_start, g_route ? L"Route" : g_preset ? L"Preset" : L"Free ride",
                          g_route ? g_rt.name.c_str() : g_preset ? kProgName[(int)g_prog] : L"", g_wk))
        g_saveNote = L"Not saved · couldn't write to the Data folder";
    else { g_saved = true; g_saveNote = L"Saved"; reloadProfiles(cur()->name); }
    g_screen = SUMMARY;
    keepAwake(false);
}
static void afterPhaseChange(Phase before) {
    if (g_wk.phase == Phase::Cooldown && before != Phase::Cooldown) bikeSetResistance(1);
    if (g_wk.phase == Phase::Done && before != Phase::Done) finishWorkout();
}
static void openRoutes() {
    CreateDirectoryW(g_routesDir.c_str(), nullptr);  // so there's a folder to copy GPX files into
    g_routes = loadRoutes(g_routesDir);
    g_routeSel = 0;
    for (int i = (int)g_routes.size() - 1; i >= 0; i--)
        if (g_routes[i].hasEle) g_routeSel = i;  // the first usable one
    g_scroll = 0;
    g_screen = ROUTES;
}
static void onButton(int id) {
    if (id >= B_RROW) { g_routeSel = id - B_RROW; return; }
    if (id >= B_ROW) { selectRow(id - B_ROW); return; }
    if (id >= B_LEN) { g_len = kLengths[id - B_LEN]; return; }
    if (id >= B_PROG) { g_prog = (Program)(id - B_PROG); return; }
    if (id >= B_EDIT) { openForm(id - B_EDIT); return; }
    if (id >= B_PROFILE) { g_sel = id - B_PROFILE - 1; return; }
    Phase before = g_wk.phase;
    BikeData b = bikeRead();
    switch (id) {
    case B_EXIT: case B_EXIT_NO: g_confirmExit = id == B_EXIT; return;
    case B_EXIT_YES: PostQuitMessage(0); return;
    case B_UPD_YES: updateInstall(); return;
    case B_UPD_NO: g_updateIgnored = true; return;
    case B_FREE: startWorkout(false); return;
    case B_PRESETS: g_screen = PRESETS; return;
    case B_START: startWorkout(true); return;
    case B_ROUTES: openRoutes(); return;
    case B_RIDE_ROUTE: startWorkout(false, true); return;
    case B_NEW: openForm(-1); return;
    case B_HISTORY: case B_VIEW: openHistory(); return;
    case B_BACK: case B_DONE: g_screen = HOME; return;
    case B_SAVE: saveForm(); return;
    case B_CANCEL: closeForm(); return;
    case B_DELETE: g_confirm = true; showEdits(false); hideTouchKeyboard(); return;
    case B_DEL_YES: case B_DEL_NO: confirmDelete(id == B_DEL_YES); return;
    case B_SKIP: g_wk.skip(); break;
    case B_PAUSE: g_wk.togglePause(); break;
    case B_END: g_wk.end(); break;
    case B_MINUS: case B_PLUS: {
        int dir = id == B_PLUS ? 1 : -1;
        if (!g_preset && !g_route) bikeSetResistance(b.resistance + dir);
        else if (isHrProgram(g_prog)) g_offset = std::clamp(g_offset + 5 * dir, -20, 20);
        else g_offset = std::clamp(g_offset + dir, -10, 10);
        break;
    }
    }
    afterPhaseChange(before);
}
static void tick(double dt) {
    if (g_screen != RIDE) return;
    BikeData b = bikeRead();
    int hr = heartRate();
    Phase before = g_wk.phase;
    size_t n = g_wk.samples.size();
    g_wk.tick(dt, b.cadence, bikePower(b.cadence, b.resistance), b.resistance, hr);
    if (g_route && g_wk.phase == Phase::Main) {
        double pos = std::min(g_wk.mainDistM, g_rt.length()), grade = g_rt.gradeAt(pos);
        for (size_t i = n; i < g_wk.samples.size(); i++) {  // the second just recorded
            Sample& s = g_wk.samples[i];
            s.hasEle = true;
            s.ele = (float)g_rt.eleAt(pos);
            s.grade = (float)grade;
        }
        // The road's level changes at most every 5 s so bumpy elevation data doesn't make it jump; the offset applies at once.
        ULONGLONG now = GetTickCount64();
        if (!g_wk.paused() && b.cadence > 0 && now >= g_routeAt + 5000) {
            int lvl = routeLevel(grade, b.cadence, g_wk.weightKg);
            if (lvl != g_routeBase || !g_routeAt) { g_routeBase = lvl; g_routeAt = now; }
        }
        if (g_routeAt) steerBike(std::clamp(g_routeBase + g_offset, 1, 32), b);
    }
    if (g_preset && g_wk.phase == Phase::Main) {
        if (isHrProgram(g_prog) && !g_wk.paused()) {
            int lo, hi;
            hrTarget(g_prog, g_wk.age, g_offset, &lo, &hi);
            g_steer.tick(dt, hr, lo, hi, b.cadence);
        }
        steerBike(programWant(), b);
    }
    afterPhaseChange(before);
}

// ---- window
static void paint(HWND hwnd) {
    RECT c;
    GetClientRect(hwnd, &c);
    if (!g_hwndRt) {
        g_d2d->CreateHwndRenderTarget(
            D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(), 96, 96),  // 96 dpi: 1 unit = 1 pixel
            D2D1::HwndRenderTargetProperties(hwnd, D2D1::SizeU(c.right, c.bottom)), &g_hwndRt);
        makeBrushes(g_hwndRt.Get());
    }
    R = g_hwndRt.Get();
    R->BeginDraw();
    draw((float)c.right, (float)c.bottom);
    if (R->EndDraw() == D2DERR_RECREATE_TARGET) g_hwndRt.Reset();
}

static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    static ULONGLONG last = GetTickCount64();
    switch (msg) {
    case WM_PAINT: paint(hwnd); ValidateRect(hwnd, nullptr); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SIZE:
        if (g_hwndRt) g_hwndRt->Resize(D2D1::SizeU(LOWORD(lp), HIWORD(lp)));
        layout(LOWORD(lp), HIWORD(lp));
        placeEdits();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_TIMER: {
        ULONGLONG now = GetTickCount64();
        tick((now - last) / 1000.0);
        last = now;
        bikeConnect(bikeNeeded());
        if (updateState() == Update::Installing) PostQuitMessage(0);  // install.cmd /update is waiting for us to go
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_POINTERDOWN:
    case WM_POINTERUPDATE:
    case WM_POINTERUP: {
        if (!IS_POINTER_PRIMARY_WPARAM(wp)) return 0;
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(hwnd, &p);
        float x = (p.x - g_ox) / g_scale, y = (p.y - g_oy) / g_scale;
        if (msg == WM_POINTERUPDATE) {  // drag to scroll the history list; a drag is never a tap
            if (!g_dragging) return 0;
            if (std::fabs(y - g_dragY) > 12) g_pressed = B_NONE;
            if (g_pressed == B_NONE) g_scroll = std::clamp(g_dragScroll - (y - g_dragY), 0.f, g_scrollMax);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        int id = B_NONE;
        for (auto& h : g_hits)
            if (x >= h.r.left && x <= h.r.right && y >= h.r.top && y <= h.r.bottom) id = h.id;
        if (msg == WM_POINTERDOWN) {
            g_pressed = id;
            g_dragging = (g_screen == HISTORY || g_screen == ROUTES) && x >= kList.left && x <= kList.right && y >= kList.top && y <= kList.bottom;
            g_dragY = y;
            g_dragScroll = g_scroll;
        } else {
            if (id != B_NONE && id == g_pressed) onButton(id);
            g_pressed = B_NONE;
            g_dragging = false;
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_COMMAND: if (HIWORD(wp) == EN_SETFOCUS) showTouchKeyboard(); return 0;
    case WM_CTLCOLOREDIT: SetTextColor((HDC)wp, cref(FG)); SetBkColor((HDC)wp, cref(PANEL)); return (LRESULT)g_panelBrush;
    case 0x02CC: return 0x00010001;  // WM_TABLET_QUERYSYSTEMGESTURESTATUS: no press-and-hold right-click or flicks
    case WM_KEYDOWN: if (g_sim && wp == VK_SPACE) bikeSimTogglePedal(); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---- --shot: draw a screen state to a PNG, for checking layouts without the tablet
static int shot(wstring name, const wchar_t* file, UINT w, UINT h) {
    g_sim = true;
    if (name != L"home-nobike") { bikeStart(true); Sleep(300); }
    auto ride = [](double secs, bool varyResistance) {
        for (double t = 0; t < secs; t += 0.25) {
            double cad = 82 + 8 * std::sin(t / 37), res = varyResistance ? 10 + 6 * std::sin(t / 95) : 1;
            int hr = (int)(105 + std::min(t, 300.0) / 300 * 25 + res * 1.5);  // climbs with time and effort
            g_wk.tick(0.25, cad, bikePower(cad, (int)res), (int)res, hr);
        }
    };
    bool alex = name.size() > 5 && name.compare(name.size() - 5, 5, L"-alex") == 0;  // e.g. main-alex: ride as Alex
    if (alex) name.resize(name.size() - 5);
    bool profiles = alex || name == L"home-profiles" || name.compare(0, 4, L"form") == 0 || name == L"summary-saved" || name == L"history";
    if (profiles) {
        if (loadProfiles().empty()) {
            Profile a;
            a.name = L"Alex"; a.age = 38; a.weight = 75; a.email = L"alex@example.com";
            saveProfile(a, L"");
            Profile s;
            s.name = L"Sam";
            saveProfile(s, L"");
            for (WORD d = 0; d < 6; d++) {
                g_wk = Workout();
                g_wk.age = 38;
                g_wk.weightKg = 75;
                ride(60, false);
                ride(600 + d * 240, true);
                g_wk.end();
                ride(60, false);
                SYSTEMTIME t = { 2026, 11, 0, (WORD)(17 + d * 2), (WORD)(7 + d % 2 * 11), (WORD)(10 + d * 7), 0, 0 };
                auto routes = loadRoutes(g_routesDir);
                if (d == 5 && !routes.empty() && routes[0].hasEle) {  // the newest one rides the first route, for its elevation line
                    const Route& r = routes[0];
                    g_wk.routeLength = r.length();
                    for (auto& x : g_wk.samples)
                        if (x.phase == Phase::Main) { x.hasEle = true; x.ele = (float)r.eleAt(std::fmod(x.distanceM - 450, r.length())); }
                    saveWorkout(L"Alex", t, L"Route", r.name.c_str(), g_wk);
                } else {
                    saveWorkout(L"Alex", t, L"Free ride", L"", g_wk);
                }
            }
        }
        reloadProfiles(L"Alex");
    }
    if (name.compare(0, 4, L"form") == 0) {
        openForm(g_sel);
        g_confirm = name == L"form-confirm";
    } else if (name == L"history") {
        openHistory();
    } else if (name == L"home-exit") {
        g_confirmExit = true;
    } else if (name == L"presets" || name == L"presets-hr") {
        if (name == L"presets-hr") g_prog = Program::FatBurn;
        g_screen = PRESETS;
    } else if (name == L"routes") {
        openRoutes();
    } else if (name != L"home" && name != L"home-nobike" && name != L"home-profiles") {
        bool preset = name.find(L"preset") != wstring::npos;  // preset-hills, preset-fatburn, summary-preset
        bool route = name.find(L"route") != wstring::npos;    // route, summary-route: the first file in Routes
        if (name.find(L"fatburn") != wstring::npos) g_prog = Program::FatBurn;
        if (route) openRoutes();
        if (route && g_routes.empty()) return 1;
        startWorkout(preset, route);
        if (name == L"warmup") ride(22, false);
        else {
            ride(60, false);
            ride(route ? 400 : 761, true);
            bikeSetResistance(14);
            if (preset) {
                g_offset = isHrProgram(g_prog) ? 0 : 2;
                g_steer.level = 17;
                g_steer.prompt = HrSteer::PEDAL_FASTER;
            }
            if (name == L"paused") { bikeSimTogglePedal(); g_wk.tick(4, 0, 0); }
            if (name == L"cooldown") { g_wk.end(); ride(15, false); bikeSetResistance(1); }
            if (name.compare(0, 7, L"summary") == 0) {
                g_wk.end();
                ride(60, false);
                g_screen = SUMMARY;
                g_saved = name == L"summary-saved";
                g_saveNote = g_saved ? L"Saved" : L"Not saved · Guest workouts aren't saved";
            }
        }
        Sleep(300);
    }
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmap> bmp;
    ComPtr<ID2D1RenderTarget> rt;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return 1;
    wic->CreateBitmap(w, h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bmp);
    g_d2d->CreateWicBitmapRenderTarget(bmp.Get(), D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96), &rt);
    makeBrushes(rt.Get());
    rt->BeginDraw();
    draw((float)w, (float)h);
    if (FAILED(rt->EndDraw())) return 1;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> enc;
    ComPtr<IWICBitmapFrameEncode> frame;
    wic->CreateStream(&stream);
    if (FAILED(stream->InitializeFromFilename(file, GENERIC_WRITE))) return 1;
    wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc);
    enc->Initialize(stream.Get(), WICBitmapEncoderNoCache);
    enc->CreateNewFrame(&frame, nullptr);
    frame->Initialize(nullptr);
    frame->WriteSource(bmp.Get(), nullptr);
    frame->Commit();
    return FAILED(enc->Commit()) ? 1 : 0;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    SetProcessDPIAware();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, g_d2d.GetAddressOf());
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)g_dw.GetAddressOf());
    g_d2d->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND), nullptr, 0, &g_round);
    g_panelBrush = CreateSolidBrush(cref(PANEL));

    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    wstring exeDir = wstring(exe).substr(0, wstring(exe).find_last_of(L'\\')), dataDir = exeDir + L"\\Data";
    g_routesDir = exeDir + L"\\Routes";
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool windowed = false;
    int shotArg = 0;
    for (int i = 1; i < argc; i++) {
        wstring a = argv[i];
        if (a == L"--sim") g_sim = true;
        else if (a == L"--window") windowed = true;
        else if (a == L"--data" && i + 1 < argc) dataDir = argv[++i];
        else if (a == L"--shot" && i + 2 < argc) shotArg = i;
    }
    storeInit(dataDir);
    reloadProfiles(L"");  // always starts on Guest
    if (shotArg) {
        int i = shotArg;
        return shot(argv[i + 1], argv[i + 2], i + 4 < argc ? _wtoi(argv[i + 3]) : 1366, i + 4 < argc ? _wtoi(argv[i + 4]) : 768);
    }
    // One copy only: a second one would fight the first over the bike's Bluetooth connection. Bring the first forward.
    CreateMutexW(nullptr, TRUE, L"EchelonConsole.single");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND other = FindWindowW(L"EchelonConsole", nullptr)) {
            ShowWindow(other, SW_RESTORE);
            SetForegroundWindow(other);
        }
        return 0;
    }
    bikeStart(g_sim);
    updateCheck(exeDir);

    WNDCLASSW wc = {};
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.lpszClassName = L"EchelonConsole";
    RegisterClassW(&wc);
    RECT r = { 0, 0, 1366, 768 };
    DWORD style = WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_CLIPCHILDREN;  // children: the profile form's text boxes
    if (windowed) AdjustWindowRect(&r, style, FALSE);
    else { style = WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN; r = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) }; }
    g_hwnd = CreateWindowExW(0, wc.lpszClassName, L"Echelon Console", style, windowed ? CW_USEDEFAULT : 0, windowed ? CW_USEDEFAULT : 0,
                             r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
    EnableMouseInPointer(TRUE);  // mouse and touch both arrive as WM_POINTER messages
    SetTimer(g_hwnd, 1, 250, nullptr);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0)) { TranslateMessage(&m); DispatchMessageW(&m); }
    return 0;
}
