#include "furniture/Joints.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace f3d {

PartFrame partFrame(const Part& p) {
    PartFrame f;
    const auto e = p.extent();
    f.lo[0] = p.x0; f.lo[1] = p.y0; f.lo[2] = p.z0;
    for (int k = 0; k < 3; ++k) f.hi[k] = f.lo[k] + e[size_t(k)];
    switch (p.orient) {
        case PanelOrient::Horizontal: f.u = 0; f.v = 1; f.w = 2; break;
        case PanelOrient::Frontal: f.u = 0; f.v = 2; f.w = 1; break;
        case PanelOrient::Vertical: f.u = 1; f.v = 2; f.w = 0; break;
    }
    return f;
}

namespace {

std::string mm(double v) {
    char b[32];
    std::snprintf(b, sizeof b, std::fabs(v - std::round(v)) < 0.05 ? "%.0f" : "%.1f", v);
    return b;
}

// Детали, которые соединяются крепежом: всё, кроме задних стенок (в пазу/на гвоздях), фасадов (петли/направляющие),
// днищ ящиков (в пазу) и съёмных полок (на полкодержателях). Свои детали — соединяются.
bool joinable(const Part& p) {
    if (p.custom) return true;
    switch (p.role) {
        case PartRole::Back: case PartRole::Door: case PartRole::DrawerFront: case PartRole::Glass: case PartRole::Appliance:
        case PartRole::Countertop: case PartRole::WallPanel: case PartRole::Filler: case PartRole::DrawerBottom: case PartRole::Shelf: return false;
        default: return true;
    }
}

std::vector<double> positions(double len, double edgeOffset, double pitch) {
    std::vector<double> out;
    if (len <= 2 * edgeOffset) { out.push_back(len / 2); return out; }
    double span = len - 2 * edgeOffset;
    // короткая деталь (лоб ящика ~100 мм): два крепежа впритык друг к другу бессмысленны — ставим на четвертях
    if (span < 32) return {len / 4, len - len / 4};
    const int n = std::max(2, int(std::ceil(span / pitch - 1e-9)) + 1);
    for (int i = 0; i < n; ++i) out.push_back(edgeOffset + span * i / (n - 1));
    return out;
}

// Точка в координатах изделия → координаты отверстия на грани детали
struct Spot { PartFace face; double p1, p2; };
Spot toFace(const Part& p, const PartFrame& f, PartFace face, const double pt[3]) {
    const double u = pt[f.u] - f.lo[f.u], v = pt[f.v] - f.lo[f.v], w = pt[f.w] - f.lo[f.w];
    switch (face) {
        case PartFace::A: case PartFace::B: return {face, u, v};
        case PartFace::UMin: case PartFace::UMax: return {face, v, w};
        case PartFace::VMin: case PartFace::VMax: return {face, u, w};
    }
    (void)p;
    return {face, u, v};
}

// Грань детали, лежащая в плоскости контакта по оси k (hi — верхняя сторона по оси)
PartFace contactFace(const PartFrame& f, int k, bool hi) {
    if (k == f.w) return hi ? PartFace::A : PartFace::B;
    if (k == f.u) return hi ? PartFace::UMax : PartFace::UMin;
    return hi ? PartFace::VMax : PartFace::VMin;
}

// Ось отверстия в локальных координатах детали (u, v, w): вход и конец
struct Seg { double a[3], b[3]; };
Seg holeSeg(const Part& p, PartFace face, double p1, double p2, double depth) {
    const double L = p.length, W = p.width, T = p.thickness;
    Seg s{};
    double dir[3] = {0, 0, 0};
    switch (face) {
        case PartFace::A: s.a[0] = p1; s.a[1] = p2; s.a[2] = T; dir[2] = -1; break;
        case PartFace::B: s.a[0] = p1; s.a[1] = p2; s.a[2] = 0; dir[2] = 1; break;
        case PartFace::UMin: s.a[0] = 0; s.a[1] = p1; s.a[2] = p2; dir[0] = 1; break;
        case PartFace::UMax: s.a[0] = L; s.a[1] = p1; s.a[2] = p2; dir[0] = -1; break;
        case PartFace::VMin: s.a[0] = p1; s.a[1] = 0; s.a[2] = p2; dir[1] = 1; break;
        case PartFace::VMax: s.a[0] = p1; s.a[1] = W; s.a[2] = p2; dir[1] = -1; break;
    }
    for (int k = 0; k < 3; ++k) s.b[k] = s.a[k] + dir[k] * depth;
    return s;
}
// Кратчайшее расстояние между отрезками
double segDist(const Seg& s1, const Seg& s2) {
    double d1[3], d2[3], r[3];
    for (int k = 0; k < 3; ++k) { d1[k] = s1.b[k] - s1.a[k]; d2[k] = s2.b[k] - s2.a[k]; r[k] = s1.a[k] - s2.a[k]; }
    auto dot = [](const double* x, const double* y) { return x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; };
    const double a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r);
    double sc = 0, tc = 0;
    if (a <= 1e-12 && e <= 1e-12) { sc = tc = 0; }
    else if (a <= 1e-12) { sc = 0; tc = std::clamp(f / e, 0.0, 1.0); }
    else {
        const double c = dot(d1, r);
        if (e <= 1e-12) { tc = 0; sc = std::clamp(-c / a, 0.0, 1.0); }
        else {
            const double b = dot(d1, d2), den = a * e - b * b;
            sc = den > 1e-12 ? std::clamp((b * f - c * e) / den, 0.0, 1.0) : 0.0;
            tc = (b * sc + f) / e;
            if (tc < 0) { tc = 0; sc = std::clamp(-c / a, 0.0, 1.0); }
            else if (tc > 1) { tc = 1; sc = std::clamp((b - c) / a, 0.0, 1.0); }
        }
    }
    double q = 0;
    for (int k = 0; k < 3; ++k) { const double x = r[k] + d1[k] * sc - d2[k] * tc; q += x * x; }
    return std::sqrt(q);
}
// Новое отверстие встречается в теле детали с уже имеющимися (объёмная проверка осей с радиусами)
bool clashes(const Part& p, PartFace face, double p1, double p2, double d, double depth, bool through) {
    const Seg s = holeSeg(p, face, p1, p2, through ? p.thickness : depth);
    for (const auto& o : p.ops) {
        if (o.type != OpType::Hole) continue;
        const Seg t = holeSeg(p, o.face, o.p1, o.p2, o.through ? p.thickness : o.depth);
        if (segDist(s, t) < (o.diameter + d) / 2 + 2.5) return true;   // как в проверке: стенка между отверстиями не меньше 2 мм
    }
    return false;
}

}  // namespace

