#include "Easels.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace SL {

constexpr double kPi = 3.14159265358979323846;

EaselRect EaselDragRect(EaselPoint anchor, EaselPoint end, bool square) {
    double dx = end.x - anchor.x;
    double dy = end.y - anchor.y;
    if (square) {
        double len = std::max(std::fabs(dx), std::fabs(dy));
        dx = std::copysign(len, dx);
        dy = std::copysign(len, dy);
    }
    return EaselRect{anchor.x + std::min(0.0, dx), anchor.y + std::min(0.0, dy),
                     std::fabs(dx), std::fabs(dy)};
}

EaselPoint EaselStraightEnd(EaselPoint anchor, EaselPoint end) {
    double len = std::hypot(end.x - anchor.x, end.y - anchor.y);
    double angle = std::round(std::atan2(end.y - anchor.y, end.x - anchor.x) / (kPi / 4.0)) * (kPi / 4.0);
    return EaselPoint{anchor.x + len * std::cos(angle), anchor.y + len * std::sin(angle)};
}

std::vector<EaselPoint> EaselShapeTemplate(const std::string& type, const EaselRect& bounds) {
    int vertices = 0;
    if (type == "triangle") vertices = 3;
    else if (type == "diamond") vertices = 4;
    else if (type == "pentagon") vertices = 5;
    else if (type == "hexagon") vertices = 6;
    else if (type == "star") vertices = 10;

    std::vector<EaselPoint> pts;
    pts.reserve(97);
    for (int i = 0; i <= 96; ++i) {
        double t = i / 96.0, x = 0.0, y = 0.0;
        if (vertices > 0) {
            double side = t * vertices;
            int a = static_cast<int>(std::floor(side)) % vertices;
            int b = (a + 1) % vertices;
            double frac = side - std::floor(side);
            double ra = (type == "star" && (a % 2) != 0) ? 0.22 : 0.5;
            double rb = (type == "star" && (b % 2) != 0) ? 0.22 : 0.5;
            double aa = a * 2.0 * kPi / vertices - kPi / 2.0;
            double ab = b * 2.0 * kPi / vertices - kPi / 2.0;
            x = 0.5 + ra * std::cos(aa) * (1.0 - frac) + rb * std::cos(ab) * frac;
            y = 0.5 + ra * std::sin(aa) * (1.0 - frac) + rb * std::sin(ab) * frac;
        } else if (type == "oval") {
            x = 0.5 + 0.5 * std::cos(t * 2.0 * kPi);
            y = 0.5 + 0.5 * std::sin(t * 2.0 * kPi);
        } else if (type == "rectangle") {
            double side = t * 4.0;
            if (side < 1.0) { x = side; y = 0.0; }
            else if (side < 2.0) { x = 1.0; y = side - 1.0; }
            else if (side < 3.0) { x = 3.0 - side; y = 1.0; }
            else { x = 0.0; y = 4.0 - side; }
        } else if (type == "heart") {
            double ang = t * 2.0 * kPi;
            x = 16.0 * std::pow(std::sin(ang), 3.0);
            y = -(13.0 * std::cos(ang) - 5.0 * std::cos(2.0 * ang) - 2.0 * std::cos(3.0 * ang) - std::cos(4.0 * ang));
        } else if (type == "line") {
            x = t;
            y = t;
        } else {
            return {};
        }
        pts.push_back({x, y});
    }

    double minX = std::numeric_limits<double>::infinity();
    double minY = std::numeric_limits<double>::infinity();
    double maxX = -std::numeric_limits<double>::infinity();
    double maxY = -std::numeric_limits<double>::infinity();
    for (const auto& p : pts) {
        minX = std::min(minX, p.x);
        maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y);
        maxY = std::max(maxY, p.y);
    }
    double spanX = std::max(0.001, maxX - minX);
    double spanY = std::max(0.001, maxY - minY);
    for (auto& p : pts) {
        p.x = bounds.x + ((p.x - minX) / spanX) * bounds.w;
        p.y = bounds.y + ((p.y - minY) / spanY) * bounds.h;
    }
    return pts;
}

EaselRect EaselObjectRect(const JsonValue& obj) {
    const auto& r = obj.at("rect").asArray();
    if (r.size() != 4) return {};
    return EaselRect{r[0].asDouble(), r[1].asDouble(), r[2].asDouble(), r[3].asDouble()};
}

JsonValue EaselRectToJson(const EaselRect& r) {
    return JsonValue(JsonValue::Array{r.x, r.y, r.w, r.h});
}

JsonValue EaselPointsToJson(const std::vector<EaselPoint>& pts) {
    JsonValue::Array arr;
    arr.reserve(pts.size());
    for (const auto& p : pts) {
        arr.push_back(JsonValue(JsonValue::Array{p.x, p.y}));
    }
    return JsonValue(std::move(arr));
}

std::vector<EaselPoint> EaselJsonToPoints(const JsonValue& arr) {
    std::vector<EaselPoint> pts;
    if (!arr.isArray()) return pts;
    pts.reserve(arr.asArray().size());
    for (const auto& p : arr.asArray()) {
        if (p.isArray() && p.asArray().size() == 2) {
            pts.push_back({p.asArray()[0].asDouble(), p.asArray()[1].asDouble()});
        }
    }
    return pts;
}

JsonValue EaselTransformObject(const JsonValue& obj, const EaselRect& newFrame) {
    JsonValue out = obj;
    EaselRect oldFrame = EaselObjectRect(obj);
    EaselRect safeNew{newFrame.x, newFrame.y, std::max(1.0, newFrame.w), std::max(1.0, newFrame.h)};
    out.set("rect", EaselRectToJson(safeNew));

    if (obj.has("points") && oldFrame.w > 0.001 && oldFrame.h > 0.001) {
        auto pts = EaselJsonToPoints(obj.at("points"));
        for (auto& p : pts) {
            double ux = (p.x - oldFrame.x) / oldFrame.w;
            double uy = (p.y - oldFrame.y) / oldFrame.h;
            p.x = safeNew.x + ux * safeNew.w;
            p.y = safeNew.y + uy * safeNew.h;
        }
        out.set("points", EaselPointsToJson(pts));
    }
    return out;
}

} // namespace SL
