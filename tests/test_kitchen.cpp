// Кухня (этап 3.5, контрольный проект B): помещение, ряд у стены, нижние/верхние модули, пеналы, техника,
// столешница с вырезами, цоколь, стеновая панель, стандарт со своими размерами, проверки, сохранение.
#include <QTemporaryDir>

#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "furniture/Checks.h"
#include "furniture/Kitchen.h"
#include "furniture/Room.h"
#include "io/ProjectFile.h"

using namespace f3d;

static const GeneratedAssembly* genOf(const std::vector<GeneratedAssembly>& gen, const Id& id) {
    for (const auto& g : gen) if (g.assemblyId == id) return &g;
    return nullptr;
}
static int countRole(const GeneratedAssembly& g, PartRole r) {
    int n = 0;
    for (const auto& p : g.parts) n += p.role == r;
    return n;
}
static void dumpErr(const Diagnostics& d) {
    for (const auto& x : d.items) if (x.severity == Severity::Error) std::printf("  %s: %s\n", x.code.c_str(), x.message.c_str());
}

int main() {
    Project prj = makeDefaultProject();
    prj.rooms.push_back(makeRectRoom(3600, 2600));
    const Room& room = prj.rooms[0];
    const KitchenStandard& std0 = prj.kitchenStandards[0];

    // ряд у стены 0 (длина 3600)
    Assembly row = makeKitchenRow(prj, "Кухня у окна");
    double len = 0;
    CHECK(kitchenRowAtWall(room, 0, std0, row.placement, len));
    CHECK_NEAR(len, 3600, 1e-6);
    row.row.length = len;
    prj.assemblies.push_back(row);
    const Id rowId = row.id;
    auto add = [&](KitchenModule k, double w) {
        Assembly m = makeKitchenModule(prj, k, w);
        addToRow(*prj.assembly(rowId), m);
        prj.assemblies.push_back(m);
        return prj.assemblies.back().id;
    };
    const Id fridge = add(KitchenModule::Fridge, 600);
    add(KitchenModule::Base, 400);
    const Id sink = add(KitchenModule::Sink, 600);
    const Id dw = add(KitchenModule::Dishwasher, 600);
    const Id oven = add(KitchenModule::Oven, 600);
    add(KitchenModule::BaseDrawers, 400);
    const Id filler = add(KitchenModule::Filler, 0);
    prj.assembly(rowId)->row.wallStart = 600;   // навесные — правее пенала
    add(KitchenModule::Wall, 400);
    add(KitchenModule::WallDryer, 600);
    add(KitchenModule::Wall, 600);
    const Id hood = add(KitchenModule::WallHood, 600);
    add(KitchenModule::Wall, 400);

    auto gen = regenerateAll(prj);
    for (const auto& g : gen) { if (g.diag.hasErrors()) std::printf(" asm %s\n", g.assemblyId.c_str()); dumpErr(g.diag); }
    for (const auto& g : gen) CHECK(!g.diag.hasErrors());
    // доборная панель берёт остаток: 3600 − 3200
    CHECK_NEAR(prj.assembly(filler)->params.get("W"), 400, 1e-6);
    // модули стоят спиной к стене 0 (y = 0), внутри помещения
    {
        Box3 b;
        const Assembly* s = prj.assembly(sink);
        CHECK(std::fabs(s->placement.z) < 1e-9);
        double ymin = 1e9;
        for (const auto& p : genOf(gen, sink)->parts) {
            const Box3 w = toWorld(s->placement, partBox(p));
            ymin = std::min(ymin, w.lo[1]);
            CHECK(w.lo[0] >= -0.5 && w.hi[0] <= 3600.5 && w.lo[1] >= -0.5 && w.hi[1] <= 2600.5);
        }
        CHECK_NEAR(ymin, 0, 1e-6);   // спина к стене
        (void)b;
    }
    // высоты по стандарту: низ 850 − 38 = 812, навесные с 1400 высотой 720, пенал 2120
    CHECK_NEAR(prj.assembly(sink)->params.get("H"), 812, 1e-6);
    CHECK_NEAR(prj.assembly(fridge)->params.get("H"), 2120, 1e-6);
    CHECK_NEAR(prj.assembly(hood)->placement.z, 1400 + 720 - 360, 1e-6);
    // ряд: столешница одной частью от пенала до конца (3000 мм) с двумя вырезами; цоколь из двух частей; стеновая панель
    const GeneratedAssembly* rg = genOf(gen, rowId);
    CHECK(rg);
    CHECK(countRole(*rg, PartRole::Countertop) == 1);
    for (const auto& p : rg->parts)
        if (p.role == PartRole::Countertop) {
            CHECK_NEAR(p.length, 3000, 1e-6);
            CHECK_NEAR(p.z0, 850 - 38, 1e-6);
            int cuts = 0;
            for (const auto& o : p.ops) cuts += o.purpose == "вырез под мойку" || o.purpose == "вырез под варочную панель";
            CHECK(cuts == 2);
        }
    CHECK(countRole(*rg, PartRole::Plinth) == 2);
    CHECK(countRole(*rg, PartRole::WallPanel) == 1);
    // техника: мойка, духовка, варочная, посудомойка, холодильник, вытяжка; в спецификации деталей её нет
    {
        int app = 0;
        for (const auto& g : gen) app += countRole(g, PartRole::Appliance);
        CHECK(app == 7);   // духовка — корпус и лицевая панель
        CHECK(countRole(*genOf(gen, sink), PartRole::Rail) == 0);   // у мойки нет царг
        CHECK(countRole(*genOf(gen, oven), PartRole::Rail) == 2);
    }
    // проверки всего проекта: пересечений нет (мойка и варочная в вырезах, модули вплотную)
    {
        const auto d = runChecks(prj, gen);
        dumpErr(d);
        CHECK(!d.hasErrors());
    }
    // над варочной — обычный навесной: низко → предупреждение
    {
        Project q = prj;
        Assembly* r = q.assembly(rowId);
        Assembly* h = q.assembly(hood);
        h->module = KitchenModule::Wall;
        (void)r;
        auto g2 = regenerateAll(q);
        CHECK(genOf(g2, rowId)->diag.hasCode("kitchen.hood"));
    }
    // посудомойка не рядом с мойкой — сообщение
    {
        Project q = prj;
        Assembly* r = q.assembly(rowId);
        CHECK(moveInRow(*r, dw, 1));   // ПММ правее духовки
        auto g2 = regenerateAll(q);
        CHECK(genOf(g2, rowId)->diag.hasCode("kitchen.dwSink"));
    }
    // свой стандарт: столешница 900 — все нижние выше, столешница выше, навесные — как заданы
    {
        Project q = prj;
        KitchenStandard s = q.kitchenStandards[0];
        s.id = "kitchen.my";
        s.name = "Мой 900";
        s.counterTop = 900;
        s.wallBottom = 1500;
        q.kitchenStandards.push_back(s);
        q.assembly(rowId)->row.standardId = s.id;
        auto g2 = regenerateAll(q);
        CHECK_NEAR(q.assembly(sink)->params.get("H"), 862, 1e-6);
        for (const auto& p : genOf(g2, rowId)->parts) if (p.role == PartRole::Countertop) CHECK_NEAR(p.z0, 862, 1e-6);
        CHECK_NEAR(q.assembly(hood)->placement.z, 1500 + 720 - 360, 1e-6);
        CHECK(!runChecks(q, g2).hasErrors());
    }
    // модули длиннее места у стены — ошибка
    {
        Project q = prj;
        q.assembly(rowId)->row.length = 3000;
        auto g2 = regenerateAll(q);
        CHECK(genOf(g2, rowId)->diag.hasCode("kitchen.length"));
    }
    // угловой ряд: на стене 1 (2600) угловая тумба 1000 с глухой частью у угла, отступ под соседний ряд
    {
        Project q = prj;
        Assembly r2 = makeKitchenRow(q, "Кухня, угол");
        double l2 = 0;
        CHECK(kitchenRowAtWall(q.rooms[0], 3, q.kitchenStandards[0], r2.placement, l2));
        r2.row.length = l2;
        q.assemblies.push_back(r2);
        Assembly c1 = makeKitchenModule(q, KitchenModule::Corner, 1000);
        addToRow(q.assemblies.back(), c1);
        q.assemblies.push_back(c1);
        auto g2 = regenerateAll(q);
        for (const auto& g : g2) dumpErr(g.diag);
        for (const auto& g : g2) CHECK(!g.diag.hasErrors());
    }
    // сохранение: ряд, модули и стандарты
    {
        QTemporaryDir dir;
        const QString fn = dir.filePath("k.f3d");
        CHECK(saveProject(prj, fn));
        Project back;
        Diagnostics dd;
        CHECK(loadProject(fn, back, dd));
        dumpErr(dd);
        const Assembly* r = back.assembly(rowId);
        CHECK(r && r->type == AssemblyType::KitchenRow && r->row.base.size() == 7 && r->row.wall.size() == 5);
        CHECK(back.assembly(sink) && back.assembly(sink)->module == KitchenModule::Sink && back.assembly(sink)->kitchenRow == rowId);
        CHECK(back.kitchenStandards.size() == 1);
        auto g2 = regenerateAll(back);
        size_t n1 = 0, n2 = 0;
        for (const auto& g : gen) n1 += g.parts.size();
        for (const auto& g : g2) n2 += g.parts.size();
        CHECK(n1 == n2);
    }
    return testResult("test_kitchen");
}
