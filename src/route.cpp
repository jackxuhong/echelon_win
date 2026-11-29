#include "route.h"
#include <windows.h>
#include <stdio.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string_view>

using std::string;

double Route::eleAt(double d) const {
    if (ele.empty()) return 0;
    size_t i = std::upper_bound(dist.begin(), dist.end(), d) - dist.begin();
    if (i == 0) return ele.front();
    if (i >= dist.size()) return ele.back();
    double span = dist[i] - dist[i - 1];
    return span > 0 ? ele[i - 1] + (ele[i] - ele[i - 1]) * (d - dist[i - 1]) / span : ele[i];
}

double Route::gradeAt(double d) const {
    double end = std::min(d + 50, length());
    return end - d > 1 ? (eleAt(end) - eleAt(d)) / (end - d) : 0;
}

static std::wstring widen(const string& s) {
    std::wstring w(s.size(), 0);
    w.resize(MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], (int)w.size()));
    return w;
}

static string unescape(string s) {
    const char* from[] = { "&lt;", "&gt;", "&quot;", "&apos;", "&#39;", "&amp;" };  // &amp; last
    const char* to[] = { "<", ">", "\"", "'", "'", "&" };
    for (int i = 0; i < 6; i++)
        for (size_t p = 0; (p = s.find(from[i], p)) != string::npos; p++) s.replace(p, strlen(from[i]), to[i]);
    return s;
}

// The value of attribute `name` inside one tag, accepting either quote.
static bool attr(const string& tag, const char* name, double& out) {
    string key = string(name) + "=";
    for (size_t p = tag.find(key); p != string::npos; p = tag.find(key, p + 1)) {
        size_t v = p + key.size();
        if (p > 0 && isspace((unsigned char)tag[p - 1]) && v < tag.size() && (tag[v] == '"' || tag[v] == '\'')) {
            out = atof(tag.c_str() + v + 1);
            return true;
        }
    }
    return false;
}

bool parseGpx(const string& xml, Route& r) {
    r.dist.clear();
    r.ele.clear();
    r.gain = 0;
    size_t n0 = xml.find("<name>"), n1 = xml.find("</name>", n0);
    if (n0 != string::npos && n1 != string::npos) r.name = widen(unescape(xml.substr(n0 + 6, n1 - n0 - 6)));
    bool allEle = true;
    double lat0 = 0, lon0 = 0;
    // The next "<trkpt" and "<rtept" at or after `from`. Each is searched for again only once passed, so a file of
    // only trkpts isn't rescanned to the end for an rtept at every point (that took minutes on the tablet).
    size_t a = xml.find("<trkpt"), b = xml.find("<rtept");
    auto nextPoint = [&](size_t from) {
        if (a < from) a = xml.find("<trkpt", from);
        if (b < from) b = xml.find("<rtept", from);
        return std::min(a, b);
    };
    for (size_t p = nextPoint(0), next; p != string::npos; p = next) {
        size_t close = xml.find('>', p);
        if (close == string::npos) break;
        string tag = xml.substr(p, close - p);
        double lat, lon;
        next = nextPoint(close + 1);
        if (!attr(tag, "lat", lat) || !attr(tag, "lon", lon)) continue;
        // The point's own <ele>, if it comes before the next point.
        size_t e = std::string_view(xml).substr(close + 1, next - (close + 1)).find("<ele>");
        bool has = tag.back() != '/' && e != string::npos;
        e += close + 1;
        allEle = allEle && has;
        double d = 0;
        if (!r.dist.empty()) {  // haversine
            const double R = 6371000, k = 3.14159265358979 / 180;
            double dl = (lat - lat0) * k, dn = (lon - lon0) * k;
            double h = std::sin(dl / 2) * std::sin(dl / 2) + std::cos(lat0 * k) * std::cos(lat * k) * std::sin(dn / 2) * std::sin(dn / 2);
            d = r.dist.back() + 2 * R * std::asin(std::sqrt(std::min(1.0, h)));
        }
        r.dist.push_back(d);
        r.ele.push_back(has ? atof(xml.c_str() + e + 5) : 0);
        if (has && r.ele.size() > 1) r.gain += std::max(0.0, r.ele.back() - r.ele[r.ele.size() - 2]);
        lat0 = lat;
        lon0 = lon;
    }
    r.hasEle = allEle && r.dist.size() >= 2;
    return r.dist.size() >= 2 && r.length() > 0;
}

std::vector<Route> loadRoutes(const std::wstring& dir) {
    std::vector<Route> out;
    std::error_code ec;
    for (auto& e : std::filesystem::directory_iterator(dir, ec)) {
        if (_wcsicmp(e.path().extension().c_str(), L".gpx") != 0) continue;
        std::ifstream f(e.path(), std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        Route r;
        if (!parseGpx(ss.str(), r)) continue;
        r.file = e.path().wstring();
        if (r.name.empty()) r.name = e.path().stem().wstring();
        out.push_back(std::move(r));
    }
    std::sort(out.begin(), out.end(), [](const Route& a, const Route& b) { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
    return out;
}
