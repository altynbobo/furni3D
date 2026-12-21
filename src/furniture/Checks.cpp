#include "Checks.h"
#include "furniture/Contour.h"

#include <map>
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "CabinetGenerator.h"
#include "Room.h"

namespace f3d {

namespace {
std::string mm(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.1f", v);
    std::string s = b;
    if (s.size() > 2 && s.compare(s.size() - 2, 2, ".0") == 0) s.resize(s.size() - 2);
    for (auto& c : s) if (c == '.') c = ',';
    return s;
}

// Локальные (u, v, w) → координаты сборки
std::array<double, 3> localToAsm(const Part& p, double u, double v, double w) {
    switch (p.orient) {
        case PanelOrient::Horizontal: return {p.x0 + u, p.y0 + v, p.z0 + w};
        case PanelOrient::Frontal: return {p.x0 + u, p.y0 + p.thickness - w, p.z0 + v};
        case PanelOrient::Vertical: return {p.x0 + w, p.y0 + u, p.z0 + v};
    }
    return {0, 0, 0};
}

Box3 localBoxToAsm(const Part& p, double u0, double u1, double v0, double v1, double w0, double w1) {
    auto a = localToAsm(p, u0, v0, w0), b = localToAsm(p, u1, v1, w1);
    Box3 r;
    for (int i = 0; i < 3; ++i) { r.lo[i] = std::min(a[i], b[i]); r.hi[i] = std::max(a[i], b[i]); }
    return r;
}

double rule(const Project& prj, const char* k, double def = 0) {
    auto it = prj.rules.find(k);
    return it == prj.rules.end() ? def : it->second.value;
}
}  // namespace

bool Box3::intersects(const Box3& o, double tol) const {
    for (int i = 0; i < 3; ++i)
        if (hi[i] <= o.lo[i] + tol || o.hi[i] <= lo[i] + tol) return false;
    return true;
}
Box3 Box3::intersection(const Box3& o) const {
    Box3 r;
    for (int i = 0; i < 3; ++i) { r.lo[i] = std::max(lo[i], o.lo[i]); r.hi[i] = std::min(hi[i], o.hi[i]); }
    return r;
}
double Box3::overlapVolume(const Box3& o) const {
    double v = 1;
    for (int i = 0; i < 3; ++i) v *= std::max(0.0, std::min(hi[i], o.hi[i]) - std::max(lo[i], o.lo[i]));
    return v;
}
bool Box3::contains(const Box3& o, double tol) const {
    for (int i = 0; i < 3; ++i)
        if (o.lo[i] < lo[i] - tol || o.hi[i] > hi[i] + tol) return false;
    return true;
}

// площадь фигуры детали внутри прямоугольника [u0,u1]×[v0,v1] (отсечение многоугольника, Сазерленд — Ходжмен)
static double contourAreaIn(const Part& p, double u0, double u1, double v0, double v1) {
    std::string err;
    const auto segs = contourSegments(p.contour, p.length, p.width, &err);
    if (!err.empty()) return (u1 - u0) * (v1 - v0);
    std::vector<std::pair<double, double>> poly = contourPolyline(segs);
    auto clip = [&](int axis, double lim, bool keepGreater) {
        std::vector<std::pair<double, double>> out;
        auto val = [&](const std::pair<double, double>& q) { return axis == 0 ? q.first : q.second; };
        auto in = [&](const std::pair<double, double>& q) { return keepGreater ? val(q) >= lim : val(q) <= lim; };
        for (size_t i = 0; i < poly.size(); ++i) {
            const auto& a = poly[i];
            const auto& b = poly[(i + 1) % poly.size()];
            if (in(a)) out.push_back(a);
            if (in(a) != in(b)) {
                const double t = (lim - val(a)) / (val(b) - val(a));
                out.push_back({a.first + (b.first - a.first) * t, a.second + (b.second - a.second) * t});
            }
        }
        poly.swap(out);
    };
    clip(0, u0, true); clip(0, u1, false); clip(1, v0, true); clip(1, v1, false);
    double area = 0;
    for (size_t i = 0; i < poly.size(); ++i) {
        const auto& a = poly[i];
        const auto& b = poly[(i + 1) % poly.size()];
        area += a.first * b.second - b.first * a.second;
    }
    return std::fabs(area) / 2;
}

// перекрытие боксов действительно задевает фигурные детали (вырез, скругление могут обходить соседнюю)
static bool shapesOverlap(const Part& p, const Box3& ov) {
    if (p.contour.empty()) return true;
    static const int ax[3][2] = {{0, 1}, {0, 2}, {1, 2}};   // оси u, v по ориентации (Horizontal, Frontal, Vertical)
    const int ua = ax[int(p.orient)][0], va = ax[int(p.orient)][1];
    const double org[3] = {p.x0, p.y0, p.z0};
    const double u0 = ov.lo[size_t(ua)] - org[ua], u1 = ov.hi[size_t(ua)] - org[ua];
    const double v0 = ov.lo[size_t(va)] - org[va], v1 = ov.hi[size_t(va)] - org[va];
    return contourAreaIn(p, u0, u1, v0, v1) > 1.0;   // меньше 1 мм² — касание
}

Box3 partBox(const Part& p) {
    auto e = p.extent();
    Box3 b;
    b.lo = {p.x0, p.y0, p.z0};
    b.hi = {p.x0 + e[0], p.y0 + e[1], p.z0 + e[2]};
    return b;
}

Box3 toWorld(const Placement& pl, const Box3& b) {
    const double a = pl.rotZ * M_PI / 180.0, c = std::cos(a), s = std::sin(a);
    Box3 r;
    r.lo = {1e300, 1e300, b.lo[2] + pl.z};
    r.hi = {-1e300, -1e300, b.hi[2] + pl.z};
    for (int i = 0; i < 4; ++i) {
        const double x = (i & 1) ? b.hi[0] : b.lo[0], y = (i & 2) ? b.hi[1] : b.lo[1];
        const double X = pl.x + c * x - s * y, Y = pl.y + s * x + c * y;
        r.lo[0] = std::min(r.lo[0], X); r.hi[0] = std::max(r.hi[0], X);
        r.lo[1] = std::min(r.lo[1], Y); r.hi[1] = std::max(r.hi[1], Y);
    }
    return r;
}

Box3 operationBox(const Part& p, const Operation& op) {
    const double L = p.length, W = p.width, T = p.thickness;
    const double r = op.diameter / 2;
    const double dep = op.through ? 1e9 : op.depth;
    if (op.type == OpType::Groove) {
        double w0 = op.face == PartFace::A ? T - op.depth : 0, w1 = op.face == PartFace::A ? T : op.depth;
        if (op.alongU) return localBoxToAsm(p, op.start, op.end, op.offset - op.width / 2, op.offset + op.width / 2, w0, w1);
        return localBoxToAsm(p, op.offset - op.width / 2, op.offset + op.width / 2, op.start, op.end, w0, w1);
    }
    switch (op.face) {
        case PartFace::A: return localBoxToAsm(p, op.p1 - r, op.p1 + r, op.p2 - r, op.p2 + r, std::max(0.0, T - dep), T);
        case PartFace::B: return localBoxToAsm(p, op.p1 - r, op.p1 + r, op.p2 - r, op.p2 + r, 0, std::min(T, dep));
        case PartFace::UMin: return localBoxToAsm(p, 0, std::min(L, dep), op.p1 - r, op.p1 + r, op.p2 - r, op.p2 + r);
        case PartFace::UMax: return localBoxToAsm(p, std::max(0.0, L - dep), L, op.p1 - r, op.p1 + r, op.p2 - r, op.p2 + r);
        case PartFace::VMin: return localBoxToAsm(p, op.p1 - r, op.p1 + r, 0, std::min(W, dep), op.p2 - r, op.p2 + r);
        case PartFace::VMax: return localBoxToAsm(p, op.p1 - r, op.p1 + r, std::max(0.0, W - dep), W, op.p2 - r, op.p2 + r);
    }
    return {};
}

// Фигурная деталь: отверстие должно входить в материал — в пласть внутри контура или в оставшийся торец
static bool insidePoly(const std::vector<std::pair<double, double>>& poly, double u, double v) {
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const auto& a = poly[i];
        const auto& b = poly[j];
        if ((a.second > v) != (b.second > v) && u < (b.first - a.first) * (v - a.second) / (b.second - a.second) + a.first) in = !in;
    }
    return in;
}
static void checkContourOps(const Part& p, Diagnostics& d) {
    if (p.contour.empty()) return;
    std::string err;
    const auto segs = contourSegments(p.contour, p.length, p.width, &err);
    if (!err.empty()) { d.add(Severity::Error, "shape.invalid", "«" + p.name + "»: форма не строится — " + err, p.id); return; }
    const auto poly = contourPolyline(segs);
    const double L = p.length, W = p.width;
    int bad = 0;
    for (const auto& op : p.ops) {
        if (op.type != OpType::Hole) continue;
        double u = 0, v = 0, nu = 0, nv = 0;   // точка входа и направление внутрь
        switch (op.face) {
            case PartFace::A: case PartFace::B: u = op.p1; v = op.p2; break;
            case PartFace::UMin: u = 0; v = op.p1; nu = 1; break;
            case PartFace::UMax: u = L; v = op.p1; nu = -1; break;
            case PartFace::VMin: u = op.p1; v = 0; nv = 1; break;
            case PartFace::VMax: u = op.p1; v = W; nv = -1; break;
        }
        const bool ok = (nu == 0 && nv == 0) ? insidePoly(poly, u, v)
                                             : insidePoly(poly, u + nu * 1.0, v + nv * 1.0) && !insidePoly(poly, u - nu * 1.0, v - nv * 1.0);
        if (!ok) ++bad;
    }
    if (bad)
        d.add(Severity::Warning, "shape.holeOutside",
              "«" + p.name + "»: " + std::to_string(bad) + " отв. попадают в срезанную часть фигурной детали — сдвиньте или уберите их", p.id);
}

