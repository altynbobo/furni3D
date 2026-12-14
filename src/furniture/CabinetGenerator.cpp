#include "CabinetGenerator.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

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

// Равномерные позиции крепежа по длине: крайние — на отступе от края, шаг не больше pitch.
std::vector<double> fastenerPositions(double len, double edgeOffset, double pitch) {
    std::vector<double> out;
    if (len <= 2 * edgeOffset) { out.push_back(len / 2); return out; }
    const double span = len - 2 * edgeOffset;
    int n = std::max(2, int(std::ceil(span / pitch - 1e-9)) + 1);
    for (int i = 0; i < n; ++i) out.push_back(edgeOffset + span * i / (n - 1));
    return out;
}

struct Ctx {
    const Project& prj;
    Assembly& a;
    GeneratedAssembly& g;
    double rule(const char* k) const {
        auto it = prj.rules.find(k);
        return it == prj.rules.end() ? 0.0 : it->second.value;
    }
    Part& addPart(const std::string& key, PartRole role, const std::string& name, const char* matSlot,
                  PanelOrient o, double x0, double y0, double z0, double len, double wid) {
        Part p;
        p.id = derivedId(a.id, key);
        p.roleKey = key;
        p.role = role;
        p.name = name;
        p.assemblyId = a.id;
        auto it = a.materialSlots.find(matSlot);
        p.materialId = it == a.materialSlots.end() ? Id{} : it->second;
        const Material* m = prj.material(p.materialId);
        p.thickness = m ? m->thickness : 16;
        // Текстура по мебельному обычаю: у вертикальных деталей и дверей — по высоте,
        // у горизонтальных, ящичных фасадов и цоколя — по ширине изделия (ось X)
        p.grainAlongLength = !(o == PanelOrient::Vertical || (o == PanelOrient::Frontal && role == PartRole::Door));
        p.orient = o;
        p.x0 = x0; p.y0 = y0; p.z0 = z0;
        p.length = len; p.width = wid;
        g.parts.push_back(p);
        return g.parts.back();
    }
    Id edge(const char* slot) const {
        auto it = a.edgeSlots.find(slot);
        return it == a.edgeSlots.end() ? Id{} : it->second;
    }
    void hole(Part& p, const std::string& key, PartFace f, double p1, double p2, double d, double depth, bool through,
              const char* purpose) {
        Operation op;
        op.id = derivedId(p.id, key);
        op.type = OpType::Hole; op.face = f; op.p1 = p1; op.p2 = p2; op.diameter = d; op.depth = depth;
        op.through = through; op.purpose = purpose;
        p.ops.push_back(op);
    }
    // Свободное место для отверстия в пласти стенки: если с обратной стороны (или рядом на той же пласти)
    // уже есть отверстие, с которым новое встретится в толще плиты, берём соседнее отверстие системы 32.
    double freeU(const Part& w, PartFace face, double u, double v, double d, double depth, double uMin, double uMax) const {
        const PartFace opp = face == PartFace::A ? PartFace::B : PartFace::A;
        for (double du : {0.0, 32.0, -32.0, 64.0, -64.0, 96.0, -96.0}) {
            const double uu = u + du;
            if (uu < uMin || uu > uMax) continue;
            bool ok = true;
            for (const auto& o : w.ops) {
                if (o.type != OpType::Hole) continue;
                const double dist = std::hypot(o.p1 - uu, o.p2 - v), touch = (o.diameter + d) / 2 + 1;
                if (o.face == face && dist < touch) ok = false;
                if (o.face == opp && dist < touch && (o.through || o.depth + depth > w.thickness - 1)) ok = false;
            }
            if (ok) return uu;
        }
        return u;
    }
    // позиция каталога, выбранная в изделии для назначения (слота); нет — размеры из правил
    const HardwareDef* def(const char* slot) const {
        auto it = a.hardwareSlots.find(slot);
        return it == a.hardwareSlots.end() ? nullptr : prj.hardwareDef(it->second);
    }
    double hp(const char* slot, const char* key, const char* ruleKey) const {
        const HardwareDef* d = def(slot);
        return d ? d->p(key) : rule(ruleKey);
    }
    void hw(HardwareKind k, const std::string& key, const std::string& name, const std::string& art, const Id& host,
            int qty, double len = 0, const char* slot = nullptr) {
        HardwareItem h;
        h.id = derivedId(a.id, "hw." + key);
        h.kind = k; h.name = name; h.article = art; h.hostPartId = host; h.quantity = qty; h.length = len;
        if (const HardwareDef* d = slot ? def(slot) : nullptr) {
            h.defId = d->id;
            h.price = d->price;
            h.name = d->name + (len > 0 ? " " + std::to_string(int(std::lround(len))) + " мм" : "");
            h.article = d->article;
        }
        g.hardware.push_back(h);
    }
};

}  // namespace

Expression::Resolver makeResolver(const Project& prj, const Assembly& a) {
    return [&prj, &a](const std::string& name, double& out) -> bool {
        if (name.rfind("rule.", 0) == 0) {
            auto it = prj.rules.find(name.substr(5));
            if (it == prj.rules.end()) return false;
            out = it->second.value;
            return true;
        }
        static const std::pair<const char*, const char*> slots[] = {
            {"tBody", "body"}, {"tBack", "back"}, {"tFacade", "facade"}, {"tDrawerBox", "drawerBox"},
            {"tDrawerBottom", "drawerBottom"}};
        for (const auto& s : slots) {
            if (name == s.first) {
                auto it = a.materialSlots.find(s.second);
                const Material* m = it == a.materialSlots.end() ? nullptr : prj.material(it->second);
                if (!m) return false;
                out = m->thickness;
                return true;
            }
        }
        return false;
    };
}

