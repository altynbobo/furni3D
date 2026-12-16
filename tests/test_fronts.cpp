// Фасады (этап 3.3): наложение у каждого фасада, петли под наложение, ручки и открывание, вид фасада,
// стекло, подъёмники, внутренние ящики, проверка открывания у стены, сохранение.
#include <QTemporaryDir>

#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "furniture/Checks.h"
#include "furniture/Layout.h"
#include "io/ProjectFile.h"

using namespace f3d;

static std::vector<const Part*> parts(const GeneratedAssembly& g, PartRole r) {
    std::vector<const Part*> v;
    for (const auto& p : g.parts) if (p.role == r) v.push_back(&p);
    std::sort(v.begin(), v.end(), [](const Part* a, const Part* b) { return a->x0 != b->x0 ? a->x0 < b->x0 : a->z0 < b->z0; });
    return v;
}
static int ops(const Part& p, const char* purpose) {
    int n = 0;
    for (const auto& o : p.ops) n += o.purpose == purpose;
    return n;
}
static const HardwareItem* hw(const GeneratedAssembly& g, const Id& host, const char* namePart) {
    for (const auto& h : g.hardware)
        if (h.hostPartId == host && h.name.find(namePart) != std::string::npos) return &h;
    return nullptr;
}
static Front* frontFor(Assembly& a, const Id& zone) {
    for (auto& f : a.fronts)
        if (std::find(f.zones.begin(), f.zones.end(), zone) != f.zones.end()) return &f;
    return nullptr;
}
static void dump(const GeneratedAssembly& g) {
    for (const auto& d : g.diag.items) if (d.severity == Severity::Error) std::printf("  diag %s: %s\n", d.code.c_str(), d.message.c_str());
}

