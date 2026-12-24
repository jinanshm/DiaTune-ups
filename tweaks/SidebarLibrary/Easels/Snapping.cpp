#include "Easels.h"

#include <cmath>

namespace SL {

EaselSnapResult EaselSnapRect(const EaselRect& proposed, const std::vector<EaselRect>& neighbors,
                              double canvasW, double canvasH, bool bypass, double radius) {
    EaselSnapResult out;
    out.rect = proposed;
    if (bypass) return out;

    std::vector<double> xs = {0.0, canvasW * 0.5, canvasW};
    std::vector<double> ys = {0.0, canvasH * 0.5, canvasH};
    for (const auto& n : neighbors) {
        xs.push_back(n.x); xs.push_back(n.midX()); xs.push_back(n.maxX());
        ys.push_back(n.y); ys.push_back(n.midY()); ys.push_back(n.maxY());
    }

    double anchorsX[3] = {out.rect.x, out.rect.midX(), out.rect.maxX()};
    double anchorsY[3] = {out.rect.y, out.rect.midY(), out.rect.maxY()};

    for (int axis = 0; axis < 2; ++axis) {
        double best = radius + 0.001, delta = 0.0, target = 0.0;
        bool found = false;
        const auto& candidates = (axis == 0) ? xs : ys;
        const double* anchors = (axis == 0) ? anchorsX : anchorsY;
        for (int i = 0; i < 3; ++i) {
            for (double c : candidates) {
                double diff = c - anchors[i];
                if (std::fabs(diff) < best) {
                    best = std::fabs(diff);
                    delta = diff;
                    target = c;
                    found = true;
                }
            }
        }
        if (!found) continue;
        if (axis == 0) out.rect.x += delta;
        else out.rect.y += delta;
        out.guides.push_back({axis, target});
    }
    return out;
}

} // namespace SL
