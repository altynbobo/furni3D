#include "Model.h"
#include <cstdio>
#include "Layout.h"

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

const char* componentMountName(ComponentMount m) {
    switch (m) {
        case ComponentMount::Room: return "Изделие в помещение";
        case ComponentMount::Row: return "Модуль в ряд кухни";
        case ComponentMount::Niche: return "Наполнение ниши";
        case ComponentMount::DrawerBox: return "Короб ящика";
        case ComponentMount::Front: return "Фасад";
    }
    return "";
}
const char* componentMountKey(ComponentMount m) {
    static const char* k[] = {"room", "row", "niche", "drawerBox", "front"};
    return k[int(m)];
}
ComponentMount componentMountFromKey(const std::string& k) {
    for (int i = 0; i < 5; ++i) if (k == componentMountKey(ComponentMount(i))) return ComponentMount(i);
    return ComponentMount::Room;
}
const char* partMotionName(PartMotion m) {
    switch (m) {
        case PartMotion::None: return "Неподвижная";
        case PartMotion::Slide: return "Выдвигается";
        case PartMotion::HingeLeft: return "На петлях слева";
        case PartMotion::HingeRight: return "На петлях справа";
        case PartMotion::FlapUp: return "Откидывается вверх";
        case PartMotion::FlapDown: return "Откидывается вниз";
    }
    return "";
}

const ComponentDef* Project::component(const Id& id) const {
    for (const auto& c : components) if (c.id == id) return &c;
    return nullptr;
}
ComponentDef* Project::component(const Id& id) {
    for (auto& c : components) if (c.id == id) return &c;
    return nullptr;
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
        case PartRole::Glass: return "Стекло фасада";
        case PartRole::Rail: return "Царга";
        case PartRole::Countertop: return "Столешница";
        case PartRole::WallPanel: return "Стеновая панель";
        case PartRole::Filler: return "Доборная панель";
        case PartRole::Appliance: return "Техника";
        case PartRole::Panel: return "Панель (не задано)";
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
        case HardwareKind::Appliance: return "Техника";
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
    add("door.minGap", 1.0, "мм", "Проверки", "Минимально допустимый зазор между фасадами");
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
    add("hole.minEdgeDistance", 3, "мм", "Проверки", "Мин. стенка от края отверстия до края детали");
    add("hole.minRemaining", 3, "мм", "Проверки", "Мин. остаток материала под глухим отверстием");
    add("hole.minSpacing", 2, "мм", "Проверки", "Мин. перемычка между отверстиями на одной грани");
    add("part.minSize", 40, "мм", "Проверки", "Минимальный размер детали для станка");
    add("edge.minLength", 150, "мм", "Кромка", "Мин. длина детали для кромкооблицовочного станка");
    add("edge.minWidth", 60, "мм", "Кромка", "Мин. ширина детали для кромкооблицовочного станка");
    add("edge.widthMargin", 2, "мм", "Кромка", "Ширина ленты должна превышать толщину детали не меньше чем на");
    add("cut.trim", 10, "мм", "Раскрой", "Технологическое поле листа с каждой стороны");
    add("cut.kerf", 4.4, "мм", "Раскрой", "Толщина пропила");
    add("edge.subtractFromCut", 1, "", "Кромка", "1 — вычитать толщину кромки из размера заготовки");
    return r;
}