// Проверки кромки: ширина ленты, тонкие и стеклянные детали, размер для станка, паз на кромлёный торец
static void checkEdges(const Project& prj, const Part& p, Diagnostics& d) {
    static const char* sideName[4] = {"Ш1", "Ш2", "Д1", "Д2"};
    bool any = false;
    const Material* m = prj.material(p.materialId);
    const double margin = rule(prj, "edge.widthMargin", 2);
    for (int i = 0; i < 4; ++i) {
        const EdgeBand* e = prj.edge(p.edges[size_t(i)]);
        if (!e) continue;
        any = true;
        if (e->width < p.thickness + margin - 1e-6)
            d.add(Severity::Error, "edge.width",
                  p.name + " (" + sideName[i] + "): ширина кромки «" + e->name + "» " + mm(e->width) + " мм меньше толщины детали " +
                      mm(p.thickness) + " + " + mm(margin) + " мм",
                  p.id);
    }
    if (!any) return;
    if (p.thickness < 8 || (m && m->kind == MaterialKind::Glass) || p.role == PartRole::Glass)
        d.add(Severity::Warning, "edge.thin", p.name + ": кромка на детали толщиной " + mm(p.thickness) + " мм или на стекле — не кромится", p.id);
    const double minL = rule(prj, "edge.minLength", 150), minW = rule(prj, "edge.minWidth", 60);
    if (p.length < minL || p.width < minW)
        d.add(Severity::Warning, "edge.size",
              p.name + ": деталь " + mm(p.length) + "×" + mm(p.width) + " мм мала для кромкооблицовочного станка (мин. " + mm(minL) + "×" +
                  mm(minW) + ") — кромить вручную",
              p.id);
    // паз на пласти, выходящий на торец с кромкой ≥ 1 мм: кромка ляжет на паз
    for (const auto& op : p.ops) {
        if (op.type != OpType::Groove || (op.face != PartFace::A && op.face != PartFace::B)) continue;
        const double L = op.alongU ? p.length : p.width;
        const int lo = op.alongU ? 0 : 2, hi = op.alongU ? 1 : 3;
        for (int i : {lo, hi}) {
            const bool reaches = i == lo ? op.start <= 0.5 : op.end >= L - 0.5;
            const EdgeBand* e = prj.edge(p.edges[size_t(i)]);
            if (reaches && e && e->thickness >= 1 - 1e-6)
                d.add(Severity::Warning, "edge.groove",
                      p.name + ": " + (op.purpose.empty() ? std::string("паз") : op.purpose) + " выходит на торец " + sideName[i] +
                          " с кромкой «" + e->name + "» — сделайте паз глухим или кромку тоньше",
                      p.id);
        }
    }
}