bool evaluateAssembly(const Project& prj, Assembly& a, Diagnostics& diag) {
    return a.params.evaluate(makeResolver(prj, a), diag, a.id);
}

GeneratedAssembly generateCabinet(const Project& prj, Assembly& a) {
    GeneratedAssembly g;
    g.assemblyId = a.id;
    Ctx c{prj, a, g};

    // Полнота данных: материалы должны быть назначены.
    for (const char* slot : {"body", "back", "facade", "drawerBox", "drawerBottom"}) {
        auto it = a.materialSlots.find(slot);
        if (it == a.materialSlots.end() || !prj.material(it->second))
            g.diag.add(Severity::Error, "data.material", std::string("Шкаф «") + a.name + "»: не назначен материал «" + slot + "»", a.id);
    }
    if (!evaluateAssembly(prj, a, g.diag) || g.diag.hasErrors()) {
        g.notes.push_back("Пересчёт остановлен: исправьте ошибки параметров. Детали не изменены.");
        return g;
    }

    const auto& P = a.params;
    const double W = P.get("W"), H = P.get("H"), D = P.get("D");
    const double plinth = P.get("plinth");
    const int n = int(std::lround(P.get("sections")));
    const double pitch = P.get("shelfPitch");
    const int ds = int(std::lround(P.get("drawerSection")));
    const int dc = int(std::lround(P.get("drawerCount")));

    double t = 16, tb = 3, tf = 19, tdb = 16, tdd = 3;
    auto res = makeResolver(prj, a);
    res("tBody", t); res("tBack", tb); res("tFacade", tf); res("tDrawerBox", tdb); res("tDrawerBottom", tdd);

    const double Db = D - tb;  // глубина корпуса без задней стенки
    const double innerW = W - 2 * t - (n - 1) * t;
    const double sw = innerW / n;
    if (sw < c.rule("section.minWidth")) {
        g.diag.add(Severity::Error, "rule.sectionWidth",
                   "Ширина секции " + mm(sw) + " мм меньше минимальной " + mm(c.rule("section.minWidth")) +
                       " мм. Уменьшите число секций или увеличьте ширину.",
                   a.id);
        g.notes.push_back("Пересчёт остановлен: секции получаются уже допустимого.");
        return g;
    }
    g.notes.push_back("Секций: " + std::to_string(n) + ", ширина секции в свету " + mm(sw) + " мм");

    const Id eFront = c.edge("bodyFront"), eHidden = c.edge("bodyHidden"), eFacade = c.edge("facade");
    const double cfEO = c.hp("confirmat", "edgeOffset", "confirmat.edgeOffset"), cfP = c.hp("confirmat", "pitch", "confirmat.pitch");
    const double cfFD = c.hp("confirmat", "faceDiameter", "confirmat.faceDiameter"),
                 cfED = c.hp("confirmat", "edgeDiameter", "confirmat.edgeDiameter"),
                 cfDepth = c.hp("confirmat", "edgeDepth", "confirmat.edgeDepth");
    int confirmats = 0;

    // ---------- корпус ----------
    Part& sideL = c.addPart("side.L", PartRole::Side, "Бок левый", "body", PanelOrient::Vertical, 0, 0, 0, Db, H);
    sideL.edges = {eFront, Id{}, Id{}, Id{}};
    Part& sideR = c.addPart("side.R", PartRole::Side, "Бок правый", "body", PanelOrient::Vertical, W - t, 0, 0, Db, H);
    sideR.edges = {eFront, Id{}, Id{}, Id{}};
    const double innerBottomZ = plinth + t, innerTopZ = H - t;
    Part& bottom = c.addPart("bottom", PartRole::Bottom, "Дно", "body", PanelOrient::Horizontal, t, 0, plinth, W - 2 * t, Db);
    bottom.edges = {Id{}, Id{}, eFront, Id{}};
    Part& top = c.addPart("top", PartRole::Top, "Крыша", "body", PanelOrient::Horizontal, t, 0, H - t, W - 2 * t, Db);
    top.edges = {Id{}, Id{}, eFront, Id{}};
    if (plinth >= 30) {
        Part& pl = c.addPart("plinth", PartRole::Plinth, "Цоколь", "body", PanelOrient::Frontal, t,
                             c.rule("plinth.inset"), 0, W - 2 * t, plinth);
        pl.edges = {Id{}, Id{}, Id{}, Id{}};
    } else if (plinth > 0) {
        g.diag.add(Severity::Warning, "rule.plinth", "Цоколь " + mm(plinth) + " мм ниже 30 мм — планка цоколя не создана, нужны опоры", a.id);
    }
    // Задняя стенка. Правило back.split: если стенка не помещается в лист,
    // она делится на части по перегородкам (стык на перегородке) — с записью в журнал.
    {
        const double bi = c.rule("back.inset");
        const double bh = H - plinth - 2 * bi;
        const Material* bm = prj.material(a.materialSlots["back"]);
        const double trim = c.rule("cut.trim");
        const double SL = bm ? bm->sheetLength - 2 * trim : 1e9, SW = bm ? bm->sheetWidth - 2 * trim : 1e9;
        const bool rot = bm && !bm->hasGrain;
        auto fits = [&](double w) { return (w <= SL && bh <= SW) || (rot && w <= SW && bh <= SL); };
        // возможные стыки — оси перегородок
        std::vector<double> joints;
        for (int i = 1; i < n; ++i) joints.push_back(t + i * (sw + t) - t / 2);
        std::vector<std::pair<double, double>> pieces;
        const double jg = c.rule("back.jointGap") / 2;
        double start = bi;
        if (c.rule("back.split") != 0 && !fits(W - 2 * bi)) {
            for (size_t k = 0; k < joints.size(); ++k) {
                const double nextEnd = (k + 1 < joints.size()) ? joints[k + 1] - jg : W - bi;
                if (!fits(nextEnd - start)) {  // следующий кусок уже не влезет — режем здесь
                    pieces.push_back({start, joints[k] - jg});
                    start = joints[k] + jg;
                }
            }
        }
        pieces.push_back({start, W - bi});
        for (size_t k = 0; k < pieces.size(); ++k) {
            const std::string key = pieces.size() == 1 ? "back" : "back." + std::to_string(k + 1);
            const std::string nm = pieces.size() == 1 ? "Задняя стенка" : "Задняя стенка, часть " + std::to_string(k + 1);
            c.addPart(key, PartRole::Back, nm, "back", PanelOrient::Frontal, pieces[k].first, Db, plinth + bi,
                      pieces[k].second - pieces[k].first, bh);
        }
        if (pieces.size() > 1)
            g.notes.push_back("Задняя стенка разделена на " + std::to_string(pieces.size()) +
                              " части по перегородкам: целиком не помещается в лист (правило back.split)");
    }

    // Указатели могли стать недействительными после push_back — дальше работаем по индексам.
    auto P_ = [&](const std::string& key) -> Part& {
        for (auto& p : g.parts) if (p.roleKey == key) return p;
        return g.parts.front();
    };

    // Конфирматы: боковины ↔ дно/крыша
    for (const char* hk : {"bottom", "top"}) {
        const double zc = (std::string(hk) == "bottom" ? plinth : H - t) + t / 2;
        auto ys = fastenerPositions(Db, cfEO, cfP);
        for (size_t i = 0; i < ys.size(); ++i) {
            const std::string k = std::string(hk) + "." + std::to_string(i);
            c.hole(P_("side.L"), "cf." + k, PartFace::B, ys[i], zc, cfFD, t, true, "конфирмат");
            c.hole(P_("side.R"), "cf." + k, PartFace::A, ys[i], zc, cfFD, t, true, "конфирмат");
            c.hole(P_(hk), "cf.L." + std::to_string(i), PartFace::UMin, ys[i], t / 2, cfED, cfDepth, false, "конфирмат");
            c.hole(P_(hk), "cf.R." + std::to_string(i), PartFace::UMax, ys[i], t / 2, cfED, cfDepth, false, "конфирмат");
            confirmats += 2;
        }
    }
    if (plinth >= 30) {
        c.hole(P_("side.L"), "cf.plinth", PartFace::B, c.rule("plinth.inset") + t / 2, plinth / 2, cfFD, t, true, "конфирмат");
        c.hole(P_("side.R"), "cf.plinth", PartFace::A, c.rule("plinth.inset") + t / 2, plinth / 2, cfFD, t, true, "конфирмат");
        c.hole(P_("plinth"), "cf.L", PartFace::UMin, plinth / 2, t / 2, cfED, cfDepth, false, "конфирмат");
        c.hole(P_("plinth"), "cf.R", PartFace::UMax, plinth / 2, t / 2, cfED, cfDepth, false, "конфирмат");
        confirmats += 2;
    }

    // ---------- перегородки ----------
    std::vector<double> secL(n);
    for (int i = 0; i < n; ++i) secL[i] = t + i * (sw + t);
    for (int i = 1; i < n; ++i) {
        const double x0 = secL[i] - t;
        const std::string key = "partition." + std::to_string(i);
        Part& pt = c.addPart(key, PartRole::Partition, "Перегородка " + std::to_string(i), "body", PanelOrient::Vertical,
                             x0, 0, innerBottomZ, Db, innerTopZ - innerBottomZ);
        pt.edges = {eFront, Id{}, Id{}, Id{}};
        auto ys = fastenerPositions(Db, cfEO, cfP);
        for (size_t k = 0; k < ys.size(); ++k) {
            const std::string ks = std::to_string(i) + "." + std::to_string(k);
            const double u = x0 + t / 2 - t;  // координата u на дне/крыше (их x0 = t)
            c.hole(P_("bottom"), "cf.p" + ks, PartFace::B, u, ys[k], cfFD, t, true, "конфирмат");
            c.hole(P_("top"), "cf.p" + ks, PartFace::A, u, ys[k], cfFD, t, true, "конфирмат");
            c.hole(P_(key), "cf.bot." + std::to_string(k), PartFace::VMin, ys[k], t / 2, cfED, cfDepth, false, "конфирмат");
            c.hole(P_(key), "cf.top." + std::to_string(k), PartFace::VMax, ys[k], t / 2, cfED, cfDepth, false, "конфирмат");
            confirmats += 2;
        }
    }
    c.hw(HardwareKind::Confirmat, "confirmat", "Конфирмат 7×50", "CF-7x50", Id{}, confirmats, 0, "confirmat");

    // ---------- фасадная сетка ----------
    const double gap = c.rule("door.gap"), eg = c.rule("door.edgeGap");
    const double fz0 = plinth + eg, fz1 = H - eg;
    auto facadeLeft = [&](int i) { return i == 0 ? eg : secL[i] - t / 2 + gap / 2; };
    auto facadeRight = [&](int i) { return i == n - 1 ? W - eg : secL[i] + sw + t / 2 - gap / 2; };

    if (ds > n) {
        g.diag.add(Severity::Error, "rule.drawerSection",
                   "Секция с ящиками №" + std::to_string(ds) + " не существует (секций " + std::to_string(n) +
                       "). Ящики не построены — укажите номер секции.",
                   a.id);
    }
    const bool hasDrawers = ds >= 1 && ds <= n && dc > 0;
    const double dpitch = c.rule("drawer.pitch");
    const double zoneH = hasDrawers ? dc * dpitch : 0;

    int shelfPins = 0, hinges = 0, handles = 0;
    const double spD = c.hp("shelfPin", "diameter", "shelfpin.diameter"), spDepth = c.hp("shelfPin", "depth", "shelfpin.depth"),
                 spEO = c.rule("shelfpin.edgeOffset");
    // ручки: межосевое и отверстия — из каталога
    const double hC = c.def("handle") ? c.def("handle")->p("centers") : 128.0;
    const double hD = c.def("handle") ? c.def("handle")->p("holeDiameter") : 5.0;
    const double hEO = c.def("handle") ? c.def("handle")->p("edgeOffset") : 40.0;
    const double shelfFront = c.rule("shelf.frontInset"), shelfGap = c.rule("shelf.sideGap");

    for (int i = 0; i < n; ++i) {
        const std::string si = "s" + std::to_string(i + 1);
        const bool drawerSec = hasDrawers && (i + 1 == ds);
        double base = innerBottomZ;

        // ---------- ящики ----------
        if (drawerSec) {
            const double divZ = fz0 + zoneH - gap / 2 - t / 2;
            Part& dv = c.addPart("divider." + si, PartRole::Divider, "Горизонт. перегородка секции " + std::to_string(i + 1),
                                 "body", PanelOrient::Horizontal, secL[i], 0, divZ, sw, Db);
            dv.edges = {Id{}, Id{}, eFront, Id{}};
            base = divZ + t;
            // крепление перегородки к стенкам секции — конфирматы через стенки
            // (стенки: бок/перегородка; отверстия в пласти, торцевые — в перегородке)
            const std::string leftWall = i == 0 ? "side.L" : "partition." + std::to_string(i);
            const std::string rightWall = i == n - 1 ? "side.R" : "partition." + std::to_string(i + 1);
            auto ys = fastenerPositions(Db, cfEO, cfP);
            for (size_t k = 0; k < ys.size(); ++k) {
                Part& lw = P_(leftWall);
                Part& rw = P_(rightWall);
                c.hole(lw, "cf.div." + si + "." + std::to_string(k), i == 0 ? PartFace::B : PartFace::A, ys[k],
                       divZ + t / 2 - lw.z0, cfFD, t, true, "конфирмат");
                c.hole(rw, "cf.div." + si + "." + std::to_string(k), i == n - 1 ? PartFace::A : PartFace::B, ys[k],
                       divZ + t / 2 - rw.z0, cfFD, t, true, "конфирмат");
                c.hole(P_("divider." + si), "cf.L." + std::to_string(k), PartFace::UMin, ys[k], t / 2, cfED, cfDepth, false, "конфирмат");
                c.hole(P_("divider." + si), "cf.R." + std::to_string(k), PartFace::UMax, ys[k], t / 2, cfED, cfDepth, false, "конфирмат");
                confirmats += 2;
            }

            // направляющие: стандартная длина ≤ глубины корпуса − 10
            const HardwareDef* rdef = c.def("runner");
            std::vector<double> lens = rdef ? rdef->lengthList() : std::vector<double>{};
            if (lens.empty()) for (double L = 250; L <= 650; L += 50) lens.push_back(L);
            const double clearance = rdef ? rdef->p("minClearance") : 10.0;
            double runner = 0;
            for (double L : lens) if (L <= Db - clearance) runner = L;  // самая длинная, что помещается
            if (runner == 0) {
                g.diag.add(Severity::Error, "rule.runner", "Глубина корпуса " + mm(Db) + " мм мала для направляющих «" +
                                                               (rdef ? rdef->name : std::string("по правилам")) + "» (мин. " +
                                                               mm(lens.front() + clearance) + ")", a.id);
            } else {
                const double rg = rdef ? rdef->p("sideGap") : c.rule("drawer.runnerGap");
                const std::string wallL = i == 0 ? "side.L" : "partition." + std::to_string(i);
                const std::string wallR = i == n - 1 ? "side.R" : "partition." + std::to_string(i + 1);
                const double rhD = rdef ? rdef->p("holeDiameter") : 5, rhDepth = rdef ? rdef->p("holeDepth") : 12;
                const double rhF = rdef ? rdef->p("holeFront") : 37, rhB = rdef ? rdef->p("holeBack") : 37;
                const double bw = sw - 2 * rg;
                const double boxH = dpitch - c.rule("drawer.boxReduce");
                const double go = c.rule("drawer.grooveOffset"), gw = c.rule("drawer.grooveWidth"), gd = c.rule("drawer.grooveDepth");
                for (int k = 0; k < dc; ++k) {
                    const std::string dk = si + ".d" + std::to_string(k + 1);
                    const std::string dn = "ящика " + std::to_string(k + 1) + " секции " + std::to_string(i + 1);
                    const double fzA = fz0 + k * dpitch;
                    const double fh = dpitch - gap;
                    Part& fr = c.addPart("dfront." + dk, PartRole::DrawerFront, "Фасад " + dn, "facade", PanelOrient::Frontal,
                                         facadeLeft(i), -tf, fzA, facadeRight(i) - facadeLeft(i), fh);
                    fr.edges = {eFacade, eFacade, eFacade, eFacade};
                    // ручка по центру фасада, межосевое 128
                    c.hole(P_("dfront." + dk), "handle.1", PartFace::B, fr.length / 2 - hC / 2, fh / 2, hD, tf, true, "ручка");
                    c.hole(P_("dfront." + dk), "handle.2", PartFace::B, fr.length / 2 + hC / 2, fh / 2, hD, tf, true, "ручка");
                    ++handles;

                    const double bz = std::max(innerBottomZ + 3, fzA + (fh - boxH) / 2);
                    const double bx = secL[i] + rg;
                    Part& s1 = c.addPart("dside.L." + dk, PartRole::DrawerSide, "Бок левый " + dn, "drawerBox", PanelOrient::Vertical,
                                         bx, 0, bz, runner, boxH);
                    s1.edges = {eHidden, eHidden, Id{}, eHidden};
                    Part& s2 = c.addPart("dside.R." + dk, PartRole::DrawerSide, "Бок правый " + dn, "drawerBox", PanelOrient::Vertical,
                                         bx + bw - tdb, 0, bz, runner, boxH);
                    s2.edges = {eHidden, eHidden, Id{}, eHidden};
                    // пазы под дно на внутренних пластях боков
                    for (auto [key, face] : {std::pair<std::string, PartFace>{"dside.L." + dk, PartFace::A},
                                             std::pair<std::string, PartFace>{"dside.R." + dk, PartFace::B}}) {
                        Operation op;
                        Part& sp = P_(key);
                        op.id = derivedId(sp.id, "groove.bottom");
                        op.type = OpType::Groove; op.face = face; op.alongU = true;
                        op.offset = go + gw / 2; op.width = gw; op.depth = gd; op.start = 0; op.end = runner;
                        op.purpose = "паз под дно";
                        sp.ops.push_back(op);
                    }
                    const double pz = bz + go + gw;
                    Part& f2 = c.addPart("dfrontin." + dk, PartRole::DrawerBack, "Лоб " + dn, "drawerBox", PanelOrient::Frontal,
                                         bx + tdb, 0, pz, bw - 2 * tdb, boxH - go - gw);
                    f2.edges = {Id{}, Id{}, Id{}, eHidden};
                    Part& bk = c.addPart("dback." + dk, PartRole::DrawerBack, "Задняя стенка " + dn, "drawerBox", PanelOrient::Frontal,
                                         bx + tdb, runner - tdb, pz, bw - 2 * tdb, boxH - go - gw);
                    bk.edges = {Id{}, Id{}, Id{}, eHidden};
                    Part& db = c.addPart("dbottom." + dk, PartRole::DrawerBottom, "Дно " + dn, "drawerBottom",
                                         PanelOrient::Horizontal, bx + tdb - (gd - 1), 0, bz + go + (gw - tdd) / 2,
                                         bw - 2 * tdb + 2 * (gd - 1), runner);
                    (void)db;
                    c.hw(HardwareKind::Runner, "runner." + dk, "Направляющие шариковые " + mm(runner) + " мм (пара)",
                         "BB-" + mm(runner), P_("dside.L." + dk).id, 1, runner, "runner");
                    c.hw(HardwareKind::Handle, "handle." + dk, "Ручка-скоба 128 мм", "H-128", P_("dfront." + dk).id, 1, 0, "handle");
                    // отверстия крепления направляющих на стенках секции — по оси ящика
                    {
                        const double rz = bz + boxH / 2;
                        Part& wl = P_(wallL);
                        Part& wr = P_(wallR);
                        for (auto [pos, idx] : {std::pair<double, int>{rhF, 0}, std::pair<double, int>{runner - rhB, 1}}) {
                            const double uL = c.freeU(wl, PartFace::A, pos, rz - wl.z0, rhD, rhDepth, 8, runner - 8);
                            c.hole(wl, "runner." + dk + "." + std::to_string(idx), PartFace::A, uL, rz - wl.z0, rhD, rhDepth, false, "направляющая");
                            // правая стенка — соседнее отверстие системы 32: с другой стороны перегородки петли соседней секции
                            // ставятся позже на линии 37 мм
                            const double uR = c.freeU(wr, PartFace::B, pos + (idx == 0 ? 32 : -32), rz - wr.z0, rhD, rhDepth, 8, runner - 8);
                            c.hole(wr, "runner." + dk + "." + std::to_string(idx), PartFace::B, uR, rz - wr.z0, rhD, rhDepth, false, "направляющая");
                        }
                    }
                }
                g.notes.push_back("Ящиков: " + std::to_string(dc) + " в секции " + std::to_string(i + 1) +
                                  ", направляющие " + mm(runner) + " мм");
            }
        }

        // ---------- полки ----------
        const double avail = innerTopZ - base;
        const int shelves = pitch > 0 ? std::max(0, int(std::lround(avail / pitch)) - 1) : 0;
        const std::string leftWall = i == 0 ? "side.L" : "partition." + std::to_string(i);
        const std::string rightWall = i == n - 1 ? "side.R" : "partition." + std::to_string(i + 1);
        for (int k = 1; k <= shelves; ++k) {
            const double zc = base + avail * k / (shelves + 1);
            const double z0 = zc - t / 2;
            const std::string key = "shelf." + si + ".n" + std::to_string(k);
            Part& sh = c.addPart(key, PartRole::Shelf, "Полка " + std::to_string(k) + " секции " + std::to_string(i + 1), "body",
                                 PanelOrient::Horizontal, secL[i] + shelfGap, shelfFront, z0, sw - 2 * shelfGap, Db - shelfFront);
            sh.edges = {Id{}, Id{}, eFront, Id{}};
            // полкодержатели: левая стенка секции — грань, смотрящая в секцию (+X);
            // правая — (−X); на правой стенке смещение +32 мм (система 32),
            // чтобы отверстия с двух сторон перегородки не встречались.
            Part& lw = P_(leftWall);
            Part& rw = P_(rightWall);
            const double vz = z0 - spD / 2 - 1;
            const std::array<double, 2> yL = {shelfFront + spEO, Db - spEO};
            const std::array<double, 2> yR = {shelfFront + spEO + 32, Db - spEO - 32};
            for (int j = 0; j < 2; ++j) {
                c.hole(lw, "pin." + si + ".n" + std::to_string(k) + "." + std::to_string(j), PartFace::A, yL[j], vz - lw.z0, spD,
                       spDepth, false, "полкодержатель");
                c.hole(rw, "pin." + si + ".n" + std::to_string(k) + "." + std::to_string(j), PartFace::B, yR[j], vz - rw.z0, spD,
                       spDepth, false, "полкодержатель");
            }
            shelfPins += 4;
        }

        // ---------- двери ----------
        const double dz0 = drawerSec ? fz0 + zoneH : fz0;
        const double dh = fz1 - dz0;
        const double xl = facadeLeft(i), xr = facadeRight(i);
        const double fw = xr - xl;
        const int doors = fw > c.rule("door.maxWidth") ? 2 : 1;
        const double dw = doors == 2 ? (fw - gap) / 2 : fw;
        int hingeCount;
        if (dh <= 900) hingeCount = int(c.rule("hinge.h900"));
        else if (dh <= 1600) hingeCount = int(c.rule("hinge.h1600"));
        else if (dh <= 2000) hingeCount = int(c.rule("hinge.h2000"));
        else hingeCount = int(c.rule("hinge.hMax"));
        hingeCount = std::max(2, hingeCount);
        for (int k = 0; k < doors; ++k) {
            const bool hingeLeft = doors == 2 ? (k == 0) : (2 * i + 1 <= n);
            const std::string key = "door." + si + (doors == 2 ? (k == 0 ? ".L" : ".R") : "");
            Part& dr = c.addPart(key, PartRole::Door,
                                 "Дверь секции " + std::to_string(i + 1) + (doors == 2 ? (k == 0 ? " левая" : " правая") : ""),
                                 "facade", PanelOrient::Frontal, xl + k * (dw + gap), -tf, dz0, dw, dh);
            dr.edges = {eFacade, eFacade, eFacade, eFacade};
            const double eo = c.rule("hinge.edgeOffset");
            const double cupOff = c.hp("hinge", "cupOffset", "hinge.cupOffset");
            const double cu = hingeLeft ? cupOff : dw - cupOff;
            const HardwareDef* hdef = c.def("hinge");
            // стенка, на которую ставятся монтажные планки петель
            const std::string hwall = hingeLeft ? (i == 0 ? "side.L" : "partition." + std::to_string(i))
                                                : (i == n - 1 ? "side.R" : "partition." + std::to_string(i + 1));
            for (int h = 0; h < hingeCount; ++h) {
                const double v = eo + (dh - 2 * eo) * h / (hingeCount - 1);
                c.hole(P_(key), "hinge." + std::to_string(h), PartFace::B, cu, v, c.hp("hinge", "cupDiameter", "hinge.cupDiameter"),
                       c.hp("hinge", "cupDepth", "hinge.cupDepth"), false, "чашка петли");
                if (hdef) {
                    Part& w = P_(hwall);
                    const double zc = dz0 + v - w.z0, sp = hdef->p("plateSpacing") / 2;
                    for (int s2 = 0; s2 < 2; ++s2)
                        c.hole(w, "plate." + key + "." + std::to_string(h) + "." + std::to_string(s2), hingeLeft ? PartFace::A : PartFace::B,
                               hdef->p("plateOffset"), zc + (s2 == 0 ? -sp : sp), hdef->p("plateHoleDiameter"), hdef->p("plateHoleDepth"),
                               false, "планка петли");
                }
            }
            // ручка — со стороны, противоположной петлям
            const double hu = hingeLeft ? dw - hEO : hEO;
            const double hv = std::min(dh / 2, 1000.0);
            c.hole(P_(key), "handle.1", PartFace::B, hu, hv - hC / 2, hD, tf, true, "ручка");
            c.hole(P_(key), "handle.2", PartFace::B, hu, hv + hC / 2, hD, tf, true, "ручка");
            ++handles;
            const Id did = P_(key).id;
            c.hw(HardwareKind::Hinge, "hinge." + key, "Петля накладная 110° с доводчиком", "HG-110", did, hingeCount, 0, "hinge");
            c.hw(HardwareKind::Handle, "handle." + key, "Ручка-скоба 128 мм", "H-128", did, 1, 0, "handle");
            hinges += hingeCount;
        }
    }
    // обновляем итоговое количество конфирматов (перегородки ящиков добавились после)
    for (auto& h : g.hardware)
        if (h.kind == HardwareKind::Confirmat) h.quantity = confirmats;
    c.hw(HardwareKind::ShelfPin, "shelfpin", "Полкодержатель 5 мм", "SP-5", Id{}, shelfPins, 0, "shelfPin");
    (void)hinges; (void)handles;

    if (W > 2 * c.rule("section.targetWidth") * 6)
        g.diag.add(Severity::Info, "info.wide", "Очень широкий шкаф: проверьте разбиение на модули для транспортировки", a.id);
    if (a.mirrored) {
        mirrorGenerated(g, W);
        g.notes.push_back("Зеркальное исполнение: секции, петли и ящики отражены по ширине");
    }
    applyManualEdits(prj, a, g);
    return g;
}

