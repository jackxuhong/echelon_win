// EX-5 Console: full-screen Direct2D workout console for the Echelon EX-5 on Windows 8.1.
// Everything is drawn in a fixed 1366x768 design space and scaled to the window, so it stays vector-sharp.
//   --sim             fake a pedalling bike (space bar toggles pedalling)
//   --window          run in a 1366x768 window instead of full screen
//   --shot NAME FILE [W H]  draw one screen to a PNG and exit (home, home-nobike, warmup, main, paused, cooldown, summary)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <map>
#include <string>
#include <vector>
#include "bike.h"
#include "workout.h"
#pragma comment(lib, "user32.lib")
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
static const float W = 1366, H = 768;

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
enum Screen { HOME, RIDE, SUMMARY };
enum Btn { B_NONE, B_EXIT, B_FREE, B_SKIP, B_PAUSE, B_END, B_MINUS, B_PLUS, B_DONE };
struct Hit { D2D1_RECT_F r; int id; };
static std::vector<Hit> g_hits;
static int g_pressed = B_NONE;
static Screen g_screen = HOME;
static Workout g_wk;
static SYSTEMTIME g_start;
static bool g_sim;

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
    }
    return f.Get();
}
// align: 0 left, 1 centre, 2 right; valign: 0 top, 1 centre, 2 bottom
static void text(const wstring& s, D2D1_RECT_F r, float size, UINT32 c, DWRITE_FONT_WEIGHT w = DWRITE_FONT_WEIGHT_NORMAL, int align = 0, int valign = 1) {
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
    g_dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), fmt(size, DWRITE_FONT_WEIGHT_SEMI_BOLD, align, 2), r.right - r.left, r.bottom - r.top, &l);
    if (!unit.empty()) {
        DWRITE_TEXT_RANGE u = { (UINT32)v.size(), (UINT32)(s.size() - v.size()) };
        l->SetFontSize(size * 0.3f, u);
        l->SetFontWeight(DWRITE_FONT_WEIGHT_MEDIUM, u);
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

enum { ST_NORMAL, ST_ACCENT, ST_GHOST };
static void button(int id, D2D1_RECT_F r, const wstring& label, int style, bool enabled = true, float size = 26) {
    if (enabled) g_hits.push_back({ r, id });
    float a = g_alpha;
    if (!enabled) g_alpha = a * 0.35f;
    if (style == ST_GHOST) outline(r, LINE, 11, 2);
    else fill(r, style == ST_ACCENT ? ACC : LINE, 11);
    if (enabled && g_pressed == id) { g_br->SetColor(D2D1::ColorF(0xFFFFFF, 0.12f)); R->FillRoundedRectangle(D2D1::RoundedRect(r, 11, 11), g_br.Get()); }
    text(label, r, size, style == ST_ACCENT ? ACC_INK : FG, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1, 1);
    g_alpha = a;
}
static void label(const wstring& s, D2D1_RECT_F r, UINT32 c = MUTE) { text(s, r, 18, c, DWRITE_FONT_WEIGHT_MEDIUM, 0, 0); }
static void tile(D2D1_RECT_F r, const wstring& name, const wstring& v, const wstring& unit, float size = 87) {
    fill(r, PANEL, 11);
    label(name, rc(r.left + 19, r.top + 14, r.right - 19, r.top + 40));
    value(v, unit, rc(r.left + 19, r.top + 40, r.right - 19, r.bottom - 10), size);
}

// Top bar: title, optional phase pills, then right-aligned [extra] [bike chip] [clock] [Exit].
static void topBar(const wstring& title, int phase, bool exitButton) {
    fill(rc(0, 59, W, 60), LINE);
    text(title, rc(27, 0, 700, 60), 26, FG, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    if (phase >= 0) {
        const wchar_t* names[] = { L"Warm-up", L"Main", L"Cool-down" };
        float x = 27 + textWidth(title, 26, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 24;
        for (int i = 0; i < 3; i++) {
            float w = textWidth(names[i], 19, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 24;
            fill(rc(x, 15, x + w, 45), i == phase ? ACC : PANEL, 5);
            text(names[i], rc(x, 15, x + w, 45), 19, i == phase ? ACC_INK : MUTE, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1, 1);
            x += w + 6;
        }
    }
    float x = W - 27;
    if (exitButton) { button(B_EXIT, rc(x - 100, 10, x, 50), L"Exit", ST_GHOST, true, 21); x -= 120; }
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t hm[8];
    swprintf(hm, 8, L"%02d:%02d", t.wHour, t.wMinute);
    text(hm, rc(x - 80, 0, x, 60), 22, FG, DWRITE_FONT_WEIGHT_NORMAL, 2);
    x -= 100;
    BikeData b = bikeRead();
    wstring s = b.connected ? (g_sim ? L"Bike (simulated)" : L"Bike connected") : L"Connecting to bike…";
    float w = textWidth(s, 20, DWRITE_FONT_WEIGHT_NORMAL) + 56;
    D2D1_RECT_F chip = rc(x - w, 13, x, 47);
    fill(chip, PANEL, 17);
    outline(chip, LINE, 17, 1.5f);
    R->FillEllipse(D2D1::Ellipse(D2D1::Point2F(chip.left + 21, 30), 6, 6), br(b.connected ? OK : BAD));
    text(s, rc(chip.left + 36, 13, chip.right, 47), 20, FG);
}

// ---- screens
static void drawHome() {
    BikeData b = bikeRead();
    topBar(L"EX-5 Console", -1, true);
    label(L"WHO'S RIDING?", rc(41, 82, 600, 110));
    D2D1_RECT_F guest = rc(41, 112, 261, 196);
    fill(guest, PANEL, 14);
    outline(guest, ACC, 14, 2.5f);
    text(L"Guest", rc(guest.left + 24, guest.top, guest.right, guest.bottom), 34, FG, DWRITE_FONT_WEIGHT_SEMI_BOLD);

    struct Mode { const wchar_t* name; const wchar_t* sub; bool enabled; std::vector<D2D1_POINT_2F> icon; };
    std::vector<D2D1_POINT_2F> wave;
    for (int i = 0; i <= 30; i++) wave.push_back({ 5 + 3.0f * i, 36 - 18 * sinf(3.14159f * i / 30 * 1.3f) + 4 * sinf(i * 0.9f) });
    Mode modes[] = {
        { L"Free ride", b.connected ? L"You set the resistance" : L"Waiting for the bike…", b.connected, { { 5, 40 }, { 95, 40 } } },
        { L"Presets", L"Coming in a later step", false,
          { { 5, 42 }, { 20, 42 }, { 20, 30 }, { 35, 30 }, { 35, 14 }, { 50, 14 }, { 50, 30 }, { 65, 30 }, { 65, 22 }, { 80, 22 }, { 80, 42 }, { 95, 42 } } },
        { L"Routes", L"Needs a profile with weight", false, wave },
    };
    float gap = 19, w = (W - 82 - 2 * gap) / 3;
    for (int i = 0; i < 3; i++) {
        D2D1_RECT_F r = rc(41 + i * (w + gap), 228, 41 + i * (w + gap) + w, 727);
        float a = g_alpha;
        if (!modes[i].enabled) g_alpha = 0.4f;
        fill(r, PANEL, 16);
        if (modes[i].enabled) {
            g_hits.push_back({ r, B_FREE });
            if (g_pressed == B_FREE) { g_br->SetColor(D2D1::ColorF(0xFFFFFF, 0.08f)); R->FillRoundedRectangle(D2D1::RoundedRect(r, 16, 16), g_br.Get()); }
        }
        float iw = r.right - r.left - 54, ix = r.left + 27, iy = r.top + 40;  // icons are drawn in a 100x50 box
        std::vector<D2D1_POINT_2F> p;
        for (auto& q : modes[i].icon) p.push_back({ ix + q.x / 100 * iw, iy + q.y / 100 * iw });
        polyline(p, ACC, 8);
        text(modes[i].name, rc(r.left + 27, r.bottom - 124, r.right - 27, r.bottom - 66), 46, FG, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        text(modes[i].sub, rc(r.left + 27, r.bottom - 64, r.right - 27, r.bottom - 30), 20, modes[i].enabled ? MUTE : FG);
        g_alpha = a;
    }
}

static void drawRide() {
    BikeData b = bikeRead();
    bool warm = g_wk.phase == Phase::Warmup, cool = g_wk.phase == Phase::Cooldown;
    topBar(L"Free ride", (int)g_wk.phase, false);

    const float L = 27, T = 76, Rr = W - 27, B = H - 22, gap = 14, side = 246, strip = 191;
    float cw = (Rr - L - side - 3 * gap) / 3, rh = (B - T - strip - 2 * gap) / 2;
    auto cell = [&](int c, int r) { return rc(L + c * (cw + gap), T + r * (rh + gap), L + c * (cw + gap) + cw, T + r * (rh + gap) + rh); };
    tile(cell(0, 0), L"POWER", num(bikePower(b.cadence, b.resistance)), L"W");
    tile(cell(1, 0), L"CADENCE", num(b.cadence), L"rpm");
    tile(cell(2, 0), L"SPEED", num(bikeSpeedKmh(b.cadence), 1), L"km/h");
    tile(cell(0, 1), L"TIME", clock(g_wk.moving), L"");
    tile(cell(1, 1), L"DISTANCE", num(g_wk.distanceM / 1000, 2), L"km");
    tile(cell(2, 1), L"AVG POWER", num(g_wk.avgPower()), L"W");

    // resistance column
    D2D1_RECT_F res = rc(Rr - side, T, Rr, T + 2 * rh + gap);
    fill(res, PANEL, 11);
    label(L"RESISTANCE", rc(res.left + 19, res.top + 14, res.right, res.top + 40));
    text(b.resistance ? num(b.resistance) : L"--", rc(res.left, res.top + 60, res.right, res.top + 240), 110, FG, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1, 1);
    text(warm || cool ? L"Held at 1" : L"of 32", rc(res.left, res.top + 240, res.right, res.top + 280), 22, warm || cool ? ACC : MUTE, DWRITE_FONT_WEIGHT_MEDIUM, 1, 1);
    bool canAdjust = g_wk.phase == Phase::Main && b.connected;
    float bw = (side - 19 * 2 - 12) / 2;
    button(B_MINUS, rc(res.left + 19, res.bottom - 110, res.left + 19 + bw, res.bottom - 19), L"−", ST_NORMAL, canAdjust && b.resistance > 1, 60);
    button(B_PLUS, rc(res.right - 19 - bw, res.bottom - 110, res.right - 19, res.bottom - 19), L"+", ST_NORMAL, canAdjust && b.resistance < 32, 60);

    // bottom strip: warm-up / cool-down countdown, or the power chart
    D2D1_RECT_F st = rc(L, B - strip, L + 3 * cw + 2 * gap, B);
    const wchar_t* pauseMsg = g_wk.manualPause ? L"Paused · tap Resume to continue" : L"Paused · start pedalling to resume";
    if (warm || cool) {
        fill(st, PANEL, 11);
        outline(st, ACC, 11, 2.5f);
        text(clock(std::ceil(g_wk.phaseLeft)), rc(st.left + 32, st.top, st.left + 260, st.bottom), 87, ACC, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        text(warm ? L"Warming up" : L"Cooling down", rc(st.left + 270, st.top + 46, st.right - 300, st.top + 92), 33, FG, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        text(g_wk.paused() ? pauseMsg : warm ? L"Resistance stays at 1 for the first minute." : L"Resistance stays at 1. Tap Finish when you're done.",
             rc(st.left + 270, st.top + 96, st.right - 300, st.top + 140), 22, g_wk.paused() ? ACC : MUTE);
        button(B_SKIP, rc(st.right - 280, st.top + 58, st.right - 32, st.bottom - 58), warm ? L"Skip warm-up" : L"Finish", ST_ACCENT);
    } else {
        fill(st, PANEL, 11);
        label(L"POWER · LAST 10 MINUTES", rc(st.left + 19, st.top + 14, st.right, st.top + 40));
        D2D1_RECT_F plot = rc(st.left + 19, st.top + 48, st.right - 19, st.bottom - 16);
        size_t n = std::min<size_t>(g_wk.trace.size(), 600), first = g_wk.trace.size() - n;
        float top = 150;
        for (size_t i = first; i < g_wk.trace.size(); i++) top = std::max(top, g_wk.trace[i] * 1.15f);
        std::vector<D2D1_POINT_2F> p;
        for (size_t i = 0; i < n; i++)
            p.push_back({ plot.right - (n - 1 - i) * (plot.right - plot.left) / 599, plot.bottom - g_wk.trace[first + i] / top * (plot.bottom - plot.top) });
        polyline(p, ACC, 3);
        if (g_wk.paused()) {
            fill(rc(st.left + 1, st.top + 1, st.right - 1, st.bottom - 1), PANEL, 11);
            text(pauseMsg, st, 33, ACC, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1, 1);
        }
    }
    float ch = (strip - 12) / 2;
    button(B_PAUSE, rc(Rr - side, B - strip, Rr, B - strip + ch), g_wk.paused() ? L"Resume" : L"Pause", g_wk.paused() ? ST_ACCENT : ST_NORMAL);
    button(B_END, rc(Rr - side, B - ch, Rr, B), L"End", ST_GHOST);
}

static void drawSummary() {
    topBar(g_wk.endedInWarmup ? L"Workout ended" : L"Workout complete", -1, false);
    text(L"Free ride", rc(41, 76, 400, 140), 44, FG, DWRITE_FONT_WEIGHT_SEMI_BOLD, 0, 1);
    wchar_t date[64], tm[16];
    GetDateFormatW(LOCALE_USER_DEFAULT, 0, &g_start, L"ddd d MMM yyyy", date, 64);
    GetTimeFormatW(LOCALE_USER_DEFAULT, 0, &g_start, L"HH':'mm", tm, 16);
    float x = 41 + textWidth(L"Free ride", 44, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 24;
    wstring when = wstring(L"Guest · ") + date + L", " + tm;
    text(when, rc(x, 76, x + 500, 140), 23, MUTE);
    x += textWidth(when, 23, DWRITE_FONT_WEIGHT_NORMAL) + 24;
    const wchar_t* why = g_wk.endedInWarmup ? L"Not saved · ended during warm-up" : L"Not saved · Guest workouts aren't saved";
    float bw = textWidth(why, 19, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 28;
    fill(rc(x, 92, x + bw, 124), LINE, 5);
    text(why, rc(x, 92, x + bw, 124), 19, FG, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1, 1);

    const float gap = 14, top = 156, bot = 642, cw = (W - 82 - 2 * gap) / 3, rh = (bot - top - gap) / 2;
    auto cell = [&](int c, int r) { return rc(41 + c * (cw + gap), top + r * (rh + gap), 41 + c * (cw + gap) + cw, top + r * (rh + gap) + rh); };
    tile(cell(0, 0), L"DURATION", clock(g_wk.moving), L"", 72);
    tile(cell(1, 0), L"DISTANCE", num(g_wk.distanceM / 1000, 2), L"km", 72);
    tile(cell(2, 0), L"AVG SPEED", num(g_wk.avgSpeedKmh(), 1), L"km/h", 72);
    tile(cell(0, 1), L"AVG CADENCE", num(g_wk.avgCadence()), L"rpm", 72);
    tile(cell(1, 1), L"AVG POWER", num(g_wk.avgPower()), L"W", 72);
    tile(cell(2, 1), L"MAX POWER", num(g_wk.maxPower), L"W", 72);
    button(B_DONE, rc(W - 41 - 240, 664, W - 41, 740), L"Done", ST_ACCENT, true, 30);
}

// Draws the current screen into R, scaled to a w x h target.
static void draw(float w, float h) {
    g_hits.clear();
    R->SetTransform(D2D1::Matrix3x2F::Identity());
    R->Clear(D2D1::ColorF(BG));
    // shortcut: non-16:9 screens get plain bars at the sides or top; add a second layout if a 4:3 screen ever matters
    g_scale = std::min(w / W, h / H);
    g_ox = (w - W * g_scale) / 2;
    g_oy = (h - H * g_scale) / 2;
    R->SetTransform(D2D1::Matrix3x2F::Scale(g_scale, g_scale) * D2D1::Matrix3x2F::Translation(g_ox, g_oy));
    if (g_screen == HOME) drawHome();
    else if (g_screen == RIDE) drawRide();
    else drawSummary();
}

static void makeBrushes(ID2D1RenderTarget* rt) {
    R = rt;
    rt->CreateSolidColorBrush(D2D1::ColorF(FG), g_br.ReleaseAndGetAddressOf());
    rt->CreateSolidColorBrush(D2D1::ColorF(FG), g_br2.ReleaseAndGetAddressOf());
}

// ---- workout control
static void keepAwake(bool on) { SetThreadExecutionState(ES_CONTINUOUS | (on ? ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED : 0)); }

static void startWorkout() {
    g_wk = Workout();
    GetLocalTime(&g_start);
    bikeSetResistance(1);
    g_screen = RIDE;
    keepAwake(true);
}
static void afterPhaseChange(Phase before) {
    if (g_wk.phase == Phase::Cooldown && before != Phase::Cooldown) bikeSetResistance(1);
    if (g_wk.phase == Phase::Done) { g_screen = SUMMARY; keepAwake(false); }
}
static void onButton(int id) {
    Phase before = g_wk.phase;
    BikeData b = bikeRead();
    switch (id) {
    case B_EXIT: PostQuitMessage(0); return;
    case B_FREE: startWorkout(); return;
    case B_SKIP: g_wk.skip(); break;
    case B_PAUSE: g_wk.togglePause(); break;
    case B_END: g_wk.end(); break;
    case B_MINUS: bikeSetResistance(b.resistance - 1); break;
    case B_PLUS: bikeSetResistance(b.resistance + 1); break;
    case B_DONE: g_screen = HOME; return;
    }
    afterPhaseChange(before);
}
static void tick(double dt) {
    if (g_screen != RIDE) return;
    BikeData b = bikeRead();
    Phase before = g_wk.phase;
    g_wk.tick(dt, b.cadence, bikePower(b.cadence, b.resistance));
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
    case WM_SIZE: if (g_hwndRt) g_hwndRt->Resize(D2D1::SizeU(LOWORD(lp), HIWORD(lp))); InvalidateRect(hwnd, nullptr, FALSE); return 0;
    case WM_TIMER: {
        ULONGLONG now = GetTickCount64();
        tick((now - last) / 1000.0);
        last = now;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_POINTERDOWN:
    case WM_POINTERUP: {
        if (!IS_POINTER_PRIMARY_WPARAM(wp)) return 0;
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(hwnd, &p);
        float x = (p.x - g_ox) / g_scale, y = (p.y - g_oy) / g_scale;
        int id = B_NONE;
        for (auto& h : g_hits)
            if (x >= h.r.left && x <= h.r.right && y >= h.r.top && y <= h.r.bottom) id = h.id;
        if (msg == WM_POINTERDOWN) g_pressed = id;
        else { if (id != B_NONE && id == g_pressed) onButton(id); g_pressed = B_NONE; }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case 0x02CC: return 0x00010001;  // WM_TABLET_QUERYSYSTEMGESTURESTATUS: no press-and-hold right-click or flicks
    case WM_KEYDOWN: if (g_sim && wp == VK_SPACE) bikeSimTogglePedal(); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---- --shot: draw a screen state to a PNG, for checking layouts without the tablet
static int shot(const wstring& name, const wchar_t* file, UINT w, UINT h) {
    g_sim = true;
    if (name != L"home-nobike") { bikeStart(true); Sleep(300); }
    auto ride = [](double secs, bool varyResistance) {
        for (double t = 0; t < secs; t += 0.25) {
            double cad = 82 + 8 * std::sin(t / 37), res = varyResistance ? 10 + 6 * std::sin(t / 95) : 1;
            g_wk.tick(0.25, cad, bikePower(cad, (int)res));
        }
    };
    if (name != L"home" && name != L"home-nobike") {
        startWorkout();
        if (name == L"warmup") ride(22, false);
        else {
            ride(60, false);
            ride(761, true);
            bikeSetResistance(14);
            if (name == L"paused") { bikeSimTogglePedal(); g_wk.tick(4, 0, 0); }
            if (name == L"cooldown") { g_wk.end(); ride(15, false); bikeSetResistance(1); }
            if (name == L"summary") { g_wk.end(); ride(60, false); g_screen = SUMMARY; }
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

    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool windowed = false;
    for (int i = 1; i < argc; i++) {
        wstring a = argv[i];
        if (a == L"--sim") g_sim = true;
        else if (a == L"--window") windowed = true;
        else if (a == L"--shot" && i + 2 < argc)
            return shot(argv[i + 1], argv[i + 2], i + 4 < argc ? _wtoi(argv[i + 3]) : 1366, i + 4 < argc ? _wtoi(argv[i + 4]) : 768);
    }
    bikeStart(g_sim);

    WNDCLASSW wc = {};
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"EX5Console";
    RegisterClassW(&wc);
    RECT r = { 0, 0, 1366, 768 };
    DWORD style = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
    if (windowed) AdjustWindowRect(&r, style, FALSE);
    else { style = WS_POPUP | WS_VISIBLE; r = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) }; }
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"EX-5 Console", style, windowed ? CW_USEDEFAULT : 0, windowed ? CW_USEDEFAULT : 0,
                                r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
    EnableMouseInPointer(TRUE);  // mouse and touch both arrive as WM_POINTER messages
    SetTimer(hwnd, 1, 250, nullptr);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0)) { TranslateMessage(&m); DispatchMessageW(&m); }
    return 0;
}