static void checkOperations(const Project& prj, const Part& p, Diagnostics& d) {
    const double minEdge = rule(prj, "hole.minEdgeDistance", 3), minRem = rule(prj, "hole.minRemaining", 3),
                 minSp = rule(prj, "hole.minSpacing", 2);
    const double L = p.length, W = p.width, T = p.thickness;
    for (size_t i = 0; i < p.ops.size(); ++i) {
        const Operation& op = p.ops[i];
        if (op.type != OpType::Hole) {
            if (!op.through && op.depth >= T - minRem)   // сквозной вырез (окно под стекло) — не паз
                d.add(Severity::Error, "ops.grooveDepth", p.name + ": паз глубиной " + mm(op.depth) + " мм в детали толщиной " + mm(T) + " мм", p.id);
            continue;
        }
        const double r = op.diameter / 2;
        const bool flat = op.face == PartFace::A || op.face == PartFace::B;
        if (flat) {
            if (!op.through && op.depth > T - minRem)
                d.add(Severity::Error, "ops.depth",
                      p.name + ": глухое отверстие Ø" + mm(op.diameter) + " глубиной " + mm(op.depth) + " мм оставляет меньше " +
                          mm(minRem) + " мм материала (толщина " + mm(T) + ")",
                      p.id);
            if (op.p1 - r < minEdge - 1e-6 || op.p1 + r > L - minEdge + 1e-6 || op.p2 - r < minEdge - 1e-6 ||
                op.p2 + r > W - minEdge + 1e-6)
                d.add(Severity::Error, "ops.edgeDistance",
                      p.name + ": " + op.purpose + " Ø" + mm(op.diameter) + " ближе " + mm(minEdge) + " мм к краю детали", p.id);
        } else {
            const double span = (op.face == PartFace::UMin || op.face == PartFace::UMax) ? W : L;
            if (op.p2 - r < 1 - 1e-6 || op.p2 + r > T - 1 + 1e-6)
                d.add(Severity::Error, "ops.edgeHoleThickness",
                      p.name + ": торцевое отверстие Ø" + mm(op.diameter) + " не помещается в толщину " + mm(T) + " мм", p.id);
            if (op.p1 - r < minEdge - 1e-6 || op.p1 + r > span - minEdge + 1e-6)
                d.add(Severity::Error, "ops.edgeDistance", p.name + ": торцевое отверстие ближе " + mm(minEdge) + " мм к краю", p.id);
            const double len = (op.face == PartFace::UMin || op.face == PartFace::UMax) ? L : W;
            if (op.depth > len - minRem)
                d.add(Severity::Error, "ops.depth", p.name + ": торцевое отверстие глубже детали", p.id);
        }
        // пересечения отверстий между собой
        for (size_t j = i + 1; j < p.ops.size(); ++j) {
            const Operation& o2 = p.ops[j];
            if (o2.type != OpType::Hole) continue;
            // стержень эксцентрика входит в корпус эксцентрика — так устроено соединение, это не конфликт
            if ((op.purpose == "эксцентрик" && o2.purpose == "стержень эксцентрика") ||
                (op.purpose == "стержень эксцентрика" && o2.purpose == "эксцентрик"))
                continue;
            Box3 a = operationBox(p, op), b = operationBox(p, o2);
            const bool sameFace = op.face == o2.face;
            const double dist = std::hypot(op.p1 - o2.p1, op.p2 - o2.p2);
            if (sameFace && dist < r + o2.diameter / 2 + minSp - 1e-6) {
                d.add(Severity::Error, "ops.holeConflict",
                      p.name + ": отверстия «" + op.purpose + "» и «" + o2.purpose + "» на одной грани ближе " + mm(minSp) +
                          " мм друг к другу",
                      p.id);
            } else if (!sameFace && a.intersects(b)) {
                d.add(Severity::Error, "ops.holeConflict",
                      p.name + ": отверстия «" + op.purpose + "» (" + faceName(op.face) + ") и «" + o2.purpose + "» (" +
                          faceName(o2.face) + ") пересекаются в теле детали",
                      p.id);
            }
        }
    }
}