// Ручные правки поверх правил: сдвиг и размер — отклонения от правила, материал и кромка — замена,
// удаление; свои детали. Конфликт с пересчётом — предупреждение, правка сохраняется.
void applyManualEdits(const Project& prj, const Assembly& a, GeneratedAssembly& g) {
    auto fmt = [](double v) {
        char b[32];
        std::snprintf(b, sizeof b, std::fabs(v - std::round(v)) < 0.05 ? "%.0f" : "%.1f", v);
        return std::string(b);
    };
    for (auto& p : g.parts) { p.ruleLength = p.length; p.ruleWidth = p.width; p.ruleX = p.x0; p.ruleY = p.y0; p.ruleZ = p.z0; }
    int edited = 0, removed = 0;
    std::set<std::string> used;
    for (auto& p : g.parts) {
        auto it = a.partEdits.find(p.roleKey);
        if (it == a.partEdits.end() || it->second.empty()) continue;
        used.insert(p.roleKey);
        const PartEdit& e = it->second;
        if (e.removed) continue;
        ++edited;
        p.edited = true;
        if (e.hasGeometry()) {
            const bool sizeChanged = std::fabs(e.baseLength - p.length) > 0.05 || std::fabs(e.baseWidth - p.width) > 0.05;
            const bool posChanged = std::fabs(e.baseX - p.x0) > 0.05 || std::fabs(e.baseY - p.y0) > 0.05 || std::fabs(e.baseZ - p.z0) > 0.05;
            if (sizeChanged || posChanged)
                g.diag.add(Severity::Warning, "edit.conflict",
                           "«" + p.name + "» изменена вручную, а правила её пересчитали (" +
                               (sizeChanged ? "размер по правилу " + fmt(e.baseLength) + "×" + fmt(e.baseWidth) + " → " + fmt(p.length) + "×" + fmt(p.width)
                                            : std::string("положение")) +
                               "). Ручная правка применена поверх; проверьте деталь или нажмите «Принять»",
                           p.id);
            p.length = std::max(1.0, p.length + e.dLength);
            p.width = std::max(1.0, p.width + e.dWidth);
            p.x0 += e.dx; p.y0 += e.dy; p.z0 += e.dz;
            // отверстия за пределами новой детали — отбросить с предупреждением, а не молча
            if (e.dLength < 0 || e.dWidth < 0) {
                size_t before = p.ops.size();
                p.ops.erase(std::remove_if(p.ops.begin(), p.ops.end(), [&](const Operation& o) {
                    if (o.type != OpType::Hole) return false;
                    double u = 0, v = 0;
                    switch (o.face) {
                        case PartFace::A: case PartFace::B: u = o.p1; v = o.p2; break;
                        case PartFace::VMin: case PartFace::VMax: u = o.p1; v = 0; break;
                        case PartFace::UMin: case PartFace::UMax: u = 0; v = o.p1; break;
                    }
                    return u > p.length + 1e-6 || v > p.width + 1e-6;
                }), p.ops.end());
                if (p.ops.size() != before)
                    g.diag.add(Severity::Warning, "edit.ops", "«" + p.name + "»: после ручного уменьшения убрано отверстий: " +
                                                                std::to_string(before - p.ops.size()), p.id);
            }
            if (e.dx != 0 || e.dy != 0 || e.dz != 0)
                g.diag.add(Severity::Info, "edit.moved", "«" + p.name + "» сдвинута вручную: присадка соседних деталей не пересчитывается — проверьте", p.id);
        }
        if (!e.materialId.empty()) {
            if (const Material* m = prj.material(e.materialId)) { p.materialId = e.materialId; p.thickness = m->thickness; }
            else g.diag.add(Severity::Warning, "edit.material", "«" + p.name + "»: материал ручной правки не найден — оставлен по правилу", p.id);
        }
        if (e.edgesSet) p.edges = e.edges;
    }
    // удалённые детали
    const size_t before = g.parts.size();
    g.parts.erase(std::remove_if(g.parts.begin(), g.parts.end(), [&](const Part& p) {
        auto it = a.partEdits.find(p.roleKey);
        return it != a.partEdits.end() && it->second.removed;
    }), g.parts.end());
    removed = int(before - g.parts.size());
    // правки деталей, которых больше нет по правилам (например, полка исчезла)
    for (const auto& [key, e] : a.partEdits)
        if (!e.empty() && !used.count(key))
            g.diag.add(Severity::Info, "edit.orphan", "Ручная правка детали «" + key + "» не применена: такой детали больше нет в изделии", a.id);
    // свои детали
    for (const auto& c : a.customParts) {
        Part p;
        p.id = c.id;
        p.roleKey = "custom." + c.id;
        p.role = c.orient == PanelOrient::Horizontal ? PartRole::Shelf : c.orient == PanelOrient::Vertical ? PartRole::Partition : PartRole::Back;
        p.name = c.name;
        p.assemblyId = a.id;
        Id mid = c.materialId;
        if (mid.empty()) if (auto it = a.materialSlots.find("body"); it != a.materialSlots.end()) mid = it->second;
        p.materialId = mid;
        const Material* m = prj.material(mid);
        p.thickness = m ? m->thickness : 16;
        p.orient = c.orient;
        p.grainAlongLength = c.orient != PanelOrient::Vertical;
        p.x0 = c.x0; p.y0 = c.y0; p.z0 = c.z0;
        p.length = c.length; p.width = c.width;
        p.edges = c.edges;
        p.custom = p.edited = true;
        p.ruleLength = p.length; p.ruleWidth = p.width; p.ruleX = p.x0; p.ruleY = p.y0; p.ruleZ = p.z0;
        g.parts.push_back(p);
    }
    if (edited || removed || !a.customParts.empty())
        g.notes.push_back("Ручные правки: изменено " + std::to_string(edited) + ", удалено " + std::to_string(removed) +
                          ", своих деталей " + std::to_string(a.customParts.size()));
}

