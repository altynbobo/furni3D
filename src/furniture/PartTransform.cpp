#include "furniture/PartTransform.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>

namespace f3d {

namespace {
// ось изделия, вдоль которой идёт длина (u) / ширина (v) / толщина (w) детали
int axisOf(PanelOrient o, int uvw) {
    static const int map[3][3] = {{0, 1, 2}, {0, 2, 1}, {1, 2, 0}};   // Horizontal, Frontal, Vertical
    return map[int(o)][uvw];
}
PanelOrient orientWithThickness(int axis) {
    return axis == 2 ? PanelOrient::Horizontal : axis == 1 ? PanelOrient::Frontal : PanelOrient::Vertical;
}
using V3 = std::array<double, 3>;

struct Frame {
    PanelOrient o;
    V3 lo;
    double ext[3];   // u, v, w
    V3 world(double u, double v, double w) const {
        V3 p = lo;
        p[size_t(axisOf(o, 0))] += u;
        p[size_t(axisOf(o, 1))] += v;
        p[size_t(axisOf(o, 2))] += w;
        return p;
    }
    void local(const V3& p, double& u, double& v, double& w) const {
        u = p[size_t(axisOf(o, 0))] - lo[size_t(axisOf(o, 0))];
        v = p[size_t(axisOf(o, 1))] - lo[size_t(axisOf(o, 1))];
        w = p[size_t(axisOf(o, 2))] - lo[size_t(axisOf(o, 2))];
    }
};

// точка операции на грани: (u, v, w) детали
V3 opPoint(const Operation& o, const Frame& f, double p1, double p2) {
    const double L = f.ext[0], W = f.ext[1], T = f.ext[2];
    switch (o.face) {
        case PartFace::A: return {p1, p2, T};
        case PartFace::B: return {p1, p2, 0};
        case PartFace::UMin: return {0, p1, p2};
        case PartFace::UMax: return {L, p1, p2};
        case PartFace::VMin: return {p1, 0, p2};
        case PartFace::VMax: return {p1, W, p2};
    }
    return {p1, p2, 0};
}
// грань и координаты на ней по точке (u, v, w) новой детали
void toFace(Operation& o, const Frame& f, double u, double v, double w, double& p1, double& p2) {
    const double eps = 0.01, L = f.ext[0], W = f.ext[1], T = f.ext[2];
    if (std::fabs(w - T) < eps) { o.face = PartFace::A; p1 = u; p2 = v; }
    else if (std::fabs(w) < eps) { o.face = PartFace::B; p1 = u; p2 = v; }
    else if (std::fabs(u) < eps) { o.face = PartFace::UMin; p1 = v; p2 = w; }
    else if (std::fabs(u - L) < eps) { o.face = PartFace::UMax; p1 = v; p2 = w; }
    else if (std::fabs(v) < eps) { o.face = PartFace::VMin; p1 = u; p2 = w; }
    else { o.face = PartFace::VMax; p1 = u; p2 = w; }
}

// общее преобразование: точка → точка (поворот или отражение) — новая ориентация, габарит и операции
void transform(CustomPart& c, double T, const std::function<V3(const V3&)>& map, std::vector<Operation>* ops) {
    Frame f0{c.orient, {c.x0, c.y0, c.z0}, {c.length, c.width, T}};
    V3 lo{1e18, 1e18, 1e18}, hi{-1e18, -1e18, -1e18};
    for (int i = 0; i < 8; ++i) {
        const V3 p = map(f0.world(i & 1 ? c.length : 0, i & 2 ? c.width : 0, i & 4 ? T : 0));
        for (int k = 0; k < 3; ++k) { lo[size_t(k)] = std::min(lo[size_t(k)], p[size_t(k)]); hi[size_t(k)] = std::max(hi[size_t(k)], p[size_t(k)]); }
    }
    // ось толщины — образ старой оси w
    const V3 a = map(f0.world(0, 0, 0)), b = map(f0.world(0, 0, T));
    int wAxis = 0;
    for (int k = 1; k < 3; ++k) if (std::fabs(b[size_t(k)] - a[size_t(k)]) > std::fabs(b[size_t(wAxis)] - a[size_t(wAxis)])) wAxis = k;
    const PanelOrient no = orientWithThickness(wAxis);
    Frame f1{no, lo, {hi[size_t(axisOf(no, 0))] - lo[size_t(axisOf(no, 0))], hi[size_t(axisOf(no, 1))] - lo[size_t(axisOf(no, 1))], T}};
    if (ops)
        for (auto& o : *ops) {
            if (o.type == OpType::Hole) {
                double u, v, w;
                const V3 p = opPoint(o, f0, o.p1, o.p2);
                f1.local(map(f0.world(p[0], p[1], p[2])), u, v, w);
                toFace(o, f1, u, v, w, o.p1, o.p2);
            } else {   // паз на пласти: концы и середина по ширине
                const bool A = o.face == PartFace::A;
                const double wv = A ? T : 0;
                const V3 s = o.alongU ? V3{o.start, o.offset, wv} : V3{o.offset, o.start, wv};
                const V3 e = o.alongU ? V3{o.end, o.offset, wv} : V3{o.offset, o.end, wv};
                double su, sv, sw, eu, ev, ew;
                f1.local(map(f0.world(s[0], s[1], s[2])), su, sv, sw);
                f1.local(map(f0.world(e[0], e[1], e[2])), eu, ev, ew);
                o.face = std::fabs(sw - T) < 0.01 ? PartFace::A : PartFace::B;
                o.alongU = std::fabs(eu - su) >= std::fabs(ev - sv);
                o.start = o.alongU ? std::min(su, eu) : std::min(sv, ev);
                o.end = o.alongU ? std::max(su, eu) : std::max(sv, ev);
                o.offset = o.alongU ? sv : su;
            }
        }
    // углы контура и стороны (кромка, дуги) — туда, куда попали их точки
    {
        const double L0 = c.length, W0 = c.width;
        const double cu[4] = {0, L0, L0, 0}, cv[4] = {0, 0, W0, W0};
        const double su[4] = {0, L0, L0 / 2, L0 / 2}, sv[4] = {W0 / 2, W0 / 2, 0, W0};
        auto newLocal = [&](double u, double v, double& nu, double& nv) {
            double nw;
            f1.local(map(f0.world(u, v, 0)), nu, nv, nw);
        };
        bool swapUV = false;
        {
            double a0, b0, a1, b1;
            newLocal(0, 0, a0, b0);
            newLocal(L0, 0, a1, b1);
            swapUV = std::fabs(b1 - b0) > std::fabs(a1 - a0);
        }
        PartContour nc;
        std::array<Id, 4> ne = c.edges;
        for (int k = 0; k < 4; ++k) {
            double nu, nv;
            newLocal(cu[k], cv[k], nu, nv);
            const bool hiU = nu > f1.ext[0] / 2, hiV = nv > f1.ext[1] / 2;
            const int nk = !hiV ? (hiU ? 1 : 0) : (hiU ? 2 : 3);
            CornerShape cs = c.contour.corners[size_t(k)];
            if (swapUV && cs.kind != CornerShape::Radius) std::swap(cs.a, cs.b);
            if (swapUV && cs.kind != CornerShape::Radius && cs.a == 0) cs.a = cs.b;   // фаска «a×a»
            nc.corners[size_t(nk)] = cs;
            newLocal(su[k], sv[k], nu, nv);
            int ns;
            const double du = std::min(nu, f1.ext[0] - nu), dv = std::min(nv, f1.ext[1] - nv);
            if (du < dv) ns = nu < f1.ext[0] / 2 ? 0 : 1;
            else ns = nv < f1.ext[1] / 2 ? 2 : 3;
            nc.bulge[size_t(ns)] = c.contour.bulge[size_t(k)];
            ne[size_t(ns)] = c.edges[size_t(k)];
        }
        c.contour = nc;
        c.edges = ne;
    }
    c.orient = no;
    c.x0 = lo[0]; c.y0 = lo[1]; c.z0 = lo[2];
    c.length = f1.ext[0];
    c.width = f1.ext[1];
    c.formula = {};   // положение и размеры по формулам после поворота теряют смысл — деталь становится числовой
}
}  // namespace

bool isAutoJointOp(const Operation& o) {
    static const char* autoP[] = {"конфирмат", "эксцентрик", "стержень эксцентрика", "шкант", "полкодержатель"};
    for (const char* x : autoP) if (o.purpose == x) return true;
    return false;
}

CustomPart customFromPart(const Part& p, std::vector<Operation>* ops) {
    CustomPart c;
    c.id = newId();
    c.name = p.name;
    c.orient = p.orient;
    c.x0 = p.x0; c.y0 = p.y0; c.z0 = p.z0;
    c.length = p.length; c.width = p.width;
    c.materialId = p.materialId;
    c.edges = p.edges;
    c.contour = p.contour;
    c.role = p.role;
    c.roleSet = true;
    c.motion = p.motion;
    if (ops)
        for (const auto& o : p.ops)
            if (!isAutoJointOp(o)) {
                Operation x = o;
                x.id = newId();
                ops->push_back(x);
            }
    return c;
}

void rotateCustom(CustomPart& c, double T, int axis, int quarterTurns, std::vector<Operation>* ops) {
    Frame f0{c.orient, {c.x0, c.y0, c.z0}, {c.length, c.width, T}};
    V3 ctr = f0.world(c.length / 2, c.width / 2, T / 2);
    const int q = ((quarterTurns % 4) + 4) % 4;
    if (q == 0) return;
    const int a1 = (axis + 1) % 3, a2 = (axis + 2) % 3;
    transform(c, T, [=](const V3& p) {
        V3 r{p[0] - ctr[0], p[1] - ctr[1], p[2] - ctr[2]};
        for (int i = 0; i < q; ++i) {   // (a1, a2) → (−a2, a1)
            const double x = r[size_t(a1)], y = r[size_t(a2)];
            r[size_t(a1)] = -y;
            r[size_t(a2)] = x;
        }
        return V3{r[0] + ctr[0], r[1] + ctr[1], r[2] + ctr[2]};
    }, ops);
}

void mirrorCustom(CustomPart& c, double T, int axis, double plane, std::vector<Operation>* ops) {
    transform(c, T, [=](const V3& p) {
        V3 r = p;
        r[size_t(axis)] = 2 * plane - p[size_t(axis)];
        return r;
    }, ops);
}

}  // namespace f3d
