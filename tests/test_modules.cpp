// Библиотека модулей: пустой модуль, свои панели с формулами, сохранение в папку, список, вставка в ряд кухни
// с другой шириной, в помещение, своя высота/глубина модуля, стандартные модули, перенос связей при вставке.
#include <QFile>
#include <QTemporaryDir>

#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "furniture/Checks.h"
#include "furniture/Kitchen.h"
#include "furniture/Room.h"
#include "io/ModuleLibrary.h"
#include "io/ProjectFile.h"

using namespace f3d;

static const GeneratedAssembly* genOf(const std::vector<GeneratedAssembly>& gen, const Id& id) {
    for (const auto& g : gen) if (g.assemblyId == id) return &g;
    return nullptr;
}
static const Part* partNamed(const GeneratedAssembly& g, const std::string& n) {
    for (const auto& p : g.parts) if (p.name == n) return &p;
    return nullptr;
}

int main() {
    Project prj = makeDefaultProject();
    prj.rooms.push_back(makeRectRoom(3600, 2600));
    Assembly row = makeKitchenRow(prj, "Ряд");
    double len = 0;
    CHECK(kitchenRowAtWall(prj.rooms[0], 0, prj.kitchenStandards[0], row.placement, len));
    row.row.length = len;
    prj.assemblies.push_back(row);
    const Id rowId = row.id;

    // ---- пустой модуль + свои панели с формулами
    Assembly m = makeEmptyModule(prj, 0, 600, "Тумба с полкой и стойкой");
    CHECK(m.module == KitchenModule::Base);
    CHECK(m.fronts.empty() && m.root.kids.empty());
    CustomPart shelf;
    shelf.id = newId();
    shelf.name = "Полка своя";
    shelf.orient = PanelOrient::Horizontal;
    shelf.formula = {"W - 2*tBody", "D - 20", "tBody", "0", "H/2"};
    CustomPart post;
    post.id = newId();
    post.name = "Стойка своя";
    post.orient = PanelOrient::Vertical;
    post.formula = {"D - 20", "H/2 - 30", "W/2 - T/2", "0", ""};
    post.z0 = 30;
    m.customParts = {shelf, post};
    // связь: стойка стоит на полке (центр низа стойки — в центр верха полки)
    PartMate mate;
    mate.id = newId();
    mate.part = "custom." + post.id;
    mate.target = "custom." + shelf.id;
    mate.pf = {0.5, 0, 0};
    mate.tf = {0.5, 0, 1};
    m.mates.push_back(mate);
    addToRow(*prj.assembly(rowId), m);
    prj.assemblies.push_back(m);
    const Id mId = m.id;

    auto gen = regenerateAll(prj);
    const GeneratedAssembly* g = genOf(gen, mId);
    CHECK(g && !g->diag.hasErrors());
    if (g) {
        const Part* s = partNamed(*g, "Полка своя");
        CHECK(s);
        if (s) {
            CHECK_NEAR(s->length, 600 - 32, 1e-6);
            CHECK_NEAR(s->width, 560 - 20, 1e-6);
            CHECK_NEAR(s->x0, 16, 1e-6);
        }
    }

    // ---- сохранить в библиотеку (общая папка) и найти в списке
    QTemporaryDir dir;
    const QString path = moduleFileName(dir.path(), "Нижние", "Тумба с полкой и стойкой");
    CHECK(saveTemplateFile(path, moduleToJson(prj, *prj.assembly(mId), "Тумба с полкой и стойкой", "Нижние", "тест", QByteArray("PNG"))));
    auto list = listModules(dir.path());
    CHECK(list.size() == 1);
    if (!list.empty()) {
        CHECK(list[0].group == "Нижние");
        CHECK(list[0].panels == 2);
        CHECK(list[0].kind == KitchenModule::Base);
        CHECK(list[0].preview == QByteArray("PNG"));
        CHECK_NEAR(list[0].W, 600, 1e-6);
    }

    // ---- вставка в ряд другой ширины: панели пересчитаны по формулам, связь перенесена
    AssemblyTemplate t;
    ModuleInfo info;
    Diagnostics d;
    CHECK(loadModule(path, t, &info, d));
    std::vector<std::string> notes;
    const Id m2 = insertModule(prj, t, 800, rowId, mId, 0, 0, &notes);
    CHECK(!m2.empty());
    {
        const Assembly* a2 = prj.assembly(m2);
        CHECK(a2 && a2->kitchenRow == rowId);
        const auto& base = prj.assembly(rowId)->row.base;
        CHECK(base.size() == 2 && base[1] == m2);   // после первого
        CHECK(a2->mates.size() == 1);
        bool found = false;
        for (const auto& c : a2->customParts) found |= a2->mates[0].part == "custom." + c.id;
        CHECK(found);
    }
    gen = regenerateAll(prj);
    if (const GeneratedAssembly* g2 = genOf(gen, m2)) {
        CHECK(!g2->diag.hasErrors());
        const Part* s = partNamed(*g2, "Полка своя");
        const Part* p = partNamed(*g2, "Стойка своя");
        CHECK(s && p);
        if (s && p) {
            CHECK_NEAR(s->length, 800 - 32, 1e-6);
            CHECK_NEAR(p->z0, s->z0 + s->thickness, 1e-6);   // связь держит стойку на полке
            CHECK_NEAR(p->x0 + p->thickness / 2, 400, 1e-6); // по центру новой ширины
        }
        CHECK_NEAR(prj.assembly(m2)->placement.x, prj.assembly(mId)->placement.x - 600 * 1, 1.0);   // встык за первым (ось ряда −X)
    } else CHECK(false);
    // ширина вне диапазона — ограничена с сообщением
    notes.clear();
    const Id m3 = insertModule(prj, t, 9000, {}, {}, 100, 1500, &notes);
    CHECK(!notes.empty());
    CHECK(prj.assembly(m3)->kitchenRow.empty());            // в помещение, не в ряд
    CHECK_NEAR(prj.assembly(m3)->placement.x, 100, 1e-9);

    // ---- своя высота и глубина модуля поверх стандарта
    prj.assembly(mId)->moduleH = 700;
    prj.assembly(mId)->moduleD = 450;
    gen = regenerateAll(prj);
    CHECK_NEAR(prj.assembly(mId)->params.get("H"), 700, 1e-6);
    CHECK_NEAR(prj.assembly(mId)->params.get("D"), 450, 1e-6);
    // навесной своей глубины — спиной к стене
    Assembly w = makeEmptyModule(prj, 1, 600);
    w.moduleD = 200;
    addToRow(*prj.assembly(rowId), w);
    prj.assemblies.push_back(w);
    gen = regenerateAll(prj);
    {
        const Assembly* wa = prj.assembly(w.id);
        double ymin = 1e9;
        for (const auto& p : genOf(gen, w.id)->parts) ymin = std::min(ymin, toWorld(wa->placement, partBox(p)).lo[1]);
        CHECK_NEAR(ymin, 0, 1e-6);   // стена ряда — y = 0
        CHECK_NEAR(wa->params.get("D"), 200, 1e-6);
    }

    // ---- ошибка в формуле — понятное сообщение с привязкой к модулю, не молча
    prj.assembly(mId)->customParts[0].formula[0] = "W - qq";
    gen = regenerateAll(prj);
    CHECK(genOf(gen, mId)->diag.hasCode("custom.formula"));
    prj.assembly(mId)->customParts[0].formula[0] = "W - 2*tBody";

    // ---- сохранение проекта: формулы, своя высота/глубина, скрытые детали
    prj.assembly(mId)->hiddenParts.insert(shelf.id);
    {
        Project back;
        Diagnostics dd;
        CHECK(deserializeProject(serializeProject(prj), back, dd));
        const Assembly* b = back.assembly(mId);
        CHECK(b && b->customParts.size() == 2 && b->customParts[0].formula[0] == "W - 2*tBody" && b->customParts[1].formula[4].empty());
        CHECK(b && std::fabs(b->moduleH - 700) < 1e-9 && std::fabs(b->moduleD - 450) < 1e-9);
        CHECK(b && b->hiddenParts.count(shelf.id) == 1);
    }

    // ---- стандартные модули: один раз, удалённые не возвращаются
    QTemporaryDir sd;
    const int n = seedStandardModules(sd.path(), prj, [](const Project&, const Assembly&) { return QByteArray(); });
    CHECK(n == 13);
    auto std13 = listModules(sd.path());
    CHECK(std13.size() == 13);
    int base = 0, wall = 0, tall = 0;
    for (const auto& i : std13) {
        CHECK(i.standard);
        base += i.group == "Нижние";
        wall += i.group == "Навесные";
        tall += i.group == "Пеналы";
    }
    CHECK(base == 7 && wall == 4 && tall == 2);
    CHECK(QFile::remove(std13[0].path));
    CHECK(seedStandardModules(sd.path(), prj, nullptr) == 0);
    CHECK(listModules(sd.path()).size() == 12);
    // стандартный модуль из библиотеки ставится в ряд и проходит проверки
    {
        Project q = makeDefaultProject();
        q.rooms.push_back(makeRectRoom(3000, 2600));
        Assembly r = makeKitchenRow(q, "Ряд");
        double L = 0;
        kitchenRowAtWall(q.rooms[0], 0, q.kitchenStandards[0], r.placement, L);
        q.assemblies.push_back(r);
        for (const auto& i : listModules(sd.path())) {
            if (i.group != "Нижние") continue;
            AssemblyTemplate tt;
            Diagnostics dd;
            CHECK(loadModule(i.path, tt, nullptr, dd));
            CHECK(!insertModule(q, tt, 0, r.id, {}, 0, 0).empty());
        }
        auto gq = regenerateAll(q);
        for (const auto& gg : gq) CHECK(!gg.diag.hasErrors());
    }
    return testResult("test_modules");
}