static void swapLeftRight(std::string& s) {
    static const std::pair<std::string, std::string> pairs[] = {
        {"левый", "правый"}, {"левая", "правая"}, {"левое", "правое"}};
    for (const auto& [l, r] : pairs) {
        const std::string tmp = "\x01";
        for (size_t p; (p = s.find(l)) != std::string::npos;) s.replace(p, l.size(), tmp);
        for (size_t p; (p = s.find(r)) != std::string::npos;) s.replace(p, r.size(), l);
        for (size_t p; (p = s.find(tmp)) != std::string::npos;) s.replace(p, tmp.size(), r);
    }
}

void mirrorGenerated(GeneratedAssembly& g, double W) {
    for (auto& p : g.parts) {
        const auto e = p.extent();
        p.x0 = W - (p.x0 + e[0]);
        swapLeftRight(p.name);
        const double L = p.length, T = p.thickness;
        if (p.orient == PanelOrient::Vertical) {
            // ось w детали совпадает с X: пласти A и B меняются местами, торцевые отверстия — по толщине
            for (auto& op : p.ops) {
                if (op.face == PartFace::A) op.face = PartFace::B;
                else if (op.face == PartFace::B) op.face = PartFace::A;
                else op.p2 = T - op.p2;
            }
        } else {
            // ось u детали совпадает с X: координаты вдоль длины отражаются, торцы U− и U+ меняются
            for (auto& op : p.ops) {
                if (op.type == OpType::Groove) {
                    if (op.alongU) { const double s = op.start; op.start = L - op.end; op.end = L - s; }
                    else op.offset = L - op.offset;
                    continue;
                }
                switch (op.face) {
                    case PartFace::A: case PartFace::B: case PartFace::VMin: case PartFace::VMax: op.p1 = L - op.p1; break;
                    case PartFace::UMin: op.face = PartFace::UMax; break;
                    case PartFace::UMax: op.face = PartFace::UMin; break;
                }
            }
            std::swap(p.edges[0], p.edges[1]);
        }
    }
    for (auto& h : g.hardware) swapLeftRight(h.name);
}

