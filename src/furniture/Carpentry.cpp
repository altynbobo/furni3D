#include "furniture/Carpentry.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace f3d {

const char* carpentryKindName(CarpentryJoint::Kind k) {
    switch (k) {
        case CarpentryJoint::Butt: return "одна закрывает другую";
        case CarpentryJoint::Miter: return "на ус 45°";
        case CarpentryJoint::HalfLap: return "вполдерева";
        case CarpentryJoint::Tenon: return "шип-паз";
    }
    return "";
}

namespace {

constexpr double kEps = 0.5;

// оси детали в координатах изделия: u, v, w
const int kAx[3][3] = {{0, 1, 2}, {0, 2, 1}, {1, 2, 0}};

struct Box {
    double lo[3], hi[3];
    double size(int k) const { return hi[k] - lo[k]; }
    bool empty(double tol = 1e-6) const { return size(0) <= tol || size(1) <= tol || size(2) <= tol; }
};

struct Frame {
    int ax[3];       // оси изделия для u, v, w
    double org[3];   // начало детали
    double ext[3];   // L, W, T
};

Frame frameOf(const Part& p) {
    Frame f;
    for (int i = 0; i < 3; ++i) f.ax[i] = kAx[int(p.orient)][i];
    f.org[0] = p.x0; f.org[1] = p.y0; f.org[2] = p.z0;
    f.ext[0] = p.length; f.ext[1] = p.width; f.ext[2] = p.thickness;
    return f;
}

Box boxOf(const Part& p) {
    const Frame f = frameOf(p);
    Box b;
    for (int k = 0; k < 3; ++k) { b.lo[k] = f.org[k]; b.hi[k] = f.org[k]; }
    for (int i = 0; i < 3; ++i) b.hi[f.ax[i]] += f.ext[i];
    return b;
}

Box intersect(const Box& a, const Box& b) {
    Box r;
    for (int k = 0; k < 3; ++k) { r.lo[k] = std::max(a.lo[k], b.lo[k]); r.hi[k] = std::min(a.hi[k], b.hi[k]); }
    return r;
}

// область изделия → прямоугольник в (u, v) детали
void toUV(const Part& p, const Box& r, double& u0, double& u1, double& v0, double& v1) {
    const Frame f = frameOf(p);
    u0 = r.lo[f.ax[0]] - f.org[f.ax[0]]; u1 = r.hi[f.ax[0]] - f.org[f.ax[0]];
    v0 = r.lo[f.ax[1]] - f.org[f.ax[1]]; v1 = r.hi[f.ax[1]] - f.org[f.ax[1]];
    u0 = std::max(0.0, u0); v0 = std::max(0.0, v0);
    u1 = std::min(p.length, u1); v1 = std::min(p.width, v1);
}

// торец детали внутри области: ось (0 — u, 1 — v), какой конец, глубина области вдоль оси
struct End { int axis = -1; bool atMax = false; double depth = 0; int side() const { return axis == 0 ? (atMax ? 1 : 0) : (atMax ? 3 : 2); } };

End endIn(const Part& p, const Box& r) {
    const Frame f = frameOf(p);
    const Box b = boxOf(p);
    End best;
    for (int i = 0; i < 2; ++i) {
        const int k = f.ax[i], o = f.ax[1 - i], w = f.ax[2];
        // область перекрывает деталь целиком по второй оси и по толщине
        if (r.lo[o] > b.lo[o] + kEps || r.hi[o] < b.hi[o] - kEps) continue;
        if (r.lo[w] > b.lo[w] + kEps || r.hi[w] < b.hi[w] - kEps) continue;
        const double d = std::min(r.hi[k], b.hi[k]) - std::max(r.lo[k], b.lo[k]);
        if (d >= f.ext[i] - kEps) continue;   // вся деталь — не торец
        End e;
        e.axis = i;
        if (r.hi[k] >= b.hi[k] - kEps) e.atMax = true;
        else if (r.lo[k] <= b.lo[k] + kEps) e.atMax = false;
        else continue;
        e.depth = std::max(0.0, d);
        if (best.axis < 0 || e.depth < best.depth) best = e;
    }
    return best;
}

// укоротить (d > 0) или удлинить (d < 0) деталь с торца; отверстия у начала сдвигаются вместе с ним
void trimEnd(Part& p, const End& e, double d) {
    double& len = e.axis == 0 ? p.length : p.width;
    len -= d;
    if (e.atMax) return;
    const Frame f = frameOf(p);
    double* o[3] = {&p.x0, &p.y0, &p.z0};
    *o[f.ax[e.axis]] += d;
    for (auto& op : p.ops) {
        if (op.type == OpType::Hole) {
            const bool face = op.face == PartFace::A || op.face == PartFace::B;
            if (e.axis == 0 && (face || op.face == PartFace::VMin || op.face == PartFace::VMax)) op.p1 -= d;
            if (e.axis == 1 && face) op.p2 -= d;
            if (e.axis == 1 && (op.face == PartFace::UMin || op.face == PartFace::UMax)) op.p1 -= d;
        } else if ((op.alongU && e.axis == 0) || (!op.alongU && e.axis == 1)) { op.start -= d; op.end -= d; }
        else op.offset -= d;
    }
}

// паз-выборка на пласти; depth ≥ толщины — насквозь
Operation groove(const Part& p, PartFace face, double u0, double u1, double v0, double v1, double depth, const std::string& purpose) {
    Operation o;
    o.id = newId();
    o.type = OpType::Groove;
    o.face = face;
    o.alongU = (u1 - u0) >= (v1 - v0);
    o.start = o.alongU ? u0 : v0;
    o.end = o.alongU ? u1 : v1;
    o.offset = o.alongU ? (v0 + v1) / 2 : (u0 + u1) / 2;
    o.width = o.alongU ? v1 - v0 : u1 - u0;
    o.through = depth >= p.thickness - 1e-6;
    o.depth = std::min(depth, p.thickness);
    o.purpose = purpose;
    return o;
}

Operation relief(PartFace face, double u, double v, double r, double depth) {
    Operation o;
    o.id = newId();
    o.type = OpType::Hole;
    o.face = face;
    o.p1 = u; o.p2 = v;
    o.diameter = 2 * r;
    o.depth = depth;
    o.purpose = "подрезка под фрезу";
    return o;
}

// подрезка внутренних углов прямоугольного выреза: отверстие Ø2R в каждом углу, не лежащем на краю детали
void relieveCorners(Part& p, PartFace face, double u0, double u1, double v0, double v1, double r, double depth) {
    if (r <= 0) return;
    for (double u : {u0, u1})
        for (double v : {v0, v1}) {
            const bool onEdgeU = u <= kEps || u >= p.length - kEps, onEdgeV = v <= kEps || v >= p.width - kEps;
            if (onEdgeU || onEdgeV) continue;
            Operation o = relief(face, u, v, r, std::min(depth, p.thickness));
            o.through = depth >= p.thickness - 1e-6;   // у сквозной прорези — сквозная подрезка
            p.ops.push_back(o);
        }
}

std::string mm(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%g", std::round(v * 10) / 10);
    return b;
}

}  // namespace

