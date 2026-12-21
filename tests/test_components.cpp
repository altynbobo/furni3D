// Компоненты (свои модели из панелей, как объекты библиотеки Базиса): короб ящика по направляющим, наполнение ниши,
// свой фасад (отверстия петель переходят в стойку рамки), свободное изделие, растяжение по привязкам, формулы,
// фурнитура по слотам (выбор при вставке), сохранение и загрузка.
#include <algorithm>

#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "furniture/Checks.h"
#include "furniture/Layout.h"
#include <functional>
#include "io/ProjectFile.h"
#include "io/ModuleLibrary.h"
#include <QTemporaryDir>

using namespace f3d;

static CustomPart panel(const char* name, PanelOrient o, double x, double y, double z, double len, double wid) {
    CustomPart c;
    c.id = newId();
    c.name = name;
    c.orient = o;
    c.x0 = x; c.y0 = y; c.z0 = z;
    c.length = len; c.width = wid;
    c.edgesAuto = true;
    return c;
}
static std::vector<const Part*> ofComponent(const GeneratedAssembly& g, const Id& def) {
    std::vector<const Part*> r;
    for (const auto& p : g.parts) if (p.componentId == def) r.push_back(&p);
    return r;
}
static const Part* named(const std::vector<const Part*>& v, const std::string& n) {
    for (auto* p : v) if (p->name.find(n) != std::string::npos) return p;
    return nullptr;
}
static void dumpErr(const Diagnostics& d) {
    for (const auto& x : d.items) if (x.severity == Severity::Error) std::printf("  %s: %s\n", x.code.c_str(), x.message.c_str());
}

