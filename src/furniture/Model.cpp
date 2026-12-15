#include "Model.h"

#include <cmath>

namespace f3d {

const char* materialKindName(MaterialKind k) {
    switch (k) {
        case MaterialKind::Chipboard: return "ЛДСП";
        case MaterialKind::MDF: return "МДФ";
        case MaterialKind::HDF: return "ХДФ";
        case MaterialKind::Plywood: return "Фанера";
        case MaterialKind::Solid: return "Массив";
        case MaterialKind::HPL: return "HPL";
        case MaterialKind::Veneer: return "Шпон";
        case MaterialKind::Glass: return "Стекло";
        case MaterialKind::Metal: return "Металл";
        case MaterialKind::Plastic: return "Пластик";
    }
    return "";
}

const char* openingKindName(OpeningKind k) {
    switch (k) {
        case OpeningKind::Window: return "Окно";
        case OpeningKind::Door: return "Дверь";
        case OpeningKind::Passage: return "Проём";
    }
    return "";
}

const char* guidePlaneName(GuidePlane p) {
    switch (p) {
        case GuidePlane::XY: return "план";
        case GuidePlane::XZ: return "фронтальная";
        case GuidePlane::YZ: return "профильная";
    }
    return "";
}

bool guideFloorConstraint(const GuideLine& g, int& axis, double& value) {
    const double eps = 1e-6;
    const bool alongX = std::fabs(std::fabs(g.dx) - 1) < eps, alongY = std::fabs(std::fabs(g.dy) - 1) < eps,
               alongZ = std::fabs(std::fabs(g.dz) - 1) < eps;
    switch (g.plane) {
        case GuidePlane::XY:
            if (alongX) { axis = 1; value = g.py; return true; }
            if (alongY) { axis = 0; value = g.px; return true; }
            return false;
        case GuidePlane::XZ:
            if (alongZ) { axis = 0; value = g.px; return true; }  // вертикаль в виде спереди задаёт X
            return false;
        case GuidePlane::YZ:
            if (alongZ) { axis = 1; value = g.py; return true; }  // вертикаль в виде сбоку задаёт Y
            return false;
    }
    return false;
}

const char* orientName(PanelOrient o) {
    switch (o) {
        case PanelOrient::Horizontal: return "горизонтальная";
        case PanelOrient::Frontal: return "фронтальная";
        case PanelOrient::Vertical: return "вертикальная";
    }
    return "";
}

const char* faceName(PartFace f) {
    switch (f) {
        case PartFace::A: return "пласть A";
        case PartFace::B: return "пласть B";
        case PartFace::UMin: return "торец U−";
        case PartFace::UMax: return "торец U+";
        case PartFace::VMin: return "торец V−";
        case PartFace::VMax: return "торец V+";
    }
    return "";
}

const char* roleName(PartRole r) {
    switch (r) {
        case PartRole::Side: return "Бок";
        case PartRole::Top: return "Крыша";
        case PartRole::Bottom: return "Дно";
        case PartRole::Partition: return "Перегородка";
        case PartRole::Shelf: return "Полка";
        case PartRole::Divider: return "Горизонт. перегородка";
        case PartRole::Back: return "Задняя стенка";
        case PartRole::Plinth: return "Цоколь";
        case PartRole::Door: return "Дверь";
        case PartRole::DrawerFront: return "Фасад ящика";
        case PartRole::DrawerSide: return "Бок ящика";
        case PartRole::DrawerBack: return "Задняя стенка ящика";
        case PartRole::DrawerBottom: return "Дно ящика";
    }
    return "";
}

const char* hardwareName(HardwareKind k) {
    switch (k) {
        case HardwareKind::Hinge: return "Петля";
        case HardwareKind::Runner: return "Направляющие";
        case HardwareKind::Handle: return "Ручка";
        case HardwareKind::Confirmat: return "Конфирмат";
        case HardwareKind::ShelfPin: return "Полкодержатель";
        case HardwareKind::Leg: return "Опора";
    }
    return "";
}

std::string matePointName(const std::array<double, 3>& f) {
    int mids = 0;
    for (double v : f) if (v > 0.01 && v < 0.99) ++mids;
    return mids == 0 ? "угол" : mids == 1 ? "середина ребра" : mids == 2 ? "центр грани" : "центр";
}

std::array<double, 3> Part::extent() const {
    switch (orient) {
        case PanelOrient::Horizontal: return {length, width, thickness};
        case PanelOrient::Frontal: return {length, thickness, width};
        case PanelOrient::Vertical: return {thickness, length, width};
    }
    return {0, 0, 0};
}

const Part* GeneratedAssembly::part(const Id& id) const {
    for (const auto& p : parts) if (p.id == id) return &p;
    return nullptr;
}

const Material* Project::material(const Id& id) const {
    for (const auto& m : materials) if (m.id == id) return &m;
    return nullptr;
}
const HardwareDef* Project::hardwareDef(const Id& id) const {
    if (id.empty()) return nullptr;
    for (const auto& h : hardware) if (h.id == id) return &h;
    return nullptr;
}

const EdgeBand* Project::edge(const Id& id) const {
    for (const auto& e : edges) if (e.id == id) return &e;
    return nullptr;
}
Room* Project::room(const Id& id) {
    for (auto& r : rooms) if (r.id == id) return &r;
    return nullptr;
}
const Room* Project::room(const Id& id) const {
    for (const auto& r : rooms) if (r.id == id) return &r;
    return nullptr;
}

Assembly* Project::assembly(const Id& id) {
    for (auto& a : assemblies) if (a.id == id) return &a;
    return nullptr;
}
const Assembly* Project::assembly(const Id& id) const {
    for (const auto& a : assemblies) if (a.id == id) return &a;
    return nullptr;
}

RuleSet defaultRules() {
    RuleSet r;
    auto add = [&](const char* key, double v, const char* unit, const char* group, const char* d) {
        r[key] = Rule{v, unit, group, d};
    };
    add("plinth.height", 80, "мм", "Корпус", "Высота цоколя");
    add("plinth.inset", 50, "мм", "Корпус", "Отступ цоколя от переднего края");
    add("section.targetWidth", 600, "мм", "Корпус", "Желаемая ширина секции (для расчёта числа секций)");
    add("section.minWidth", 250, "мм", "Корпус", "Минимальная ширина секции");
    add("back.inset", 2, "мм", "Корпус", "Задняя стенка меньше корпуса на величину с каждой стороны");
    add("back.split", 1, "", "Корпус", "1 — делить заднюю стенку по перегородкам, если она больше листа");
    add("back.jointGap", 2, "мм", "Корпус", "Зазор в стыке частей задней стенки");
    add("door.gap", 3, "мм", "Фасады", "Зазор между фасадами");
    add("door.edgeGap", 1.5, "мм", "Фасады", "Зазор фасада до края корпуса");
    add("door.maxWidth", 650, "мм", "Фасады", "Макс. ширина одной двери; шире — две двери в секции");
    add("door.minGap", 1.0, "мм", "Проверки", "Минимально допустимый зазор между фасадами");
    add("shelf.pitch", 400, "мм", "Полки", "Шаг полок по высоте");
    add("shelf.sideGap", 1, "мм", "Полки", "Зазор полки до боковин (на сторону)");
    add("shelf.frontInset", 20, "мм", "Полки", "Отступ полки от переднего края");
    add("hinge.edgeOffset", 100, "мм", "Петли", "Отступ крайних петель от края двери");
    add("hinge.cupDiameter", 35, "мм", "Петли", "Диаметр чашки петли");
    add("hinge.cupDepth", 12.5, "мм", "Петли", "Глубина чашки петли");
    add("hinge.cupOffset", 22.5, "мм", "Петли", "Расстояние от края двери до центра чашки");
    add("hinge.h900", 2, "шт", "Петли", "Петель при высоте двери до 900 мм");
    add("hinge.h1600", 3, "шт", "Петли", "Петель при высоте двери до 1600 мм");
    add("hinge.h2000", 4, "шт", "Петли", "Петель при высоте двери до 2000 мм");
    add("hinge.hMax", 5, "шт", "Петли", "Петель при высоте двери более 2000 мм");
    add("confirmat.edgeOffset", 50, "мм", "Крепёж", "Отступ крайнего конфирмата от края");
    add("confirmat.pitch", 300, "мм", "Крепёж", "Максимальный шаг конфирматов");
    add("confirmat.faceDiameter", 7, "мм", "Крепёж", "Диаметр отверстия в пласти");
    add("confirmat.edgeDiameter", 5, "мм", "Крепёж", "Диаметр отверстия в торце");
    add("confirmat.edgeDepth", 50, "мм", "Крепёж", "Глубина отверстия в торце");
    add("shelfpin.diameter", 5, "мм", "Крепёж", "Диаметр отверстия под полкодержатель");
    add("shelfpin.depth", 10, "мм", "Крепёж", "Глубина отверстия под полкодержатель");
    add("shelfpin.edgeOffset", 37, "мм", "Крепёж", "Отступ полкодержателя от переднего/заднего края");
    add("drawer.pitch", 180, "мм", "Ящики", "Высота фасада ящика (шаг)");
    add("drawer.runnerGap", 13, "мм", "Ящики", "Зазор под направляющую с каждой стороны");
    add("drawer.boxReduce", 60, "мм", "Ящики", "Короб ящика ниже фасада на");
    add("drawer.grooveOffset", 10, "мм", "Ящики", "Паз под дно: отступ от нижнего края бока");
    add("drawer.grooveWidth", 4, "мм", "Ящики", "Ширина паза под дно");
    add("drawer.grooveDepth", 6, "мм", "Ящики", "Глубина паза под дно");
    add("hole.minEdgeDistance", 3, "мм", "Проверки", "Мин. стенка от края отверстия до края детали");
    add("hole.minRemaining", 3, "мм", "Проверки", "Мин. остаток материала под глухим отверстием");
    add("hole.minSpacing", 2, "мм", "Проверки", "Мин. перемычка между отверстиями на одной грани");
    add("part.minSize", 40, "мм", "Проверки", "Минимальный размер детали для станка");
    add("cut.trim", 10, "мм", "Раскрой", "Технологическое поле листа с каждой стороны");
    add("cut.kerf", 4.4, "мм", "Раскрой", "Толщина пропила");
    add("edge.subtractFromCut", 1, "", "Кромка", "1 — вычитать толщину кромки из размера заготовки");
    return r;
}

Project makeDefaultProject() {
    Project p;
    p.info.id = newId();
    p.rules = defaultRules();
    p.hardware = defaultHardwareCatalog();

    auto mat = [&](const char* name, MaterialKind k, double t, const char* color, double rough, bool grain,
                   double dens, double price) {
        Material m;
        m.id = newId(); m.name = name; m.kind = k; m.thickness = t; m.decor = name; m.color = color;
        m.roughness = rough; m.hasGrain = grain; m.density = dens; m.pricePerM2 = price;
        if (k == MaterialKind::HDF) { m.sheetLength = 2800; m.sheetWidth = 2070; }
        p.materials.push_back(m);
        return m.id;
    };
    mat("ЛДСП 16 Белый", MaterialKind::Chipboard, 16, "#ecebe6", 0.55, false, 650, 620);
    mat("ЛДСП 16 Дуб Сонома", MaterialKind::Chipboard, 16, "#c49a6c", 0.6, true, 650, 690);
    mat("ХДФ 3 Белый", MaterialKind::HDF, 3, "#f1f1ee", 0.6, false, 850, 260);
    mat("МДФ 19 Эмаль", MaterialKind::MDF, 19, "#e6e1d8", 0.35, false, 750, 2400);
    mat("ЛДСП 16 Антрацит", MaterialKind::Chipboard, 16, "#3c3f43", 0.5, false, 650, 720);
    Material glass;
    glass.id = newId(); glass.name = "Стекло 4 прозрачное"; glass.kind = MaterialKind::Glass; glass.thickness = 4;
    glass.color = "#d7ecec"; glass.roughness = 0.05; glass.density = 2500; glass.pricePerM2 = 1800;
    p.materials.push_back(glass);

    auto edge = [&](const char* name, double t, double w, double price) {
        EdgeBand e; e.id = newId(); e.name = name; e.thickness = t; e.width = w; e.pricePerM = price;
        p.edges.push_back(e);
    };
    edge("ПВХ 0,4 мм Белая", 0.4, 19, 9);
    edge("ПВХ 2 мм Белая", 2.0, 19, 24);
    edge("ПВХ 1 мм Белая", 1.0, 22, 16);
    return p;
}

Assembly makeDefaultCabinet(const Project& prj, const std::string& name) {
    Assembly a;
    a.id = newId();
    a.name = name;
    a.type = AssemblyType::Cabinet;
    auto P = [&](const char* n, const char* f, const char* unit, const char* label, double mn, double mx) {
        Parameter p; p.name = n; p.formula = f; p.unit = unit; p.label = label; p.minValue = mn; p.maxValue = mx;
        a.params.add(p);
    };
    P("W", "1800", "мм", "Ширина", 300, 4000);
    P("H", "2400", "мм", "Высота", 300, 2800);
    P("D", "600", "мм", "Глубина (с задней стенкой)", 250, 900);
    P("plinth", "rule.plinth.height", "мм", "Цоколь", 0, 300);
    P("sections", "max(1, round((W - 2*tBody) / rule.section.targetWidth))", "шт", "Число секций", 1, 12);
    P("shelfPitch", "rule.shelf.pitch", "мм", "Шаг полок", 150, 1000);
    P("drawerSection", "1", "№", "Секция с ящиками (0 — нет)", 0, 12);
    P("drawerCount", "2", "шт", "Количество ящиков", 0, 6);

    // материалы по умолчанию — по названию из библиотеки проекта
    auto byName = [&](const char* n) {
        for (const auto& m : prj.materials) if (m.name == n) return m.id;
        return prj.materials.empty() ? Id{} : prj.materials.front().id;
    };
    a.materialSlots["body"] = byName("ЛДСП 16 Белый");
    a.materialSlots["back"] = byName("ХДФ 3 Белый");
    a.materialSlots["facade"] = byName("МДФ 19 Эмаль");
    a.materialSlots["drawerBox"] = byName("ЛДСП 16 Белый");
    a.materialSlots["drawerBottom"] = byName("ХДФ 3 Белый");
    auto edgeByName = [&](const char* n) {
        for (const auto& e : prj.edges) if (e.name == n) return e.id;
        return Id{};
    };
    a.edgeSlots["bodyFront"] = edgeByName("ПВХ 2 мм Белая");
    a.edgeSlots["bodyHidden"] = edgeByName("ПВХ 0,4 мм Белая");
    a.edgeSlots["facade"] = Id{};  // эмалированный МДФ без кромки
    a.hardwareSlots = defaultHardwareSlots();
    (void)prj;
    return a;
}

}  // namespace f3d