void applyCarpentry(const Assembly& a, GeneratedAssembly& g) {
    for (const auto& j : a.carpentry) {
        Part* A = nullptr;
        Part* B = nullptr;
        for (auto& p : g.parts) {
            if (p.roleKey == j.a) A = &p;
            if (p.roleKey == j.b) B = &p;
        }
        const std::string title = std::string("Соединение «") + carpentryKindName(j.kind) + "»";
        if (!A || !B || A == B) {
            g.diag.add(Severity::Warning, "carpentry.missing", title + ": деталь «" + (A ? j.b : j.a) + "» не найдена — соединение не применено", a.id);
            continue;
        }
        const std::string names = " «" + A->name + "» и «" + B->name + "»";
        const Box bA = boxOf(*A), bB = boxOf(*B);
        Box I = intersect(bA, bB);
        const Frame fA = frameOf(*A), fB = frameOf(*B);

        if (j.kind == CarpentryJoint::Butt) {
            if (I.empty()) { g.diag.add(Severity::Warning, "carpentry.apart", title + names + ": детали не пересекаются", A->id, B->id); continue; }
            g.joinedPairs.push_back({A->id, B->id});
            if (j.noTrim) continue;
            const End e = endIn(*B, I);
            if (e.axis < 0) {
                g.diag.add(Severity::Warning, "carpentry.noEnd", title + names + ": «" + B->name + "» не заходит торцом в «" + A->name + "» — не обрезана", A->id, B->id);
                continue;
            }
            trimEnd(*B, e, e.depth + j.gap);
            g.notes.push_back("«" + B->name + "» обрезана по «" + A->name + "» на " + mm(e.depth + j.gap) + " мм");
            continue;
        }

        if (j.kind == CarpentryJoint::Miter) {
            const End eA = endIn(*A, I), eB = endIn(*B, I);
            if (I.empty() || eA.axis < 0 || eB.axis < 0) {
                g.diag.add(Severity::Warning, "carpentry.miter", title + names + ": торцы должны перекрываться в углу (обе детали — до наружного угла)", A->id, B->id);
                continue;
            }
            g.joinedPairs.push_back({A->id, B->id});
            for (auto [P, Q, e] : {std::make_tuple(A, B, eA), std::make_tuple(B, A, eB)}) {
                const Frame f = frameOf(*P);
                const Box bp = boxOf(*P), bq = boxOf(*Q);
                const int w = f.ax[2];
                // короткая пласть — со стороны второй детали
                const bool shortA = (bq.lo[w] + bq.hi[w]) / 2 > (bp.lo[w] + bp.hi[w]) / 2;
                const int s = e.side();
                P->bevel[size_t(s)] = e.depth + j.gap;
                P->bevelShortA[size_t(s)] = shortA;
                P->edges[size_t(s)].clear();   // торец на ус не кромится
            }
            g.notes.push_back("Ус:" + names + " — торцы скошены на " + mm(eA.depth) + " / " + mm(eB.depth) + " мм");
            continue;
        }

        if (j.kind == CarpentryJoint::HalfLap) {
            if (I.empty()) { g.diag.add(Severity::Warning, "carpentry.apart", title + names + ": детали не пересекаются", A->id, B->id); continue; }
            g.joinedPairs.push_back({A->id, B->id});
            if (fA.ax[2] == fB.ax[2]) {
                // в одной плоскости: полупаз сверху у a, снизу у b
                for (auto [P, face] : {std::make_pair(A, PartFace::A), std::make_pair(B, PartFace::B)}) {
                    double u0, u1, v0, v1;
                    toUV(*P, I, u0, u1, v0, v1);
                    const double d = P->thickness / 2;
                    P->ops.push_back(groove(*P, face, u0, u1, v0, v1, d, "вполдерева"));
                    if (j.toolR > 0 && std::min(u1 - u0, v1 - v0) < 2 * j.toolR - 1e-6)
                        g.diag.add(Severity::Warning, "carpentry.narrow", title + names + ": полупаз уже фрезы Ø" + mm(2 * j.toolR), A->id, B->id);
                    relieveCorners(*P, face, u0, u1, v0, v1, j.toolR, d);
                }
                g.notes.push_back("Вполдерева:" + names + " — полупазы глубиной " + mm(A->thickness / 2) + " мм");
                continue;
            }
            // крест-накрест (решётка): общая ось плоскостей — по ней прорези на половину пересечения навстречу
            int c = -1;
            for (int i = 0; i < 2; ++i)
                for (int k = 0; k < 2; ++k)
                    if (fA.ax[i] == fB.ax[k]) c = fA.ax[i];
            if (c < 0) { g.diag.add(Severity::Warning, "carpentry.halfLap", title + names + ": детали должны пересекаться крест-накрест или лежать в одной плоскости", A->id, B->id); continue; }
            const double m = (I.lo[c] + I.hi[c]) / 2;
            // a режется с того края, который пересечение достаёт; b — навстречу
            const bool aFromHi = I.hi[c] >= bA.hi[c] - kEps || I.lo[c] > bA.lo[c] + kEps;
            for (auto [P, upper] : {std::make_pair(A, aFromHi), std::make_pair(B, !aFromHi)}) {
                // прорезь от края детали до середины пересечения; внутренние углы — с подрезкой под фрезу
                Box h = I;
                const Box bp = boxOf(*P);
                if (upper) { h.lo[c] = m; h.hi[c] = bp.hi[c]; }
                else { h.hi[c] = m; h.lo[c] = bp.lo[c]; }
                double u0, u1, v0, v1;
                toUV(*P, h, u0, u1, v0, v1);
                P->ops.push_back(groove(*P, PartFace::A, u0, u1, v0, v1, 1e9, "прорезь вполдерева"));
                relieveCorners(*P, PartFace::A, u0, u1, v0, v1, j.toolR, P->thickness);
            }
            const bool reach = (I.hi[c] >= bA.hi[c] - kEps || I.lo[c] <= bA.lo[c] + kEps) && (I.hi[c] >= bB.hi[c] - kEps || I.lo[c] <= bB.lo[c] + kEps);
            if (!reach)
                g.diag.add(Severity::Warning, "carpentry.halfLapClosed", title + names + ": пересечение не выходит к краям — прорези режутся от края детали", A->id, B->id);
            g.notes.push_back("Вполдерева крест-накрест:" + names + " — прорези до середины пересечения");
            continue;
        }

        // шип-паз: торец b упирается в пласть a (или уже заходит в неё)
        Box R = bB;
        for (int i = 0; i < 2; ++i) { R.lo[fB.ax[i]] -= kEps; R.hi[fB.ax[i]] += kEps; }
        R = intersect(bA, R);
        End e = endIn(*B, R);
        const int wA = fA.ax[2];
        if (R.empty(0.1) || e.axis < 0) {
            g.diag.add(Severity::Warning, "carpentry.tenon", title + names + ": торец «" + B->name + "» должен упираться в пласть «" + A->name + "»", A->id, B->id);
            continue;
        }
        const int k = fB.ax[e.axis];
        if (k != wA) {
            g.diag.add(Severity::Warning, "carpentry.tenon", title + names + ": «" + B->name + "» упирается не в пласть, а в торец «" + A->name + "»", A->id, B->id);
            continue;
        }
        g.joinedPairs.push_back({A->id, B->id});
        const double inside = e.depth > 0.1 ? e.depth : 0;
        double L = j.length > 0 ? j.length : std::round(A->thickness * 2 / 3);
        L = std::min(L, A->thickness);
        if (inside > 0.1) L = inside;   // уже заходит — шип по фактическому заходу
        else {
            trimEnd(*B, e, -L);   // удлинить на шип
        }
        const Box nb = boxOf(*B);
        const double tT = j.tenonT > 0 ? std::min(j.tenonT, B->thickness) : B->thickness;   // по умолчанию — во всю толщину (шип-прорезь)
        const int n = std::max(1, j.count);
        // область шипа в координатах изделия: вдоль k — [грань a … конец b]
        const bool onA = (nb.lo[k] + nb.hi[k]) / 2 > (bA.lo[wA] + bA.hi[wA]) / 2;   // b со стороны пласти A детали a
        const double kFace = onA ? bA.hi[wA] : bA.lo[wA];
        const double kEnd = onA ? kFace - L : kFace + L;
        const int s = fB.ax[1 - e.axis], wB = fB.ax[2];
        const double span = nb.hi[s] - nb.lo[s], tw = span / (2 * n + 1);
        const double wMid = (nb.lo[wB] + nb.hi[wB]) / 2;
        auto region = [&](double s0, double s1, double w0, double w1) {
            Box r;
            r.lo[k] = std::min(kFace, kEnd); r.hi[k] = std::max(kFace, kEnd);
            r.lo[s] = s0; r.hi[s] = s1;
            r.lo[wB] = w0; r.hi[wB] = w1;
            return r;
        };
        // b: щёчки с обеих пластей и промежутки между шипами насквозь
        {
            const double cheek = (B->thickness - tT) / 2;
            double u0, u1, v0, v1;
            toUV(*B, region(nb.lo[s], nb.hi[s], nb.lo[wB], nb.hi[wB]), u0, u1, v0, v1);
            if (cheek > 0.05) {
                B->ops.push_back(groove(*B, PartFace::A, u0, u1, v0, v1, cheek, "щёчка шипа"));
                B->ops.push_back(groove(*B, PartFace::B, u0, u1, v0, v1, cheek, "щёчка шипа"));
            }
            for (int i = 0; i <= n; ++i) {
                const double s0 = nb.lo[s] + 2 * i * tw, s1 = s0 + tw;
                toUV(*B, region(s0, s1, nb.lo[wB], nb.hi[wB]), u0, u1, v0, v1);
                B->ops.push_back(groove(*B, PartFace::A, u0, u1, v0, v1, 1e9, "между шипами"));
            }
        }
        // a: гнёзда под шипы с зазором, глубина — шип + зазор (не глубже толщины)
        const PartFace faceA = onA ? PartFace::A : PartFace::B;
        if (j.toolR > 0 && std::min(tT + 2 * j.gap, tw + 2 * j.gap) < 2 * j.toolR - 1e-6)
            g.diag.add(Severity::Warning, "carpentry.narrow", title + names + ": гнездо " + mm(tT + 2 * j.gap) + " мм уже фрезы Ø" + mm(2 * j.toolR) +
                                                                  " — увеличьте толщину шипа или возьмите фрезу меньше", A->id, B->id);
        const double depth = std::min(A->thickness, L + j.gap);
        for (int i = 0; i < n; ++i) {
            const double s0 = nb.lo[s] + (2 * i + 1) * tw - j.gap, s1 = s0 + tw + 2 * j.gap;
            const Box r = region(s0, s1, wMid - tT / 2 - j.gap, wMid + tT / 2 + j.gap);
            double u0, u1, v0, v1;
            toUV(*A, r, u0, u1, v0, v1);
            A->ops.push_back(groove(*A, faceA, u0, u1, v0, v1, depth, "гнездо под шип"));
            relieveCorners(*A, faceA, u0, u1, v0, v1, j.toolR, depth);
        }
        g.notes.push_back("Шип-паз:" + names + " — шипов " + std::to_string(n) + ", " + mm(tw) + "×" + mm(tT) + "×" + mm(L) + " мм");
    }
}

}  // namespace f3d