int main() {
    Project prj = makeDefaultProject();
    prj.assemblies.push_back(makeDefaultCabinet(prj));

    // ---------- 1. Короб ящика: нарисован в габарите 400×450×150, ставится на любые направляющие ----------
    ComponentDef box;
    box.id = newId();
    box.group = "Ящики";
    box.body = makeComponentBody(prj, ComponentMount::DrawerBox, 400, 150, 450, "Ящик ЛДСП, лоб между боками");
    box.body.customParts = {
        panel("Бок левый", PanelOrient::Vertical, 0, 0, 0, 450, 150),
        panel("Бок правый", PanelOrient::Vertical, 384, 0, 0, 450, 150),
        panel("Лоб", PanelOrient::Frontal, 16, 0, 0, 368, 150),
        panel("Задняя стенка", PanelOrient::Frontal, 16, 434, 0, 368, 150),
        panel("Дно", PanelOrient::Horizontal, 16, 16, 0, 368, 418),
    };
    // дно — по формулам: опущено на 10 мм от низа (своя переменная)
    box.body.customParts[4].formula[4] = "10";
    // своя фурнитура: доводчик на ящик — по слоту, позиция выбирается при вставке
    HardwareSlot closer;
    closer.key = "closer"; closer.name = "Доводчик"; closer.category = HwCategory::Runner; closer.quantity = "if(W > 500, 2, 1)";
    box.body.hwSlots.push_back(closer);
    prj.components.push_back(box);

    Assembly& a = prj.assemblies[0];
    // записи фасадов ящиков (без них фасад ящика строится по умолчанию)
    {
        auto g0 = regenerateAll(prj)[0];
        for (const auto& p : g0.parts)
            if (p.role == PartRole::DrawerFront && !p.zoneId.empty() && !drawerFrontOf(a, p.zoneId))
                a.fronts.push_back({newId(), FrontKind::Drawer, HingeSide::Auto, {p.zoneId}, {}, {}});
    }
    Front* df = nullptr;
    for (auto& f : a.fronts) if (f.kind == FrontKind::Drawer) { df = &f; break; }
    CHECK(df != nullptr);
    if (!df) return testResult("test_components");
    df->drawer.componentId = box.id;
    auto gen = regenerateAll(prj);
    CHECK(!gen[0].diag.hasErrors());
    dumpErr(gen[0].diag);
    {
        auto v = ofComponent(gen[0], box.id);
        CHECK(v.size() == 5);
        const Part *L = named(v, "Бок левый"), *R = named(v, "Бок правый"), *F = named(v, "Лоб"), *B = named(v, "Задняя"), *Bt = named(v, "Дно");
        CHECK(L && R && F && B && Bt);
        if (L && R && F && B && Bt) {
            const double bw = R->x0 + R->thickness - L->x0;     // ширина короба = между направляющими
            CHECK(bw > 500 && bw < 600);                        // ниша ~568 − 2·12,5
            CHECK_NEAR(F->length, bw - 32, 1e-6);               // лоб растянулся между боками
            CHECK_NEAR(F->x0, L->x0 + 16, 1e-6);
            CHECK_NEAR(L->length, B->y0 + B->thickness - L->y0, 1e-6);   // задняя стенка ушла с длиной направляющей
            CHECK(L->length >= 300 && L->length <= 600);
            CHECK_NEAR(Bt->z0 - L->z0, 10, 1e-6);               // формула важнее растяжения
            CHECK(L->role == PartRole::DrawerSide && Bt->role == PartRole::DrawerBottom && F->role == PartRole::DrawerBack);
            CHECK(L->zoneId == df->zones[0]);
            CHECK(L->motion == PartMotion::Slide);
            // материалы по роли: дно — слот «дно ящика» изделия
            CHECK(Bt->materialId == a.materialSlots["drawerBottom"]);
            CHECK(L->materialId == a.materialSlots["drawerBox"]);
        }
        int runners = 0, closers = 0;
        for (const auto& h : gen[0].hardware) {
            if (h.id == derivedId(a.id, "hw.runner." + df->zones[0])) ++runners;
            if (h.id == derivedId(a.id, "hw.dbox." + df->zones[0] + ".closer")) closers = h.quantity;
        }
        CHECK(runners == 1);
        CHECK(closers == 2);   // ширина короба > 500
        // встроенный короб не строится
        for (const auto& p : gen[0].parts) CHECK(p.roleKey.rfind("dside.", 0) != 0 || p.zoneId != df->zones[0]);
        CHECK(!runChecks(prj, gen).hasErrors());
    }
    // переменные направляющих в формулах: зазор сбоку берётся из выбранных направляющих
    {
        Project q = prj;
        ComponentDef& b = q.components[0];
        b.body.customParts[0].formula[2] = "runner.sideGap - runner.sideGap";   // 0, но через параметр позиции
        b.body.customParts[2].formula[0] = "W - 2*T - 1";
        auto g2 = regenerateAll(q);
        auto v = ofComponent(g2[0], b.id);
        const Part *L = named(v, "Бок левый"), *F = named(v, "Лоб");
        CHECK(L && F);
        if (L && F) CHECK_NEAR(F->length + 1 + 32, named(v, "Бок правый")->x0 + 16 - L->x0, 1e-6);
        // неизвестное имя в формуле — понятная ошибка с названием компонента
        b.body.customParts[2].formula[0] = "W - shelfX";
        auto g3 = regenerateAll(q);
        bool msg = false;
        for (const auto& x : g3[0].diag.items) msg |= x.code == "custom.formula" && x.message.find("Ящик ЛДСП") != std::string::npos;
        CHECK(msg);
    }

    // ---------- 2. Наполнение ниши: две полки посередине и перегородка ----------
    ComponentDef fill;
    fill.id = newId();
    fill.body = makeComponentBody(prj, ComponentMount::Niche, 500, 900, 500, "Две полки и стойка");
    fill.body.customParts = {
        panel("Полка 1", PanelOrient::Horizontal, 0, 0, 300, 500, 480),
        panel("Полка 2", PanelOrient::Horizontal, 0, 0, 600, 500, 480),
        panel("Стойка", PanelOrient::Vertical, 242, 0, 0, 480, 300),
    };
    prj.components.push_back(fill);
    // верхняя ниша первой секции
    Zone* top = nullptr;
    std::function<void(Zone&)> walk = [&](Zone& z) {
        if (z.leaf()) { if (z.fill == ZoneFill::Empty && !top) top = &z; return; }
        for (auto& k : z.kids) walk(k);
    };
    walk(prj.assemblies[0].root);
    CHECK(top != nullptr);
    Id topId = top ? top->id : Id{};
    if (top) { top->fill = ZoneFill::Component; top->componentId = fill.id; }
    gen = regenerateAll(prj);
    dumpErr(gen[0].diag);
    {
        auto v = ofComponent(gen[0], fill.id);
        CHECK(v.size() == 3);
        const ZoneBox* zb = nullptr;
        for (const auto& z : gen[0].zones) if (z.id == topId) zb = &z;
        CHECK(zb != nullptr);
        const Part *s1 = named(v, "Полка 1"), *s2 = named(v, "Полка 2"), *st = named(v, "Стойка");
        if (zb && s1 && s2 && st) {
            const double W = zb->x1 - zb->x0, H = zb->z1 - zb->z0;
            CHECK_NEAR(s1->length, W, 1e-6);                          // полка — во всю ширину ниши
            CHECK_NEAR(s1->z0 + 8 - zb->z0, 308 * H / 900, 1e-6);     // в середине — пропорционально (по оси полки)
            CHECK_NEAR(s2->z0 + 8 - zb->z0, 608 * H / 900, 1e-6);
            CHECK_NEAR(st->x0 - zb->x0 + 8, W / 2, 1e-6);             // стойка — по центру, толщина не меняется
            CHECK_NEAR(st->thickness, 16, 1e-6);
            CHECK(s1->role == PartRole::Shelf && st->role == PartRole::Partition);
        }
        const Diagnostics dd = runChecks(prj, gen);
        CHECK(!dd.hasErrors());
        dumpErr(dd);
    }

    // ---------- 3. Свой фасад: рамка из 4 брусков и филёнка 6 мм; чашки петель — в стойке ----------
    ComponentDef fr;
    fr.id = newId();
    fr.body = makeComponentBody(prj, ComponentMount::Front, 400, 700, 19, "Фасад рамочный");
    fr.body.customParts = {
        panel("Стойка левая", PanelOrient::Frontal, 0, 0, 0, 60, 700),
        panel("Стойка правая", PanelOrient::Frontal, 340, 0, 0, 60, 700),
        panel("Перемычка нижняя", PanelOrient::Frontal, 60, 0, 0, 280, 60),
        panel("Перемычка верхняя", PanelOrient::Frontal, 60, 0, 640, 280, 60),
        panel("Филёнка", PanelOrient::Frontal, 60, 6, 60, 280, 580),
    };
    for (const auto& m : prj.materials) if (m.name.find("ХДФ") != std::string::npos) fr.body.customParts[4].materialId = m.id;
    prj.components.push_back(fr);
    Front* door = nullptr;
    for (auto& f : prj.assemblies[0].fronts) if (f.kind == FrontKind::Door) { door = &f; break; }
    CHECK(door != nullptr);
    door->look.componentId = fr.id;
    door->hinge = HingeSide::Left;
    gen = regenerateAll(prj);
    dumpErr(gen[0].diag);
    {
        std::vector<const Part*> v;
        for (const auto& p : gen[0].parts) if (p.frontId == door->id) v.push_back(&p);
        CHECK(v.size() == 5);
        int cups = 0, cupsInStile = 0;
        for (auto* p : v) {
            CHECK(p->role == PartRole::Door);
            for (const auto& o : p->ops)
                if (o.purpose == "чашка петли") {
                    ++cups;
                    if (p->length < 100) ++cupsInStile;   // в стойке шириной 60
                    CHECK(o.p1 >= 0 && o.p1 <= p->length && o.p2 >= 0 && o.p2 <= p->width);
                }
        }
        CHECK(cups >= 4);
        CHECK(cupsInStile == cups);
        // главная деталь — с ключом фасада (по ней ведётся анимация и связи)
        bool main = false;
        for (auto* p : v) main |= p->roleKey == "front." + door->id;
        CHECK(main);
        bool noOpsLost = true;
        for (const auto& x : gen[0].diag.items) noOpsLost &= x.code != "front.componentOps";
        CHECK(noOpsLost);
        CHECK(!runChecks(prj, gen).hasErrors());
    }

    // ---------- 4. Свободное изделие (в помещение): стеллаж из панелей, растяжение по ширине ----------
    Assembly rack = makeComponentBody(prj, ComponentMount::Room, 800, 1800, 300, "Стеллаж");
    rack.customParts = {
        panel("Бок левый", PanelOrient::Vertical, 0, 0, 0, 300, 1800),
        panel("Бок правый", PanelOrient::Vertical, 784, 0, 0, 300, 1800),
        panel("Дно", PanelOrient::Horizontal, 16, 0, 60, 768, 300),
        panel("Крыша", PanelOrient::Horizontal, 16, 0, 1784, 768, 300),
        panel("Полка", PanelOrient::Horizontal, 16, 0, 900, 768, 300),
    };
    rack.placement.x = 3000;
    HardwareSlot pins;
    pins.key = "pin"; pins.name = "Полкодержатели"; pins.category = HwCategory::ShelfPin; pins.quantity = "4";
    rack.hwSlots.push_back(pins);
    prj.assemblies.push_back(rack);
    gen = regenerateAll(prj);
    dumpErr(gen[1].diag);
    CHECK(gen[1].parts.size() == 5);
    CHECK(!gen[1].diag.hasErrors());
    prj.assemblies[1].params.find("W")->formula = "1200";
    gen = regenerateAll(prj);
    {
        const Part *R = nullptr, *S = nullptr, *T = nullptr;
        for (const auto& p : gen[1].parts) {
            if (p.name == "Бок правый") R = &p;
            if (p.name == "Полка") S = &p;
            if (p.name == "Крыша") T = &p;
        }
        CHECK(R && S && T);
        if (R && S && T) {
            CHECK_NEAR(R->x0, 1184, 1e-6);
            CHECK_NEAR(S->length, 1168, 1e-6);
            CHECK_NEAR(T->z0, 1784, 1e-6);
            CHECK(R->role == PartRole::Side && S->role == PartRole::Shelf);
            CHECK(!R->edges[0].empty());   // кромка по правилам: передний торец бока
        }
        int pinsQty = 0;
        for (const auto& h : gen[1].hardware) if (h.kind == HardwareKind::ShelfPin && h.id == derivedId(prj.assemblies[1].id, "hw.pin")) pinsQty = h.quantity;
        CHECK(pinsQty == 4);
    }

    // ---------- 5. Одно определение — все вставки: исправили компонент → обновились оба ящика ----------
    {
        Front* d2 = nullptr;
        for (auto& f : prj.assemblies[0].fronts) if (f.kind == FrontKind::Drawer && &f != df) d2 = &f;
        CHECK(d2 != nullptr);
        if (d2) d2->drawer.componentId = box.id;
        prj.component(box.id)->body.customParts[2].name = "Лоб ящика";
        gen = regenerateAll(prj);
        int fronts = 0;
        for (const auto& p : gen[0].parts) fronts += p.componentId == box.id && p.name == "Лоб ящика";
        CHECK(fronts == 2);
    }

    // ---------- 6. Сохранение и загрузка без потерь ----------
    {
        Project back;
        Diagnostics d;
        CHECK(deserializeProject(serializeProject(prj), back, d));
        CHECK(back.components.size() == 3);
        const ComponentDef* b = back.component(box.id);
        CHECK(b && b->body.freeform && b->body.mount == ComponentMount::DrawerBox);
        if (b) {
            CHECK(b->body.hwSlots.size() == 1 && b->body.hwSlots[0].quantity == "if(W > 500, 2, 1)");
            CHECK(b->body.customParts.size() == 5 && b->body.customParts[4].formula[4] == "10");
            CHECK(b->body.customParts[0].edgesAuto);
            CHECK_NEAR(b->body.design[0], 400, 1e-9);
        }
        CHECK(back.assemblies[1].freeform && back.assemblies[1].mount == ComponentMount::Room);
        auto g1 = regenerateAll(prj), g2 = regenerateAll(back);
        for (size_t i = 0; i < g1.size(); ++i) {
            CHECK(g1[i].parts.size() == g2[i].parts.size());
            for (size_t k = 0; k < g1[i].parts.size() && k < g2[i].parts.size(); ++k) {
                CHECK(g1[i].parts[k].id == g2[i].parts[k].id);
                CHECK_NEAR(g1[i].parts[k].length, g2[i].parts[k].length, 1e-6);
                CHECK_NEAR(g1[i].parts[k].x0, g2[i].parts[k].x0, 1e-6);
            }
        }
    }
    // ---------- 6б. Открытые параметры вставки, смещение, окружение ниши, округление до знаков ----------
    {
        Project q = makeDefaultProject();
        q.assemblies.push_back(makeDefaultCabinet(q));
        ComponentDef sh;
        sh.id = newId();
        sh.body = makeComponentBody(q, ComponentMount::Niche, 600, 900, 500, "Полки по числу");
        Parameter n;
        n.name = "n"; n.formula = "2"; n.exposed = true; n.label = "Число полок";
        sh.body.params.add(n);
        Parameter hid;
        hid.name = "gap"; hid.formula = "1";   // закрытый — у вставки не меняется
        sh.body.params.add(hid);
        CustomPart s1 = panel("Полка", PanelOrient::Horizontal, 0, 0, 300, 600, 480);
        s1.formula = {"W - 2*gap", "D - tBack - 20", "gap", "0", "round(H/(n+1); 1)"};
        sh.body.customParts = {s1};
        q.components.push_back(sh);
        Zone* t = nullptr;
        std::function<void(Zone&)> w = [&](Zone& z) { if (z.leaf()) { if (z.fill == ZoneFill::Empty && !t) t = &z; return; } for (auto& k : z.kids) w(k); };
        w(q.assemblies[0].root);
        CHECK(t != nullptr);
        if (t) {
            t->fill = ZoneFill::Component; t->componentId = sh.id;
            t->cmpParams = {{"n", "3"}, {"gap", "50"}};   // gap закрыт — значение вставки не применяется
            t->cmpOffset = {0, 10, 0};
            const Id tz = t->id;
            auto gq = regenerateAll(q);
            CHECK(!gq[0].diag.hasErrors());
            dumpErr(gq[0].diag);
            const ZoneBox* zb = nullptr;
            for (const auto& z : gq[0].zones) if (z.id == tz) zb = &z;
            const Part* p = nullptr;
            for (const auto& x : gq[0].parts) if (x.componentId == sh.id) p = &x;
            CHECK(zb && p);
            if (zb && p) {
                const double H = zb->z1 - zb->z0, W = zb->x1 - zb->x0;
                CHECK_NEAR(p->z0 - zb->z0, std::round(H / 4 * 10) / 10, 1e-6);   // n = 3 у вставки, округление до 0,1
                CHECK_NEAR(p->length, W - 2, 1e-6);                             // gap остался 1
                CHECK_NEAR(p->y0, zb->y0 + 10, 1e-6);                            // смещение по Y
                CHECK(p->width > 300 && p->width < (zb->y1 - zb->y0) - 20 + 1e-6);   // tBack — толщина задней стенки
            }
            Project back;
            Diagnostics d;
            CHECK(deserializeProject(serializeProject(q), back, d));
            const Zone* bz = back.assemblies[0].root.find(tz);
            CHECK(bz && bz->cmpParams.at("n") == "3" && std::fabs(bz->cmpOffset[1] - 10) < 1e-9);
            CHECK(back.component(sh.id)->body.params.find("n")->exposed);
        }
    }

    // ---------- 7. Библиотека: примеры, перенос с шаблоном, без дублей, обновление из файла ----------
    {
        QTemporaryDir dir;
        Project lib = makeDefaultProject();
        const auto ex = exampleComponents(lib);
        CHECK(ex.size() == 6);
        std::map<ComponentMount, QString> fileOf;
        for (const auto& [group, body] : ex) {
            const QString path = moduleFileName(dir.path(), group, body.name);
            CHECK(saveTemplateFile(path, moduleToJson(lib, body, body.name, group, "пример", {}, true)));
            if (!fileOf.count(body.mount)) fileOf[body.mount] = path;   // первый пример каждого места (ящик — «дно в паз»)
        }
        const auto list = listModules(dir.path());
        CHECK(list.size() == 6);
        int boxes = 0;
        for (const auto& m : list) boxes += m.mount == ComponentMount::DrawerBox && m.group == "Ящики";
        CHECK(boxes == 2);

        // каждый пример — на своё место, без ошибок
        Project q = makeDefaultProject();
        q.assemblies.push_back(makeDefaultCabinet(q));
        auto cabRef = [&]() -> Assembly& { return q.assemblies[0]; };   // вставки растят вектор — ссылку не держим
        {
            auto g0 = regenerateAll(q)[0];
            for (const auto& p : g0.parts)
                if (p.role == PartRole::DrawerFront && !drawerFrontOf(cabRef(), p.zoneId))
                    cabRef().fronts.push_back({newId(), FrontKind::Drawer, HingeSide::Auto, {p.zoneId}, {}, {}});
        }
        AssemblyTemplate t;
        ModuleInfo info;
        Diagnostics d;
        CHECK(loadModule(fileOf[ComponentMount::DrawerBox], t, &info, d));
        CHECK(info.mount == ComponentMount::DrawerBox);
        const Id boxId = importComponent(q, t, fileOf[ComponentMount::DrawerBox].toStdString());
        CHECK(importComponent(q, t, fileOf[ComponentMount::DrawerBox].toStdString()) == boxId);   // без дублей
        CHECK(q.assemblies.size() == 1);
        for (auto& f : cabRef().fronts) if (f.kind == FrontKind::Drawer) f.drawer.componentId = boxId;
        AssemblyTemplate tf;
        CHECK(loadModule(fileOf[ComponentMount::Front], tf, &info, d));
        const Id frId = importComponent(q, tf, fileOf[ComponentMount::Front].toStdString());
        for (auto& f : cabRef().fronts) if (f.kind == FrontKind::Door) f.look.componentId = frId;
        AssemblyTemplate tr;
        CHECK(loadModule(fileOf[ComponentMount::Room], tr, &info, d));
        const Id rackId = insertModule(q, tr, 1000, {}, {}, 2500, 0);
        CHECK(q.assembly(rackId) && q.assembly(rackId)->freeform);
        auto gq = regenerateAll(q);
        for (const auto& g : gq) { CHECK(!g.diag.hasErrors()); dumpErr(g.diag); }
        const Diagnostics dq = runChecks(q, gq);
        CHECK(!dq.hasErrors());
        dumpErr(dq);
        int grooves = 0, bottoms = 0, frontParts = 0;
        for (const auto& p : gq[0].parts) {
            if (p.componentId == boxId && p.role == PartRole::DrawerSide)
                for (const auto& o : p.ops) if (o.purpose == "паз под дно") { ++grooves; CHECK_NEAR(o.end, p.length, 1e-6); }
            if (p.componentId == boxId && p.role == PartRole::DrawerBottom) {
                ++bottoms;
                CHECK(p.materialId == cabRef().materialSlots["drawerBottom"]);
            }
            frontParts += p.componentId == frId;
        }
        if (grooves != 4)
            for (const auto& p : gq[0].parts)
                if (p.componentId == boxId) for (const auto& o : p.ops) std::printf("  %s: %s end %g len %g\n", p.name.c_str(), o.purpose.c_str(), o.end, p.length);
        CHECK(grooves == 4);     // 2 ящика × 2 бока, паз во всю длину направляющей
        CHECK(bottoms == 2);
        CHECK(frontParts == 15);   // 3 двери × 5 деталей

        // шаблон шкафа берёт свои компоненты с собой
        const QByteArray tj = templateToJson(q, cabRef(), "Шкаф с рамочными", "");
        AssemblyTemplate tc;
        CHECK(templateFromJson(tj, tc, d));
        CHECK(tc.data.components.size() == 2);
        Project r = makeDefaultProject();
        const Id rid = insertTemplate(r, tc, 0, 0);
        CHECK(r.components.size() == 2);
        auto gr = regenerateAll(r);
        int rf = 0;
        for (const auto& p : gr[0].parts) rf += p.componentId == frId;
        CHECK(rf == 15);
        CHECK(r.assembly(rid) != nullptr);

        // исправили файл в библиотеке → «Обновить из библиотеки» меняет все вставки
        Assembly changed = ex[4].second;   // фасад рамочный
        CHECK(changed.mount == ComponentMount::Front);
        changed.customParts[0].name = "Стойка петельная";
        CHECK(saveTemplateFile(fileOf[ComponentMount::Front], moduleToJson(lib, changed, changed.name, "Фасады", "пример", {}, true)));
        std::vector<std::string> notes;
        CHECK(updateComponentsFromLibrary(q, &notes) == 2);
        gq = regenerateAll(q);
        int renamed = 0;
        for (const auto& p : gq[0].parts) renamed += p.componentId == frId && p.name.find("Стойка петельная") != std::string::npos;
        CHECK(renamed == 3);
        CHECK(q.component(frId) != nullptr);   // id определения не меняется — вставки на месте
    }
    return testResult("test_components");
}
