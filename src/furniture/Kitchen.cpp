#include "Kitchen.h"

#include <algorithm>
#include <cmath>

#include "Layout.h"
#include "CabinetGenerator.h"

namespace f3d {

static Id methodByName(const Project& prj, const char* part) {
    for (const auto& m : prj.methods)
        if (m.name.find(part) != std::string::npos) return m.id;
    return prj.methods.empty() ? Id{} : prj.methods.front().id;
}

Assembly makeKitchenModule(const Project& prj, KitchenModule kind, double width) {
    Assembly a = makeDefaultCabinet(prj, kitchenModuleName(kind));
    a.module = kind;
    if (kind == KitchenModule::Filler) a.params.find("W")->minValue = 1;
    a.methodId = methodByName(prj, "Кухня");
    a.params.find("W")->formula = std::to_string(int(std::lround(width)));
    // корень — пустая ниша; наполнение по типу
    a.root = Zone{};
    a.root.id = newId();
    a.fronts.clear();
    auto door = [&](const Id& z, FrontKind k = FrontKind::Door) { a.fronts.push_back({newId(), k, k == FrontKind::Flap ? HingeSide::Top : HingeSide::Auto, {z}, {}, {}}); };
    const KitchenStandard& s = prj.kitchenStandard({});
    switch (kind) {
        case KitchenModule::Base:
            makeShelves(a.root, a.root.id, 1);
            door(a.root.id);
            break;
        case KitchenModule::BaseDrawers:
            makeDrawers(a.root, a.root.id, 3);
            break;
        case KitchenModule::Sink:
            door(a.root.id);
            break;
        case KitchenModule::Oven: {
            // духовка снизу в нише 600, над ней фальш-панель до столешницы
            splitZone(a.root, a.root.id, SplitAxis::Z, 2);
            a.root.sizes[0] = {ZoneSize::Kind::Mm, 600};
            a.root.dividers[0].panel = false;
            door(a.root.kids[1].id, FrontKind::Fixed);
            break;
        }
        case KitchenModule::Corner:
        case KitchenModule::WallCorner: {
            splitZone(a.root, a.root.id, SplitAxis::X, 2);
            const double blind = (kind == KitchenModule::Corner ? s.baseDepth : s.wallDepth) + 40;
            a.root.sizes[0] = {ZoneSize::Kind::Mm, blind};   // глухая часть (сторона — blindLeft, по умолчанию справа → зеркало)
            a.mirrored = true;   // глухая часть справа: зеркальное исполнение
            makeShelves(a.root, a.root.kids[1].id, 1);
            door(a.root.kids[1].id);
            break;
        }
        case KitchenModule::Wall:
            makeShelves(a.root, a.root.id, 1);
            door(a.root.id);
            break;
        case KitchenModule::WallDryer:
            door(a.root.id);
            break;
        case KitchenModule::WallHood:
            door(a.root.id, FrontKind::Flap);
            break;
        case KitchenModule::Tall:
            makeShelves(a.root, a.root.id, 5);
            door(a.root.id);
            break;
        case KitchenModule::Fridge: {
            splitZone(a.root, a.root.id, SplitAxis::Z, 2);
            a.root.sizes[0] = {ZoneSize::Kind::Mm, 1780};  // ниша холодильника; антресоль — остаток
            door(a.root.kids[0].id);
            door(a.root.kids[1].id);
            break;
        }
        case KitchenModule::Dishwasher:
        case KitchenModule::Filler:
        case KitchenModule::None:
            break;
    }
    return a;
}

Assembly makeKitchenRow(const Project& prj, const std::string& name) {
    Assembly a = makeDefaultCabinet(prj, name);
    a.type = AssemblyType::KitchenRow;
    a.params.find("W")->maxValue = 30000;
    a.root = Zone{};
    a.root.id = newId();
    a.fronts.clear();
    a.row.standardId = prj.kitchenStandards.empty() ? Id{} : prj.kitchenStandards.front().id;
    return a;
}

bool kitchenRowAtWall(const Room& r, int wall, const KitchenStandard& s, Placement& out, double& length) {
    const int n = int(r.points.size());
    if (n < 3 || wall < 0 || wall >= n) return false;
    const auto& p0 = r.points[size_t(wall)];
    const auto& p1 = r.points[size_t((wall + 1) % n)];
    const double dx = p1[0] - p0[0], dy = p1[1] - p0[1];
    length = std::hypot(dx, dy);
    if (length < 1) return false;
    // контур — против часовой: комната слева от стены. Ряд идёт от конца стены к началу, тогда его ось Y
    // (вглубь модулей) смотрит в стену, а фасады — в комнату.
    const double ux = -dx / length, uy = -dy / length;   // ось X ряда
    const double nx = -uy, ny = ux;                        // ось Y ряда = поворот X на 90° — к стене
    out.rotZ = std::atan2(uy, ux) * 180.0 / M_PI;
    out.x = p1[0] - nx * s.baseDepth;
    out.y = p1[1] - ny * s.baseDepth;
    out.z = 0;
    return true;
}

Assembly* rowOf(Project& prj, const Assembly& m) {
    if (m.kitchenRow.empty()) return nullptr;
    Assembly* r = prj.assembly(m.kitchenRow);
    return r && r->type == AssemblyType::KitchenRow ? r : nullptr;
}

void addToRow(Assembly& row, Assembly& m, int at) {
    m.kitchenRow = row.id;
    auto& v = kitchenLine(m.module) == KitchenLine::Wall ? row.row.wall : row.row.base;
    v.erase(std::remove(v.begin(), v.end(), m.id), v.end());
    if (at < 0 || at > int(v.size())) v.push_back(m.id);
    else v.insert(v.begin() + at, m.id);
}

void removeFromRow(Assembly& row, const Id& id) {
    for (auto* v : {&row.row.base, &row.row.wall}) v->erase(std::remove(v->begin(), v->end(), id), v->end());
}

bool moveInRow(Assembly& row, const Id& id, int delta) {
    for (auto* v : {&row.row.base, &row.row.wall}) {
        auto it = std::find(v->begin(), v->end(), id);
        if (it == v->end()) continue;
        const int i = int(it - v->begin()), j = i + delta;
        if (j < 0 || j >= int(v->size())) return false;
        std::swap((*v)[size_t(i)], (*v)[size_t(j)]);
        return true;
    }
    return false;
}

static void setNum(Assembly& a, const char* n, double v) {
    if (Parameter* p = a.params.find(n)) {
        char b[32];
        std::snprintf(b, sizeof b, "%.1f", v);
        std::string s = b;
        if (s.size() > 2 && s.substr(s.size() - 2) == ".0") s.resize(s.size() - 2);
        p->formula = s;
    }
}

// ширина модуля: параметры ещё не пересчитаны — считаем формулу
static double widthOf(const Project& prj, Assembly& m) {
    Diagnostics d;
    evaluateAssembly(prj, m, d);
    return m.params.get("W");
}

void layoutKitchens(Project& prj) {
    for (auto& row : prj.assemblies) {
        if (row.type != AssemblyType::KitchenRow) continue;
        const KitchenStandard& s = prj.kitchenStandard(row.row.standardId);
        // в ряду только существующие модули этого ряда
        for (auto* v : {&row.row.base, &row.row.wall})
            v->erase(std::remove_if(v->begin(), v->end(), [&](const Id& id) {
                         const Assembly* m = prj.assembly(id);
                         return !m || m->module == KitchenModule::None || m->type != AssemblyType::Cabinet;
                     }), v->end());
        const double ang = row.placement.rotZ * M_PI / 180.0, c = std::cos(ang), sn = std::sin(ang);
        auto place = [&](Assembly& m, double x, double y, double z) {
            m.kitchenRow = row.id;
            m.placement.x = row.placement.x + c * x - sn * y;
            m.placement.y = row.placement.y + sn * x + c * y;
            m.placement.z = row.placement.z + z;
            m.placement.rotZ = row.placement.rotZ;
        };
        // доборная панель берёт остаток длины места у стены
        double fixedW = 0;
        Assembly* filler = nullptr;
        for (const auto& id : row.row.base) {
            Assembly* m = prj.assembly(id);
            if (m->module == KitchenModule::Filler && !filler && row.row.length > 0) filler = m;
            else fixedW += widthOf(prj, *m);
        }
        if (filler) setNum(*filler, "W", std::max(1.0, row.row.length - row.row.baseStart - fixedW));
        double x = row.row.baseStart;
        for (const auto& id : row.row.base) {
            Assembly* m = prj.assembly(id);
            const bool tall = kitchenLine(m->module) == KitchenLine::Tall;
            setNum(*m, "H", m->moduleH > 0 ? m->moduleH : tall ? s.tallHeight : s.counterTop - s.counterThickness);
            setNum(*m, "D", m->moduleD > 0 ? m->moduleD : s.baseDepth);
            place(*m, x, 0, 0);
            x += widthOf(prj, *m);
        }
        double xw = row.row.wallStart;
        for (const auto& id : row.row.wall) {
            Assembly* m = prj.assembly(id);
            const double h = m->moduleH > 0 ? m->moduleH : m->module == KitchenModule::WallHood ? std::min(s.wallHeight, 360.0) : s.wallHeight;
            const double dw = m->moduleD > 0 ? m->moduleD : s.wallDepth;
            setNum(*m, "H", h);
            setNum(*m, "D", dw);
            place(*m, xw, s.baseDepth - dw, s.wallBottom + s.wallHeight - h);   // спиной к стене, верх по линии навесных
            xw += widthOf(prj, *m);
        }
        setNum(row, "W", std::max({x, xw, 1.0}));
        setNum(row, "H", s.counterTop);
        setNum(row, "D", s.baseDepth);
    }
    // модуль, выпавший из ряда, — обычное изделие
    for (auto& m : prj.assemblies) {
        if (m.kitchenRow.empty()) continue;
        const Assembly* r = prj.assembly(m.kitchenRow);
        bool in = false;
        if (r) for (const auto* v : {&r->row.base, &r->row.wall}) in |= std::find(v->begin(), v->end(), m.id) != v->end();
        if (!in) m.kitchenRow.clear();
    }
}

}  // namespace f3d
