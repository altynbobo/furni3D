#include "CabinetGenerator.h"
#include "furniture/Carpentry.h"
#include "furniture/Joints.h"
#include "furniture/Layout.h"
#include "furniture/Kitchen.h"
#include "furniture/Checks.h"

#include <map>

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
        const std::string sl = slot;   // сравнение строк, а не указателей (MSVC не объединяет одинаковые литералы)
        const std::string cls = sl == "bodyFront" ? "front" : sl == "bodyHidden" ? "hidden" : sl;
        return prj.edgeFor(a, cls);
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
        const Id id = prj.hardwareSlot(a, slot);
        return id.empty() ? nullptr : prj.hardwareDef(id);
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
    // техника: габарит (деталь роли Appliance — в 3D и проверках, не в раскрое) + строка в ведомости
    Part& appliance(const std::string& key, const std::string& name, double x0, double y0, double z0, double w, double d, double h) {
        Part p;
        p.id = derivedId(a.id, "app." + key);
        p.roleKey = "app." + key;
        p.role = PartRole::Appliance;
        p.name = name;
        p.assemblyId = a.id;
        for (const auto& m : prj.materials) if (m.kind == MaterialKind::Metal) { p.materialId = m.id; break; }
        p.orient = PanelOrient::Horizontal;
        p.x0 = x0; p.y0 = y0; p.z0 = z0;
        p.length = w; p.width = d; p.thickness = h;
        g.parts.push_back(p);
        hwDef(HardwareKind::Appliance, "app." + key, nullptr, name, "", p.id, 1);
        return g.parts.back();
    }
    void hwDef(HardwareKind k, const std::string& key, const HardwareDef* d, const std::string& name, const std::string& art,
               const Id& host, int qty, double len = 0) {
        HardwareItem h;
        h.id = derivedId(a.id, "hw." + key);
        h.kind = k; h.name = name; h.article = art; h.hostPartId = host; h.quantity = qty; h.length = len;
        if (d) {
            h.defId = d->id; h.price = d->price;
            if (!d->article.empty()) h.article = d->article;   // в каталоге без артикула — артикул генератора
            h.name = d->name + (len > 0 ? " " + std::to_string(int(std::lround(len))) + " мм" : "");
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

// ===================== Компоненты: свои панели, растяжение, фурнитура по слотам =====================
// Растяжение по привязкам к габариту (как «правило по умолчанию» Базиса): у края (ближе четверти габарита) —
// держится за этот край, в середине — пропорционально. Отрезок вдоль длины/ширины детали тянется, по толщине — едет.
static void stretchAxis(double& lo, double& ext, double S0, double S, bool fixedExtent) {
    if (S0 <= 0 || std::fabs(S - S0) < 1e-9) return;
    auto map = [&](double v) {
        if (v <= 0.25 * S0) return v;                    // у нижнего/левого/переднего края
        if (v >= 0.75 * S0) return S - (S0 - v);         // у дальнего края
        return v * S / S0;                               // в середине — пропорционально
    };
    if (fixedExtent) {
        const double c = lo + ext / 2;
        const double dLo = lo, dHi = S0 - (lo + ext);
        if (dLo <= dHi && dLo <= 0.25 * S0) return;                       // прижата к ближнему краю
        if (dHi < dLo && dHi <= 0.25 * S0) { lo += S - S0; return; }      // к дальнему
        lo = c * S / S0 - ext / 2;
        return;
    }
    const double a = map(lo), b = map(lo + ext);
    lo = a;
    ext = std::max(1.0, b - a);
}

// ось изделия (0 X, 1 Y, 2 Z), вдоль которой идёт длина (u) / ширина (v) / толщина (w) детали данной ориентации
static int axisOf(PanelOrient o, int uvw) {
    static const int map[3][3] = {{0, 1, 2}, {0, 2, 1}, {1, 2, 0}};   // Horizontal, Frontal, Vertical
    return map[int(o)][uvw];
}

static PartRole defaultRole(const Assembly& body, const CustomPart& c, bool hostFreeform) {
    if (c.roleSet) return c.role;
    if (!hostFreeform)   // своя деталь обычного шкафа — как раньше
        return c.orient == PanelOrient::Horizontal ? PartRole::Divider : c.orient == PanelOrient::Vertical ? PartRole::Partition : PartRole::Back;
    switch (body.mount) {
        case ComponentMount::DrawerBox:
            return c.orient == PanelOrient::Vertical ? PartRole::DrawerSide : c.orient == PanelOrient::Frontal ? PartRole::DrawerBack : PartRole::DrawerBottom;
        case ComponentMount::Front:
            return PartRole::Door;
        case ComponentMount::Niche:
            return c.orient == PanelOrient::Horizontal ? PartRole::Shelf : c.orient == PanelOrient::Vertical ? PartRole::Partition : PartRole::Back;
        default:
            return c.orient == PanelOrient::Horizontal ? PartRole::Shelf : c.orient == PanelOrient::Vertical ? PartRole::Side : PartRole::Back;
    }
}

static const char* materialSlotOf(PartRole r) {
    switch (r) {
        case PartRole::DrawerBottom: return "drawerBottom";
        case PartRole::DrawerSide: case PartRole::DrawerBack: return "drawerBox";
        case PartRole::Back: return "back";
        case PartRole::Door: case PartRole::DrawerFront: case PartRole::Filler: return "facade";
        default: return "body";
    }
}

static HardwareKind kindOf(HwCategory c) {
    switch (c) {
        case HwCategory::Hinge: case HwCategory::Lift: return HardwareKind::Hinge;
        case HwCategory::Runner: return HardwareKind::Runner;
        case HwCategory::Handle: return HardwareKind::Handle;
        case HwCategory::Confirmat: case HwCategory::Dowel: case HwCategory::Cam: return HardwareKind::Confirmat;
        case HwCategory::ShelfPin: return HardwareKind::ShelfPin;
        case HwCategory::Leg: return HardwareKind::Leg;
        default: return HardwareKind::Confirmat;
    }
}

// Позиция каталога для слота: выбранная при вставке → по умолчанию в модели → первая подходящая
const HardwareDef* slotDef(const Project& prj, const HardwareSlot& s, const std::map<std::string, Id>& choice) {
    auto ok = [&](const HardwareDef* d) { return d && d->category == s.category && (s.type < 0 || int(d->p("type")) == s.type); };
    if (auto it = choice.find(s.key); it != choice.end())
        if (const HardwareDef* d = prj.hardwareDef(it->second); ok(d)) return d;
    if (const HardwareDef* d = prj.hardwareDef(s.defaultId); ok(d)) return d;
    for (const auto& d : prj.hardware) if (ok(&d)) return &d;
    return nullptr;
}

// Имена в формулах компонента: W, H, D (габарит вставки), свои параметры, «слот.параметр» выбранной фурнитуры,
// внешние переменные (короб ящика: runner, nicheW, frontH), rule.*, tBody…
static Expression::Resolver componentResolver(const Project& prj, const Assembly& body, const std::map<std::string, Id>& choice,
                                              const Expression::Resolver& extra) {
    const auto base = makeResolver(prj, body);
    return [&prj, &body, &choice, extra, base](const std::string& n, double& out) -> bool {
        if (extra && extra(n, out)) return true;
        if (const Parameter* pr = body.params.find(n)) { out = pr->value; return true; }
        if (const auto dot = n.find('.'); dot != std::string::npos && n.rfind("rule.", 0) != 0) {
            const std::string key = n.substr(0, dot), param = n.substr(dot + 1);
            for (const auto& s : body.hwSlots)
                if (s.key == key) {
                    const HardwareDef* d = slotDef(prj, s, choice);
                    if (!d) return false;
                    out = d->p(param);
                    return true;
                }
        }
        return base(n, out);
    };
}

// Своя панель → деталь: материал (панель → слот по роли), формулы, растяжение по габариту.
// hostSlots — материалы изделия, в которое вставлен компонент (у свободного изделия — свои).
static Part makeCustomPart(const Project& prj, const Assembly& body, const std::map<std::string, Id>& hostSlots, const CustomPart& c,
                           const Expression::Resolver& R, Diagnostics& diag) {
    Part p;
    p.id = c.id;
    p.roleKey = "custom." + c.id;
    p.role = defaultRole(body, c, body.freeform);
    p.name = c.name;
    p.assemblyId = body.id;
    p.motion = c.motion;
    Id mid = c.materialId;
    auto slot = [&](const char* k) -> Id {
        if (auto it = hostSlots.find(k); it != hostSlots.end() && prj.material(it->second)) return it->second;
        if (auto it = body.materialSlots.find(k); it != body.materialSlots.end() && prj.material(it->second)) return it->second;
        return {};
    };
    if (mid.empty() && body.freeform) mid = slot(materialSlotOf(p.role));
    if (mid.empty()) mid = slot("body");
    p.materialId = mid;
    const Material* m = prj.material(mid);
    p.thickness = m ? m->thickness : 16;
    if (m && m->kind == MaterialKind::Glass && !c.roleSet) p.role = PartRole::Glass;
    p.orient = c.orient;
    p.grainAlongLength = !(c.orient == PanelOrient::Vertical || (c.orient == PanelOrient::Frontal && p.role == PartRole::Door));
    p.x0 = c.x0; p.y0 = c.y0; p.z0 = c.z0;
    p.length = c.length; p.width = c.width;
    p.edges = c.edges;
    p.contour = c.contour;
    p.custom = p.edited = true;
    p.ruleEdges = c.edgesAuto;
    // растяжение: панели без формул следуют за габаритом, в котором нарисованы
    const auto& d0 = body.design;
    if (body.freeform && d0[0] > 0 && d0[1] > 0 && d0[2] > 0) {
        double S[3];
        if (!R("W", S[0]) || !R("D", S[1]) || !R("H", S[2])) { S[0] = d0[0]; S[1] = d0[1]; S[2] = d0[2]; }
        double* pos[3] = {&p.x0, &p.y0, &p.z0};
        double* ext[2] = {&p.length, &p.width};
        for (int uvw = 0; uvw < 3; ++uvw) {
            const int ax = axisOf(c.orient, uvw);
            const bool posF = !c.formula[size_t(2 + ax)].empty();
            const bool sizeF = uvw < 2 && !c.formula[size_t(uvw)].empty();
            if (posF && (sizeF || uvw == 2)) continue;
            double lo = *pos[ax], e = uvw < 2 ? *ext[uvw] : p.thickness;
            const double S0 = ax == 0 ? d0[0] : ax == 1 ? d0[1] : d0[2];
            stretchAxis(lo, e, S0, S[ax], uvw == 2 || sizeF);
            if (!posF) *pos[ax] = lo;
            if (uvw < 2 && !sizeF) *ext[uvw] = e;
        }
    }
    if (c.hasFormula()) {
        const double T = p.thickness;
        const Expression::Resolver RT = [&](const std::string& n, double& out) -> bool {
            if (n == "T") { out = T; return true; }
            return R(n, out);
        };
        double* slotv[5] = {&p.length, &p.width, &p.x0, &p.y0, &p.z0};
        static const char* what[5] = {"длина", "ширина", "X", "Y", "Z"};
        for (int i = 0; i < 5; ++i) {
            if (c.formula[size_t(i)].empty()) continue;
            try {
                const double v = Expression::parse(c.formula[size_t(i)]).evaluate(RT);
                if (i < 2 && v < 1) throw ExprError("размер меньше 1 мм");
                *slotv[i] = v;
            } catch (const std::exception& ex) {
                diag.add(Severity::Error, "custom.formula", "«" + c.name + "»: формула (" + what[i] + ") «" + c.formula[size_t(i)] + "» — " + ex.what(), c.id);
            }
        }
    }
    return p;
}

// Касания сохраняются: детали, стоявшие в модели вплотную (грань к грани, с перекрытием по двум другим осям),
// остаются вплотную после растяжения. Подстраивается та, что тянется по этой оси (длина/ширина без формулы);
// если не тянется ни одна — дальняя (верхняя, правая, задняя) едет за ближней. Формулы положения не трогаются.
static void keepContacts(const Assembly& body, std::vector<Part>& parts, size_t first) {
    const auto& d0 = body.design;
    if (!body.freeform || d0[0] <= 0 || d0[1] <= 0 || d0[2] <= 0) return;
    const size_t n = body.customParts.size();
    if (parts.size() < first + n) return;
    struct Box { double lo[3], hi[3]; };
    auto designBox = [&](size_t i) {
        const CustomPart& c = body.customParts[i];
        const double ext[3] = {c.length, c.width, parts[first + i].thickness};
        Box b{{c.x0, c.y0, c.z0}, {c.x0, c.y0, c.z0}};
        for (int uvw = 0; uvw < 3; ++uvw) b.hi[axisOf(c.orient, uvw)] += ext[uvw];
        return b;
    };
    std::vector<Box> D(n);
    for (size_t i = 0; i < n; ++i) D[i] = designBox(i);
    // ось → какой размер детали (0 длина, 1 ширина, 2 толщина)
    auto uvwOf = [](PanelOrient o, int ax) { for (int k = 0; k < 3; ++k) if (axisOf(o, k) == ax) return k; return 2; };
    auto lo = [&](Part& p, int ax) -> double& { return ax == 0 ? p.x0 : ax == 1 ? p.y0 : p.z0; };
    auto extRef = [&](Part& p, int k) -> double& { return k == 0 ? p.length : p.width; };
    for (int pass = 0; pass < 4; ++pass) {
        bool changed = false;
        for (size_t i = 0; i < n; ++i)
            for (size_t j = 0; j < n; ++j) {
                if (i == j) continue;
                for (int ax = 0; ax < 3; ++ax) {
                    if (std::fabs(D[i].hi[ax] - D[j].lo[ax]) > 0.01) continue;
                    bool overlap = true;
                    for (int o = 0; o < 3; ++o)
                        if (o != ax && std::min(D[i].hi[o], D[j].hi[o]) - std::max(D[i].lo[o], D[j].lo[o]) < 0.5) overlap = false;
                    if (!overlap) continue;
                    const CustomPart &ci = body.customParts[i], &cj = body.customParts[j];
                    Part &A = parts[first + i], &B = parts[first + j];
                    const int ka = uvwOf(ci.orient, ax), kb = uvwOf(cj.orient, ax);
                    // край, заданный формулой, главнее касания: формула могла задать зазор намеренно
                    if ((ka < 2 && !ci.formula[size_t(ka)].empty()) || (ka == 2 && !ci.formula[size_t(2 + ax)].empty())) continue;
                    const bool aStretch = ka < 2;
                    const bool bStretch = kb < 2 && cj.formula[size_t(kb)].empty();
                    const bool bPosFree = cj.formula[size_t(2 + ax)].empty();
                    const bool aPosFree = ci.formula[size_t(2 + ax)].empty();
                    const bool bAtFar = D[j].hi[ax] >= d0[size_t(ax == 0 ? 0 : ax == 1 ? 1 : 2)] - 0.01;   // прижата к дальнему краю габарита
                    const bool aAtNear = D[i].lo[ax] <= 0.01;
                    const double aHi = lo(A, ax) + (ka < 2 ? extRef(A, ka) : A.thickness);
                    const double gap = lo(B, ax) - aHi;
                    if (std::fabs(gap) < 1e-6) continue;
                    if (bStretch && bPosFree) {            // B тянется: подводим её ближний край
                        const double e = extRef(B, kb) + gap;
                        if (e < 1) continue;
                        extRef(B, kb) = e;
                        lo(B, ax) = aHi;
                    } else if (aStretch) {                 // A тянется: подводим её дальний край
                        const double e = extRef(A, ka) + gap;
                        if (e < 1) continue;
                        extRef(A, ka) = e;
                    } else if (bPosFree && !bAtFar) {      // обе жёсткие: B едет за A
                        lo(B, ax) = aHi;
                    } else if (aPosFree && !aAtNear) {     // B держится за дальний край — A едет к ней
                        lo(A, ax) += gap;
                    } else {
                        continue;
                    }
                    changed = true;
                }
            }
        if (!changed) break;
    }
}

// Ручные отверстия и пазы своих панелей при растяжении: паз во всю длину тянется, отверстие у дальнего края едет за ним
static void stretchManualOps(const Assembly& body, GeneratedAssembly& g) {
    for (auto& p : g.parts) {
        auto it = body.overrides.find(p.roleKey);
        if (it == body.overrides.end() || it->second.opsAdded.empty() || p.roleKey.rfind("custom.", 0) != 0) continue;
        const std::string cid = p.roleKey.substr(7);
        const CustomPart* c = nullptr;
        for (const auto& x : body.customParts) if (x.id == cid) c = &x;
        if (!c) continue;
        const double dl = p.length - c->length, dw = p.width - c->width;
        if (std::fabs(dl) < 1e-9 && std::fabs(dw) < 1e-9) continue;
        for (auto& o : p.ops) {
            bool manual = false;
            for (const auto& m : it->second.opsAdded) manual |= m.id == o.id;
            if (!manual) continue;
            if (o.type == OpType::Hole) {
                if (o.p1 > c->length / 2) o.p1 += dl;
                if (o.p2 > c->width / 2) o.p2 += dw;
            } else {
                const double L0 = o.alongU ? c->length : c->width, dL = o.alongU ? dl : dw, dO = o.alongU ? dw : dl;
                const double O0 = o.alongU ? c->width : c->length;
                if (o.offset > O0 / 2) o.offset += dO;
                if (o.end >= L0 - 0.5) o.end += dL;
                else if (o.end > L0 / 2) o.end += dL;
                if (o.start > L0 / 2) o.start += dL;
            }
        }
    }
}

// Фурнитура по слотам компонента: количество по формуле, позиция — выбранная при вставке
static void slotHardware(const Project& prj, const Assembly& body, const std::map<std::string, Id>& choice, const Expression::Resolver& R,
                         const Id& hostAsm, const std::string& keyPrefix, const std::map<Id, Id>& partIds, GeneratedAssembly& g) {
    for (const auto& s : body.hwSlots) {
        const HardwareDef* d = slotDef(prj, s, choice);
        int qty = 1;
        try { qty = int(std::lround(Expression::parse(s.quantity).evaluate(R))); }
        catch (const std::exception& ex) {
            g.diag.add(Severity::Error, "component.hwQty", "«" + body.name + "», «" + s.name + "»: количество «" + s.quantity + "» — " + ex.what(), hostAsm);
            continue;
        }
        if (qty <= 0) continue;
        if (!d) g.diag.add(Severity::Warning, "component.hw", "«" + body.name + "»: в каталоге нет позиции для «" + s.name + "» (" +
                                                               hwCategoryName(s.category) + ")", hostAsm);
        HardwareItem h;
        h.id = derivedId(hostAsm, "hw." + keyPrefix + s.key);
        h.kind = kindOf(s.category);
        h.name = d ? d->name : s.name;
        h.article = d ? d->article : "";
        if (d) { h.defId = d->id; h.price = d->price; }
        if (auto it = partIds.find(s.host); it != partIds.end()) h.hostPartId = it->second;
        h.quantity = qty;
        g.hardware.push_back(h);
    }
}

// Связи «точка к точке» внутри набора деталей (по roleKey)
void applyMates(const Assembly& a, GeneratedAssembly& g);

struct Instance {
    const ComponentDef* def = nullptr;
    std::array<double, 3> size{0, 0, 0};      // W, D, H вставки
    std::array<double, 3> origin{0, 0, 0};    // мин. угол в координатах изделия
    std::string key;                          // префикс roleKey деталей
    Id zoneId, frontId;
    const std::map<std::string, Id>* choice = nullptr;
    const std::map<std::string, std::string>* params = nullptr;   // открытые параметры этой вставки
    Expression::Resolver extra;               // внешние переменные: окружение (tLeft…, gLeft…), короб ящика (runner…)
};

// Вставка компонента в изделие: детали в координатах изделия с id от изделия и места вставки
static std::vector<Part> instantiate(const Project& prj, const Assembly& host, const Instance& in, GeneratedAssembly& g) {
    std::vector<Part> out;
    if (!in.def) return out;
    Assembly b = in.def->body;
    b.id = host.id;
    const std::map<std::string, Id> noChoice;
    const auto& choice = in.choice ? *in.choice : noChoice;
    auto setP = [&](const char* n, double v) {
        if (Parameter* p = b.params.find(n)) { char s[32]; std::snprintf(s, sizeof s, "%.9g", v); p->formula = s; }
    };
    setP("W", in.size[0]); setP("D", in.size[1]); setP("H", in.size[2]);
    if (in.params)   // своё значение открытого параметра у этой вставки; закрытые не меняются
        for (const auto& [k, v] : *in.params)
            if (Parameter* p = b.params.find(k); p && p->exposed && !v.empty()) p->formula = v;
    for (const auto& [k, v] : host.materialSlots) b.materialSlots[k] = v;   // материалы — как у изделия
    Diagnostics pd;
    if (!b.params.evaluate(componentResolver(prj, b, choice, in.extra), pd, host.id)) {
        for (const auto& x : pd.items) g.diag.add(x.severity, x.code, "Компонент «" + b.name + "»: " + x.message, host.id);
        return out;
    }
    const Expression::Resolver R = componentResolver(prj, b, choice, in.extra);
    GeneratedAssembly tmp;
    tmp.assemblyId = host.id;
    for (const auto& c : b.customParts) tmp.parts.push_back(makeCustomPart(prj, b, host.materialSlots, c, R, tmp.diag));
    keepContacts(b, tmp.parts, 0);
    applyMates(b, tmp);
    // свойства и ручные операции своих панелей, заданные в модели компонента
    for (auto& p : tmp.parts)
        if (auto it = b.overrides.find(p.roleKey); it != b.overrides.end()) {
            if (!it->second.materialId.empty())
                if (const Material* m = prj.material(it->second.materialId)) { p.materialId = it->second.materialId; p.thickness = m->thickness; }
            if (it->second.edgesSet) { p.edges = it->second.edges; p.ruleEdges = false; }
            if (it->second.contourSet) p.contour = it->second.contour;
        }
    applyCarpentry(b, tmp);   // ус, вполдерева, шип-паз внутри модели компонента
    applyManualOps(b, tmp);
    stretchManualOps(b, tmp);
    for (const auto& x : tmp.diag.items) g.diag.add(x.severity, x.code, "Компонент «" + b.name + "»: " + x.message, host.id);
    std::map<Id, Id> ids;
    for (auto& p : tmp.parts) {
        const Id local = p.id;
        p.roleKey = in.key + "." + local;
        p.id = derivedId(host.id, p.roleKey);
        ids[local] = p.id;
        p.assemblyId = host.id;
        p.x0 += in.origin[0]; p.y0 += in.origin[1]; p.z0 += in.origin[2];
        p.zoneId = in.zoneId;
        p.frontId = in.frontId;
        p.componentId = in.def->id;
        p.groupKey = in.key;
        p.custom = p.edited = false;
        p.keepEdges = !p.ruleEdges;
        for (auto& op : p.ops) op.id = derivedId(p.id, op.id);
        out.push_back(p);
    }
    for (const auto& [x, y] : tmp.joinedPairs)
        if (ids.count(x) && ids.count(y)) g.joinedPairs.push_back({ids[x], ids[y]});
    slotHardware(prj, b, choice, R, host.id, in.key + ".", ids, g);
    return out;
}

// Свободное изделие (компонент «в помещение» или «в ряд кухни»): только свои панели, связи, фурнитура по слотам
static void generateFreeform(const Project& prj, Assembly& a, GeneratedAssembly& g) {
    if (!a.params.evaluate(componentResolver(prj, a, a.hwChoice, {}), g.diag, a.id) || g.diag.hasErrors()) {
        g.notes.push_back("Пересчёт остановлен: исправьте ошибки параметров. Детали не изменены.");
        return;
    }
    const Expression::Resolver R = componentResolver(prj, a, a.hwChoice, {});
    std::map<Id, Id> ids;
    for (const auto& c : a.customParts) {
        g.parts.push_back(makeCustomPart(prj, a, a.materialSlots, c, R, g.diag));
        g.parts.back().assemblyId = a.id;
        ids[c.id] = c.id;
    }
    keepContacts(a, g.parts, 0);
    applyMates(a, g);
    slotHardware(prj, a, a.hwChoice, R, a.id, "", ids, g);
    // габарит — как ниша-лист: виден в режиме «Ниши» и задаёт пределы модели
    ZoneBox zb;
    zb.id = a.root.id; zb.name = "Габарит"; zb.leaf = true;
    zb.x0 = 0; zb.x1 = a.params.get("W"); zb.y0 = 0; zb.y1 = a.params.get("D"); zb.z0 = 0; zb.z1 = a.params.get("H");
    g.zones.push_back(zb);
    g.notes.push_back(std::string("Свободная модель (") + componentMountName(a.mount) + "): панелей " + std::to_string(a.customParts.size()) +
                      ", фурнитуры по слотам " + std::to_string(a.hwSlots.size()));
}

// ---------- граница ниши ----------
// Carcass — деталь корпуса (бок, дно, крыша): face — её внутренняя грань, outer — наружный край изделия.
// Panel — разделитель с панелью: face — грань со стороны ниши, center — ось панели.
// Virtual — деление без панели (между ящиками): face = center = линия деления.
namespace {
struct Bound {
    enum Kind { Carcass, Panel, Virtual } kind = Carcass;
    double face = 0, outer = 0, center = 0;
    std::string key;   // roleKey стенки (для петель и направляющих)
};
struct ZoneGeo {
    double x0, x1, z0, z1;
    Bound L, R, B, T;
};

struct Builder {
    const Project& prj;
    Assembly& a;
    GeneratedAssembly& g;
    Ctx& c;
    const ConstructionMethod& M;
    double W, H, t, tf, tdb, tdd, yFront, yBack;
    Id eFront, eHidden, eFacade;
    std::map<Id, ZoneGeo> geo;
    struct PendingFront { std::string key; const ComponentDef* def; std::map<std::string, Id> choice; std::map<std::string, std::string> params; };
    std::vector<PendingFront> pendingFronts;
    int nPart = 0, nShelf = 0, nDiv = 0, nDrawer = 0, nRod = 0;
    bool failed = false;

    Part& P_(const std::string& key) {
        for (auto& p : g.parts) if (p.roleKey == key) return p;
        return g.parts.front();
    }
    bool has(const std::string& key) const {
        for (const auto& p : g.parts) if (p.roleKey == key) return true;
        return false;
    }

    // наложение фасада на стенку: метод → накладной на корпус и полунакладной на стойку (или вкладной)
    FrontLook::Overlay overlayAt(const Bound& b, const FrontLook& L) const {
        if (L.overlay != FrontLook::Overlay::Method) return L.overlay;
        if (M.fronts == ConstructionMethod::Fronts::Inset) return FrontLook::Overlay::Inset;
        return b.kind == Bound::Carcass ? FrontLook::Overlay::Full : FrontLook::Overlay::Half;
    }
    bool insetFront(const FrontLook& L) const {
        return L.overlay == FrontLook::Overlay::Inset ||
               (L.overlay == FrontLook::Overlay::Method && M.fronts == ConstructionMethod::Fronts::Inset);
    }
    // край фасада по границе ниши: side = −1 (левый/нижний край фасада), +1 (правый/верхний)
    double facadeEdge(const Bound& b, int side, const FrontLook& L) const {
        const double gap = L.gap >= 0 ? L.gap : M.doorGap, eg = L.edgeGap >= 0 ? L.edgeGap : M.edgeGap;
        if (b.kind == Bound::Virtual) return b.center - side * gap / 2;
        switch (overlayAt(b, L)) {
            case FrontLook::Overlay::Inset: return b.face - side * M.insetReveal;
            case FrontLook::Overlay::Half: return b.center - side * gap / 2;
            default: return (2 * b.center - b.face) - side * eg;   // накладной: до дальней грани стенки
        }
    }
    // материал и толщина фасада по виду
    void frontMaterial(const FrontLook& L, Id& mat, double& th) const {
        mat = L.materialId;
        if (mat.empty() && L.style == FrontLook::Style::Glass)
            for (const auto& m : prj.materials) if (m.kind == MaterialKind::Glass) { mat = m.id; break; }
        if (mat.empty()) if (auto it = a.materialSlots.find("facade"); it != a.materialSlots.end()) mat = it->second;
        const Material* m = prj.material(mat);
        th = m ? m->thickness : tf;
    }
    Part& facadePart(const std::string& key, PartRole role, const std::string& name, const FrontLook& L, double x0, double z0,
                     double len, double wid, bool inner, const Id& frontId, const Id& zoneId) {
        Id mat;
        double th;
        frontMaterial(L, mat, th);
        const ComponentDef* fd = L.componentId.empty() ? nullptr : prj.component(L.componentId);
        if (!L.componentId.empty() && !fd)
            g.diag.add(Severity::Warning, "component.missing", "«" + a.name + "», «" + name + "»: свой фасад не найден в проекте — фасад гладкий", a.id);
        if (fd) {
            // свой фасад: сначала «носитель» во весь проём (на нём размечаются петли и ручка), после всех фасадов
            // носитель заменяется деталями компонента, а отверстия переходят в ту деталь, где оказались (expandFronts)
            const double fdep = fd->body.design[1] > 0 ? fd->body.design[1] : th;
            const double y = inner ? yFront + 2 : insetFront(L) ? yFront : yFront - fdep;
            Part& p = c.addPart(key, role, name, "facade", PanelOrient::Frontal, x0, y, z0, len, wid);
            p.materialId = mat;
            p.thickness = fdep;
            p.edges = {eFacade, eFacade, eFacade, eFacade};
            p.frontId = frontId;
            p.zoneId = zoneId;
            p.componentId = fd->id;
            pendingFronts.push_back({key, fd, L.hwChoice, L.cmpParams});
            return p;
        }
        const double y = inner ? yFront + 2 : insetFront(L) ? yFront : yFront - th;
        Part& p = c.addPart(key, role, name, "facade", PanelOrient::Frontal, x0, y, z0, len, wid);
        p.materialId = mat;
        p.thickness = th;
        p.edges = L.style == FrontLook::Style::Glass ? std::array<Id, 4>{} : std::array<Id, 4>{eFacade, eFacade, eFacade, eFacade};
        p.frontId = frontId;
        p.zoneId = zoneId;
        style(p, L, key);
        return p;
    }
    // вид фасада: фрезеровка, окно под стекло и само стекло
    void style(Part& p, const FrontLook& L, const std::string& key) {
        const double f = L.frame;
        if (L.style == FrontLook::Style::Milled || L.style == FrontLook::Style::FrameGlass) {
            if (2 * f + 60 > std::min(p.length, p.width)) {
                g.diag.add(Severity::Warning, "front.frame", "«" + a.name + "», «" + p.name + "»: фасад мал для рамки " + mm(f) +
                                                                 " мм — вид «" + frontStyleName(L.style) + "» не применён", a.id);
                return;
            }
        }
        auto groove = [&](const char* k, PartFace face, bool alongU, double off, double w, double dep, double st, double en, const char* purpose) {
            Operation op;
            op.id = derivedId(p.id, k);
            op.type = OpType::Groove; op.face = face; op.alongU = alongU;
            op.offset = off; op.width = w; op.depth = dep; op.start = st; op.end = en;
            op.purpose = purpose;
            p.ops.push_back(op);
        };
        if (L.style == FrontLook::Style::Milled) {
            const double w = 6, d = 3;
            groove("mill.b", PartFace::A, true, f, w, d, f, p.length - f, "фрезеровка");
            groove("mill.t", PartFace::A, true, p.width - f, w, d, f, p.length - f, "фрезеровка");
            groove("mill.l", PartFace::A, false, f, w, d, f, p.width - f, "фрезеровка");
            groove("mill.r", PartFace::A, false, p.length - f, w, d, f, p.width - f, "фрезеровка");
        } else if (L.style == FrontLook::Style::FrameGlass) {
            const double rb = 8, rd = std::min(6.0, p.thickness - 6);
            groove("window", PartFace::A, true, p.width / 2, p.width - 2 * f, p.thickness, f, p.length - f, "окно под стекло");
            p.ops.back().through = true;
            groove("rebate", PartFace::B, true, p.width / 2, p.width - 2 * f + 2 * rb, rd, f - rb, p.length - f + rb, "четверть под стекло");
            Id gid = L.glassId;
            if (gid.empty()) for (const auto& m : prj.materials) if (m.kind == MaterialKind::Glass) { gid = m.id; break; }
            const Material* gm = prj.material(gid);
            if (!gm) {
                g.diag.add(Severity::Warning, "front.glass", "«" + a.name + "»: в библиотеке нет стекла — стекло фасада не добавлено", a.id);
                return;
            }
            const double gl = p.length - 2 * f + 2 * rb - 2, gw = p.width - 2 * f + 2 * rb - 2;
            Part gp;
            gp.id = derivedId(a.id, "glass." + key);
            gp.roleKey = "glass." + key;
            gp.role = PartRole::Glass;
            gp.name = "Стекло (" + p.name + ")";
            gp.assemblyId = a.id;
            gp.materialId = gid;
            gp.thickness = gm->thickness;
            gp.orient = PanelOrient::Frontal;
            gp.x0 = p.x0 + f - rb + 1; gp.z0 = p.z0 + f - rb + 1;
            gp.y0 = p.y0 + p.thickness - rd;   // в четверти с тыльной стороны
            gp.length = gl; gp.width = gw;
            gp.frontId = p.frontId; gp.zoneId = p.zoneId;
            g.parts.push_back(gp);
        }
    }

    void build(const Zone& z, const ZoneGeo& r, const std::string& name, int depth) {
        geo[z.id] = r;
        ZoneBox zb;
        zb.id = z.id; zb.name = name; zb.leaf = z.leaf(); zb.fill = z.fill; zb.split = z.leaf() ? SplitAxis::None : z.split;
        zb.x0 = r.x0; zb.x1 = r.x1; zb.z0 = r.z0; zb.z1 = r.z1; zb.y0 = yFront; zb.y1 = yBack; zb.depth = depth;
        g.zones.push_back(zb);
        if (z.leaf()) {
            if (z.fill == ZoneFill::Drawer) drawer(z, r, name);
            if (z.fill == ZoneFill::Rod) rod(z, r, name);
            if (z.fill == ZoneFill::Component) nicheComponent(z, r, name);
            return;
        }
        const int n = int(z.kids.size());
        if (int(z.sizes.size()) != n || int(z.dividers.size()) != n - 1) {
            g.diag.add(Severity::Error, "zone.data", "«" + a.name + "», " + name + ": повреждено деление ниши", a.id);
            failed = true;
            return;
        }
        const bool X = z.split == SplitAxis::X;
        const double span = X ? r.x1 - r.x0 : r.z1 - r.z0;
        double panels = 0;
        for (const auto& d : z.dividers) if (d.panel) panels += t;
        std::string why;
        const auto len = resolveSizes(z.sizes, span - panels, &why);
        for (double v : len)
            if (v < M.minZone - 1e-6) {
                g.diag.add(Severity::Error, "zone.size", "«" + a.name + "», " + name + ": ниша " + mm(v) + " мм меньше допустимой " +
                                                             mm(M.minZone) + " мм. " + (why.empty() ? "Уменьшите число делений или размеры ниш." : why), a.id);
                failed = true;
                return;
            }
        double cur = X ? r.x0 : r.z0;
        Bound prev = X ? r.L : r.B;
        for (int i = 0; i < n; ++i) {
            ZoneGeo k = r;
            const double a0 = cur, a1 = cur + len[i];
            Bound next = X ? r.R : r.T;
            if (i < n - 1) {
                const Divider& d = z.dividers[i];
                const std::string key = "div." + z.id + "." + std::to_string(i);
                if (d.panel) {
                    next = {Bound::Panel, a1, 0, a1 + t / 2, key};
                    divider(z, i, d, X, a1, r, key, name);
                    cur = a1 + t;
                } else {
                    next = {Bound::Virtual, a1, 0, a1, key};
                    cur = a1;
                }
            }
            if (X) { k.x0 = a0; k.x1 = a1; k.L = prev; k.R = next; }
            else { k.z0 = a0; k.z1 = a1; k.B = prev; k.T = next; }
            if (i < n - 1 && z.dividers[i].panel) {   // граница следующей ниши — другая грань той же панели
                prev = {Bound::Panel, a1 + t, 0, a1 + t / 2, next.key};
            } else if (i < n - 1) {
                prev = next;
            }
            build(z.kids[i], k, (depth == 0 ? "Ниша " : name + ".") + std::to_string(i + 1), depth + 1);
            if (failed) return;
        }
    }

    void divider(const Zone& z, int i, const Divider& d, bool X, double at, const ZoneGeo& r, const std::string& key,
                 const std::string& zoneName) {
        const std::string where = zoneName.empty() ? "" : " (" + zoneName + ")";
        Part* p;
        if (X) {
            const double y0 = yFront + M.dividerSetback;
            p = &c.addPart(key, PartRole::Partition, "Стойка " + std::to_string(++nPart) + where, "body", PanelOrient::Vertical,
                           at, y0, r.z0, yBack - y0, r.z1 - r.z0);
        } else if (d.adjustable) {
            const double y0 = yFront + M.shelfSetback;
            p = &c.addPart(key, PartRole::Shelf, "Полка " + std::to_string(++nShelf) + where, "body", PanelOrient::Horizontal,
                           r.x0 + M.shelfSideGap, y0, at, r.x1 - r.x0 - 2 * M.shelfSideGap, yBack - y0);
        } else {
            const double y0 = yFront + M.dividerSetback;
            p = &c.addPart(key, PartRole::Divider, "Полка жёсткая " + std::to_string(++nDiv) + where, "body", PanelOrient::Horizontal,
                           r.x0, y0, at, r.x1 - r.x0, yBack - y0);
        }
        p->edges = X ? std::array<Id, 4>{eFront, Id{}, Id{}, Id{}} : std::array<Id, 4>{Id{}, Id{}, eFront, Id{}};
        p->zoneId = z.id;
        p->divider = i;
    }

    // фасадный прямоугольник по границам ниши
    void facadeRect(const ZoneGeo& r, const FrontLook& L, double& x0, double& x1, double& z0, double& z1) const {
        x0 = facadeEdge(r.L, -1, L); x1 = facadeEdge(r.R, +1, L);
        z0 = facadeEdge(r.B, -1, L); z1 = facadeEdge(r.T, +1, L);
    }

    // Ручка / толкатель / Gola. kind: 0 — дверь, 1 — ящик, 2 — откидной
    void opening(Part& p, const FrontLook& L, int kind, bool hingeLeft, const std::string& key) {
        if (L.opening == FrontLook::Opening::PushToOpen) {
            const int n = kind == 0 && p.width > 1600 ? 2 : 1;
            c.hwDef(HardwareKind::Handle, "push." + key, nullptr, kind == 1 ? "Push-to-open для направляющих ящика" : "Толкатель push-to-open",
                    "PUSH", p.id, n);
            return;
        }
        if (L.opening == FrontLook::Opening::Gola) {
            c.hwDef(HardwareKind::Handle, "gola." + key, nullptr, "Профиль Gola (интегрированная ручка)", "GOLA", p.id, 1, p.length);
            return;
        }
        if (L.handleId == kNoHardware) { g.notes.push_back("«" + p.name + "»: ручка убрана вручную"); return; }
        const HardwareDef* d = L.handleId.empty() ? c.def("handle") : prj.hardwareDef(L.handleId);
        const double C = d ? d->p("centers") : 128.0, D = d ? d->p("holeDiameter") : 5.0;
        const double E = L.handleEdge >= 0 ? L.handleEdge : d ? d->p("edgeOffset") : 40.0;
        const bool vert = L.orient == FrontLook::Orient::Vertical || (L.orient == FrontLook::Orient::Auto && kind == 0);
        double u, v;
        if (kind == 0) {
            u = vert ? (hingeLeft ? p.length - E : E) : (hingeLeft ? p.length - E - C / 2 : E + C / 2);
            v = L.handleHeight >= 0 ? L.handleHeight : std::min(p.width / 2, 1000.0);
        } else if (kind == 1) {
            u = p.length / 2;
            v = L.handleHeight >= 0 ? L.handleHeight : p.width / 2;
        } else {
            u = p.length / 2;
            v = L.handleHeight >= 0 ? L.handleHeight : E;
        }
        const double along = vert ? p.width : p.length, at = vert ? v : u;
        if (at - C / 2 < 8 || at + C / 2 > along - 8 || u < 8 || u > p.length - 8 || v < 8 || v > p.width - 8) {
            g.diag.add(Severity::Warning, "front.handle", "«" + a.name + "», «" + p.name + "»: ручка " + mm(C) +
                                                              " мм не помещается на фасаде в заданном месте — выберите другую или смените положение", p.id);
            return;
        }
        const char* purpose = L.style == FrontLook::Style::Glass ? "ручка (сверлит стекольщик)" : "ручка";
        if (vert) {
            c.hole(p, "handle.1", PartFace::B, u, v - C / 2, D, p.thickness, true, purpose);
            c.hole(p, "handle.2", PartFace::B, u, v + C / 2, D, p.thickness, true, purpose);
        } else {
            c.hole(p, "handle.1", PartFace::B, u - C / 2, v, D, p.thickness, true, purpose);
            c.hole(p, "handle.2", PartFace::B, u + C / 2, v, D, p.thickness, true, purpose);
        }
        c.hwDef(HardwareKind::Handle, "handle." + key, d, "Ручка-скоба " + mm(C) + " мм", "H-" + mm(C), p.id, 1);
    }

    // петля под наложение: из слота, а если в слоте другой тип — такая же петля нужного типа из каталога
    // петли фасада: «без петель», своя позиция каталога или подбор по наложению
    const HardwareDef* hingeOf(const FrontLook& L, int overlayCode, bool& none) const {
        none = L.hingeId == kNoHardware;
        if (none) return nullptr;
        if (const HardwareDef* d = prj.hardwareDef(L.hingeId); d && d->category == HwCategory::Hinge) return d;
        return hingeFor(overlayCode);
    }
    const HardwareDef* hingeFor(int overlayCode) const {
        const HardwareDef* d = c.def("hinge");
        if (d && int(d->p("overlay")) == overlayCode) return d;
        const HardwareDef* any = nullptr;
        for (const auto& h : prj.hardware)
            if (h.category == HwCategory::Hinge && int(h.p("overlay")) == overlayCode) {
                if (d && h.brand == d->brand) return &h;
                if (!any) any = &h;
            }
        return any ? any : d;
    }

    // подъёмник откидного фасада: по массе фасада и его высоте
    void lift(Part& p, const FrontLook& L, const std::string& key) {
        if (L.liftId == kNoHardware) { g.notes.push_back("«" + p.name + "»: подъёмник убран вручную"); return; }
        double mass = 0;
        for (const auto& q : g.parts)
            if (q.frontId == p.frontId && (q.id == p.id || q.role == PartRole::Glass)) {
                const Material* m = prj.material(q.materialId);
                mass += q.length * q.width * q.thickness * 1e-9 * (m ? m->density : 750);
            }
        const int n = p.length > 600 ? 2 : 1;
        const double need = mass * 9.81 * 1.5 / n;   // усилие газлифта на один подъёмник, Н
        const HardwareDef* pick = L.liftId.empty() ? nullptr : prj.hardwareDef(L.liftId);
        if (!pick) {
            double best = 1e18;
            for (const auto& h : prj.hardware) {
                if (h.category != HwCategory::Lift) continue;
                if (p.width < h.p("minHeight") || p.width > h.p("maxHeight")) continue;
                const bool gas = int(h.p("type")) == 0;
                const double f = gas ? h.p("force") : 1e9;   // механизм настраивается под массу
                if (gas && f < need) continue;
                if (f < best) { best = f; pick = &h; }
            }
        }
        char mbuf[64];
        std::snprintf(mbuf, sizeof mbuf, "%.1f", mass);
        if (!pick) {
            g.diag.add(Severity::Warning, "lift.none", "«" + a.name + "», «" + p.name + "»: подъёмник не подобран (масса " + mbuf +
                                                           " кг, высота " + mm(p.width) + " мм) — добавьте подходящий в каталог фурнитуры", p.id);
            return;
        }
        c.hwDef(HardwareKind::Hinge, "lift." + key, pick, "Подъёмник", "LIFT", p.id, n);
        g.notes.push_back("«" + p.name + "»: масса " + std::string(mbuf) + " кг, подъёмник «" + pick->name + "» × " + std::to_string(n));
    }

    void drawer(const Zone& z, const ZoneGeo& r, const std::string& zname) {
        const int num = ++nDrawer;
        const std::string dk = z.id;
        const std::string dn = "ящика " + std::to_string(num);
        if (r.L.kind == Bound::Virtual || r.R.kind == Bound::Virtual) {
            g.diag.add(Severity::Error, "drawer.walls", "«" + a.name + "», " + zname + ": у ящика нет стенки слева или справа для направляющих", a.id);
            return;
        }
        const Front* fRec = drawerFrontOf(a, z.id);
        const FrontLook L = fRec ? fRec->look : FrontLook{};
        // ящик за дверью — внутренний: фасад в проёме ниши, с запасом под петли двери, без выступающей ручки
        const bool inner = coveredByDoor(a, z.id);
        double fx0, fx1, fz0, fz1;
        if (inner) {
            const double hc = 20;   // плечо петли двери внутри корпуса
            fx0 = r.L.face + (r.L.kind == Bound::Virtual ? 2 : hc);
            fx1 = r.R.face - (r.R.kind == Bound::Virtual ? 2 : hc);
            fz0 = r.z0 + 2; fz1 = r.z1 - 2;
        } else {
            facadeRect(r, L, fx0, fx1, fz0, fz1);
        }
        const double fh = fz1 - fz0;
        Part& fr = facadePart("dfront." + dk, PartRole::DrawerFront, (inner ? "Внутренний фасад " : "Фасад ") + dn, L, fx0, fz0, fx1 - fx0, fh, inner, fRec ? fRec->id : Id{}, z.id);
        fr.zoneId = z.id;
        if (fRec) fr.frontId = fRec->id;
        if (inner) {
            g.notes.push_back(zname + ": ящик за дверью — внутренний (фасад в проёме, отступ 20 мм под петли)");
            if (L.opening == FrontLook::Opening::Handle)
                g.diag.add(Severity::Info, "drawer.inner", "«" + a.name + "», " + zname + ": у внутреннего ящика ручка не ставится — упрётся в дверь; "
                                                                 "отверстия не размечены (выберите push-to-open или врезную ручку)", a.id);
            else opening(P_("dfront." + dk), L, 1, false, dk);
        } else {
            opening(P_("dfront." + dk), L, 1, false, dk);
        }
        const double y0 = inner ? P_("dfront." + dk).y0 + P_("dfront." + dk).thickness : yFront;

        const DrawerSpec spec = fRec ? fRec->drawer : DrawerSpec{};
        const bool noRun = spec.runnerId == kNoHardware;   // без направляющих: короб по направляющим изделия, без позиции и отверстий
        const HardwareDef* rdef = spec.runnerId.empty() || noRun ? c.def("runner") : prj.hardwareDef(spec.runnerId);
        const int rtype = rdef ? int(rdef->p("type")) : 0;
        std::vector<double> lens = rdef ? rdef->lengthList() : std::vector<double>{};
        if (lens.empty()) for (double L = 250; L <= 650; L += 50) lens.push_back(L);
        const double clearance = rdef ? rdef->p("minClearance") : 10.0;
        const double depthAvail = yBack - (inner ? yFront + 2 + tf : yFront);
        double runner = 0;
        if (spec.length > 0) {
            for (double L : lens) if (L <= spec.length + 1e-6) runner = L;   // заданная длина — ближайшая из ряда (не длиннее)
            if (runner == 0) runner = lens.front();
            if (std::fabs(runner - spec.length) > 1e-6)
                g.diag.add(Severity::Info, "drawer.length", "«" + a.name + "», " + zname + ": направляющих " + mm(spec.length) +
                                                               " мм нет в ряду — взята " + mm(runner) + " мм", a.id);
            if (runner > depthAvail - clearance) {
                g.diag.add(Severity::Error, "drawer.depth", "«" + a.name + "», " + zname + ": направляющая " + mm(runner) + " мм не помещается в глубину " +
                                                               mm(depthAvail) + " мм (нужен запас " + mm(clearance) + " мм)", a.id);
                return;
            }
        } else {
            for (double L : lens) if (L <= depthAvail - clearance) runner = L;
        }
        if (runner == 0) {
            g.diag.add(Severity::Error, "rule.runner", "«" + a.name + "», " + zname + ": глубина " + mm(depthAvail) +
                                                           " мм мала для направляющих (мин. " + mm(lens.front() + clearance) + ")", a.id);
            return;
        }
        if (spec.load > 0 && rdef && spec.load > rdef->p("maxLoad") + 1e-6)
            g.diag.add(Severity::Warning, "drawer.load", "«" + a.name + "», " + zname + ": нагрузка " + mm(spec.load) + " кг больше допустимой для «" +
                                                            rdef->name + "» (" + mm(rdef->p("maxLoad")) + " кг)", a.id);
        const double innerW = r.R.face - r.L.face;
        const double y0b = y0;
        double boxH, bz;
        if (rtype == 2) {
            boxH = rdef->p("sideHeight");
            bz = std::max(r.z0 + 3, fz0 + 15);
        } else {
            boxH = spec.boxHeight > 0 ? spec.boxHeight : fh - M.drawerBoxReduce;
            bz = std::max(r.z0 + 3, fz0 + (fh - boxH) / 2);
            if (spec.boxHeight <= 0 && bz + boxH > r.z1 - 3) boxH = r.z1 - 3 - bz;
        }
        if (bz + boxH > r.z1 - 3 + 1e-6) {
            g.diag.add(Severity::Error, "drawer.height", "«" + a.name + "», " + zname + ": короб " + mm(boxH) + " мм не помещается в нишу высотой " +
                                                             mm(r.z1 - r.z0) + " мм", a.id);
            return;
        }
        const double rg = rtype == 2 ? 0 : rdef ? rdef->p("sideGap") : M.runnerGap;
        const double bw = innerW - 2 * rg;
        if (boxH < 50 || bw < 100) {
            g.diag.add(Severity::Error, "drawer.size", "«" + a.name + "», " + zname + ": ниша мала для ящика (короб " + mm(bw) + "×" + mm(boxH) + ")", a.id);
            return;
        }
        const double bx = r.L.face + rg;
        std::vector<std::string> keys = {"dfront."};
        const ComponentDef* boxDef = spec.componentId.empty() ? nullptr : prj.component(spec.componentId);
        if (!spec.componentId.empty() && !boxDef)
            g.diag.add(Severity::Warning, "component.missing", "«" + a.name + "», " + zname + ": конструкция короба не найдена — короб встроенный", a.id);
        if (boxDef) {
            // свой короб: габарит — по нише и направляющим (W — между направляющими, D — длина направляющей, H — высота короба);
            // в формулах — runner (длина), runner.* (параметры направляющих), nicheW, frontH
            const double runLen = runner, nW = innerW, fH = fh;
            const HardwareDef* rd = rdef;
            Instance in;
            in.def = boxDef;
            in.size = {bw, runner, boxH};
            in.origin = {bx + spec.cmpOffset[0], y0b + spec.cmpOffset[1], bz + spec.cmpOffset[2]};
            in.key = "dbox." + dk;
            in.zoneId = z.id;
            in.choice = &spec.hwChoice;
            in.params = &spec.cmpParams;
            const double gL = in.origin[0] - r.L.face, gR = r.R.face - (in.origin[0] + bw), gB = in.origin[2] - r.z0,
                         gT = r.z1 - (in.origin[2] + boxH), gK = yBack - (in.origin[1] + runner), gF = in.origin[1] - yFront;
            in.extra = envOf(r, gL, gR, gB, gT, gK, gF, [runLen, nW, fH, rd](const std::string& n, double& out) -> bool {
                if (n == "runner") { out = runLen; return true; }
                if (n == "nicheW") { out = nW; return true; }
                if (n == "frontH") { out = fH; return true; }
                if (n.rfind("runner.", 0) == 0 && rd) { out = rd->p(n.substr(7)); return true; }
                return false;
            });
            auto parts = instantiate(prj, a, in, g);
            if (parts.empty()) {
                g.diag.add(Severity::Error, "drawer.component", "«" + a.name + "», " + zname + ": короб «" + boxDef->body.name + "» не построен", a.id);
                return;
            }
            const Id host = parts.front().id;
            for (auto& p : parts) g.parts.push_back(p);
            c.hwDef(HardwareKind::Runner, "runner." + dk, rdef, "Направляющие (пара)", "RUN-" + mm(runner), host, 1, runner);
        } else if (rtype == 2) {
            // металлобокс: боковины — в комплекте; из плиты дно (на полках боковин) и задняя стенка (на дне)
            const double tb = tdb;
            const double dW = innerW - rdef->p("bottomDeductW"), dL = runner - rdef->p("bottomDeductL");
            const double kW = innerW - rdef->p("backDeductW"), kH = rdef->p("backHeight");
            if (dW < 100 || kW < 100) {
                g.diag.add(Severity::Error, "drawer.size", "«" + a.name + "», " + zname + ": ниша узка для металлобокса", a.id);
                return;
            }
            Part& bt = c.addPart("dbottom." + dk, PartRole::DrawerBottom, "Дно " + dn, "drawerBox", PanelOrient::Horizontal,
                                 r.L.face + (innerW - dW) / 2, y0b, bz + 7, dW, dL);
            bt.edges = {Id{}, Id{}, eHidden, Id{}};
            Part& bk = c.addPart("dback." + dk, PartRole::DrawerBack, "Задняя стенка " + dn, "drawerBox", PanelOrient::Frontal,
                                 r.L.face + (innerW - kW) / 2, y0b + dL - tb, bz + 7 + bt.thickness, kW, kH);
            bk.edges = {Id{}, Id{}, Id{}, eHidden};
            keys.insert(keys.end(), {"dbottom.", "dback."});
            c.hwDef(HardwareKind::Runner, "runner." + dk, rdef, "Металлобокс", "MBOX", P_("dbottom." + dk).id, 1, runner);
            c.hwDef(HardwareKind::Runner, "front." + dk, nullptr, "Крепление фасада к металлобоксу (пара)", "MBOX-F", P_("dbottom." + dk).id, 1);
        } else {
            const bool hidden = rtype == 1;
            const double go = hidden ? rdef->p("bottomRecess") : M.drawerGrooveOffset;
            const double gw = M.drawerGrooveWidth, gd = M.drawerGrooveDepth;
            Part& s1 = c.addPart("dside.L." + dk, PartRole::DrawerSide, "Бок левый " + dn, "drawerBox", PanelOrient::Vertical, bx, y0b, bz, runner, boxH);
            s1.edges = {eHidden, eHidden, Id{}, eHidden};
            Part& s2 = c.addPart("dside.R." + dk, PartRole::DrawerSide, "Бок правый " + dn, "drawerBox", PanelOrient::Vertical, bx + bw - tdb, y0b, bz,
                                 runner, boxH);
            s2.edges = {eHidden, eHidden, Id{}, eHidden};
            for (auto [key, face] : {std::pair<std::string, PartFace>{"dside.L." + dk, PartFace::A}, std::pair<std::string, PartFace>{"dside.R." + dk, PartFace::B}}) {
                Operation op;
                Part& sp = P_(key);
                op.id = derivedId(sp.id, "groove.bottom");
                op.type = OpType::Groove; op.face = face; op.alongU = true;
                op.offset = go + gw / 2; op.width = gw; op.depth = gd; op.start = 0; op.end = runner;
                op.purpose = "паз под дно";
                sp.ops.push_back(op);
            }
            const double pz = bz + go + gw;
            Part& f2 = c.addPart("dfrontin." + dk, PartRole::DrawerBack, "Лоб " + dn, "drawerBox", PanelOrient::Frontal, bx + tdb, y0b, pz,
                                 bw - 2 * tdb, boxH - go - gw);
            f2.edges = {Id{}, Id{}, Id{}, eHidden};
            Part& bk = c.addPart("dback." + dk, PartRole::DrawerBack, "Задняя стенка " + dn, "drawerBox", PanelOrient::Frontal, bx + tdb,
                                 y0b + runner - tdb, pz, bw - 2 * tdb, boxH - go - gw);
            bk.edges = {Id{}, Id{}, Id{}, eHidden};
            c.addPart("dbottom." + dk, PartRole::DrawerBottom, "Дно " + dn, "drawerBottom", PanelOrient::Horizontal, bx + tdb - (gd - 1), y0b,
                      bz + go + (gw - tdd) / 2, bw - 2 * tdb + 2 * (gd - 1), runner);
            keys.insert(keys.end(), {"dside.L.", "dside.R.", "dfrontin.", "dback.", "dbottom."});
            if (hidden) {   // крючки направляющих скрытого монтажа — в задней стенке у низа
                Part& b2 = P_("dback." + dk);
                c.hole(b2, "hook.1", PartFace::B, 10, 6, 6, 10, false, "крючок направляющей");
                c.hole(b2, "hook.2", PartFace::B, b2.length - 10, 6, 6, 10, false, "крючок направляющей");
                c.hwDef(HardwareKind::Runner, "lock." + dk, nullptr, "Замки направляющих скрытого монтажа (пара)", "LOCK", P_("dside.L." + dk).id, 1);
            }
            c.hwDef(HardwareKind::Runner, "runner." + dk, rdef, "Направляющие шариковые (пара)", "BB-" + mm(runner), P_("dside.L." + dk).id, 1, runner);
        }
        for (const auto& k : keys) P_(k + dk).zoneId = z.id;
        if (boxDef) {   // фасад ящика едет вместе с коробом — детали короба с той же нишей
            for (auto& p : g.parts) if (p.componentId == boxDef->id && p.zoneId == z.id) p.motion = PartMotion::Slide;
        }
        if (noRun) {
            const Id rid = derivedId(a.id, "hw.runner." + dk);
            g.hardware.erase(std::remove_if(g.hardware.begin(), g.hardware.end(), [&](const HardwareItem& h) { return h.id == rid; }), g.hardware.end());
            g.notes.push_back(zname + ": направляющие убраны вручную");
            return;
        }
        // отверстия крепления направляющих на стенках ниши
        const double rhD = rdef ? rdef->p("holeDiameter") : 5, rhDepth = rdef ? rdef->p("holeDepth") : 12;
        const double rhF = rdef ? rdef->p("holeFront") : 37, rhB = rdef ? rdef->p("holeBack") : 37;
        const double hh = rdef ? rdef->p("holeHeight") : -1;
        const double rz = bz + (hh >= 0 ? hh : boxH / 2);
        for (int side = 0; side < 2; ++side) {
            const Bound& b = side == 0 ? r.L : r.R;
            if (!has(b.key)) continue;
            Part& w = P_(b.key);
            const PartFace face = side == 0 ? PartFace::A : PartFace::B;
            for (auto [pos, idx] : {std::pair<double, int>{rhF, 0}, std::pair<double, int>{runner - rhB, 1}}) {
                const double uw = (y0b - w.y0) + pos + (side == 1 ? (idx == 0 ? 32 : -32) : 0);
                const double u = c.freeU(w, face, uw, rz - w.z0, rhD, rhDepth, 8, w.length - 8);
                c.hole(w, "runner." + dk + "." + std::to_string(idx), face, u, rz - w.z0, rhD, rhDepth, false, "направляющая");
            }
        }
        g.notes.push_back(zname + ": ящик — " + (boxDef ? "«" + boxDef->body.name + "»" : std::string(drawerBoxName(rtype))) +
                          ", направляющие " + mm(runner) + " мм");
    }

    // Свои фасады: носитель → детали компонента. Главная (наибольшая лицевая) деталь наследует id и ключ носителя,
    // отверстия носителя (чашки петель, ручка) переходят в деталь, в которую попадают.
    void expandFronts() {
        for (const auto& pf : pendingFronts) {
            size_t ci = g.parts.size();
            for (size_t i = 0; i < g.parts.size(); ++i) if (g.parts[i].roleKey == pf.key) ci = i;
            if (ci == g.parts.size()) continue;
            const Part carrier = g.parts[ci];
            Instance in;
            in.def = pf.def;
            in.size = {carrier.length, carrier.thickness, carrier.width};
            in.origin = {carrier.x0, carrier.y0, carrier.z0};
            in.key = pf.key;
            in.zoneId = carrier.zoneId;
            in.frontId = carrier.frontId;
            in.choice = &pf.choice;
            in.params = &pf.params;
            auto parts = instantiate(prj, a, in, g);
            if (parts.empty()) {
                g.diag.add(Severity::Warning, "front.component", "«" + a.name + "», «" + carrier.name + "»: свой фасад «" + pf.def->body.name +
                                                                   "» не построен — оставлен гладкий", a.id);
                g.parts[ci].componentId.clear();
                continue;
            }
            size_t main = 0;
            double best = -1;
            for (size_t i = 0; i < parts.size(); ++i) {
                Part& p = parts[i];
                const bool face = p.role == PartRole::Door || p.role == PartRole::DrawerFront;
                if (face) p.role = carrier.role;
                if (face && !p.keepEdges) { p.edges = carrier.edges; p.keepEdges = true; }
                p.motion = carrier.motion;
                const double area = p.length * p.width + (face ? 1e12 : 0);
                if (area > best) { best = area; main = i; }
            }
            for (size_t i = 0; i < parts.size(); ++i)
                if (i == main) { parts[i].roleKey = carrier.roleKey; parts[i].id = carrier.id; parts[i].name = carrier.name; }
                else parts[i].name = carrier.name + ": " + parts[i].name;
            int lost = 0;
            for (const auto& op : carrier.ops) {
                const double wx = carrier.x0 + (op.type == OpType::Hole ? op.p1 : 0), wz = carrier.z0 + (op.type == OpType::Hole ? op.p2 : 0);
                Part* host = nullptr;
                for (auto& p : parts) {
                    if (p.orient != PanelOrient::Frontal || op.type != OpType::Hole) continue;
                    const double r = op.diameter / 2;
                    if (wx - r < p.x0 - 1e-6 || wx + r > p.x0 + p.length + 1e-6 || wz - r < p.z0 - 1e-6 || wz + r > p.z0 + p.width + 1e-6) continue;
                    if (!host || p.thickness > host->thickness) host = &p;
                }
                if (!host) { ++lost; continue; }
                Operation o = op;
                o.p1 = wx - host->x0; o.p2 = wz - host->z0;
                if (o.depth > host->thickness - 2 && !o.through) o.depth = std::max(1.0, host->thickness - 2);
                host->ops.push_back(o);
            }
            if (lost)
                g.diag.add(Severity::Warning, "front.componentOps", "«" + a.name + "», «" + carrier.name + "»: " + std::to_string(lost) +
                                                                      " отв. (петли/ручка) не попали ни в одну деталь своего фасада — проверьте модель", a.id);
            g.parts.erase(g.parts.begin() + long(ci));
            for (auto& p : parts) g.parts.push_back(p);
        }
        pendingFronts.clear();
    }

    // окружение ниши для формул компонента (как контекст SWOODBox): толщины стенок вокруг и зазоры до них
    static double wallT(const Bound& b) { return b.kind == Bound::Virtual ? 0.0 : std::fabs(b.outer - b.face); }
    Expression::Resolver envOf(const ZoneGeo& r, double gl, double gr, double gb, double gt, double gk, double gf,
                               Expression::Resolver more = {}) const {
        const double tl = wallT(r.L), tr = wallT(r.R), tb = wallT(r.B), tt = wallT(r.T), tk = hasBack() ? tdb : 0.0;
        return [=](const std::string& n, double& out) -> bool {
            if (more && more(n, out)) return true;
            static const char* names[] = {"tLeft", "tRight", "tBottom", "tTop", "tBack", "gLeft", "gRight", "gBottom", "gTop", "gBack", "gFront"};
            const double vals[] = {tl, tr, tb, tt, tk, gl, gr, gb, gt, gk, gf};
            for (int i = 0; i < 11; ++i) if (n == names[i]) { out = vals[i]; return true; }
            return false;
        };
    }
    bool hasBack() const { for (const auto& p : g.parts) if (p.role == PartRole::Back) return true; return false; }

    // компонент «в нишу»: габарит — ниша в свету (ширина × глубина × высота)
    void nicheComponent(const Zone& z, const ZoneGeo& r, const std::string& zname) {
        const ComponentDef* d = prj.component(z.componentId);
        if (!d) {
            g.diag.add(Severity::Error, "component.missing", "«" + a.name + "», " + zname + ": компонент наполнения не найден в проекте", a.id);
            return;
        }
        if (d->body.mount != ComponentMount::Niche)
            g.diag.add(Severity::Warning, "component.mount", "«" + a.name + "», " + zname + ": «" + d->body.name + "» сделан для места «" +
                                                              componentMountName(d->body.mount) + "», а стоит в нише", a.id);
        Instance in;
        in.def = d;
        in.size = {r.x1 - r.x0, yBack - yFront, r.z1 - r.z0};
        in.origin = {r.x0 + z.cmpOffset[0], yFront + z.cmpOffset[1], r.z0 + z.cmpOffset[2]};
        in.key = "cmp." + z.id;
        in.zoneId = z.id;
        in.choice = &z.hwChoice;
        in.params = &z.cmpParams;
        in.extra = envOf(r, z.cmpOffset[0], -z.cmpOffset[0], z.cmpOffset[2], -z.cmpOffset[2], -z.cmpOffset[1], z.cmpOffset[1]);
        for (auto& p : instantiate(prj, a, in, g)) g.parts.push_back(p);
        g.notes.push_back(zname + ": компонент «" + d->body.name + "»");
    }

    void rod(const Zone& z, const ZoneGeo& r, const std::string& zname) {
        const double len = r.x1 - r.x0 - 2;
        HardwareItem h;
        h.id = derivedId(a.id, "hw.rod." + z.id);
        h.kind = HardwareKind::Leg;   // учёт как длинномер
        h.name = "Штанга для одежды " + mm(len) + " мм (" + zname + ")";
        h.article = "ROD";
        h.length = len;
        h.quantity = 1;
        if (r.L.kind != Bound::Virtual && has(r.L.key)) h.hostPartId = P_(r.L.key).id;
        g.hardware.push_back(h);
        if (r.z1 - r.z0 < 900) g.diag.add(Severity::Info, "rod.height", "«" + a.name + "», " + zname + ": под штангу обычно нужно от 900 мм в свету", a.id);
        ++nRod;
    }

    void front(const Front& f) {
        if (f.kind == FrontKind::Drawer) return;   // фасады ящиков строит drawer()
        const FrontLook& L = f.look;
        double x0 = 1e18, x1 = -1e18, z0 = 1e18, z1 = -1e18;
        const ZoneGeo* left = nullptr;
        const ZoneGeo* right = nullptr;
        for (const Id& zid : f.zones) {
            auto it = geo.find(zid);
            if (it == geo.end()) continue;
            double a0, a1, b0, b1;
            facadeRect(it->second, L, a0, a1, b0, b1);
            if (a0 < x0) { x0 = a0; left = &it->second; }
            if (a1 > x1) { x1 = a1; right = &it->second; }
            z0 = std::min(z0, b0); z1 = std::max(z1, b1);
        }
        if (!left) return;
        const double gap = L.gap >= 0 ? L.gap : M.doorGap;
        const double fw = x1 - x0, dh = z1 - z0;
        const std::string fk = "front." + f.id;
        const bool glassDoor = L.style == FrontLook::Style::Glass;
        if (f.kind == FrontKind::Flap) {
            Part& fl = facadePart(fk, PartRole::Door, "Откидной фасад", L, x0, z0, fw, dh, false, f.id, f.zones.front());
            fl.frontId = f.id;
            fl.zoneId = f.zones.front();
            const int code = int(overlayAt(left->T, L) == FrontLook::Overlay::Inset ? 2 : overlayAt(left->T, L) == FrontLook::Overlay::Half ? 1 : 0);
            bool noH = false;
            const HardwareDef* hd = hingeOf(L, code, noH);
            const double cup = hd ? hd->p("cupOffset") : c.rule("hinge.cupOffset");
            const int hn = std::max(2, int(std::ceil(fw / 600.0)) + 1);
            if (!glassDoor && !noH)
                for (int h = 0; h < hn; ++h) {
                    const double u = c.rule("hinge.edgeOffset") + (fw - 2 * c.rule("hinge.edgeOffset")) * h / (hn - 1);
                    c.hole(P_(fk), "hinge." + std::to_string(h), PartFace::B, u, dh - cup, hd ? hd->p("cupDiameter") : 35,
                           hd ? hd->p("cupDepth") : 12.5, false, "чашка петли");
                }
            if (!noH) c.hwDef(HardwareKind::Hinge, "hinge." + fk, glassDoor ? nullptr : hd, "Петля для стеклянного фасада", "HG-G", P_(fk).id, hn);
            else g.notes.push_back("«" + P_(fk).name + "»: петли убраны вручную");
            opening(P_(fk), L, 2, false, fk);
            lift(P_(fk), L, fk);
            return;
        }
        if (f.kind == FrontKind::Fixed) {   // глухая (фальш-) панель: без петель и ручки, крепится к корпусу
            facadePart(fk, PartRole::Door, "Фальш-панель", L, x0, z0, fw, dh, false, f.id, f.zones.front());
            c.hwDef(HardwareKind::Handle, "fix." + fk, nullptr, "Крепление фальш-панели (уголок)", "FIX", P_(fk).id, 2);
            return;
        }
        const bool pair = f.kind == FrontKind::DoorPair || (f.hinge == HingeSide::Auto && fw > M.doorMaxWidth);
        const int doors = pair ? 2 : 1;
        const double dw = pair ? (fw - gap) / 2 : fw;
        int hingeCount = dh <= 900 ? int(c.rule("hinge.h900")) : dh <= 1600 ? int(c.rule("hinge.h1600"))
                       : dh <= 2000 ? int(c.rule("hinge.h2000")) : int(c.rule("hinge.hMax"));
        hingeCount = std::max(2, hingeCount);
        for (int k = 0; k < doors; ++k) {
            bool hingeLeft = pair ? k == 0 : f.hinge == HingeSide::Left ? true : f.hinge == HingeSide::Right ? false : (x0 + x1) / 2 <= W / 2;
            const std::string key = fk + (pair ? (k == 0 ? ".L" : ".R") : "");
            Part& dr = facadePart(key, PartRole::Door, std::string("Дверь") + (pair ? (k == 0 ? " левая" : " правая") : ""), L,
                                  x0 + k * (dw + gap), z0, dw, dh, false, f.id, f.zones.front());
            dr.frontId = f.id;
            dr.zoneId = f.zones.front();
            const Bound& wb = hingeLeft ? left->L : right->R;
            const FrontLook::Overlay ov = overlayAt(wb, L);
            const int code = ov == FrontLook::Overlay::Inset ? 2 : ov == FrontLook::Overlay::Half ? 1 : 0;
            bool noH = false;
            const HardwareDef* hdef = hingeOf(L, code, noH);
            // низкая дверь (антресоль): петли не сходятся — отступ не больше четверти высоты
            const double eo = std::min(c.rule("hinge.edgeOffset"), dh / 4);
            const double cupOff = hdef ? hdef->p("cupOffset") : c.rule("hinge.cupOffset");
            const double cu = hingeLeft ? cupOff : dw - cupOff;
            const bool wall = wb.kind != Bound::Virtual && has(wb.key);
            if (!wall)
                g.diag.add(Severity::Warning, "door.hingeWall", "«" + a.name + "»: у двери нет стенки со стороны петель — планки не размечены", a.id);
            for (int h = 0; h < hingeCount; ++h) {
                const double v = eo + (dh - 2 * eo) * h / (hingeCount - 1);
                if (!glassDoor && !noH)
                    c.hole(P_(key), "hinge." + std::to_string(h), PartFace::B, cu, v, hdef ? hdef->p("cupDiameter") : 35,
                           hdef ? hdef->p("cupDepth") : 12.5, false, "чашка петли");
                if (hdef && wall) {
                    Part& w = P_(wb.key);
                    const double zc = z0 + v - w.z0, sp = hdef->p("plateSpacing") / 2;
                    // вкладная петля: планка глубже на толщину фасада
                    const double po = hdef->p("plateOffset") + (ov == FrontLook::Overlay::Inset ? P_(key).thickness : 0);
                    for (int s2 = 0; s2 < 2; ++s2)
                        c.hole(w, "plate." + key + "." + std::to_string(h) + "." + std::to_string(s2), hingeLeft ? PartFace::A : PartFace::B,
                               (yFront - w.y0) + po, zc + (s2 == 0 ? -sp : sp), hdef->p("plateHoleDiameter"), hdef->p("plateHoleDepth"), false,
                               "планка петли");
                }
            }
            const Id did = P_(key).id;
            if (!noH) c.hwDef(HardwareKind::Hinge, "hinge." + key, glassDoor ? nullptr : hdef, "Петля для стеклянной двери", "HG-G", did, hingeCount);
            else g.notes.push_back("«" + P_(key).name + "»: петли убраны вручную");
            if (L.opening == FrontLook::Opening::PushToOpen && hdef && hdef->p("softClose") > 0)
                g.notes.push_back("«" + P_(key).name + "»: push-to-open — петли нужны без доводчика");
            opening(P_(key), L, 0, hingeLeft, key);
        }
    }
};
}  // namespace

// ===================== кухня: техника в модулях и ряд =====================
static double zoneHeight(const GeneratedAssembly& g, const Id& zid) {
    for (const auto& z : g.zones) if (z.id == zid) return z.z1 - z.z0;
    return 0;
}

static void kitchenExtras(const Project& prj, const Assembly& a, GeneratedAssembly& g, Ctx& c, const KitchenStandard& KS,
                          double W, double H, double D, double t) {
    (void)prj;
    const double yc = (KS.baseDepth - KS.counterOverhang) / 2;   // середина столешницы по глубине (от фасада корпуса)
    switch (a.module) {
        case KitchenModule::Sink: {
            const double w = std::min(480.0, W - 120), d = 430, h = 180;
            if (w < 300) { g.diag.add(Severity::Warning, "kitchen.sink", "«" + a.name + "»: мойка в модуль уже 420 мм не помещается", a.id); break; }
            c.appliance("sink", "Мойка врезная " + mm(w) + "×" + mm(d), (W - w) / 2, yc - d / 2, H + KS.counterThickness - h, w, d, h);
            break;
        }
        case KitchenModule::Oven: {
            if (W < 596) { g.diag.add(Severity::Error, "kitchen.oven", "«" + a.name + "»: духовке нужна ниша от 600 мм (сейчас " + mm(W) + ")", a.id); break; }
            // корпус духовки 560 в нише, лицевая панель 595 — перед корпусом модуля
            c.appliance("oven", "Духовой шкаф (встраиваемый) 595×595", (W - 556) / 2, 0, KS.plinth + t + 1, 556, std::min(530.0, D - 40), 585);
            c.appliance("oven.face", "Лицевая панель духовки", (W - 595) / 2, -19, KS.plinth + t + 1, 595, 18, 595);
            c.appliance("hob", "Варочная панель 580×510", (W - 580) / 2, yc - 255, H + KS.counterThickness, 580, 510, 6);
            break;
        }
        case KitchenModule::WallHood:
            c.appliance("hood", "Вытяжка встраиваемая", std::max(0.0, (W - 560) / 2), 10, -80, std::min(560.0, W), 280, 80);
            break;
        case KitchenModule::WallDryer:
            c.hwDef(HardwareKind::Appliance, "dryer", nullptr, "Сушка для посуды " + mm(W - 2 * t) + " мм", "DRY", g.parts.front().id, 1);
            break;
        case KitchenModule::Fridge: {
            const double zh = a.root.leaf() ? 0 : zoneHeight(g, a.root.kids[0].id);
            if (zh < 1700) g.diag.add(Severity::Warning, "kitchen.fridge", "«" + a.name + "»: ниша под холодильник " + mm(zh) + " мм — обычно нужно 1780–1780+", a.id);
            const double w = std::min(560.0, W - 2 * t - 4);
            if (zh > 100) c.appliance("fridge", "Холодильник встраиваемый", (W - w) / 2, 4, KS.plinth + t + 2, w, std::min(545.0, D - 20), zh - 4);
            break;
        }
        default: break;
    }
}

void generateKitchenRow(const Project& prj, Assembly& a, GeneratedAssembly& g) {
    Ctx c{prj, a, g};
    const KitchenStandard& KS = prj.kitchenStandard(a.row.standardId);
    auto byKind = [&](MaterialKind k, const char* name) -> Id {
        for (const auto& m : prj.materials) if (m.name.find(name) != std::string::npos) return m.id;
        for (const auto& m : prj.materials) if (m.kind == k) return m.id;
        return {};
    };
    const Id ctMat = !a.row.counterMaterial.empty() && prj.material(a.row.counterMaterial) ? a.row.counterMaterial : byKind(MaterialKind::HPL, "Столешница");
    const Id wpMat = byKind(MaterialKind::HPL, "Стеновая");
    struct Mod { const Assembly* a; double x0, x1; };
    std::vector<Mod> base, wall;
    double x = a.row.baseStart;
    for (const auto& id : a.row.base)
        if (const Assembly* m = prj.assembly(id)) { const double w = m->params.get("W"); base.push_back({m, x, x + w}); x += w; }
    double xw = a.row.wallStart;
    for (const auto& id : a.row.wall)
        if (const Assembly* m = prj.assembly(id)) { const double w = m->params.get("W"); wall.push_back({m, xw, xw + w}); xw += w; }
    if (a.row.length > 0 && (x > a.row.length + 0.5 || xw > a.row.length + 0.5))
        g.diag.add(Severity::Error, "kitchen.length", "«" + a.name + "»: модули (" + mm(std::max(x, xw)) + " мм) длиннее места у стены (" +
                                                          mm(a.row.length) + " мм)", a.id);
    // отрезки по модулям: участки между пеналами, каждый — не длиннее листа (делим по стыкам модулей)
    auto pieces = [&](const std::vector<Mod>& mods, bool skipTall, double maxLen) {
        std::vector<std::pair<double, double>> out;
        double s0 = -1, last = -1;
        for (const auto& m : mods) {
            const bool tall = kitchenLine(m.a->module) == KitchenLine::Tall;
            if (skipTall && tall) {
                if (s0 >= 0) out.push_back({s0, last});
                s0 = -1;
                continue;
            }
            if (s0 < 0) s0 = m.x0;
            else if (m.x1 - s0 > maxLen) { out.push_back({s0, m.x0}); s0 = m.x0; }
            last = m.x1;
        }
        if (s0 >= 0) out.push_back({s0, last});
        return out;
    };
    auto add = [&](const std::string& key, PartRole role, const std::string& name, const Id& mat, PanelOrient o,
                   double x0, double y0, double z0, double len, double wid) -> Part& {
        Part& p = c.addPart(key, role, name, "body", o, x0, y0, z0, len, wid);
        if (const Material* m = prj.material(mat)) { p.materialId = mat; p.thickness = m->thickness; }
        return p;
    };
    // столешница с вырезами под мойку и варочную
    if (a.row.countertop) {
        const Material* cm = prj.material(ctMat);
        const double ct = cm ? cm->thickness : KS.counterThickness;
        if (cm && std::fabs(ct - KS.counterThickness) > 0.5)
            g.diag.add(Severity::Warning, "kitchen.counter", "«" + a.name + "»: столешница " + mm(ct) + " мм, а стандарт рассчитан на " +
                                                                 mm(KS.counterThickness) + " мм — высота будет другой", a.id);
        const double depth = KS.baseDepth + KS.counterOverhang;
        int n = 0;
        for (const auto& [p0, p1] : pieces(base, true, cm ? cm->sheetLength - 20 : 4000)) {
            const std::string key = "counter." + std::to_string(++n);
            Part& p = add(key, PartRole::Countertop, "Столешница " + std::to_string(n), ctMat, PanelOrient::Horizontal, p0, -KS.counterOverhang,
                          KS.counterTop - ct, p1 - p0, depth);
            p.grainAlongLength = true;
            for (const auto& m : base) {
                if (m.x0 < p0 - 0.5 || m.x1 > p1 + 0.5) continue;
                const double W = m.x1 - m.x0, yc = KS.counterOverhang + (KS.baseDepth - KS.counterOverhang) / 2;
                auto cut = [&](const char* k, double w, double d, const char* purpose) {
                    Operation op;
                    op.id = derivedId(p.id, std::string(k) + "." + m.a->id);
                    op.type = OpType::Groove; op.face = PartFace::A; op.alongU = true; op.through = true;
                    op.offset = yc; op.width = d; op.depth = ct;
                    op.start = m.x0 - p0 + (W - w) / 2; op.end = op.start + w;
                    op.purpose = purpose;
                    p.ops.push_back(op);
                };
                if (m.a->module == KitchenModule::Sink && W >= 420) cut("sink", std::min(490.0, W - 110), 440, "вырез под мойку");
                if (m.a->module == KitchenModule::Oven && W >= 596) cut("hob", 560, 490, "вырез под варочную панель");
            }
        }
        if (n > 1) g.notes.push_back("Столешница из " + std::to_string(n) + " частей: стыки по модулям (пеналы, длина листа)");
    }
    // общий цоколь под нижними модулями и пеналами
    if (a.row.plinth && KS.plinth >= 30 && !base.empty()) {
        int n = 0;
        const Material* bm = prj.material(a.materialSlots.count("body") ? a.materialSlots.at("body") : Id{});
        for (const auto& [p0, p1] : pieces(base, false, bm ? bm->sheetLength - 20 : 2780)) {
            const std::string num = std::to_string(++n);   // порядок вычисления аргументов не задан — номер заранее
            c.addPart("plinth." + num, PartRole::Plinth, "Цоколь кухни " + num, "body", PanelOrient::Frontal, p0, KS.plinthInset, 0, p1 - p0,
                      KS.plinth - 3);
        }
    }
    // стеновая панель между столешницей и навесными
    if (a.row.wallPanel && KS.wallPanel > 0 && KS.wallBottom > KS.counterTop + 50) {
        const Material* wm = prj.material(wpMat);
        int n = 0;
        for (const auto& [p0, p1] : pieces(base, true, wm ? wm->sheetLength - 20 : 4000)) {
            const std::string num = std::to_string(++n);
            Part& p = add("wallpanel." + num, PartRole::WallPanel, "Стеновая панель " + num, wpMat, PanelOrient::Frontal,
                          p0, KS.baseDepth - KS.wallPanel, KS.counterTop, p1 - p0, KS.wallBottom - KS.counterTop);
            p.thickness = KS.wallPanel;
            p.y0 = KS.baseDepth - KS.wallPanel;
        }
    }
    // проверки ряда: над варочной — вытяжка или навесной не ниже допустимого
    for (const auto& b : base) {
        if (b.a->module != KitchenModule::Oven) continue;
        for (const auto& w : wall) {
            if (w.x1 <= b.x0 + 1 || w.x0 >= b.x1 - 1) continue;
            const double hz = w.a->module == KitchenModule::WallHood ? w.a->placement.z - a.placement.z - 80 : KS.wallBottom;
            if (hz - KS.counterTop < KS.hoodClearance - 0.5)
                g.diag.add(Severity::Warning, "kitchen.hood",
                           "«" + w.a->name + "» над варочной панелью «" + b.a->name + "»: " + mm(hz - KS.counterTop) + " мм от столешницы, нужно от " +
                               mm(KS.hoodClearance) + (w.a->module == KitchenModule::WallHood ? "" : " (поставьте навесной над вытяжкой)"),
                           w.a->id, b.a->id);
        }
    }
    // посудомойка — рядом с мойкой (шланги)
    for (size_t i = 0; i < base.size(); ++i) {
        if (base[i].a->module != KitchenModule::Dishwasher) continue;
        const bool near = (i > 0 && base[i - 1].a->module == KitchenModule::Sink) || (i + 1 < base.size() && base[i + 1].a->module == KitchenModule::Sink);
        if (!near)
            g.diag.add(Severity::Info, "kitchen.dwSink", "«" + base[i].a->name + "» не рядом с мойкой — проверьте длину шлангов", base[i].a->id);
    }
    g.notes.push_back("Ряд кухни: нижних/пеналов " + std::to_string(base.size()) + ", навесных " + std::to_string(wall.size()) + ", стандарт «" + KS.name + "»");
}

GeneratedAssembly generateCabinet(const Project& prj, Assembly& a) {
    GeneratedAssembly g;
    g.assemblyId = a.id;
    Ctx c{prj, a, g};
    if (a.freeform) {   // компонент «в помещение» / «в ряд»: только свои панели
        if (a.root.id.empty()) a.root.id = newId();
        generateFreeform(prj, a, g);
        if (!g.diag.hasErrors()) {
            applyEdgeRules(prj, a, g);
            applyOverrides(prj, a, g);   // материал и кромка поверх модели (свои панели уже построены)
            applyCarpentry(a, g);        // столярные соединения — до крепежа
            applyJoints(prj, a, g, &g.joints);
            applyManualOps(a, g);
            stretchManualOps(a, g);
        }
        return g;
    }
    if (a.type == AssemblyType::KitchenRow) {   // ряд кухни: столешница, цоколь, стеновая панель
        if (evaluateAssembly(prj, a, g.diag)) generateKitchenRow(prj, a, g);
        applyEdgeRules(prj, a, g);
        applyOverrides(prj, a, g);
        return g;
    }
    // кухонный модуль: размеры (цоколь, крыша) — от стандарта и линии поверх метода; стыки — от метода
    ConstructionMethod M = prj.methodOf(a);
    const bool kitchen = a.module != KitchenModule::None;
    const Assembly* rowA = kitchen ? prj.assembly(a.kitchenRow) : nullptr;
    const KitchenStandard& KS = prj.kitchenStandard(rowA ? rowA->row.standardId : Id{});
    if (kitchen) {
        M.minZone = std::min(M.minZone, 50.0);   // узкие фальш-панели (над духовкой) — норма
        const KitchenLine line = kitchenLine(a.module);
        if (line == KitchenLine::Wall) {
            M.plinth = ConstructionMethod::Plinth::None;
            if (M.top == ConstructionMethod::Mount::Rails) M.top = ConstructionMethod::Mount::Between;
        } else {
            M.plinth = ConstructionMethod::Plinth::Legs;
            M.plinthHeight = KS.plinth;
            if (line == KitchenLine::Tall && M.top == ConstructionMethod::Mount::Rails) M.top = ConstructionMethod::Mount::Between;
        }
    } else if (M.top == ConstructionMethod::Mount::Rails) {
        M.top = ConstructionMethod::Mount::Between;   // царги — только у нижних модулей кухни
    }

    for (const char* slot : {"body", "back", "facade", "drawerBox", "drawerBottom"}) {
        auto it = a.materialSlots.find(slot);
        if (it == a.materialSlots.end() || !prj.material(it->second))
            g.diag.add(Severity::Error, "data.material", std::string("«") + a.name + "»: не назначен материал «" + slot + "»", a.id);
    }
    if (a.root.id.empty()) a.root.id = newId();
    if (!evaluateAssembly(prj, a, g.diag) || g.diag.hasErrors()) {
        g.notes.push_back("Пересчёт остановлен: исправьте ошибки параметров. Детали не изменены.");
        return g;
    }
    const auto& P = a.params;
    const double W = P.get("W"), H = P.get("H"), D = P.get("D");
    double t = 16, tb = 3, tf = 19, tdb = 16, tdd = 3;
    auto res = makeResolver(prj, a);
    res("tBody", t); res("tBack", tb); res("tFacade", tf); res("tDrawerBox", tdb); res("tDrawerBottom", tdd);
    // модули без корпуса: посудомойка (фасад на технике) и доборная панель
    if (a.module == KitchenModule::Dishwasher || a.module == KitchenModule::Filler) {
        const bool fill = a.module == KitchenModule::Filler;
        const double z0 = KS.plinth;
        const Id eFacade = c.edge("facade");
        Part& f = c.addPart(fill ? "filler" : "front.dw", fill ? PartRole::Filler : PartRole::Door,
                            fill ? "Доборная панель" : "Фасад посудомоечной машины", "facade", PanelOrient::Frontal,
                            fill ? 0 : M.edgeGap, -tf, z0, fill ? W : W - 2 * M.edgeGap, H - z0 - M.edgeGap);
        f.edges = {eFacade, eFacade, eFacade, eFacade};
        const Id fid = f.id;   // ссылка на деталь станет недействительной после добавления техники
        if (!fill) {
            if (W < 448) g.diag.add(Severity::Error, "kitchen.dw", "«" + a.name + "»: посудомоечной машине нужно место от 450 мм", a.id);
            // корпус машины — над зоной цоколя (ножки за цоколем не моделируются)
            c.appliance("dw", "Посудомоечная машина (встраиваемая)", 2, 0, KS.plinth, W - 4, std::min(550.0, D), std::min(815.0, H - 2) - KS.plinth);
            c.hwDef(HardwareKind::Appliance, "dw.front", nullptr, "Крепёж фасада посудомоечной машины", "DW-F", fid, 1);
        } else if (W < 10) {
            g.diag.add(Severity::Warning, "kitchen.filler", "«" + a.name + "»: доборная панель уже 10 мм — уберите её или подвиньте модули", a.id);
        }
        applyEdgeRules(prj, a, g);
        applyOverrides(prj, a, g);
        return g;
    }

    const double plinth = M.plinth == ConstructionMethod::Plinth::None ? 0 : M.plinthHeight;
    const bool backOverlay = M.back == ConstructionMethod::Back::Overlay, backGroove = M.back == ConstructionMethod::Back::Groove;
    const double carcD = backOverlay ? D - tb : D;          // глубина боков
    const double yBack = backOverlay ? carcD : backGroove ? D - M.backGrooveOffset - tb : D;   // задняя граница ниш
    const Id eFront = c.edge("bodyFront"), eHidden = c.edge("bodyHidden"), eFacade = c.edge("facade");
    const bool topOver = M.top == ConstructionMethod::Mount::Over, botUnder = M.bottom == ConstructionMethod::Mount::Over;

    // ---------- корпус ----------
    // на опорах корпус стоит над полом: бока от высоты опор
    const double sideZ0 = botUnder ? plinth + t : M.plinth == ConstructionMethod::Plinth::Legs ? plinth : 0, sideZ1 = topOver ? H - t : H;
    Part& sideL = c.addPart("side.L", PartRole::Side, "Бок левый", "body", PanelOrient::Vertical, 0, 0, sideZ0, carcD, sideZ1 - sideZ0);
    sideL.edges = {eFront, Id{}, Id{}, Id{}};
    Part& sideR = c.addPart("side.R", PartRole::Side, "Бок правый", "body", PanelOrient::Vertical, W - t, 0, sideZ0, carcD, sideZ1 - sideZ0);
    sideR.edges = {eFront, Id{}, Id{}, Id{}};
    Part& bottom = c.addPart("bottom", PartRole::Bottom, "Дно", "body", PanelOrient::Horizontal, botUnder ? 0 : t, 0, plinth,
                             botUnder ? W : W - 2 * t, carcD);
    bottom.edges = {botUnder ? eFront : Id{}, botUnder ? eFront : Id{}, eFront, Id{}};
    const bool rails = M.top == ConstructionMethod::Mount::Rails;
    if (rails) {   // нижний модуль кухни: вместо крыши — две царги (у мойки — без них: место под чашу)
        if (a.module != KitchenModule::Sink) {
            Part& r1 = c.addPart("rail.F", PartRole::Rail, "Царга передняя", "body", PanelOrient::Horizontal, t, 0, H - t, W - 2 * t, 100);
            r1.edges = {Id{}, Id{}, eFront, Id{}};
            c.addPart("rail.B", PartRole::Rail, "Царга задняя", "body", PanelOrient::Horizontal, t, carcD - 100, H - t, W - 2 * t, 100);
        }
    } else {
        Part& top = c.addPart("top", PartRole::Top, "Крыша", "body", PanelOrient::Horizontal, topOver ? 0 : t, 0, H - t, topOver ? W : W - 2 * t, carcD);
        top.edges = {topOver ? eFront : Id{}, topOver ? eFront : Id{}, eFront, Id{}};
    }
    if (M.plinth == ConstructionMethod::Plinth::Panel && plinth >= 30) {
        c.addPart("plinth", PartRole::Plinth, "Цоколь", "body", PanelOrient::Frontal, botUnder ? 0 : t, M.plinthInset, 0, botUnder ? W : W - 2 * t, plinth);
    } else if (M.plinth == ConstructionMethod::Plinth::Panel && plinth > 0) {
        g.diag.add(Severity::Warning, "rule.plinth", "Цоколь " + mm(plinth) + " мм ниже 30 мм — планка цоколя не создана, нужны опоры", a.id);
    } else if (M.plinth == ConstructionMethod::Plinth::Legs) {
        c.hw(HardwareKind::Leg, "legs", "Опора регулируемая " + mm(plinth) + " мм", "LEG", g.parts[2].id, 4 + 2 * int(W / 1000));
    }
    const double innerZ0 = plinth + t, innerZ1 = H - t;

    // ---------- задняя стенка ----------
    std::vector<double> backJoints;   // оси стоек верхнего уровня — места стыка частей задней стенки
    if (a.root.split == SplitAxis::X && !a.root.leaf()) {
        double sp = 0;
        for (const auto& d : a.root.dividers) if (d.panel) sp += t;
        const auto len = resolveSizes(a.root.sizes, W - 2 * t - sp);
        double cur = t;
        for (size_t i = 0; i + 1 < len.size(); ++i) {
            cur += len[i];
            if (a.root.dividers[i].panel) { backJoints.push_back(cur + t / 2); cur += t; }
        }
    }
    if (backOverlay || backGroove) {
        double bx0, bx1, bz0, bz1, by;
        if (backOverlay) { bx0 = M.backInset; bx1 = W - M.backInset; bz0 = plinth + M.backInset; bz1 = H - M.backInset; by = carcD; }
        else { bx0 = t - M.backGrooveDepth + 1; bx1 = W - t + M.backGrooveDepth - 1; bz0 = innerZ0 - M.backGrooveDepth + 1; bz1 = innerZ1 + M.backGrooveDepth - 1; by = yBack; }
        const double bh = bz1 - bz0;
        const Material* bm = prj.material(a.materialSlots["back"]);
        const double trim = c.rule("cut.trim");
        const double SL = bm ? bm->sheetLength - 2 * trim : 1e9, SW = bm ? bm->sheetWidth - 2 * trim : 1e9;
        const bool rot = bm && !bm->hasGrain;
        auto fits = [&](double w) { return (w <= SL && bh <= SW) || (rot && w <= SW && bh <= SL); };
        std::vector<std::pair<double, double>> pieces;
        const double jg = M.backJointGap / 2;
        double start = bx0;
        if (backOverlay && M.backSplit && !fits(bx1 - bx0)) {
            for (size_t k = 0; k < backJoints.size(); ++k) {
                const double nextEnd = (k + 1 < backJoints.size()) ? backJoints[k + 1] - jg : bx1;
                if (!fits(nextEnd - start)) { pieces.push_back({start, backJoints[k] - jg}); start = backJoints[k] + jg; }
            }
        }
        pieces.push_back({start, bx1});
        for (size_t k = 0; k < pieces.size(); ++k) {
            const std::string key = pieces.size() == 1 ? "back" : "back." + std::to_string(k + 1);
            const std::string nm = pieces.size() == 1 ? "Задняя стенка" : "Задняя стенка, часть " + std::to_string(k + 1);
            c.addPart(key, PartRole::Back, nm, "back", PanelOrient::Frontal, pieces[k].first, by, bz0, pieces[k].second - pieces[k].first, bh);
        }
        if (pieces.size() > 1)
            g.notes.push_back("Задняя стенка разделена на " + std::to_string(pieces.size()) + " части по стойкам: целиком не помещается в лист");
        if (backOverlay && !fits(bx1 - bx0) && pieces.size() == 1)
            g.diag.add(Severity::Warning, "back.sheet", "«" + a.name + "»: задняя стенка больше листа и не делится — добавьте стойку или разрешите деление в методе", a.id);
        if (backGroove) {   // пазы в боках, дне и крыше
            const double gyc = yBack + tb / 2, gw = tb + 0.5;
            auto groove = [&](const std::string& key, PartFace face, bool alongU, double offset) {
                Part* pp = &g.parts.front();
                for (auto& q : g.parts) if (q.roleKey == key) pp = &q;
                Part& p = *pp;
                const double off = alongU ? offset - p.y0 : offset - p.y0;
                Operation op;
                op.id = derivedId(p.id, "groove.back");
                op.type = OpType::Groove; op.face = face; op.alongU = alongU;
                op.offset = off; op.width = gw; op.depth = M.backGrooveDepth; op.start = 0; op.end = alongU ? p.length : p.width;
                op.purpose = "паз под заднюю стенку";
                p.ops.push_back(op);
            };
            groove("side.L", PartFace::A, false, gyc);
            groove("side.R", PartFace::B, false, gyc);
            groove("bottom", PartFace::A, true, gyc);
            if (!rails) groove("top", PartFace::B, true, gyc);
        }
    }

    // ---------- ниши ----------
    Builder b{prj, a, g, c, M, W, H, t, tf, tdb, tdd, 0.0, yBack, eFront, eHidden, eFacade, {}, {}};
    ZoneGeo root{t, W - t, innerZ0, innerZ1,
                 {Bound::Carcass, t, 0, t / 2, "side.L"}, {Bound::Carcass, W - t, W, W - t / 2, "side.R"},
                 {Bound::Carcass, innerZ0, plinth, innerZ0 - t / 2, "bottom"}, {Bound::Carcass, innerZ1, H, innerZ1 + t / 2, rails ? "rail.F" : "top"}};
    b.build(a.root, root, "Корпус", 0);
    if (!b.failed) {
        pruneFronts(a);
        for (const auto& f : a.fronts) b.front(f);
    }
    b.expandFronts();
    g.notes.push_back("Метод: " + M.name + "; ниш-листьев " +
                      std::to_string(std::count_if(g.zones.begin(), g.zones.end(), [](const ZoneBox& z) { return z.leaf; })) +
                      ", стоек " + std::to_string(b.nPart) + ", полок " + std::to_string(b.nShelf + b.nDiv) + ", ящиков " + std::to_string(b.nDrawer));
    if (M.fronts == ConstructionMethod::Fronts::Inset && M.dividerSetback + 1e-6 < tf)
        g.diag.add(Severity::Warning, "method.inset", "Вкладные фасады: отступ стоек и жёстких полок (" + mm(M.dividerSetback) +
                                                       " мм) меньше толщины фасада " + mm(tf) + " мм — фасады упрутся", a.id);

    if (kitchen) kitchenExtras(prj, a, g, c, KS, W, H, D, t);
    if (a.mirrored) {
        mirrorGenerated(g, W);
        g.notes.push_back("Зеркальное исполнение: ниши, петли и ящики отражены по ширине");
    }
    applyEdgeRules(prj, a, g);   // кромка по видимости торцов — правила метода
    applyOverrides(prj, a, g);   // материал, кромка; свободные детали
    applyMates(a, g);            // связи свободных деталей
    applyCarpentry(a, g);        // столярные соединения: ус, вполдерева, шип-паз, «закрывает» — до крепежа
    applyJoints(prj, a, g, &g.joints);      // крепёж на стыках и полкодержатели — по фактической геометрии
    applyManualOps(a, g);        // отверстия, добавленные/убранные вручную
    return g;
}

// ===================== Правила кромления =====================
// Класс торца — по геометрии готового изделия: смотрит вперёд — лицевой; прижат к другой детали
// (не фасаду), к полу или к задней стенке — скрытый; иначе — видимый. У фасадов — свой класс.
// Не кромятся: задняя стенка, дно ящика, стекло, техника, столешница, стеновая панель, тонкие (< 8 мм) и стеклянные.
std::string edgeClassOf(const GeneratedAssembly& g, const Part& p, int side, double depth) {
    const Box3 b = partBox(p);
    const int ua = p.orient == PanelOrient::Vertical ? 1 : 0;
    const int va = p.orient == PanelOrient::Horizontal ? 1 : 2;
    const int ax = side < 2 ? ua : va;
    const bool lo = side % 2 == 0;
    // слой 2 мм за торцом, чуть уже торца (касание по ребру не считается)
    Box3 f = b;
    for (int k = 0; k < 3; ++k) if (k != ax) { f.lo[k] += 1; f.hi[k] -= 1; }
    if (lo) { f.hi[ax] = b.lo[ax]; f.lo[ax] = b.lo[ax] - 2; }
    else { f.lo[ax] = b.hi[ax]; f.hi[ax] = b.hi[ax] + 2; }
    // короб ящика стоит за фасадом: его передние торцы видны только при выдвижении
    const bool box = p.role == PartRole::DrawerSide || p.role == PartRole::DrawerBack;
    if (ax == 1 && lo) return box ? "visible" : "front";
    if (ax == 2 && lo && b.lo[2] <= 0.5) return "hidden";        // на полу
    if (ax == 1 && !lo && b.hi[1] >= depth - 1) return "hidden"; // у задней стенки / стены
    double faceArea = 1;
    for (int k = 0; k < 3; ++k) if (k != ax) faceArea *= std::max(0.0, f.hi[k] - f.lo[k]);
    double covered = 0;
    for (const auto& q : g.parts) {
        if (&q == &p || q.role == PartRole::Door || q.role == PartRole::DrawerFront || q.role == PartRole::Filler ||
            q.role == PartRole::Glass || q.role == PartRole::Appliance)
            continue;
        const Box3 qb = partBox(q);
        double a = 1;
        for (int k = 0; k < 3; ++k) {
            const double o = std::min(f.hi[k], qb.hi[k]) - std::max(f.lo[k], qb.lo[k]);
            if (o <= 0) { a = 0; break; }
            if (k != ax) a *= o;
        }
        covered += a;
    }
    return covered >= 0.3 * faceArea ? "hidden" : "visible";
}

void applyEdgeRules(const Project& prj, const Assembly& a, GeneratedAssembly& g) {
    double depth = 0;
    for (const auto& p : g.parts) if (p.role != PartRole::Appliance) depth = std::max(depth, partBox(p).hi[1]);
    for (auto& p : g.parts) {
        if ((p.custom && !p.ruleEdges) || p.keepEdges) continue;
        switch (p.role) {
            case PartRole::Back: case PartRole::DrawerBottom: case PartRole::Glass: case PartRole::Appliance:
            case PartRole::Countertop: case PartRole::WallPanel:
                p.edges = {};
                continue;
            default: break;
        }
        const Material* m = prj.material(p.materialId);
        if (p.thickness < 8 || (m && m->kind == MaterialKind::Glass)) { p.edges = {}; continue; }
        const bool facade = p.role == PartRole::Door || p.role == PartRole::DrawerFront || p.role == PartRole::Filler;
        for (int i = 0; i < 4; ++i) {
            const std::string cls = facade ? "facade" : edgeClassOf(g, p, i, depth);
            const Id e = prj.edgeFor(a, cls);
            p.edges[size_t(i)] = prj.edge(e) ? e : Id{};
        }
    }
}

// Свойства деталей поверх метода (материал, кромка) и свободные детали
void applyOverrides(const Project& prj, const Assembly& a, GeneratedAssembly& g) {
    std::set<std::string> used;
    for (auto& p : g.parts) {
        auto it = a.overrides.find(p.roleKey);
        if (it == a.overrides.end() || it->second.empty()) continue;
        used.insert(p.roleKey);
        const PartOverride& e = it->second;
        p.edited = true;
        if (!e.materialId.empty()) {
            if (const Material* m = prj.material(e.materialId)) { p.materialId = e.materialId; p.thickness = m->thickness; }
            else g.diag.add(Severity::Warning, "edit.material", "«" + p.name + "»: материал не найден — оставлен по слоту", p.id);
        }
        if (e.edgesSet) p.edges = e.edges;
        if (e.contourSet) p.contour = e.contour;
    }
    for (const auto& [key, e] : a.overrides)
        if (!e.empty() && !used.count(key) && key.rfind("custom.", 0) != 0)
            g.diag.add(Severity::Info, "edit.orphan", "Свойства детали «" + key + "» не применены: такой детали больше нет в изделии", a.id);
    if (a.freeform) return;   // у свободной модели свои панели строит generateFreeform
    const Expression::Resolver R = componentResolver(prj, a, a.hwChoice, {});
    for (const auto& c : a.customParts) {
        Part p = makeCustomPart(prj, a, a.materialSlots, c, R, g.diag);
        p.assemblyId = a.id;
        if (auto it = a.overrides.find(p.roleKey); it != a.overrides.end() && !it->second.materialId.empty())
            if (const Material* mm2 = prj.material(it->second.materialId)) { p.materialId = it->second.materialId; p.thickness = mm2->thickness; }
        g.parts.push_back(p);
    }
}

void applyMates(const Assembly& a, GeneratedAssembly& g) {
    if (a.mates.empty()) return;
    auto find = [&](const std::string& key) -> Part* {
        for (auto& p : g.parts) if (p.roleKey == key) return &p;
        return nullptr;
    };
    auto point = [](const Part& p, const std::array<double, 3>& f) {
        const auto e = p.extent();
        return std::array<double, 3>{p.x0 + f[0] * e[0], p.y0 + f[1] * e[1], p.z0 + f[2] * e[2]};
    };
    // цепочки (A к B, B к C) — повторяем, пока положения не установятся; кольцо связей — ошибка
    std::set<std::string> bad;
    bool settled = false;
    for (int pass = 0; pass < int(a.mates.size()) + 2 && !settled; ++pass) {
        settled = true;
        for (const auto& m : a.mates) {
            Part* p = find(m.part);
            Part* t = find(m.target);
            if (!p || !t || p == t) { bad.insert(m.id); continue; }
            const auto pp = point(*p, m.pf), tp = point(*t, m.tf);
            const double dx = tp[0] + m.off[0] - pp[0], dy = tp[1] + m.off[1] - pp[1], dz = tp[2] + m.off[2] - pp[2];
            if (std::fabs(dx) + std::fabs(dy) + std::fabs(dz) < 1e-6) continue;
            p->x0 += dx; p->y0 += dy; p->z0 += dz;
            p->edited = true;
            settled = false;
        }
    }
    if (!settled)
        g.diag.add(Severity::Warning, "mate.loop", "Связи «точка к точке» замкнуты в кольцо — положение деталей не определено; удалите одну из связей", a.id);
    for (const auto& m : a.mates)
        if (bad.count(m.id))
            g.diag.add(Severity::Info, "mate.orphan", "Связь детали «" + m.part + "» с «" + m.target + "» не применена: одной из деталей нет в изделии", a.id);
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
    layoutKitchens(prj);   // положение и размеры модулей кухни — по рядам и стандарту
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
    // заготовка = чистовой размер − толщина кромки + предфрезеровка (срезается перед кромлением)
    auto th = [&](const Id& id) { const EdgeBand* e = prj.edge(id); return e ? e->thickness - e->premill : 0.0; };
    c.length -= th(p.edges[0]) + th(p.edges[1]);
    c.width -= th(p.edges[2]) + th(p.edges[3]);
    return c;
}

}  // namespace f3d
