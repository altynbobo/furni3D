#include <tuple>
#include <algorithm>
#include <cstdio>
// Контрольный проект A (ТЗ, разд. 16) — логическая часть:
// шкаф 1800×2400×600, ЛДСП 16, ХДФ 3, МДФ 19, три двери; изменение габарита
// пересчитывает ниши, фасады и присадку; проверки; спецификация.
#include <map>

#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "furniture/Checks.h"
#include "furniture/Layout.h"
#include "io/Specification.h"

using namespace f3d;

static int countRole(const GeneratedAssembly& g, PartRole r) {
    return int(std::count_if(g.parts.begin(), g.parts.end(), [&](const Part& p) { return p.role == r; }));
}
static const Part* byKey(const GeneratedAssembly& g, const std::string& k) {
    for (const auto& p : g.parts) if (p.roleKey == k) return &p;
    return nullptr;
}
// n-я слева деталь роли (по X), n-й снизу ящичный фасад
static const Part* nth(const GeneratedAssembly& g, PartRole r, int n, bool byZ = false) {
    std::vector<const Part*> v;
    for (const auto& p : g.parts) if (p.role == r) v.push_back(&p);
    std::sort(v.begin(), v.end(), [&](const Part* x, const Part* y) { return byZ ? x->z0 < y->z0 : x->x0 < y->x0; });
    return n < int(v.size()) ? v[size_t(n)] : nullptr;
}
static void setFormula(Assembly& a, const char* n, const char* f) { a.params.find(n)->formula = f; }

// Раскладка: n секций, в секции ds (1…n, 0 — нет) снизу 2 ящика, над ними полки; дверь на каждую секцию без ящиков сверху
static void layout(const Project& prj, Assembly& a, int n, int ds) {
    a.root = Zone{};
    a.root.id = newId();
    a.fronts.clear();
    if (n > 1) splitZone(a.root, a.root.id, SplitAxis::X, n);
    for (int i = 0; i < n; ++i) {
        const Id s = n > 1 ? a.root.kids[size_t(i)].id : a.root.id;
        Id doorZone = s;
        if (i + 1 == ds) {
            splitZone(a.root, s, SplitAxis::Z, 2);
            Zone* z = a.root.find(s);
            z->sizes[0] = {ZoneSize::Kind::Mm, 2 * prj.methodOf(a).drawerHeight - 16};
            const Id dz = z->kids[0].id;
            doorZone = z->kids[1].id;
            makeDrawers(a.root, dz, 2);
        }
        makeShelves(a.root, doorZone, 4);
        a.fronts.push_back({newId(), FrontKind::Door, HingeSide::Auto, {doorZone}});
    }
}

