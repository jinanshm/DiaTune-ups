#include "Easels.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace SL {
namespace {

constexpr double kPi = 3.14159265358979323846;

double Dist(const EaselPoint& a, const EaselPoint& b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

double CloudError(const std::vector<EaselPoint>& a, const std::vector<EaselPoint>& b) {
    double total = 0.0, worst = 0.0;
    for (const auto& p : a) {
        double d = std::numeric_limits<double>::infinity();
        for (const auto& c : b) d = std::min(d, Dist(p, c));
        total += d;
        worst = std::max(worst, d);
    }
    return (total / std::max<size_t>(1, a.size())) * 0.7 + worst * 0.3;
}

std::vector<EaselPoint> NormalizePoints(const std::vector<EaselPoint>& pts, double angle) {
    std::vector<EaselPoint> rot;
    rot.reserve(pts.size());
    double minX = std::numeric_limits<double>::infinity();
    double minY = std::numeric_limits<double>::infinity();
    double maxX = -std::numeric_limits<double>::infinity();
    double maxY = -std::numeric_limits<double>::infinity();
    double ca = std::cos(angle), sa = std::sin(angle);
    for (const auto& p : pts) {
        double x = p.x - 0.5, y = p.y - 0.5;
        double rx = x * ca - y * sa;
        double ry = x * sa + y * ca;
        rot.push_back({rx, ry});
        minX = std::min(minX, rx); maxX = std::max(maxX, rx);
        minY = std::min(minY, ry); maxY = std::max(maxY, ry);
    }
    double sx = std::max(0.001, maxX - minX);
    double sy = std::max(0.001, maxY - minY);
    for (auto& p : rot) {
        p.x = (p.x - minX) / sx;
        p.y = (p.y - minY) / sy;
    }
    return rot;
}

} // namespace

EaselRecognitionResult EaselRecognizeStroke(const std::vector<EaselPoint>& points) {
    EaselRecognitionResult res;
    if (points.size() < 8) return res;

    double minX = std::numeric_limits<double>::infinity();
    double minY = std::numeric_limits<double>::infinity();
    double maxX = -std::numeric_limits<double>::infinity();
    double maxY = -std::numeric_limits<double>::infinity();
    double length = 0.0;
    for (size_t i = 0; i < points.size(); ++i) {
        if (!std::isfinite(points[i].x) || !std::isfinite(points[i].y)) return res;
        minX = std::min(minX, points[i].x);
        maxX = std::max(maxX, points[i].x);
        minY = std::min(minY, points[i].y);
        maxY = std::max(maxY, points[i].y);
        if (i > 0) length += Dist(points[i - 1], points[i]);
    }
    EaselRect bounds{minX, minY, maxX - minX, maxY - minY};
    double diagonal = std::hypot(bounds.w, bounds.h);
    double endDist = Dist(points.front(), points.back());
    if (diagonal < 24.0 || length < 24.0) return res;

    // Straight line detection
    if (endDist > diagonal * 0.8 && length < endDist * 2.0) {
        EaselPoint s = points.front(), e = points.back();
        double dx = e.x - s.x, dy = e.y - s.y, dev = 0.0;
        for (const auto& p : points) {
            dev = std::max(dev, std::fabs((p.x - s.x) * dy - (p.y - s.y) * dx) / endDist);
        }
        if (dev < std::max(3.0, diagonal * 0.025)) {
            res.recognized = true;
            res.type = "line";
            res.points = {s, e};
            res.rect = bounds;
            return res;
        }
    }

    if (endDist > diagonal * 0.4 || bounds.w < 16.0 || bounds.h < 16.0) return res;

    std::vector<EaselPoint> normalized;
    size_t step = std::max<size_t>(1, (points.size() + 127) / 128);
    for (size_t i = 0; i < points.size(); i += step) {
        normalized.push_back({(points[i].x - minX) / bounds.w, (points[i].y - minY) / bounds.h});
    }

    static const char* kCandidates[] = {"rectangle", "oval", "heart", "triangle", "diamond", "star", "pentagon", "hexagon"};
    std::string best;
    std::vector<EaselPoint> bestPts;
    double bestScore = 0.095;
    for (const char* type : kCandidates) {
        std::string t(type);
        int rotations = (t == "triangle" || t == "heart" || t == "pentagon" || t == "hexagon" || t == "star") ? 4 : 1;
        auto base = EaselShapeTemplate(t, {0, 0, 1, 1});
        for (int r = 0; r < rotations; ++r) {
            auto ideal = NormalizePoints(base, r * (kPi / 2.0));
            double err = std::max(CloudError(normalized, ideal), CloudError(ideal, normalized));
            if (err < bestScore) {
                bestScore = err;
                best = t;
                bestPts = std::move(ideal);
            }
        }
    }

    if (best.empty()) return res;
    if ((best == "rectangle" || best == "oval") &&
        (std::max(bounds.w, bounds.h) / std::min(bounds.w, bounds.h)) < 1.12) {
        double side = std::min(bounds.w, bounds.h);
        bounds = EaselRect{bounds.midX() - side * 0.5, bounds.midY() - side * 0.5, side, side};
    }
    res.recognized = true;
    res.type = best;
    res.rect = bounds;
    res.points.reserve(bestPts.size());
    for (const auto& p : bestPts) {
        res.points.push_back({bounds.x + p.x * bounds.w, bounds.y + p.y * bounds.h});
    }
    return res;
}

} // namespace SL