Project makeDefaultProject() {
    Project p;
    p.info.id = newId();
    p.rules = defaultRules();
    ConstructionMethod km = defaultMethod();
    km.id = "method.kitchen";
    km.name = "Кухня: царги у нижних, опоры, накладные фасады";
    km.top = ConstructionMethod::Mount::Rails;
    km.plinth = ConstructionMethod::Plinth::Legs;
    km.plinthHeight = 100;
    p.methods = {defaultMethod(), km};
    p.kitchenStandards = {defaultKitchenStandard()};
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
    Material ct;
    ct.id = newId(); ct.name = "Столешница 38 Дуб"; ct.kind = MaterialKind::HPL; ct.thickness = 38;
    ct.color = "#b89a74"; ct.roughness = 0.4; ct.density = 700; ct.pricePerM2 = 3500; ct.sheetLength = 4100; ct.sheetWidth = 600;
    ct.hasGrain = true;
    p.materials.push_back(ct);
    Material wp;
    wp.id = newId(); wp.name = "Стеновая панель 6"; wp.kind = MaterialKind::HPL; wp.thickness = 6;
    wp.color = "#e8e2d6"; wp.roughness = 0.3; wp.density = 1200; wp.pricePerM2 = 1500; wp.sheetLength = 4100; wp.sheetWidth = 600;
    p.materials.push_back(wp);
    Material steel;
    steel.id = newId(); steel.name = "Техника (нерж. сталь)"; steel.kind = MaterialKind::Metal; steel.thickness = 1;
    steel.color = "#a7abb0"; steel.roughness = 0.25; steel.metallic = 0.9; steel.density = 0; steel.pricePerM2 = 0;
    p.materials.push_back(steel);

    auto edge = [&](const char* name, double t, double w, double price, EdgeKind k, double premill, const char* color) {
        EdgeBand e; e.id = newId(); e.name = name; e.thickness = t; e.width = w; e.pricePerM = price;
        e.kind = k; e.premill = premill; e.color = color;
        p.edges.push_back(e);
        return e.id;
    };
    const Id e04 = edge("ПВХ 0,4 мм Белая", 0.4, 19, 9, EdgeKind::PVC, 0, "#f4f4f1");
    const Id e2 = edge("ПВХ 2 мм Белая", 2.0, 19, 24, EdgeKind::PVC, 0.5, "#f7f7f4");
    edge("ПВХ 1 мм Белая", 1.0, 22, 16, EdgeKind::PVC, 0.5, "#f5f5f2");
    edge("АБС 2 мм Белая", 2.0, 22, 32, EdgeKind::ABS, 0.5, "#f8f8f6");
    edge("Меламин 0,4 мм Белый", 0.4, 21, 5, EdgeKind::Melamine, 0, "#efefea");
    edge("ПВХ 2 мм Дуб", 2.0, 22, 28, EdgeKind::PVC, 0.5, "#b89a74");
    // правила кромления методов: лицевые — 2 мм, видимые и скрытые — 0,4 мм, фасады (эмаль) — без кромки
    for (auto& m : p.methods) m.edges = {{"front", e2}, {"visible", e04}, {"hidden", e04}, {"facade", Id{}}};
    return p;
}

Zone* Zone::find(const Id& zid) {
    if (id == zid) return this;
    for (auto& k : kids) if (Zone* z = k.find(zid)) return z;
    return nullptr;
}
const Zone* Zone::find(const Id& zid) const { return const_cast<Zone*>(this)->find(zid); }
Zone* Zone::parentOf(const Id& zid, int* index) {
    for (size_t i = 0; i < kids.size(); ++i) {
        if (kids[i].id == zid) { if (index) *index = int(i); return this; }
        if (Zone* p = kids[i].parentOf(zid, index)) return p;
    }
    return nullptr;
}

KitchenStandard defaultKitchenStandard() {
    KitchenStandard s;
    s.id = "kitchen.std850";
    return s;
}

const KitchenStandard& Project::kitchenStandard(const Id& id) const {
    static const KitchenStandard fallback = defaultKitchenStandard();
    for (const auto& s : kitchenStandards) if (s.id == id) return s;
    return kitchenStandards.empty() ? fallback : kitchenStandards.front();
}