std::vector<GeneratedAssembly> regenerateAll(Project& prj) {
    std::vector<GeneratedAssembly> out;
    out.reserve(prj.assemblies.size());
    for (auto& a : prj.assemblies) out.push_back(generateCabinet(prj, a));
    return out;
}

static bool near(double a, double b) { return std::fabs(a - b) < 1e-6; }

ModelDiff diffGenerated(const GeneratedAssembly& before, const GeneratedAssembly& after) {
    ModelDiff d;
    std::map<Id, const Part*> b;
    for (const auto& p : before.parts) b[p.id] = &p;
    std::set<Id> seen;
    for (const auto& p : after.parts) {
        seen.insert(p.id);
        auto it = b.find(p.id);
        if (it == b.end()) { d.added.push_back(p.id); continue; }
        const Part& o = *it->second;
        if (!near(o.length, p.length) || !near(o.width, p.width) || !near(o.thickness, p.thickness)) d.resized.push_back(p.id);
        else if (!near(o.x0, p.x0) || !near(o.y0, p.y0) || !near(o.z0, p.z0)) d.moved.push_back(p.id);
        bool opsSame = o.ops.size() == p.ops.size();
        for (size_t i = 0; opsSame && i < o.ops.size(); ++i)
            opsSame = o.ops[i].id == p.ops[i].id && near(o.ops[i].p1, p.ops[i].p1) && near(o.ops[i].p2, p.ops[i].p2) &&
                      near(o.ops[i].diameter, p.ops[i].diameter) && near(o.ops[i].depth, p.ops[i].depth);
        if (!opsSame) d.opsChanged.push_back(p.id);
    }
    for (const auto& p : before.parts) if (!seen.count(p.id)) d.removed.push_back(p.id);
    return d;
}

std::string ModelDiff::summary() const {
    return "добавлено " + std::to_string(added.size()) + ", удалено " + std::to_string(removed.size()) + ", изменён размер " +
           std::to_string(resized.size()) + ", перемещено " + std::to_string(moved.size()) + ", изменена присадка " +
           std::to_string(opsChanged.size());
}

CutSize cutSize(const Project& prj, const Part& p) {
    CutSize c{p.length, p.width};
    auto it = prj.rules.find("edge.subtractFromCut");
    if (it == prj.rules.end() || it->second.value == 0) return c;
    auto th = [&](const Id& id) { const EdgeBand* e = prj.edge(id); return e ? e->thickness : 0.0; };
    c.length -= th(p.edges[0]) + th(p.edges[1]);
    c.width -= th(p.edges[2]) + th(p.edges[3]);
    return c;
}

}  // namespace f3d
