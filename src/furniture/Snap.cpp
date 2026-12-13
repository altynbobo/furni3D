#include "Snap.h"

#include <cmath>

namespace f3d {

const char* snapKindName(SnapKind k) {
    switch (k) {
        case SnapKind::None: return "";
        case SnapKind::Touch: return "вплотную";
        case SnapKind::Edge: return "по краю";
        case SnapKind::Center: return "по центру";
        case SnapKind::Guide: return "к линии";
        case SnapKind::Grid: return "по сетке";
    }
    return "";
}

namespace {

struct Candidate {
    double shift = 0;   // поправка к сдвигу
    double dist = 1e300;
    SnapKind kind = SnapKind::None;
    int target = -1;
    double line = 0;
};

// Проекции перекрываются (с запасом) — для привязки «вплотную» соседи должны стоять в одном ряду.
bool overlaps(double a0, double a1, double b0, double b1, double margin) { return a0 < b1 + margin && b0 < a1 + margin; }

// ось a (0 — X, 1 — Y); o — другая ось
Candidate snapAxis(const Box3& m, const std::vector<Box3>& others, double da, double dOther, int a, const SnapOptions& opt) {
    const int o = 1 - a;
    Candidate best;
    const double lo = m.lo[a] + da, hi = m.hi[a] + da, c = (lo + hi) / 2;
    const double olo = m.lo[o] + dOther, ohi = m.hi[o] + dOther;
    auto consider = [&](double from, double to, SnapKind k, int idx, double limit = -1) {
        const double d = std::fabs(to - from);
        if (limit > 0 && d <= limit && d > opt.tolerance) {  // «вдавили» в соседа — выталкиваем вплотную
            if (d + 0.5 < best.dist) best = {to - from, d + 0.5, k, idx, to};
            return;
        }
        // при равном расстоянии предпочитаем «вплотную», затем край, затем центр
        const double bias = k == SnapKind::Touch ? 0 : k == SnapKind::Guide ? 5e-7 : k == SnapKind::Edge ? 1e-6 : 2e-6;
        if (d <= opt.tolerance && d + bias < best.dist) best = {to - from, d + bias, k, idx, to};
    };
    if (opt.objects) {
        for (int i = 0; i < int(others.size()); ++i) {
            const Box3& b = others[i];
            const double bc = (b.lo[a] + b.hi[a]) / 2;
            if (overlaps(olo, ohi, b.lo[o], b.hi[o], opt.tolerance)) {
                // если изделие заехало в соседа (не больше 30 % меньшей ширины) — встаёт вплотную с той стороны,
                // где находится его центр
                const double push = 0.3 * std::min(hi - lo, b.hi[a] - b.lo[a]);
                const bool penetrating = lo < b.hi[a] && hi > b.lo[a];
                consider(lo, b.hi[a], SnapKind::Touch, i, penetrating && c >= bc ? push : -1);  // левый край к правому соседа
                consider(hi, b.lo[a], SnapKind::Touch, i, penetrating && c < bc ? push : -1);
            }
            consider(lo, b.lo[a], SnapKind::Edge, i);  // выравнивание краёв (ряд, фасады в линию)
            consider(hi, b.hi[a], SnapKind::Edge, i);
            consider(c, bc, SnapKind::Center, i);
        }
    }
    for (double g : (a == 0 ? opt.guidesX : opt.guidesY)) {
        consider(lo, g, SnapKind::Guide, -1);
        consider(hi, g, SnapKind::Guide, -1);
        consider(c, g, SnapKind::Guide, -1);
    }
    if (best.kind == SnapKind::None && opt.grid > 0) {
        const double target = std::round(lo / opt.grid) * opt.grid;  // край изделия — на узел сетки
        best = {target - lo, std::fabs(target - lo), SnapKind::Grid, -1, target};
    }
    return best;
}

}  // namespace

void sweepLimit(const Box3& m, const std::vector<Box3>& others, double fromDx, double fromDy, double& dx, double& dy, int* hitX,
                int* hitY) {
    const double eps = 1e-6;
    if (hitX) *hitX = -1;
    if (hitY) *hitY = -1;
    auto overl = [&](double a0, double a1, double b0, double b1) { return a0 < b1 - eps && b0 < a1 - eps; };
    auto startsInside = [&](const Box3& b) {
        return overl(m.lo[0] + fromDx, m.hi[0] + fromDx, b.lo[0], b.hi[0]) && overl(m.lo[1] + fromDy, m.hi[1] + fromDy, b.lo[1], b.hi[1]) &&
               overl(m.lo[2], m.hi[2], b.lo[2], b.hi[2]);
    };
    // 1) по X при прежнем Y
    double nx = dx;
    for (int i = 0; i < int(others.size()); ++i) {
        const Box3& b = others[i];
        if (startsInside(b) || !overl(m.lo[1] + fromDy, m.hi[1] + fromDy, b.lo[1], b.hi[1]) || !overl(m.lo[2], m.hi[2], b.lo[2], b.hi[2]))
            continue;
        if (nx > fromDx && b.lo[0] >= m.hi[0] + fromDx - eps && m.hi[0] + nx > b.lo[0]) { nx = b.lo[0] - m.hi[0]; if (hitX) *hitX = i; }
        if (nx < fromDx && b.hi[0] <= m.lo[0] + fromDx + eps && m.lo[0] + nx < b.hi[0]) { nx = b.hi[0] - m.lo[0]; if (hitX) *hitX = i; }
    }
    // 2) по Y при новом X
    double ny = dy;
    for (int i = 0; i < int(others.size()); ++i) {
        const Box3& b = others[i];
        if (startsInside(b) || !overl(m.lo[0] + nx, m.hi[0] + nx, b.lo[0], b.hi[0]) || !overl(m.lo[2], m.hi[2], b.lo[2], b.hi[2]))
            continue;
        if (ny > fromDy && b.lo[1] >= m.hi[1] + fromDy - eps && m.hi[1] + ny > b.lo[1]) { ny = b.lo[1] - m.hi[1]; if (hitY) *hitY = i; }
        if (ny < fromDy && b.hi[1] <= m.lo[1] + fromDy + eps && m.lo[1] + ny < b.hi[1]) { ny = b.hi[1] - m.lo[1]; if (hitY) *hitY = i; }
    }
    dx = nx;
    dy = ny;
}

SnapResult snapMove(const Box3& moving, const std::vector<Box3>& others, double dx, double dy, const SnapOptions& opt) {
    SnapResult r;
    r.dx = dx;
    r.dy = dy;
    const Candidate cx = snapAxis(moving, others, dx, dy, 0, opt);
    if (cx.kind != SnapKind::None) { r.dx += cx.shift; r.x = {cx.kind, cx.target, cx.line}; }
    // ось Y проверяем уже с поправленным X (ряд определяется по итоговому положению)
    const Candidate cy = snapAxis(moving, others, dy, r.dx, 1, opt);
    if (cy.kind != SnapKind::None) { r.dy += cy.shift; r.y = {cy.kind, cy.target, cy.line}; }

    // Без пересечений: если изделие всё равно оказалось внутри соседа (быстрое движение мыши
    // проскочило зону привязки), выталкиваем его вплотную по направлению наименьшего проникновения.
    if (opt.noOverlap && opt.objects) {
        // выталкиваем вдоль основного направления движения мыши (шкаф тянут вбок — он и встаёт сбоку)
        const int axis = std::fabs(dx) >= std::fabs(dy) ? 0 : 1;
        auto hits = [&](const Box3& b) {
            const double eps = 1e-6;
            return moving.lo[0] + r.dx < b.hi[0] - eps && b.lo[0] < moving.hi[0] + r.dx - eps &&
                   moving.lo[1] + r.dy < b.hi[1] - eps && b.lo[1] < moving.hi[1] + r.dy - eps &&
                   moving.lo[2] < b.hi[2] - eps && b.lo[2] < moving.hi[2] - eps;
        };
        for (int pass = 0; pass < 2; ++pass) {  // 1-й проход — вдоль движения, 2-й — поперёк (если вдоль не вышло)
            const int ax = pass == 0 ? axis : 1 - axis;
            for (int iter = 0; iter < 6; ++iter) {
                bool moved = false;
                for (int i = 0; i < int(others.size()); ++i) {
                    const Box3& o = others[i];
                    if (!hits(o)) continue;
                    double& d = ax == 0 ? r.dx : r.dy;
                    const double lo = moving.lo[ax] + d, hi = moving.hi[ax] + d;
                    const double toLow = o.lo[ax] - hi, toHigh = o.hi[ax] - lo;  // встать перед соседом / за ним
                    const bool low = std::fabs(toLow) <= std::fabs(toHigh);
                    d += low ? toLow : toHigh;
                    (ax == 0 ? r.x : r.y) = SnapAxis{SnapKind::Touch, i, low ? o.lo[ax] : o.hi[ax]};
                    moved = true;
                }
                if (!moved) break;
            }
            bool any = false;
            for (const auto& o : others) any = any || hits(o);
            r.overlapping = any;
            if (!any) break;
        }
    }
    return r;
}

}  // namespace f3d