const char* kitchenModuleName(KitchenModule m) {
    switch (m) {
        case KitchenModule::None: return "";
        case KitchenModule::Base: return "Тумба";
        case KitchenModule::BaseDrawers: return "Тумба с ящиками";
        case KitchenModule::Sink: return "Тумба под мойку";
        case KitchenModule::Oven: return "Тумба под духовку";
        case KitchenModule::Dishwasher: return "Посудомоечная машина";
        case KitchenModule::Corner: return "Угловая тумба";
        case KitchenModule::Wall: return "Навесной шкаф";
        case KitchenModule::WallDryer: return "Навесной с сушкой";
        case KitchenModule::WallHood: return "Навесной над вытяжкой";
        case KitchenModule::WallCorner: return "Угловой навесной";
        case KitchenModule::Tall: return "Пенал";
        case KitchenModule::Fridge: return "Пенал под холодильник";
        case KitchenModule::Filler: return "Доборная панель";
    }
    return "";
}

KitchenLine kitchenLine(KitchenModule m) {
    switch (m) {
        case KitchenModule::Wall: case KitchenModule::WallDryer: case KitchenModule::WallHood: case KitchenModule::WallCorner:
            return KitchenLine::Wall;
        case KitchenModule::Tall: case KitchenModule::Fridge: return KitchenLine::Tall;
        default: return KitchenLine::Base;
    }
}

const char* drawerBoxName(int t) {
    switch (t) {
        case 1: return "короб ЛДСП на направляющих скрытого монтажа";
        case 2: return "металлобокс: боковины из комплекта, дно и задняя стенка из плиты";
        default: return "короб ЛДСП, дно в паз";
    }
}

const char* edgeKindName(EdgeKind k) {
    switch (k) {
        case EdgeKind::PVC: return "ПВХ";
        case EdgeKind::ABS: return "АБС";
        case EdgeKind::Melamine: return "Меламин";
        case EdgeKind::Veneer: return "Шпон";
        case EdgeKind::Aluminium: return "Алюминий";
    }
    return "";
}

const char* edgeClassName(const std::string& c) {
    if (c == "front") return "Лицевые торцы";
    if (c == "visible") return "Видимые торцы";
    if (c == "hidden") return "Скрытые торцы";
    if (c == "facade") return "Фасады";
    return "";
}

Id Project::edgeFor(const Assembly& a, const std::string& cls) const {
    if (auto it = a.edgeSlots.find(cls); it != a.edgeSlots.end()) return it->second;   // в изделии задано (пусто — не кромить)
    const auto& m = methodOf(a);
    if (auto it = m.edges.find(cls); it != m.edges.end()) return it->second;
    return {};
}

const char* frontStyleName(FrontLook::Style s) {
    switch (s) {
        case FrontLook::Style::Flat: return "гладкий";
        case FrontLook::Style::Milled: return "фрезерованный";
        case FrontLook::Style::FrameGlass: return "рамка со стеклом";
        case FrontLook::Style::Glass: return "стекло";
    }
    return "";
}

ConstructionMethod defaultMethod() {
    ConstructionMethod m;
    m.id = "method.standard";
    m.name = "Стандарт: накладные фасады, ХДФ накладная, цоколь";
    m.hardware = defaultHardwareSlots();
    return m;
}

const ConstructionMethod* Project::method(const Id& id) const {
    for (const auto& m : methods) if (m.id == id) return &m;
    return methods.empty() ? nullptr : &methods.front();
}

const ConstructionMethod& Project::methodOf(const Assembly& a) const {
    static const ConstructionMethod fallback = defaultMethod();
    const ConstructionMethod* m = method(a.methodId);
    return m ? *m : fallback;
}

Id Project::hardwareSlot(const Assembly& a, const std::string& slot) const {
    if (auto it = a.hardwareSlots.find(slot); it != a.hardwareSlots.end() && !it->second.empty()) return it->second;
    const auto& m = methodOf(a);
    if (auto it = m.hardware.find(slot); it != m.hardware.end()) return it->second;
    return {};
}

