#include "Snap.h"

#include <cmath>

namespace f3d {

const char* snapKindName(SnapKind k) {
    switch (k) {
        case SnapKind::None: return "";
        case SnapKind::Touch: return "вплотную";
        case SnapKind::Edge: return "по краю";
        case SnapKind::Center: return "по центру";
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
        const double bias = k == SnapKind::Touch ? 0 : k == SnapKind::Edge ? 1e-6 : 2e-6;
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
    if (best.kind == SnapKind::None && opt.grid > 0) {
        const double target = std::round(lo / opt.grid) * opt.grid;  // край изделия — на узел сетки
        best = {target - lo, std::fabs(target - lo), SnapKind::Grid, -1, target};
    }
    return best;
}

}  // namespace

SnapResult snapMove(const Box3& moving, const std::vector<Box3>& others, double dx, double dy, const SnapOptions& opt) {
    SnapResult r;
    r.dx = dx;
    r.dy = dy;
    const Candidate cx = snapAxis(moving, others, dx, dy, 0, opt);
    if (cx.kind != SnapKind::None) { r.dx += cx.shift; r.x = {cx.kind, cx.target, cx.line}; }
    // ось Y проверяем уже с поправленным X (ряд определяется по итоговому положению)
    const Candidate cy = snapAxis(moving, others, dy, r.dx, 1, opt);
    if (cy.kind != SnapKind::None) { r.dy += cy.shift; r.y = {cy.kind, cy.target, cy.line}; }
    return r;
}

}  // namespace f3d
