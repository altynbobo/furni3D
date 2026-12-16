// Ящики (этап 3.4): тип короба по направляющим (шариковые, скрытого монтажа, металлобокс), длина, высота,
// нагрузка, присадка под направляющие, проверки и сохранение.
#include <QTemporaryDir>

#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "furniture/Checks.h"
#include "furniture/Layout.h"
#include "io/ProjectFile.h"

using namespace f3d;

static const Part* byPrefix(const GeneratedAssembly& g, const std::string& pre, const Id& zone) {
    for (const auto& p : g.parts) if (p.roleKey == pre + zone) return &p;
    return nullptr;
}
static const HardwareItem* hwHost(const GeneratedAssembly& g, const char* namePart) {
    for (const auto& h : g.hardware) if (h.name.find(namePart) != std::string::npos) return &h;
    return nullptr;
}
static void dumpErr(const Diagnostics& d) {
    for (const auto& x : d.items) if (x.severity == Severity::Error) std::printf("  %s: %s\n", x.code.c_str(), x.message.c_str());
}

int main() {
    Project prj = makeDefaultProject();
    prj.assemblies.push_back(makeDefaultCabinet(prj));
    Assembly& a = prj.assemblies[0];
    // нижняя ниша секции 1 — два ящика; берём нижний
    std::vector<Id> dz;
    {
        auto g = regenerateAll(prj)[0];
        for (const auto& p : g.parts) if (p.role == PartRole::DrawerFront) dz.push_back(p.zoneId);
        std::sort(dz.begin(), dz.end(), [&](const Id& x, const Id& y) {
            double zx = 0, zy = 0;
            for (const auto& z : g.zones) { if (z.id == x) zx = z.z0; if (z.id == y) zy = z.z0; }
            return zx < zy;
        });
    }
    CHECK(dz.size() == 2);
    const Id z0 = dz[0];
    auto spec = [&](std::function<void(DrawerSpec&)> fn) {
        auto it = std::find_if(a.fronts.begin(), a.fronts.end(), [&](const Front& f) { return f.kind == FrontKind::Drawer && f.zones[0] == z0; });
        if (it == a.fronts.end()) {
            a.fronts.push_back({newId(), FrontKind::Drawer, HingeSide::Auto, {z0}, {}, {}});
            it = a.fronts.end() - 1;
        }
        fn(it->drawer);
    };
    auto innerW = [&](const GeneratedAssembly& g) {
        for (const auto& z : g.zones) if (z.id == z0) return z.x1 - z.x0;
        return 0.0;
    };

    // шариковые (по умолчанию): короб ЛДСП, дно в паз 10 мм, зазор 13 на сторону, отверстия по середине короба
    auto g = regenerateAll(prj)[0];
    CHECK(!g.diag.hasErrors());
    {
        const Part* s = byPrefix(g, "dside.L.", z0);
        CHECK(s);
        const double w = innerW(g);
        CHECK_NEAR(byPrefix(g, "dside.R.", z0)->x0 + 16 - s->x0, w - 26, 1e-6);
        CHECK(byPrefix(g, "dfrontin.", z0) && byPrefix(g, "dbottom.", z0)->materialId == a.materialSlots["drawerBottom"]);
        int holes = 0;
        for (const auto& o : g.parts[0].ops)
            if (o.purpose == "направляющая" && std::fabs(o.p2 + g.parts[0].z0 - (s->z0 + s->width / 2)) < 1e-6) ++holes;
        CHECK(holes == 2);
    }
    // скрытого монтажа: зазор 5, дно поднято на 13, крючки в задней стенке, замки, отверстия на 9 мм от низа короба
    spec([](DrawerSpec& d) { d.runnerId = builtinHardwareId("generic.runner.hidden"); });
    g = regenerateAll(prj)[0];
    CHECK(!g.diag.hasErrors());
    {
        const Part* s = byPrefix(g, "dside.L.", z0);
        CHECK_NEAR(byPrefix(g, "dside.R.", z0)->x0 + 16 - s->x0, innerW(g) - 10, 1e-6);
        double gOff = 0;
        for (const auto& o : s->ops) if (o.purpose == "паз под дно") gOff = o.offset;
        CHECK_NEAR(gOff, 13 + 2, 1e-6);
        int hooks = 0;
        for (const auto& o : byPrefix(g, "dback.", z0)->ops) hooks += o.purpose == "крючок направляющей";
        CHECK(hooks == 2);
        CHECK(hwHost(g, "Замки"));
        bool at9 = false;
        for (const auto& o : g.parts[0].ops) if (o.purpose == "направляющая") at9 |= std::fabs(o.p2 + g.parts[0].z0 - (s->z0 + 9)) < 1e-6;
        CHECK(at9);
        CHECK(!runChecks(prj, regenerateAll(prj)).hasErrors());
    }
    // металлобокс H86: боковин из плиты нет, дно и задняя стенка по вычетам, комплект в фурнитуре
    spec([](DrawerSpec& d) { d.runnerId = builtinHardwareId("generic.runner.metabox.86"); });
    g = regenerateAll(prj)[0];
    dumpErr(g.diag);
    CHECK(!g.diag.hasErrors());
    {
        CHECK(!byPrefix(g, "dside.L.", z0) && !byPrefix(g, "dfrontin.", z0));
        const Part* bt = byPrefix(g, "dbottom.", z0);
        const Part* bk = byPrefix(g, "dback.", z0);
        CHECK(bt && bk);
        CHECK_NEAR(bt->length, innerW(g) - 75, 1e-6);
        const HardwareItem* kit = hwHost(g, "Метабокс H86");
        CHECK(kit && std::fabs(bt->width - (kit->length - 24)) < 1e-6);
        CHECK_NEAR(bk->length, innerW(g) - 87, 1e-6);
        CHECK_NEAR(bk->width, 68, 1e-6);
        CHECK(bt->materialId == a.materialSlots["drawerBox"]);
        const auto d = runChecks(prj, regenerateAll(prj));
        dumpErr(d);
        CHECK(!d.hasErrors());
    }
    // металлобокс H186 в нише ~150 мм — не помещается
    spec([](DrawerSpec& d) { d.runnerId = builtinHardwareId("generic.runner.metabox.186"); });
    g = regenerateAll(prj)[0];
    CHECK(g.diag.hasCode("drawer.height"));
    // длина: 450 — как задано; 460 — ближайшая из ряда 450 (сообщение); 700 — не помещается
    spec([](DrawerSpec& d) { d = DrawerSpec{}; d.length = 450; });
    g = regenerateAll(prj)[0];
    CHECK(!g.diag.hasErrors() && std::fabs(byPrefix(g, "dside.L.", z0)->length - 450) < 1e-6);
    spec([](DrawerSpec& d) { d.length = 460; });
    g = regenerateAll(prj)[0];
    CHECK(g.diag.hasCode("drawer.length") && std::fabs(byPrefix(g, "dside.L.", z0)->length - 450) < 1e-6);
    spec([](DrawerSpec& d) { d.length = 650; });
    g = regenerateAll(prj)[0];
    CHECK(g.diag.hasCode("drawer.depth"));
    // нагрузка больше допустимой — предупреждение; высота короба задана
    spec([](DrawerSpec& d) { d = DrawerSpec{}; d.load = 45; d.boxHeight = 100; });
    g = regenerateAll(prj)[0];
    CHECK(g.diag.hasCode("drawer.load") && !g.diag.hasErrors());
    CHECK_NEAR(byPrefix(g, "dside.L.", z0)->width, 100, 1e-6);
    // перебор: все направляющие каталога на обоих ящиках — без ошибок проверок (кроме высоких металлобоксов)
    for (const auto& h : prj.hardware) {
        if (h.category != HwCategory::Runner || h.p("sideHeight") > 120) continue;
        for (auto& f : a.fronts) if (f.kind == FrontKind::Drawer) f.drawer = DrawerSpec{};
        spec([&](DrawerSpec& d) { d.runnerId = h.id; });
        const auto gen = regenerateAll(prj);
        const auto d = runChecks(prj, gen);
        if (gen[0].diag.hasErrors() || d.hasErrors()) { std::printf("  runner %s:\n", h.id.c_str()); dumpErr(gen[0].diag); dumpErr(d); }
        CHECK(!gen[0].diag.hasErrors() && !d.hasErrors());
    }
    // сохранение
    {
        spec([](DrawerSpec& d) { d.runnerId = builtinHardwareId("generic.runner.hidden"); d.length = 400; d.boxHeight = 90; d.load = 20; });
        QTemporaryDir dir;
        const QString fn = dir.filePath("d.f3d");
        CHECK(saveProject(prj, fn));
        Project back;
        Diagnostics dd;
        CHECK(loadProject(fn, back, dd));
        const Front* f = drawerFrontOf(back.assemblies[0], z0);
        CHECK(f && f->drawer.runnerId == builtinHardwareId("generic.runner.hidden") && std::fabs(f->drawer.length - 400) < 1e-9 &&
              std::fabs(f->drawer.boxHeight - 90) < 1e-9 && std::fabs(f->drawer.load - 20) < 1e-9);
    }
    return testResult("test_drawers");
}
