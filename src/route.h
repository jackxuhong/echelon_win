// GPX routes: reading the file, and turning the road ahead into a resistance level.
#pragma once
#include <string>
#include <vector>
#include "workout.h"

struct Route {
    std::wstring name, file;
    std::vector<double> dist, ele;  // per point: metres along the route, elevation in metres
    bool hasEle = false;            // every point has an elevation
    double gain = 0;                // total climb, metres

    double length() const { return dist.empty() ? 0 : dist.back(); }
    double eleAt(double d) const;    // interpolated
    double gradeAt(double d) const;  // rise over run across the next 50 m (shorter near the finish)
};

// Reads trkpt or rtept points, the first <name>, and elevations. False if there are fewer than 2 points.
bool parseGpx(const std::string& xml, Route& r);
// Every .gpx in dir, sorted by name. Unreadable files are skipped.
std::vector<Route> loadRoutes(const std::wstring& dir);

// Power to ride at speed v (m/s) up `grade` for a rider of kg plus 10 kg of bike: rolling resistance 0.005, air 1/2 * 1.2 * 0.4 * v^3.
inline double routePower(double grade, double v, double kg) { return (kg + 10) * 9.81 * (0.005 + grade) * v + 0.5 * 1.2 * 0.4 * v * v * v; }
// The lowest level whose table power at this cadence reaches the power the road needs; 1 downhill or when still.
inline int routeLevel(double grade, double cadence, double kg) {
    double p = routePower(grade, bikeSpeedKmh(cadence) / 3.6, kg);
    if (p <= 0 || cadence <= 0) return 1;
    for (int l = 1; l <= 32; l++)
        if (bikePower(cadence, l) >= p) return l;
    return 32;
}