void applyJoints(const Project& prj, const Assembly& a, GeneratedAssembly& g, std::vector<JointInfo>* out) {
    auto slotDef = [&](const char* slot) -> const HardwareDef* {
        const Id id = prj.hardwareSlot(a, slot);
        return id.empty() ? nullptr : prj.hardwareDef(id);
    };
    auto rule = [&](const char* k, double def) {
        auto it = prj.rules.find(k);
        return it == prj.rules.end() ? def : it->second.value;
    };
    // тип соединения корпуса — по позиции в слоте «Крепёж корпуса»
    const HardwareDef* fd = slotDef("confirmat");
    const HwCategory type = fd && (fd->category == HwCategory::Cam || fd->category == HwCategory::Dowel) ? fd->category : HwCategory::Confirmat;
    const HardwareDef* dowelDef = type == HwCategory::Dowel ? fd : slotDef("dowel");
    auto fp = [&](const char* key, const char* ruleKey, double def) { return fd ? fd->p(key) : rule(ruleKey, def); };
    const double edgeOffset = fp("edgeOffset", "confirmat.edgeOffset", 50), pitch = fp("pitch", "confirmat.pitch", 300);
    const bool camOutsideM = prj.methodOf(a).camOutside;
    // крепёж по позициям каталога: ключ — категория + позиция; у позиции по умолчанию прежний ключ («hw.confirmat»)
    struct Count { HwCategory cat; const HardwareDef* def; int n = 0; };
    std::map<std::string, Count> counts;
    auto countUp = [&](HwCategory cat, const HardwareDef* def, bool isDefault) {
        const char* base = cat == HwCategory::Cam ? "cam" : cat == HwCategory::Dowel ? "dowel" : "confirmat";
        const std::string key = std::string(base) + (isDefault || !def ? "" : "." + def->id);
        Count& c = counts[key];
        c.cat = cat;
        c.def = def;
        ++c.n;
    };
    auto firstOf = [&](HwCategory cat) -> const HardwareDef* {
        for (const auto& h : prj.hardware) if (h.category == cat) return &h;
        return nullptr;
    };
    // габарит изделия — чтобы знать, где «внутри» (для корпусов эксцентриков)
    double alo[3] = {1e18, 1e18, 1e18}, ahi[3] = {-1e18, -1e18, -1e18};
    for (const auto& p : g.parts) {
        const PartFrame f = partFrame(p);
        for (int k = 0; k < 3; ++k) { alo[k] = std::min(alo[k], f.lo[k]); ahi[k] = std::max(ahi[k], f.hi[k]); }
    }
    int confirmats = 0, cams = 0, dowels = 0;
    const double tol = 0.5;
    const size_t n = g.parts.size();
    for (size_t i = 0; i < n; ++i)
        for (size_t j = 0; j < n; ++j) {
            if (i == j) continue;
            Part& F = g.parts[i];  // пласть
            Part& E = g.parts[j];  // торец
            if (!joinable(F) || !joinable(E)) continue;
            if (g.joined(F.id, E.id)) continue;   // столярное соединение — без крепежа
            const PartFrame ff = partFrame(F), fe = partFrame(E);
            for (int k = 0; k < 3; ++k) {
                bool eHi;  // торец E — на верхней стороне по оси k?
                if (std::fabs(ff.lo[k] - fe.hi[k]) < tol) eHi = true;
                else if (std::fabs(ff.hi[k] - fe.lo[k]) < tol) eHi = false;
                else continue;
                if (k != ff.w || k == fe.w) continue;  // нужен стык «торец E в пласть F»
                // направление шва — ось, не совпадающая ни с нормалью контакта, ни с толщиной E
                const int line = 3 - k - fe.w;
                const double lo = std::max(ff.lo[line], fe.lo[line]), hi = std::min(ff.hi[line], fe.hi[line]);
                const double thLo = std::max(ff.lo[fe.w], fe.lo[fe.w]), thHi = std::min(ff.hi[fe.w], fe.hi[fe.w]);
                if (hi - lo < 5 || thHi - thLo < E.thickness - 0.5) continue;  // касание углом или краем
                const double len = hi - lo;
                JointInfo info;
                info.facePartId = F.id;
                info.edgePartId = E.id;
                info.type = type;
                info.length = len;
                info.key = "joint:" + F.roleKey + "|" + E.roleKey;
                // замена на этом стыке: тип, позиция каталога, число штук, сторона эксцентрика, удалённые
                const JointOverride* ov = nullptr;
                if (auto it = a.jointOverrides.find(info.key); it != a.jointOverrides.end()) ov = &it->second;
                info.overridden = ov && !ov->empty();
                if (ov && ov->type == 0) {   // без крепежа (на клей, на уголках — своими силами)
                    info.type = HwCategory::Other;
                    g.diag.add(Severity::Info, "joint.none", "Стык «" + E.name + "» — «" + F.name + "»: крепёж убран вручную", E.id);
                    if (out) out->push_back(info);
                    continue;
                }
                const HwCategory jtype = ov && ov->type > 0 ? HwCategory(ov->type) : type;
                const HardwareDef* jfd = nullptr;
                if (const HardwareDef* d = ov ? prj.hardwareDef(ov->defId) : nullptr; d && d->category == jtype) jfd = d;
                else if (jtype == type) jfd = fd;
                else jfd = firstOf(jtype);
                const bool jDefault = jfd == fd;
                if ((jtype == HwCategory::Cam || jtype == HwCategory::Dowel) && !jfd) {
                    g.diag.add(Severity::Warning, "joint.def", "Стык «" + E.name + "» — «" + F.name + "»: в каталоге нет позиции «" +
                                                                   hwCategoryName(jtype) + "» — крепёж не поставлен", E.id);
                    if (out) out->push_back(info);
                    continue;
                }
                const HardwareDef* jDowel = jtype == HwCategory::Dowel ? jfd : (dowelDef ? dowelDef : (jtype == HwCategory::Cam ? slotDef("dowel") : nullptr));
                auto jp = [&](const char* key, const char* ruleKey, double def) { return jfd ? jfd->p(key) : rule(ruleKey, def); };
                info.type = jtype;
                info.defId = jfd ? jfd->id : Id{};
                const bool camOut = ov && ov->housing >= 0 ? ov->housing == 1 : camOutsideM;
                info.camOutside = camOut;
                if (len < 30) {
                    g.diag.add(Severity::Warning, "joint.short", "Стык «" + E.name + "» — «" + F.name + "» короче 30 мм: крепёж не поставлен", E.id);
                    if (out) out->push_back(info);
                    continue;
                }
                const double plane = eHi ? fe.hi[k] : fe.lo[k];
                const double mid = fe.lo[fe.w] + E.thickness / 2;
                const PartFace eFace = contactFace(fe, k, eHi);
                const PartFace fIn = contactFace(ff, k, !eHi);              // пласть F со стороны E
                const PartFace fOut = fIn == PartFace::A ? PartFace::B : PartFace::A;  // наружная (вход конфирмата)
                // корпус эксцентрика — на пласти E, обращённой внутрь изделия
                const bool inPos = (fe.lo[fe.w] + fe.hi[fe.w]) / 2 < (alo[fe.w] + ahi[fe.w]) / 2;
                const PartFace inner = inPos ? PartFace::A : PartFace::B;
                const PartFace housingFace = camOut ? (inner == PartFace::A ? PartFace::B : PartFace::A) : inner;
                const std::string base = "joint." + F.roleKey + "." + E.roleKey + "." + std::to_string(k);
                auto addHole = [&](Part& p, const PartFrame& f, const std::string& key, PartFace face, const double pt[3], double d,
                                   double depth, bool through, const char* purpose) {
                    const Spot s = toFace(p, f, face, pt);
                    Operation op;
                    op.id = derivedId(p.id, key);
                    op.type = OpType::Hole;
                    op.face = face;
                    op.p1 = s.p1;
                    op.p2 = s.p2;
                    op.diameter = d;
                    op.depth = through ? p.thickness : depth;
                    op.through = through;
                    op.purpose = purpose;
                    p.ops.push_back(op);
                };
                // свободное место вдоль шва: исходная позиция, затем ±16, ±32 мм
                auto place = [&](double pos, double dF, double depthF, bool thrF, PartFace faceF, double dE, double depthE) {
                    for (double dv : {0.0, 16.0, -16.0, 32.0, -32.0, 48.0, -48.0}) {
                        const double q = pos + dv;
                        if (q < lo + 8 || q > hi - 8) continue;
                        double pt[3];
                        pt[k] = plane; pt[line] = q; pt[fe.w] = mid;
                        const Spot sf = toFace(F, ff, faceF, pt), se = toFace(E, fe, eFace, pt);
                        if (!clashes(F, faceF, sf.p1, sf.p2, dF, depthF, thrF) && !clashes(E, eFace, se.p1, se.p2, dE, depthE, false)) return q;
                    }
                    return pos;
                };
                const double jEO = std::min(jp("edgeOffset", "confirmat.edgeOffset", 50), len / 2), jPitch = jp("pitch", "confirmat.pitch", pitch);
                std::vector<double> ps;
                if (ov && ov->count > 0) {   // своё число штук — равномерно между отступами от краёв
                    const int cnt = ov->count;
                    if (cnt == 1 || len <= 2 * jEO) ps.push_back(len / 2);
                    else for (int q = 0; q < cnt; ++q) ps.push_back(jEO + (len - 2 * jEO) * q / (cnt - 1));
                } else {
                    ps = positions(len, jEO, jPitch);
                }
                for (size_t m = 0; m < ps.size(); ++m) {
                    const std::string key = base + "." + std::to_string(m);
                    info.at.push_back(ps[m]);
                    const bool gone = ov && ov->removed.count(int(m));
                    info.removed.push_back(gone);
                    if (gone) continue;
                    if (jtype == HwCategory::Confirmat) {
                        const double q = place(lo + ps[m], jp("faceDiameter", "confirmat.faceDiameter", 7), 0, true, fOut,
                                               jp("edgeDiameter", "confirmat.edgeDiameter", 5), jp("edgeDepth", "confirmat.edgeDepth", 50));
                        double pt[3]; pt[k] = plane; pt[line] = q; pt[fe.w] = mid;
                        addHole(F, ff, key, fOut, pt, jp("faceDiameter", "confirmat.faceDiameter", 7), 0, true, "конфирмат");
                        addHole(E, fe, key, eFace, pt, jp("edgeDiameter", "confirmat.edgeDiameter", 5),
                                jp("edgeDepth", "confirmat.edgeDepth", 50), false, "конфирмат");
                        ++confirmats;
                        countUp(HwCategory::Confirmat, jfd, jDefault);
                    } else if (jtype == HwCategory::Cam) {
                        const double q = place(lo + ps[m], jfd->p("boltDiameter"), jfd->p("boltDepth"), false, fIn, jfd->p("edgeDiameter"), jfd->p("edgeDepth"));
                        double pt[3]; pt[k] = plane; pt[line] = q; pt[fe.w] = mid;
                        addHole(F, ff, key + ".bolt", fIn, pt, jfd->p("boltDiameter"), jfd->p("boltDepth"), false, "стержень эксцентрика");
                        addHole(E, fe, key + ".rod", eFace, pt, jfd->p("edgeDiameter"), jfd->p("edgeDepth"), false, "стержень эксцентрика");
                        double hp[3] = {pt[0], pt[1], pt[2]};
                        hp[k] += eHi ? -jfd->p("housingOffset") : jfd->p("housingOffset");  // внутрь детали E
                        addHole(E, fe, key + ".cam", housingFace, hp, jfd->p("housingDiameter"), jfd->p("housingDepth"), false, "эксцентрик");
                        ++cams;
                        countUp(HwCategory::Cam, jfd, jDefault);
                        // шкант рядом — фиксирует положение
                        if (jDowel) {
                            const double dd = jDowel->p("diameter");
                            bool placed = false;
                            for (double dv : {32.0, -32.0, 48.0, -48.0, 24.0, -24.0}) {
                                const double dq = q + dv;
                                if (dq < lo + 8 || dq > hi - 8) continue;
                                double dp[3] = {pt[0], pt[1], pt[2]};
                                dp[line] = dq;
                                const Spot sf = toFace(F, ff, fIn, dp), se = toFace(E, fe, eFace, dp);
                                if (clashes(F, fIn, sf.p1, sf.p2, dd, jDowel->p("faceDepth"), false) ||
                                    clashes(E, eFace, se.p1, se.p2, dd, jDowel->p("edgeDepth"), false))
                                    continue;
                                addHole(F, ff, key + ".dowel", fIn, dp, dd, jDowel->p("faceDepth"), false, "шкант");
                                addHole(E, fe, key + ".dowel", eFace, dp, dd, jDowel->p("edgeDepth"), false, "шкант");
                                ++dowels;
                                countUp(HwCategory::Dowel, jDowel, jDowel == dowelDef);
                                placed = true;
                                break;
                            }
                            if (!placed && len >= 100)
                                g.diag.add(Severity::Info, "joint.dowel", "Стык «" + E.name + "» — «" + F.name + "»: нет места для шканта рядом с эксцентриком", E.id);
                        }
                    } else {  // только шканты (на клей)
                        const double q = place(lo + ps[m], jfd->p("diameter"), jfd->p("faceDepth"), false, fIn, jfd->p("diameter"), jfd->p("edgeDepth"));
                        double pt[3]; pt[k] = plane; pt[line] = q; pt[fe.w] = mid;
                        addHole(F, ff, key, fIn, pt, jfd->p("diameter"), jfd->p("faceDepth"), false, "шкант");
                        addHole(E, fe, key, eFace, pt, jfd->p("diameter"), jfd->p("edgeDepth"), false, "шкант");
                        ++dowels;
                        countUp(HwCategory::Dowel, jfd, jDefault);
                    }
                    ++info.fasteners;
                }
                if (out) out->push_back(info);
            }
        }

    // ---------- полкодержатели: под фактическое положение съёмных полок ----------
    const HardwareDef* sp = slotDef("shelfPin");
    const double spD0 = sp ? sp->p("diameter") : rule("shelfpin.diameter", 5), spDepth0 = sp ? sp->p("depth") : rule("shelfpin.depth", 10);
    const double spEO = rule("shelfpin.edgeOffset", 37);
    int pins = 0;
    std::map<const HardwareDef*, int> otherPins;   // полкодержатели, заменённые у отдельных полок
    for (size_t i = 0; i < n; ++i) {
        const Part& sh = g.parts[i];
        if (sh.role != PartRole::Shelf || sh.custom) continue;
        // замена у этой полки: без полкодержателей или другая позиция каталога
        const JointOverride* pov = nullptr;
        if (auto it = a.jointOverrides.find("pins:" + sh.roleKey); it != a.jointOverrides.end()) pov = &it->second;
        if (pov && pov->type == 0) {
            g.diag.add(Severity::Info, "shelf.noPins", "«" + sh.name + "»: полкодержатели убраны вручную", sh.id);
            continue;
        }
        const HardwareDef* pd = pov ? prj.hardwareDef(pov->defId) : nullptr;
        if (pd && pd->category != HwCategory::ShelfPin) pd = nullptr;
        const double spD = pd ? pd->p("diameter") : spD0, spDepth = pd ? pd->p("depth") : spDepth0;
        const PartFrame fs = partFrame(sh);
        const double z = fs.lo[2] - spD / 2 - 1;
        for (int side = 0; side < 2; ++side) {
            // стенка рядом с торцом полки (зазор до 5 мм), покрывающая полку по глубине и высоте
            int best = -1;
            double bestGap = 5.01;
            for (size_t j = 0; j < n; ++j) {
                const Part& w = g.parts[j];
                if (w.orient != PanelOrient::Vertical || w.role == PartRole::DrawerSide || j == i) continue;
                const PartFrame fw = partFrame(w);
                const double gap = side == 0 ? fs.lo[0] - fw.hi[0] : fw.lo[0] - fs.hi[0];
                if (gap < -0.01 || gap >= bestGap) continue;
                if (fw.lo[2] > z - spD || fw.hi[2] < z + spD || fw.lo[1] > fs.lo[1] + spEO || fw.hi[1] < fs.hi[1] - spEO) continue;
                bestGap = gap;
                best = int(j);
            }
            if (best < 0) {
                g.diag.add(Severity::Warning, "shelf.support", "«" + sh.name + "»: нет стенки " + (side == 0 ? "слева" : "справа") +
                                                                   " для полкодержателей (полка сдвинута?)", sh.id);
                continue;
            }
            Part& w = g.parts[size_t(best)];
            const PartFrame fw = partFrame(w);
            const PartFace face = side == 0 ? PartFace::A : PartFace::B;  // пласть стенки, обращённая к полке
            for (int e = 0; e < 2; ++e) {
                const double y0 = e == 0 ? fs.lo[1] + spEO : fs.hi[1] - spEO;
                double y = y0;
                for (double dv : {0.0, 32.0, -32.0, 64.0, -64.0}) {  // соседнее отверстие системы 32, если занято
                    const double yy = y0 + (e == 0 ? dv : -dv);
                    if (yy < fs.lo[1] + 8 || yy > fs.hi[1] - 8) continue;
                    if (!clashes(w, face, yy - fw.lo[1], z - fw.lo[2], spD, spDepth, false)) { y = yy; break; }
                }
                Operation op;
                op.id = derivedId(w.id, "pin." + sh.roleKey + "." + std::to_string(e));  // без «лево/право» — устойчиво к зеркалу
                op.type = OpType::Hole;
                op.face = face;
                op.p1 = y - fw.lo[1];
                op.p2 = z - fw.lo[2];
                op.diameter = spD;
                op.depth = spDepth;
                op.purpose = "полкодержатель";
                w.ops.push_back(op);
                if (pd && pd != sp) ++otherPins[pd];
                else ++pins;
            }
        }
    }

    // ---------- фурнитура: крепёж и полкодержатели ----------
    auto hw = [&](HardwareKind kind, const char* key, const HardwareDef* d, const char* fallback, int qty) {
        if (qty <= 0) return;
        HardwareItem h;
        h.id = derivedId(a.id, std::string("hw.") + key);
        h.kind = kind;
        h.quantity = qty;
        h.name = d ? d->name : fallback;
        h.article = d ? d->article : "";
        h.defId = d ? d->id : Id{};
        h.price = d ? d->price : 0;
        g.hardware.push_back(h);
    };
    for (const auto& [key, c] : counts) {
        const char* fallback = c.cat == HwCategory::Cam ? "Эксцентриковая стяжка" : c.cat == HwCategory::Dowel ? "Шкант 8×30" : "Конфирмат 7×50";
        const HardwareDef* d = c.def && c.def->category == c.cat ? c.def : nullptr;
        hw(HardwareKind::Confirmat, key.c_str(), d, fallback, c.n);
    }
    hw(HardwareKind::ShelfPin, "shelfpin", sp, "Полкодержатель 5 мм", pins);
    for (const auto& [d, q] : otherPins) hw(HardwareKind::ShelfPin, ("shelfpin." + d->id).c_str(), d, "Полкодержатель", q);
    if (confirmats + cams + dowels > 0) {
        std::string s = "Соединения: ";
        if (confirmats) s += "конфирматов " + std::to_string(confirmats) + " ";
        if (cams) s += "эксцентриков " + std::to_string(cams) + " ";
        if (dowels) s += "шкантов " + std::to_string(dowels) + " ";
        g.notes.push_back(s + "· полкодержателей " + std::to_string(pins));
    }
    (void)mm;
}

void applyManualOps(const Assembly& a, GeneratedAssembly& g) {
    for (auto& p : g.parts) {
        auto it = a.overrides.find(p.roleKey);
        if (it == a.overrides.end()) continue;
        const PartOverride& e = it->second;
        if (e.opsRemoved.empty() && e.opsAdded.empty()) continue;
        p.ops.erase(std::remove_if(p.ops.begin(), p.ops.end(), [&](const Operation& o) {
            return std::find(e.opsRemoved.begin(), e.opsRemoved.end(), o.id) != e.opsRemoved.end();
        }), p.ops.end());
        for (const auto& o : e.opsAdded) p.ops.push_back(o);
        p.edited = true;
    }
    for (const auto& c : a.customParts) (void)c;
}

}  // namespace f3d