int main() {
    Project prj = makeDefaultProject();
    prj.assemblies.push_back(makeDefaultCabinet(prj));
    Assembly& a = prj.assemblies[0];
    const double t = 16;
    const Id s2 = a.root.kids[1].id, s3 = a.root.kids[2].id;

    // по умолчанию (метод «накладные»): у бока — накладной до края, у стойки — полунакладной (зазор 3 по оси стойки)
    auto g = regenerateAll(prj)[0];
    CHECK(!g.diag.hasErrors());
    {
        auto d = parts(g, PartRole::Door);
        CHECK(d.size() == 3);
        const auto& sx = g.zones[2];   // ниша 2: x0 = 16 + w + 16
        (void)sx;
        // дверь секции 2: обе стороны — стойки, края на осях стоек ± 1,5
        double c1 = 0, c2 = 0;
        for (const auto& p : parts(g, PartRole::Partition)) (c1 == 0 ? c1 : c2) = p->x0 + t / 2;
        CHECK_NEAR(d[1]->x0, c1 + 1.5, 1e-6);
        CHECK_NEAR(d[1]->x0 + d[1]->length, c2 - 1.5, 1e-6);
        // петли полунакладные: в слоте накладная — подобрана полунакладная из каталога
        CHECK(hw(g, d[1]->id, "полунакладная"));
        CHECK(hw(g, d[0]->id, "накладная") && !hw(g, d[0]->id, "полунакладная"));
    }
    // фасад секции 2 — накладной на стойки целиком, секции 3 — вкладной
    {
        Front* f2 = frontFor(a, s2);
        Front* f3 = frontFor(a, s3);
        CHECK(f2 && f3);
        f2->look.overlay = FrontLook::Overlay::Full;
        f3->look.overlay = FrontLook::Overlay::Inset;
        // чтобы накладной не наехал на соседний, сосед слева — вкладной тоже
        frontFor(a, a.root.kids[0].kids[1].id)->look.overlay = FrontLook::Overlay::Inset;
        g = regenerateAll(prj)[0];
        dump(g);
        CHECK(!g.diag.hasErrors());
        auto d = parts(g, PartRole::Door);
        auto pt = parts(g, PartRole::Partition);
        CHECK_NEAR(d[1]->x0, pt[0]->x0 + 1.5, 1e-6);                 // до дальней грани стойки 1
        CHECK_NEAR(d[1]->x0 + d[1]->length, pt[1]->x0 + t - 1.5, 1e-6);
        CHECK_NEAR(d[2]->y0, 0, 1e-9);                                 // вкладной — в проёме
        CHECK_NEAR(d[2]->x0, pt[1]->x0 + t + 2, 1e-6);                 // зазор вкладного 2 мм
        CHECK(hw(g, d[2]->id, "вкладная"));
        // планка вкладной петли глубже на толщину фасада
        double plate = 0;
        for (const auto& o : parts(g, PartRole::Side)[1]->ops) if (o.purpose == "планка петли") { plate = o.p1; break; }
        CHECK_NEAR(plate, 37 + 19, 1e-6);
        for (auto& f : a.fronts) f.look.overlay = FrontLook::Overlay::Method;
    }
    // ручки: горизонтальная на двери, своя высота; push-to-open — без отверстий; Gola — профиль по ширине
    {
        Front* f2 = frontFor(a, s2);
        f2->look.orient = FrontLook::Orient::Horizontal;
        f2->look.handleHeight = 900;
        Front* f3 = frontFor(a, s3);
        f3->look.opening = FrontLook::Opening::PushToOpen;
        g = regenerateAll(prj)[0];
        auto d = parts(g, PartRole::Door);
        std::vector<Operation> h;
        for (const auto& o : d[1]->ops) if (o.purpose == "ручка") h.push_back(o);
        CHECK(h.size() == 2 && std::fabs(h[0].p2 - 900) < 1e-9 && std::fabs(h[1].p2 - 900) < 1e-9 && std::fabs(h[1].p1 - h[0].p1 - 128) < 1e-9);
        CHECK(ops(*d[2], "ручка") == 0);
        CHECK(hw(g, d[2]->id, "push-to-open"));
        f3->look.opening = FrontLook::Opening::Gola;
        g = regenerateAll(prj)[0];
        d = parts(g, PartRole::Door);
        const HardwareItem* gola = hw(g, d[2]->id, "Gola");
        CHECK(gola && std::fabs(gola->length - d[2]->length) < 1e-9);
        // ручка не помещается — предупреждение, отверстий нет
        f2->look.handleHeight = 5;
        g = regenerateAll(prj)[0];
        CHECK(g.diag.hasCode("front.handle"));
        f2->look = FrontLook{};
        f3->look = FrontLook{};
    }
    // вид: фрезерованный — 4 паза на лицевой; рамка со стеклом — окно, четверть и стекло без пересечений
    {
        frontFor(a, s2)->look.style = FrontLook::Style::Milled;
        frontFor(a, s3)->look.style = FrontLook::Style::FrameGlass;
        g = regenerateAll(prj)[0];
        dump(g);
        auto d = parts(g, PartRole::Door);
        CHECK(ops(*d[1], "фрезеровка") == 4);
        CHECK(ops(*d[2], "окно под стекло") == 1 && ops(*d[2], "четверть под стекло") == 1);
        auto gl = parts(g, PartRole::Glass);
        CHECK(gl.size() == 1 && gl[0]->frontId == d[2]->frontId);
        CHECK_NEAR(gl[0]->length, d[2]->length - 2 * 70 + 16 - 2, 1e-6);
        const auto dg = runChecks(prj, regenerateAll(prj));
        for (const auto& x : dg.items) if (x.severity == Severity::Error) std::printf("  check %s: %s\n", x.code.c_str(), x.message.c_str());
        CHECK(!dg.hasErrors());
        // стеклянная дверь: материал стекло, чашек нет, петли для стекла
        frontFor(a, s3)->look.style = FrontLook::Style::Glass;
        g = regenerateAll(prj)[0];
        d = parts(g, PartRole::Door);
        const Material* m = prj.material(d[2]->materialId);
        CHECK(m && m->kind == MaterialKind::Glass);
        CHECK(ops(*d[2], "чашка петли") == 0);
        CHECK(hw(g, d[2]->id, "стеклянной"));
        CHECK(ops(*d[2], "ручка (сверлит стекольщик)") == 2);
        for (auto& f : a.fronts) f.look = FrontLook{};
    }
    // откидной фасад: подъёмник по массе (МДФ 19, 578×372 ≈ 3,1 кг → газлифт 50 Н достаточно), лёгкий — минимальный
    {
        Zone saved = a.root;
        auto fr = a.fronts;
        Zone* z3 = a.root.find(s3);
        const Id top = z3->kids.back().id;   // верхняя ниша над последней полкой
        a.fronts.push_back({newId(), FrontKind::Flap, HingeSide::Top, {top}, {}});
        // снять дверь секции 3, чтобы откидной не пересекался с ней
        a.fronts.erase(std::remove_if(a.fronts.begin(), a.fronts.end(), [&](const Front& f) { return !f.zones.empty() && f.zones[0] == s3; }), a.fronts.end());
        g = regenerateAll(prj)[0];
        dump(g);
        const Part* flap = nullptr;
        for (const auto& p : g.parts) if (p.name == "Откидной фасад") flap = &p;
        CHECK(flap);
        const HardwareItem* lift = hw(g, flap->id, "Газлифт");
        CHECK(lift && lift->quantity == 1);
        CHECK(lift && lift->name.find("50") != std::string::npos);
        // слишком высокий для газлифтов (> 600) — предупреждение
        a.fronts.back().zones = {s3};
        clearZone(a.root, s3);
        g = regenerateAll(prj)[0];
        CHECK(g.diag.hasCode("lift.none"));
        a.root = saved;
        a.fronts = fr;
    }
    // внутренние ящики: дверь на всю секцию 1 — ящики внутри, фасады в проёме, без пересечений и без ручки
    {
        auto fr = a.fronts;
        const Id s1 = a.root.kids[0].id;
        a.fronts.erase(std::remove_if(a.fronts.begin(), a.fronts.end(), [&](const Front& f) {
                           return f.kind != FrontKind::Drawer && !f.zones.empty() && a.root.find(s1)->find(f.zones[0]);
                       }), a.fronts.end());
        a.fronts.push_back({newId(), FrontKind::Door, HingeSide::Left, {s1}, {}});
        g = regenerateAll(prj)[0];
        dump(g);
        CHECK(!g.diag.hasErrors());
        auto df = parts(g, PartRole::DrawerFront);
        CHECK(df.size() == 2);
        for (const auto* p : df) {
            CHECK(p->y0 > 0);
            CHECK(ops(*p, "ручка") == 0);
            CHECK(p->name.find("Внутренний") == 0);
        }
        CHECK(g.diag.hasCode("drawer.inner"));
        CHECK(!runChecks(prj, regenerateAll(prj)).hasCode("geom.overlap"));
        // push-to-open у внутреннего ящика — фурнитура есть
        Front df0{newId(), FrontKind::Drawer, HingeSide::Auto, {df[0]->zoneId}, {}};
        df0.look.opening = FrontLook::Opening::PushToOpen;
        a.fronts.push_back(df0);
        g = regenerateAll(prj)[0];
        CHECK(hw(g, parts(g, PartRole::DrawerFront)[0]->id, "Push-to-open"));
        a.fronts = fr;
    }
    // дверь у соседнего шкафа со стороны петель — откроется меньше 90°
    {
        Project q = prj;
        Assembly b = makeDefaultCabinet(q);
        b.placement.x = -620;   // слева, щель 20 мм, выступает вперёд на 150 мм (как стена или глубокий шкаф)
        b.placement.y = -150;
        b.params.find("W")->formula = "600";
        clearZone(b.root, b.root.id);
        b.fronts.clear();
        q.assemblies.push_back(b);
        const auto d = runChecks(q, regenerateAll(q));
        CHECK(d.hasCode("open.hinge"));
        q.assemblies.back().placement.x = -700;   // 100 мм — хватает
        CHECK(!runChecks(q, regenerateAll(q)).hasCode("open.hinge"));
    }
    // сохранение: свойства фасада переживают файл
    {
        Front* f2 = frontFor(a, s2);
        f2->look.overlay = FrontLook::Overlay::Half;
        f2->look.opening = FrontLook::Opening::PushToOpen;
        f2->look.style = FrontLook::Style::Milled;
        f2->look.frame = 55;
        f2->look.handleHeight = 800;
        QTemporaryDir dir;
        const QString fn = dir.filePath("f.f3d");
        CHECK(saveProject(prj, fn));
        Project back;
        Diagnostics dd;
        CHECK(loadProject(fn, back, dd));
        Front* b2 = frontFor(back.assemblies[0], s2);
        CHECK(b2 && b2->look.overlay == FrontLook::Overlay::Half && b2->look.opening == FrontLook::Opening::PushToOpen &&
              b2->look.style == FrontLook::Style::Milled && std::fabs(b2->look.frame - 55) < 1e-9 && std::fabs(b2->look.handleHeight - 800) < 1e-9);
    }
    return testResult("test_fronts");
}