int main() {
    Project prj = makeDefaultProject();
    prj.assemblies.push_back(makeDefaultCabinet(prj));
    Assembly& a = prj.assemblies[0];
    GeneratedAssembly g1 = generateCabinet(prj, a);
    CHECK(!g1.diag.hasErrors());
    CHECK(countRole(g1, PartRole::Side) == 2);
    CHECK(countRole(g1, PartRole::Door) == 3);
    CHECK(countRole(g1, PartRole::Partition) == 2);
    CHECK(countRole(g1, PartRole::Back) == 1);
    CHECK(countRole(g1, PartRole::Plinth) == 1);
    const Part* door2 = nth(g1, PartRole::Door, 1);
    CHECK(door2 && door2->thickness == 19);
    // зазоры фасадов: между дверями 3 мм, до краёв 1,5 мм
    {
        const Part* d0 = nth(g1, PartRole::Door, 0);
        const Part* d2 = nth(g1, PartRole::Door, 2);
        CHECK_NEAR(d0->x0, 1.5, 1e-9);
        CHECK_NEAR(door2->x0 - (d0->x0 + d0->length), 3, 1e-9);
        CHECK_NEAR(d2->x0 + d2->length, 1800 - 1.5, 1e-9);
        CHECK_NEAR(d0->z0 + d0->width, 2400 - 1.5, 1e-9);
    }
    // стабильные ID при пересчёте
    {
        const Id sideId = byKey(g1, "side.L")->id, doorId = door2->id;
        setFormula(a, "W", "2400");
        GeneratedAssembly g2 = generateCabinet(prj, a);
        CHECK(!g2.diag.hasErrors());
        CHECK(byKey(g2, "side.L")->id == sideId);
        CHECK(countRole(g2, PartRole::Partition) == 2);   // число секций — из дерева ниш, не из ширины
        // секция 2 шире 650 мм → пара дверей вместо одной; ID одиночной двери исчез
        CHECK(countRole(g2, PartRole::Door) == 6);
        bool same = false;
        for (const auto& p : g2.parts) same |= p.id == doorId;
        CHECK(!same);
        const auto d = diffGenerated(g1, g2);
        CHECK(!d.empty());
        setFormula(a, "W", "1800");
    }
    // слишком узко: ниши меньше минимума — понятная ошибка, детали не строятся дальше
    {
        setFormula(a, "W", "300");
        GeneratedAssembly g3 = generateCabinet(prj, a);
        CHECK(g3.diag.hasCode("zone.size"));
        setFormula(a, "W", "1800");
    }
    // шаблон: одна секция без ящиков — одна пара дверей
    {
        Project q = makeDefaultProject();
        q.assemblies.push_back(makeDefaultCabinet(q));
        layout(q, q.assemblies[0], 1, 0);
        q.assemblies[0].params.find("W")->formula = "900";
        auto g = regenerateAll(q)[0];
        CHECK(!g.diag.hasErrors());
        CHECK(countRole(g, PartRole::Door) == 2);
        CHECK(countRole(g, PartRole::Partition) == 0);
    }

    // --- правила редактируются: зазор дверей ---
    prj.methods[0].doorGap = 0.5;
    GeneratedAssembly g6 = generateCabinet(prj, a);
    CHECK(runChecks(prj, {g6}).hasCode("geom.facadeGap"));
    prj.methods[0].doorGap = 3;

    // --- проверка присадки: конфликт отверстий находится ---
    GeneratedAssembly g7 = generateCabinet(prj, a);
    {
        Part* d = nullptr;
        for (auto& p : g7.parts) if (p.role == PartRole::Door && (!d || p.x0 < d->x0)) d = &p;
        Operation bad = d->ops.front();  // вторая чашка поверх первой
        bad.id = "x";
        bad.p2 += 10;
        d->ops.push_back(bad);
        Operation deep;  // глухое отверстие почти насквозь
        deep.type = OpType::Hole; deep.face = PartFace::A; deep.p1 = 200; deep.p2 = 500; deep.diameter = 8; deep.depth = 18;
        deep.purpose = "тест";
        d->ops.push_back(deep);
        Operation edge;  // у самого края
        edge.type = OpType::Hole; edge.face = PartFace::A; edge.p1 = 2; edge.p2 = 700; edge.diameter = 5; edge.depth = 5;
        edge.purpose = "тест";
        d->ops.push_back(edge);
    }
    Diagnostics c7 = runChecks(prj, {g7});
    CHECK(c7.hasCode("ops.holeConflict"));
    CHECK(c7.hasCode("ops.depth"));
    CHECK(c7.hasCode("ops.edgeDistance"));

    // --- лист: деталь не помещается ---
    setFormula(a, "H", "2800");
    prj.methods[0].plinth = ConstructionMethod::Plinth::None;
    prj.materials[3].sheetLength = 2440;  // МДФ 19 — формат 2440×1220
    prj.materials[3].sheetWidth = 1220;
    GeneratedAssembly g8 = generateCabinet(prj, a);
    CHECK(runChecks(prj, {g8}).hasCode("machine.sheet"));
    prj.materials[3].sheetLength = 2800;
    prj.materials[3].sheetWidth = 2070;
    setFormula(a, "H", "2400");
    prj.methods[0].plinth = ConstructionMethod::Plinth::Panel;

    // --- второй шкаф перед первым: двери задевают при открывании ---
    prj.assemblies.push_back(makeDefaultCabinet(prj, "Тумба"));
    Assembly& b = prj.assemblies[1];
    b.params.find("W")->formula = "800";
    b.params.find("H")->formula = "800";
    b.params.find("D")->formula = "450";
    b.placement.y = -500;  // перед шкафом, с зазором 500 − 19 мм
    auto gen = regenerateAll(prj);
    Diagnostics c9 = runChecks(prj, gen);
    CHECK(c9.hasCode("open.collision"));
    CHECK(!c9.hasCode("geom.asmOverlap"));
    prj.assemblies[1].placement.y = -100;
    gen = regenerateAll(prj);
    CHECK(runChecks(prj, gen).hasCode("geom.asmOverlap"));
    prj.assemblies.pop_back();

    // --- спецификация: строка на каждую деталь, кромка уменьшает заготовку ---
    gen = regenerateAll(prj);
    SpecTotals tot;
    auto rows = buildSpecification(prj, gen, &tot);
    CHECK(rows.size() == gen[0].parts.size());
    CHECK(tot.parts == int(rows.size()));
    CHECK(tot.area > 5);
    for (const auto& r : rows)
        // лицевой торец — ПВХ 2 (предфрезеровка 0,5), задний скрытый — ПВХ 0,4: 597 − 1,5 − 0,4
        if (r.name == "Бок левый") CHECK_NEAR(r.cutLength, r.length - 1.5 - 0.4, 1e-9);
    std::printf("  деталей %d, площадь %.2f м², масса %.1f кг, кромка %.1f м, отверстий %d\n", tot.parts, tot.area, tot.mass,
                tot.edgeLength, tot.holes);

    // --- зеркальное исполнение: та же конструкция, отражённая по ширине ---
    {
        Project pm = makeDefaultProject();
        pm.assemblies.push_back(makeDefaultCabinet(pm));
        GeneratedAssembly n = generateCabinet(pm, pm.assemblies[0]);
        pm.assemblies[0].mirrored = true;
        GeneratedAssembly m = generateCabinet(pm, pm.assemblies[0]);
        CHECK(m.parts.size() == n.parts.size());
        CHECK(!runChecks(pm, {m}).hasErrors());
        // ящики были в левой секции — стали в правой; ID деталей те же
        const Part* dn = nth(n, PartRole::DrawerFront, 0, true);
        const Part* dm = byKey(m, dn->roleKey);
        CHECK(dn && dm && dn->id == dm->id);
        CHECK_NEAR(dm->x0, 1800 - (dn->x0 + dn->length), 1e-9);
        CHECK(dm->x0 > 900);
        CHECK(byKey(m, "side.L")->name == "Бок правый");
        // чашки петель левой двери оказались у правого края
        const Part* d1 = byKey(m, nth(n, PartRole::Door, 0)->roleKey);
        for (const auto& op : d1->ops) if (op.purpose == "чашка петли") CHECK(op.p1 > d1->length / 2);
        // дважды отразить — исходное
        mirrorGenerated(m, 1800);
        // детали те же; присадка — то же множество отверстий (крепёж ставится по геометрии, порядок может отличаться)
        CHECK(m.parts.size() == n.parts.size());
        for (size_t i = 0; i < n.parts.size(); ++i) {
            const Part& a = n.parts[i];
            const Part& b = m.parts[i];
            CHECK(a.id == b.id && std::fabs(a.x0 - b.x0) < 1e-6 && std::fabs(a.length - b.length) < 1e-6);
            auto key = [](const Operation& o) {
                return std::make_tuple(int(o.face), std::lround(o.p1 * 10), std::lround(o.p2 * 10), std::lround(o.diameter * 10),
                                       std::lround(o.depth * 10), o.purpose);
            };
            std::vector<decltype(key(a.ops[0]))> ka, kb;
            for (const auto& o : a.ops) ka.push_back(key(o));
            for (const auto& o : b.ops) kb.push_back(key(o));
            std::sort(ka.begin(), ka.end());
            std::sort(kb.begin(), kb.end());
            CHECK(ka == kb);
        }
    }

    // направление текстуры: бока и двери — по высоте, полки и ящичные фасады — по ширине
    {
        Project tp = makeDefaultProject();
        tp.assemblies.push_back(makeDefaultCabinet(tp));
        auto tg = regenerateAll(tp);
        for (const auto& p : tg[0].parts) {
            if (p.role == PartRole::Side || p.role == PartRole::Door) {
                CHECK(!p.grainAlongLength);
                CHECK(p.width > p.length);  // ширина детали — это её высота в шкафу
            }
            if (p.role == PartRole::Shelf || p.role == PartRole::DrawerFront) CHECK(p.grainAlongLength);
        }
    }
    // фурнитура из каталога: присадка без конфликтов при любой раскладке секций и ящиков
    {
        Project tp = makeDefaultProject();
        tp.assemblies.push_back(makeDefaultCabinet(tp));
        int combos = 0;
        for (int n = 2; n <= 5; ++n)
            for (int ds = 0; ds <= n; ++ds)
                for (bool mir : {false, true}) {
                    Assembly& a = tp.assemblies[0];
                    a.params.find("W")->formula = std::to_string(n * 550);
                    layout(tp, a, n, ds);
                    a.mirrored = mir;
                    auto g = regenerateAll(tp);
                    Diagnostics d = runChecks(tp, g);
                    bool bad = false;
                    for (const auto& x : d.items)
                        if (x.severity == Severity::Error) { bad = true; std::printf("  n=%d ящики=%d зерк=%d: %s\n", n, ds, int(mir), x.message.c_str()); }
                    CHECK(!bad);
                    ++combos;
                }
        CHECK(combos == 2 * (3 + 4 + 5 + 6));
        // каталог задаёт размеры: глубже чашка петли и другое межосевое ручки
        Project hp = makeDefaultProject();
        hp.assemblies.push_back(makeDefaultCabinet(hp));
        hp.assemblies[0].hardwareSlots["hinge"] = builtinHardwareId("hettich.hinge.sensys");
        hp.assemblies[0].hardwareSlots["handle"] = builtinHardwareId("generic.handle.256");
        hp.assemblies[0].hardwareSlots["runner"] = builtinHardwareId("blum.runner.tandem");
        auto g = regenerateAll(hp);
        bool cup = false, handle = false, plate = false;
        for (const auto& p : g[0].parts)
            for (const auto& o : p.ops) {
                if (o.purpose == "чашка петли") cup = std::fabs(o.depth - 13.5) < 1e-9;
                if (o.purpose == "ручка" && p.role == PartRole::Door) handle = true;
                if (o.purpose == "планка петли") plate = true;
            }
        CHECK(cup && handle && plate);
        // межосевое 256: два отверстия ручки на двери в 256 мм друг от друга
        for (const auto& p : g[0].parts)
            if (p.role == PartRole::Door) {
                std::vector<double> v;
                for (const auto& o : p.ops) if (o.purpose == "ручка") v.push_back(o.p2);
                CHECK(v.size() == 2 && std::fabs(std::fabs(v[1] - v[0]) - 256) < 1e-9);
                break;
            }
        bool runnerName = false;
        for (const auto& h : g[0].hardware) runnerName |= h.kind == HardwareKind::Runner && h.name.find("TANDEM") != std::string::npos && h.defId == builtinHardwareId("blum.runner.tandem");
        CHECK(runnerName);
        // позиции нет в каталоге — размеры из правил, без падения
        hp.assemblies[0].hardwareSlots["hinge"] = "нет-такой";
        g = regenerateAll(hp);
        CHECK(!g[0].parts.empty());
    }
    return testResult("test_cabinet");
}