Assembly makeComponentBody(const Project& prj, ComponentMount mount, double W, double H, double D, const std::string& name) {
    Assembly a = makeDefaultCabinet(prj, name);
    a.root = Zone{};
    a.root.id = newId();
    a.fronts.clear();
    a.freeform = true;
    a.mount = mount;
    auto set = [&](const char* n, double v, double mn, double mx) {
        Parameter* p = a.params.find(n);
        char b[32];
        std::snprintf(b, sizeof b, "%g", v);
        p->formula = b;
        p->minValue = mn;
        p->maxValue = mx;
    };
    set("W", W, 10, 6000);
    set("H", H, 1, 3000);
    set("D", D, 1, 1200);
    a.design = {W, D, H};
    return a;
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
    P("W", "1800", "мм", "Ширина", 200, 4000);
    P("H", "2400", "мм", "Высота", 200, 2800);
    P("D", "600", "мм", "Глубина", 150, 900);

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
    (void)edgeByName;   // кромка — по правилам кромления метода; в изделии только замены
    a.methodId = prj.methods.empty() ? Id{} : prj.methods.front().id;

    // Контрольное изделие: 3 секции; в первой снизу 2 ящика, над ними полки; во 2-й и 3-й — полки; дверь на каждую секцию
    a.root.id = newId();
    splitZone(a.root, a.root.id, SplitAxis::X, 3);
    const Id s1 = a.root.kids[0].id, s2 = a.root.kids[1].id, s3 = a.root.kids[2].id;
    const auto& m = prj.methodOf(a);
    splitZone(a.root, s1, SplitAxis::Z, 2);
    Zone* z1 = a.root.find(s1);
    z1->sizes[0] = {ZoneSize::Kind::Mm, 2 * m.drawerHeight - 16};
    const Id dz = z1->kids[0].id, up = z1->kids[1].id;
    makeDrawers(a.root, dz, 2);
    makeShelves(a.root, up, 4);
    makeShelves(a.root, s2, 5);
    makeShelves(a.root, s3, 5);
    for (const Id& z : {up, s2, s3}) {
        Front f;
        f.id = newId();
        f.zones = {z};
        a.fronts.push_back(f);
    }
    return a;
}

}  // namespace f3d

namespace f3d {

namespace {
// оси плоскости подложки: [0] — ширина, [1] — высота
void underlayAxes(Underlay::Plane pl, int& a, int& b) {
    if (pl == Underlay::Floor) { a = 0; b = 1; }
    else if (pl == Underlay::Front) { a = 0; b = 2; }
    else { a = 1; b = 2; }
}
}  // namespace

void Underlay::at(double s, double t, double out[3]) const {
    int a, b;
    underlayAxes(plane, a, b);
    const double r = rotDeg * 3.14159265358979323846 / 180, c = std::cos(r), sn = std::sin(r);
    const double du = s * width, dv = t * height();
    out[0] = x; out[1] = y; out[2] = z;
    out[a] += du * c - dv * sn;
    out[b] += du * sn + dv * c;
}

void Underlay::toImage(const double p[3], double& s, double& t) const {
    int a, b;
    underlayAxes(plane, a, b);
    const double o[3] = {x, y, z};
    const double r = rotDeg * 3.14159265358979323846 / 180, c = std::cos(r), sn = std::sin(r);
    const double du = p[a] - o[a], dv = p[b] - o[b];
    const double u = du * c + dv * sn, v = -du * sn + dv * c;
    s = width > 0 ? u / width : 0;
    const double h = height();
    t = h > 0 ? v / h : 0;
}

bool calibrateUnderlay(Underlay& u, const double a[3], const double b[3], double dist) {
    double sa, ta, sb, tb;
    u.toImage(a, sa, ta);
    u.toImage(b, sb, tb);
    const double measured = std::hypot((sb - sa) * u.width, (tb - ta) * u.height());
    if (measured < 1e-6 || dist <= 0) return false;
    const double k = dist / measured;
    // точка a остаётся на месте: начало сдвигается к ней на (1 − k)
    double pa[3];
    u.at(sa, ta, pa);
    u.x = pa[0] + (u.x - pa[0]) * k;
    u.y = pa[1] + (u.y - pa[1]) * k;
    u.z = pa[2] + (u.z - pa[2]) * k;
    u.width *= k;
    return true;
}

}  // namespace f3d