std::vector<ExternalObject> roomObstacles(const Project& prj) {
    std::vector<ExternalObject> out;
    for (const auto& r : prj.rooms) {
        if (!r.visible) continue;
        for (const auto& w : roomWalls(r)) {
            if (!w.axisAligned) continue;  // наклонные стены: габарит неточен — проверяются на следующем шаге
            out.push_back({derivedId(r.id, "wall." + std::to_string(w.index)),
                           "Стена " + std::to_string(w.index + 1) + " (" + r.name + ")", w.box});
        }
        for (const auto& c : r.columns) out.push_back({c.id, c.name + " (" + r.name + ")", columnBox(r, c)});
    }
    return out;
}

Diagnostics runChecks(const Project& prj, const std::vector<GeneratedAssembly>& gen,
                      const std::vector<ExternalObject>& external0, const CheckOptions& opt) {
    Diagnostics d;
    std::vector<ExternalObject> external = external0;
    for (auto& o : roomObstacles(prj)) external.push_back(std::move(o));
    for (const auto& g : gen) d.append(g.diag);

    std::vector<std::pair<const Assembly*, Box3>> asmBoxes;
    for (const auto& g : gen) {
        const Assembly* a = prj.assembly(g.assemblyId);
        if (!a) continue;
        Box3 bb{{1e300, 1e300, 1e300}, {-1e300, -1e300, -1e300}};
        for (const auto& p : g.parts) {
            Box3 b = partBox(p);
            for (int i = 0; i < 3; ++i) { bb.lo[i] = std::min(bb.lo[i], b.lo[i]); bb.hi[i] = std::max(bb.hi[i], b.hi[i]); }
        }
        if (!g.parts.empty()) asmBoxes.push_back({a, toWorld(a->placement, bb)});

        // ---- пересечения деталей внутри сборки ----
        if (opt.geometry) {
            const size_t n = g.parts.size();
            std::vector<Box3> boxes(n);
            for (size_t i = 0; i < n; ++i) boxes[i] = partBox(g.parts[i]);
            for (size_t i = 0; i < n; ++i)
                for (size_t j = i + 1; j < n; ++j) {
                    if (!boxes[i].intersects(boxes[j], 1e-4)) continue;
                    if (g.joined(g.parts[i].id, g.parts[j].id)) continue;   // ус, вполдерева, шип-паз — перекрытие задумано
                    // допустимое зацепление: деталь входит в паз другой детали
                    const Box3 ov = boxes[i].intersection(boxes[j]);
                    bool inGroove = false;
                    for (auto [host, guest] : {std::pair<size_t, size_t>{i, j}, {j, i}}) {
                        (void)guest;
                        for (const auto& op : g.parts[host].ops)
                            if (op.type == OpType::Groove && operationBox(g.parts[host], op).contains(ov, 0.05)) inGroove = true;
                    }
                    if (inGroove) continue;
                    if (!shapesOverlap(g.parts[i], ov) || !shapesOverlap(g.parts[j], ov)) continue;
                    d.add(Severity::Error, "geom.overlap",
                          "Пересечение деталей «" + g.parts[i].name + "» и «" + g.parts[j].name + "» (" +
                              mm(ov.size()[0]) + "×" + mm(ov.size()[1]) + "×" + mm(ov.size()[2]) + " мм)",
                          g.parts[i].id, g.parts[j].id);
                }
            // зазоры между фасадами
            const double minGap = rule(prj, "door.minGap", 1);
            for (size_t i = 0; i < n; ++i)
                for (size_t j = i + 1; j < n; ++j) {
                    auto isF = [](PartRole r) { return r == PartRole::Door || r == PartRole::DrawerFront; };
                    if (!isF(g.parts[i].role) || !isF(g.parts[j].role)) continue;
                    // детали одного своего фасада (рамка, филёнка) — одно целое: зазор между ними не нужен
                    if (!g.parts[i].groupKey.empty() && g.parts[i].groupKey == g.parts[j].groupKey) continue;
                    const Box3 &a = boxes[i], &b = boxes[j];
                    const bool overlapZ = a.lo[2] < b.hi[2] && b.lo[2] < a.hi[2];
                    const bool overlapX = a.lo[0] < b.hi[0] && b.lo[0] < a.hi[0];
                    double gap = 1e9;
                    if (overlapZ) gap = std::max(a.lo[0] - b.hi[0], b.lo[0] - a.hi[0]);
                    else if (overlapX) gap = std::max(a.lo[2] - b.hi[2], b.lo[2] - a.hi[2]);
                    if (gap >= 0 && gap < minGap - 1e-6)
                        d.add(Severity::Warning, "geom.facadeGap",
                              "Зазор между «" + g.parts[i].name + "» и «" + g.parts[j].name + "» " + mm(gap) + " мм меньше " + mm(minGap) + " мм",
                              g.parts[i].id, g.parts[j].id);
                }
        }

        for (const auto& p : g.parts) {
            if (p.role == PartRole::Appliance) continue;   // техника — не из плиты
            if (opt.operations) checkOperations(prj, p, d);
            if (opt.machine) {
                const Material* m = prj.material(p.materialId);
                const CutSize cs = cutSize(prj, p);
                const double minSize = rule(prj, "part.minSize", 40);
                if (cs.length < minSize || cs.width < minSize)
                    d.add(Severity::Error, "machine.minSize",
                          p.name + ": заготовка " + mm(cs.length) + "×" + mm(cs.width) + " мм меньше минимума " + mm(minSize) + " мм", p.id);
                if (m) {
                    // столешница и стеновая панель — готовые заготовки по ширине: без обрезки краёв листа
                    const double trim = p.role == PartRole::Countertop || p.role == PartRole::WallPanel ? 0 : rule(prj, "cut.trim", 10);
                    const double SL = m->sheetLength - 2 * trim, SW = m->sheetWidth - 2 * trim;
                    const bool fits = (cs.length <= SL && cs.width <= SW) ||
                                      (!(m->hasGrain) && cs.length <= SW && cs.width <= SL);
                    if (!fits)
                        d.add(Severity::Error, "machine.sheet",
                              p.name + ": заготовка " + mm(cs.length) + "×" + mm(cs.width) + " мм не помещается в лист " +
                                  mm(m->sheetLength) + "×" + mm(m->sheetWidth) + " (поле " + mm(trim) + " мм" +
                                  (m->hasGrain ? ", поворот запрещён текстурой" : "") + ")",
                          p.id);
                }
            }
            if (opt.machine) checkEdges(prj, p, d);
            checkContourOps(p, d);
            if (opt.completeness) {
                const Material* m = prj.material(p.materialId);
                if (!m) d.add(Severity::Error, "data.partMaterial", p.name + ": нет материала", p.id);
                else if (m->pricePerM2 <= 0)
                    d.add(Severity::Warning, "data.price", "Материал «" + m->name + "» без цены — смета будет неполной", p.id);
                for (const auto& e : p.edges)
                    if (!e.empty() && !prj.edge(e)) d.add(Severity::Error, "data.edge", p.name + ": ссылка на несуществующую кромку", p.id);
            }
        }
    }

    // ---- проёмы помещения: данные и перекрытие окон/дверей мебелью ----
    for (const auto& r : prj.rooms) {
        if (!r.visible) continue;
        validateRoom(r, d);
        for (const auto& o : r.openings) {
            const OpeningFrame f = openingFrame(r, o);
            if (!f.valid) continue;
            for (const auto& [a, bb] : asmBoxes)
                if (bb.intersects(f.clearance, 0.5)) {
                    const bool door = o.kind != OpeningKind::Window;
                    d.add(door ? Severity::Error : Severity::Warning, door ? "room.doorBlocked" : "room.windowBlocked",
                          "Изделие «" + a->name + "» " + (door ? "загораживает " : "перекрывает ") +
                              (o.kind == OpeningKind::Window ? "окно" : o.kind == OpeningKind::Door ? "дверь" : "проём") +
                              " на стене " + std::to_string(o.wall + 1),
                          a->id, o.id);
                }
        }
    }

    // ---- потолок помещения ----
    if (opt.geometry) {
        for (const auto& [a, bb] : asmBoxes) {
            for (const auto& r : prj.rooms) {
                if (!r.visible || r.points.empty()) continue;
                double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
                for (const auto& p : r.points) { x0 = std::min(x0, p[0]); x1 = std::max(x1, p[0]); y0 = std::min(y0, p[1]); y1 = std::max(y1, p[1]); }
                const bool inside = bb.lo[0] < x1 && bb.hi[0] > x0 && bb.lo[1] < y1 && bb.hi[1] > y0;
                if (inside && bb.hi[2] > r.height + 0.5)
                    d.add(Severity::Error, "room.ceiling",
                          "Изделие «" + a->name + "» (" + mm(bb.hi[2]) + " мм) выше потолка «" + r.name + "» (" + mm(r.height) + " мм)", a->id);
            }
        }
    }

    // ---- пересечения сборок и внешних объектов ----
    if (opt.geometry) {
        std::map<Id, const GeneratedAssembly*> genOf;
        for (const auto& g : gen) genOf[g.assemblyId] = &g;
        // изделия одной кухни (ряд и его модули) стоят вплотную и через столешницу — сравниваем детали, а не габариты
        auto family = [](const Assembly* x, const Assembly* y) {
            return (x->type == AssemblyType::KitchenRow && y->kitchenRow == x->id) || (y->type == AssemblyType::KitchenRow && x->kitchenRow == y->id) ||
                   (!x->kitchenRow.empty() && x->kitchenRow == y->kitchenRow);
        };
        auto partsClash = [&](const Assembly* x, const Assembly* y) {
            const GeneratedAssembly* gx = genOf.count(x->id) ? genOf[x->id] : nullptr;
            const GeneratedAssembly* gy = genOf.count(y->id) ? genOf[y->id] : nullptr;
            if (!gx || !gy) return;
            for (const auto& p : gx->parts) {
                const Box3 bp = toWorld(x->placement, partBox(p));
                for (const auto& q : gy->parts) {
                    const Box3 bq = toWorld(y->placement, partBox(q));
                    if (!bp.intersects(bq, 0.5)) continue;
                    const Box3 ov = bp.intersection(bq);
                    bool inCut = false;   // мойка/варочная в вырезе столешницы
                    for (const auto& [host, hp] : {std::pair<const Part*, const Assembly*>{&p, x}, {&q, y}})
                        for (const auto& op : host->ops)
                            if (op.type == OpType::Groove && toWorld(hp->placement, operationBox(*host, op)).contains(ov, 0.5)) inCut = true;
                    if (inCut) continue;
                    d.add(Severity::Error, "geom.overlap",
                          "Пересечение «" + p.name + "» («" + x->name + "») и «" + q.name + "» («" + y->name + "»)", p.id, q.id);
                }
            }
        };
        for (size_t i = 0; i < asmBoxes.size(); ++i) {
            for (size_t j = i + 1; j < asmBoxes.size(); ++j) {
                if (!asmBoxes[i].second.intersects(asmBoxes[j].second, 0.5)) continue;
                if (family(asmBoxes[i].first, asmBoxes[j].first)) { partsClash(asmBoxes[i].first, asmBoxes[j].first); continue; }
                d.add(Severity::Error, "geom.asmOverlap",
                      "Изделия «" + asmBoxes[i].first->name + "» и «" + asmBoxes[j].first->name + "» пересекаются",
                      asmBoxes[i].first->id, asmBoxes[j].first->id);
            }
            for (const auto& e : external)
                if (asmBoxes[i].second.intersects(e.worldBox, 0.5))
                    d.add(Severity::Warning, "geom.external",
                          "Изделие «" + asmBoxes[i].first->name + "» пересекается с объектом «" + e.name + "»",
                          asmBoxes[i].first->id, e.id);
        }
    }

    // ---- открывание дверей и ящиков (консервативный габарит траектории) ----
    // изделия одной кухни (ряд со столешницей и цоколем, соседние модули) сравниваем по деталям, а не по габариту
    std::map<Id, const GeneratedAssembly*> genById;
    for (const auto& g : gen) genById[g.assemblyId] = &g;
    auto hitsParts = [&](const Assembly* self, const Assembly* other, const Box3& w) {
        const bool fam = (other->type == AssemblyType::KitchenRow && self->kitchenRow == other->id) ||
                         (!self->kitchenRow.empty() && self->kitchenRow == other->kitchenRow);
        if (!fam) return true;
        auto it = genById.find(other->id);
        if (it == genById.end()) return true;
        for (const auto& q : it->second->parts)
            if (w.intersects(toWorld(other->placement, partBox(q)), 0.5)) return true;
        return false;
    };
    if (opt.opening) {
        for (const auto& g : gen) {
            const Assembly* a = prj.assembly(g.assemblyId);
            if (!a) continue;
            for (const auto& p : g.parts) {
                Box3 sweep;
                if (p.role == PartRole::Door) {
                    // дверь поворачивается на 90° наружу: занимает квадрат length × length перед корпусом
                    Box3 b = partBox(p);
                    sweep.lo = {b.lo[0], b.lo[1] - p.length, b.lo[2]};
                    sweep.hi = {b.hi[0], b.lo[1], b.hi[2]};
                } else if (p.role == PartRole::DrawerFront) {
                    Box3 b = partBox(p);
                    double runner = 0;
                    for (const auto& h : g.hardware) if (h.kind == HardwareKind::Runner) runner = std::max(runner, h.length);
                    sweep.lo = {b.lo[0], b.lo[1] - runner, b.lo[2]};
                    sweep.hi = {b.hi[0], b.lo[1], b.hi[2]};
                } else continue;
                const Box3 w = toWorld(a->placement, sweep);
                for (const auto& [other, ob] : asmBoxes)
                    if (other->id != a->id && w.intersects(ob, 0.5) && hitsParts(a, other, w))
                        d.add(Severity::Warning, "open.collision",
                              "«" + p.name + "» («" + a->name + "») при открывании задевает изделие «" + other->name + "»", p.id, other->id);
                for (const auto& e : external)
                    if (w.intersects(e.worldBox, 0.5))
                        d.add(Severity::Warning, "open.collision",
                              "«" + p.name + "» («" + a->name + "») при открывании задевает объект «" + e.name + "»", p.id, e.id);
            }
            // дверь у стены или соседнего изделия со стороны петель откроется меньше чем на 90°:
            // при открывании полотно уходит за край корпуса на свою толщину плюс ручку
            for (const auto& p : g.parts) {
                if (p.role != PartRole::Door) continue;
                int l = 0, r = 0, cups = 0;
                for (const auto& o : p.ops)
                    if (o.purpose == "чашка петли") { ++cups; (o.p1 < p.length / 2 ? l : r)++; }
                if (!cups) continue;
                bool top = false;
                for (const auto& o : p.ops) top |= o.purpose == "чашка петли" && o.p2 > p.width * 0.8 && o.p1 > 60 && o.p1 < p.length - 60;
                if (top) continue;   // откидной
                const bool left = l >= r;
                const Box3 b = partBox(p);
                const double reach = p.thickness + 35;
                Box3 zone;
                zone.lo = {left ? b.lo[0] - reach : b.hi[0], b.lo[1] - reach, b.lo[2]};
                zone.hi = {left ? b.lo[0] : b.hi[0] + reach, b.lo[1], b.hi[2]};
                const Box3 w = toWorld(a->placement, zone);
                for (const auto& [other, ob] : asmBoxes)
                    if (other->id != a->id && w.intersects(ob, 0.5) && hitsParts(a, other, w))
                        d.add(Severity::Warning, "open.hinge",
                              "«" + p.name + "» («" + a->name + "») откроется меньше чем на 90°: со стороны петель мешает «" + other->name + "»",
                              p.id, other->id);
                for (const auto& e : external)
                    if (w.intersects(e.worldBox, 0.5))
                        d.add(Severity::Warning, "open.hinge",
                              "«" + p.name + "» («" + a->name + "») откроется меньше чем на 90°: со стороны петель мешает «" + e.name + "»", p.id, e.id);
            }
        }
    }
    return d;
}

}  // namespace f3d
