#include "furniture/Opening.h"

#include <algorithm>
#include <cmath>

namespace f3d {

namespace {
const int kAx[3][3] = {{0, 1, 2}, {0, 2, 1}, {1, 2, 0}};   // Horizontal, Frontal, Vertical: u, v, w
constexpr double kEps = 0.5;
}  // namespace

const int* panelAxes(PanelOrient o) { return kAx[int(o)]; }

int thicknessDir(const std::vector<DrawBox>& parts, PanelOrient o, const double p[3]) {
    const int w = kAx[int(o)][2], a = kAx[int(o)][0], b = kAx[int(o)][1];
    for (const auto& x : parts) {
        const bool inPlane = p[a] >= x.lo[a] - kEps && p[a] <= x.hi[a] + kEps && p[b] >= x.lo[b] - kEps && p[b] <= x.hi[b] + kEps;
        if (!inPlane) continue;
        if (std::fabs(p[w] - x.hi[w]) < kEps) return +1;   // на верхней/задней/правой грани — наружу
        if (std::fabs(p[w] - x.lo[w]) < kEps) return -1;
    }
    return +1;
}

bool findOpening(const std::vector<DrawBox>& parts, PanelOrient o, const double p[3], double T, DrawBox& out, std::string* why) {
    const int* ax = kAx[int(o)];
    const int w = ax[2];
    const int dir = thicknessDir(parts, o, p);
    const double w0 = dir > 0 ? p[w] : p[w] - T, w1 = w0 + T;
    double lo[2], hi[2];
    bool hasLo[2] = {false, false}, hasHi[2] = {false, false};
    std::vector<const DrawBox*> bounders[2];
    for (int i = 0; i < 2; ++i) {
        const int k = ax[i], other = ax[1 - i];
        lo[i] = -1e300; hi[i] = 1e300;
        for (const auto& x : parts) {
            if (x.hi[w] <= w0 + kEps || x.lo[w] >= w1 - kEps) continue;          // не на уровне панели
            if (x.lo[other] > p[other] + kEps || x.hi[other] < p[other] - kEps) continue;   // не напротив точки
            if (x.hi[k] <= p[k] + kEps && x.hi[k] > lo[i]) { lo[i] = x.hi[k]; hasLo[i] = true; }
            if (x.lo[k] >= p[k] - kEps && x.lo[k] < hi[i]) { hi[i] = x.lo[k]; hasHi[i] = true; }
        }
        for (const auto& x : parts) {
            if (x.hi[w] <= w0 + kEps || x.lo[w] >= w1 - kEps) continue;
            if (x.lo[other] > p[other] + kEps || x.hi[other] < p[other] - kEps) continue;
            if ((hasLo[i] && std::fabs(x.hi[k] - lo[i]) < kEps) || (hasHi[i] && std::fabs(x.lo[k] - hi[i]) < kEps)) bounders[i].push_back(&x);
        }
    }
    // где соседа нет — по габариту деталей, ограничивающих другую ось (полка между боками — по глубине боков)
    for (int i = 0; i < 2; ++i) {
        const int k = ax[i];
        if (hasLo[i] && hasHi[i]) continue;
        const auto& src = bounders[1 - i];
        if (src.empty()) {
            if (why) *why = "нет соседних деталей по обеим сторонам — наведите между деталями";
            return false;
        }
        double mn = 1e300, mx = -1e300;
        for (const auto* x : src) { mn = std::min(mn, x->lo[k]); mx = std::max(mx, x->hi[k]); }
        if (!hasLo[i]) { lo[i] = mn; hasLo[i] = true; }
        if (!hasHi[i]) { hi[i] = mx; hasHi[i] = true; }
    }
    for (int i = 0; i < 2; ++i)
        if (hi[i] - lo[i] < 5) {
            if (why) *why = "проём слишком мал";
            return false;
        }
    for (int i = 0; i < 2; ++i) { out.lo[ax[i]] = lo[i]; out.hi[ax[i]] = hi[i]; }
    out.lo[w] = w0; out.hi[w] = w1;
    return true;
}

DrawBox panelFromCorners(PanelOrient o, const double a[3], const double b[3], double T, int dir) {
    const int* ax = kAx[int(o)];
    DrawBox r;
    for (int i = 0; i < 2; ++i) { r.lo[ax[i]] = std::min(a[ax[i]], b[ax[i]]); r.hi[ax[i]] = std::max(a[ax[i]], b[ax[i]]); }
    const int w = ax[2];
    r.lo[w] = dir > 0 ? a[w] : a[w] - T;
    r.hi[w] = r.lo[w] + T;
    return r;
}

CustomPart customFromBox(PanelOrient o, const DrawBox& b, const std::string& name) {
    const int* ax = kAx[int(o)];
    CustomPart c;
    c.id = newId();
    c.name = name;
    c.orient = o;
    c.length = std::round((b.hi[ax[0]] - b.lo[ax[0]]) * 10) / 10;
    c.width = std::round((b.hi[ax[1]] - b.lo[ax[1]]) * 10) / 10;
    c.x0 = std::round(b.lo[0] * 10) / 10;
    c.y0 = std::round(b.lo[1] * 10) / 10;
    c.z0 = std::round(b.lo[2] * 10) / 10;
    return c;
}

}  // namespace f3d
