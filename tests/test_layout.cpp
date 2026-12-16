// Дерево ниш: генерация корпуса по методу, деление ниш, полки, ящики, фасады, размеры, сохранение
#include <QTemporaryDir>

#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "furniture/Layout.h"
#include "io/ProjectFile.h"

using namespace f3d;

static int countRole(const GeneratedAssembly& g, PartRole r) {
    int n = 0;
    for (const auto& p : g.parts) n += p.role == r;
    return n;
}
static const Part* byKey(const GeneratedAssembly& g, const std::string& k) {
    for (const auto& p : g.parts) if (p.roleKey == k) return &p;
    return nullptr;
}
static void dump(const GeneratedAssembly& g) {
    for (const auto& d : g.diag.items) std::printf("  diag %s: %s\n", d.code.c_str(), d.message.c_str());
}

int main() {
    Project prj = makeDefaultProject();
    prj.assemblies.push_back(makeDefaultCabinet(prj));
    Assembly& a = prj.assemblies[0];
    auto gen = regenerateAll(prj);
    GeneratedAssembly g = gen[0];
    dump(g);
    CHECK(!g.diag.hasErrors());
    CHECK(countRole(g, PartRole::Side) == 2);
    CHECK(countRole(g, PartRole::Partition) == 2);   // 3 секции
    CHECK(countRole(g, PartRole::Door) == 3);
    CHECK(countRole(g, PartRole::DrawerFront) == 2);
    CHECK(countRole(g, PartRole::Divider) == 1);     // жёсткая полка над ящиками
    CHECK(countRole(g, PartRole::Shelf) == 4 + 5 + 5);
    // секции равной ширины в свету: (1800 − 4·16)/3
    const double sw = (1800 - 4 * 16) / 3.0;
    int leafX = 0;
    for (const auto& z : g.zones)
        if (z.depth == 1) { CHECK_NEAR(z.x1 - z.x0, sw, 1e-6); ++leafX; }
    CHECK(leafX == 3);
    // дверь секции 3: накладная, правый край = W − зазор до края, петли справа (на правом боку)
    {
        const Part* d = nullptr;
        for (const auto& p : g.parts) if (p.role == PartRole::Door && (!d || p.x0 > d->x0)) d = &p;
        CHECK(d);
        CHECK_NEAR(d->x0 + d->length, 1800 - 1.5, 1e-6);
        CHECK_NEAR(d->y0, -19, 1e-6);
        int plates = 0;
        for (const auto& o : byKey(g, "side.R")->ops) plates += o.purpose == "планка петли";
        CHECK(plates >= 4);
    }
    // ящики: направляющие на левом боку и стойке 1
    {
        int rl = 0, rp = 0;
        for (const auto& o : byKey(g, "side.L")->ops) rl += o.purpose == "направляющая";
        for (const auto& p : g.parts)
            if (p.role == PartRole::Partition && p.x0 < 700)
                for (const auto& o : p.ops) rp += o.purpose == "направляющая";
        CHECK(rl == 4);
        CHECK(rp == 4);
    }
    CHECK(!g.diag.hasCode("joint.clash"));

    // ширина секции 1 = 500 мм в свету: остальные делят остаток
    CHECK(setZoneSize(a.root, a.root.kids[0].id, {ZoneSize::Kind::Mm, 500}));
    g = regenerateAll(prj)[0];
    dump(g);
    CHECK(!g.diag.hasErrors());
    for (const auto& z : g.zones)
        if (z.id == a.root.kids[0].id) CHECK_NEAR(z.x1 - z.x0, 500, 1e-6);
        else if (z.id == a.root.kids[1].id) CHECK_NEAR(z.x1 - z.x0, (1800 - 64 - 500) / 2.0, 1e-6);

    // габарит шире — ниши «остаток» растут, ящики и фасады пересчитаны
    a.params.find("W")->formula = "2100";
    g = regenerateAll(prj)[0];
    CHECK(!g.diag.hasErrors());
    for (const auto& z : g.zones)
        if (z.id == a.root.kids[2].id) CHECK_NEAR(z.x1 - z.x0, (2100 - 64 - 500) / 2.0, 1e-6);

    // секция 3: очистить, разделить стойкой пополам, в левой — 3 ящика, на правую — дверь
    const Id s3 = a.root.kids[2].id;
    CHECK(clearZone(a.root, s3));
    CHECK(frontOf(a, s3));   // дверь на нише остаётся: очищается только содержимое
    a.fronts.erase(std::remove_if(a.fronts.begin(), a.fronts.end(), [&](const Front& f) { return f.zones[0] == s3; }), a.fronts.end());
    CHECK(splitZone(a.root, s3, SplitAxis::X, 2));
    const Id l = a.root.find(s3)->kids[0].id, r = a.root.find(s3)->kids[1].id;
    CHECK(makeDrawers(a.root, l, 3));
    a.fronts.push_back({newId(), FrontKind::Door, HingeSide::Auto, {r}});
    g = regenerateAll(prj)[0];
    dump(g);
    CHECK(!g.diag.hasErrors());
    CHECK(countRole(g, PartRole::DrawerFront) == 5);
    CHECK(countRole(g, PartRole::Door) == 4);   // секция 2 шириной 768 мм > 650 — пара дверей
    // фасады ящиков в стопке: зазор между соседними = doorGap
    {
        std::vector<const Part*> fr;
        for (const auto& p : g.parts) if (p.role == PartRole::DrawerFront && p.x0 > 1000) fr.push_back(&p);
        CHECK(fr.size() == 3);
        std::sort(fr.begin(), fr.end(), [](const Part* x, const Part* y) { return x->z0 < y->z0; });
        CHECK_NEAR(fr[1]->z0 - (fr[0]->z0 + fr[0]->width), 3, 1e-6);
    }
    // одна дверь на две ниши (секции 1 и 2 сверху) — шире максимума → пара дверей
    {
        Front f{newId(), FrontKind::Door, HingeSide::Auto, {a.root.kids[1].id}};
        a.fronts.erase(std::remove_if(a.fronts.begin(), a.fronts.end(), [&](const Front& x) { return x.zones[0] == a.root.kids[1].id; }), a.fronts.end());
        a.fronts.push_back(f);
        a.params.find("W")->formula = "2400";
        g = regenerateAll(prj)[0];
        CHECK(!g.diag.hasErrors());
        int pairDoors = 0;
        for (const auto& p : g.parts) pairDoors += p.frontId == f.id;
        CHECK(pairDoors == 2);   // ниша шире 650 мм → две двери
    }
    // убрать стойку между пустой и заполненной нишей — сливаются
    {
        Zone z = a.root;
        std::string why;
        CHECK(!removeDivider(a.root, a.root.id, 0, &why));   // секции 1 и 2 заполнены
        CHECK(!why.empty());
    }
    // ниша меньше минимума — ошибка с понятным текстом
    {
        Project q = prj;
        setZoneSize(q.assemblies[0].root, q.assemblies[0].root.kids[0].id, {ZoneSize::Kind::Mm, 2500});
        auto g2 = regenerateAll(q)[0];
        CHECK(g2.diag.hasCode("zone.size"));
    }
    // метод: вкладные фасады, задняя стенка в паз, крыша на боковинах
    {
        Project q = prj;
        ConstructionMethod& m = q.methods[0];
        m.fronts = ConstructionMethod::Fronts::Inset;
        m.dividerSetback = 20;
        m.back = ConstructionMethod::Back::Groove;
        m.top = ConstructionMethod::Mount::Over;
        auto g2 = regenerateAll(q)[0];
        dump(g2);
        CHECK(!g2.diag.hasErrors());
        const Part* top = byKey(g2, "top");
        CHECK(top && std::fabs(top->length - 2400) < 1e-6);
        const Part* sl = byKey(g2, "side.L");
        CHECK(sl && std::fabs(sl->width - (2400 - 16)) < 1e-6);
        int grooves = 0;
        for (const auto& o : sl->ops) grooves += o.purpose == "паз под заднюю стенку";
        CHECK(grooves == 1);
        for (const auto& p : g2.parts)
            if (p.role == PartRole::Door) CHECK(p.y0 >= -1e-9);   // вкладная — в проёме
    }
    // сохранение и чтение
    {
        QTemporaryDir dir;
        const QString fn = dir.filePath("l.f3d");
        CHECK(saveProject(prj, fn));
        Project back;
        Diagnostics dg;
        CHECK(loadProject(fn, back, dg));
        CHECK(!dg.hasErrors());
        CHECK(zoneIds(back.assemblies[0].root) == zoneIds(prj.assemblies[0].root));
        CHECK(back.assemblies[0].fronts.size() == prj.assemblies[0].fronts.size());
        CHECK(back.methods.size() == 2);   // стандарт и «Кухня»
        auto g2 = regenerateAll(back)[0];
        CHECK(g2.parts.size() == g.parts.size());
    }
    return testResult("test_layout");
}
