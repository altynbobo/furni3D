#include <tuple>
#include <algorithm>
#include <cstdio>
// Контрольный проект A (ТЗ, разд. 16) — логическая часть:
// шкаф 1800×2400×600, ЛДСП 16, ХДФ 3, МДФ 19, три двери; изменение ширины
// пересчитывает конструкцию по правилам; проверки; спецификация.
#include <algorithm>
#include <map>

#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "furniture/Checks.h"
#include "io/Specification.h"

using namespace f3d;

static int countRole(const GeneratedAssembly& g, PartRole r) {
    return int(std::count_if(g.parts.begin(), g.parts.end(), [&](const Part& p) { return p.role == r; }));
}
static const Part* byKey(const GeneratedAssembly& g, const std::string& k) {
    for (const auto& p : g.parts) if (p.roleKey == k) return &p;
    return nullptr;
}
static void setFormula(Assembly& a, const char* n, const char* f) { a.params.find(n)->formula = f; }

int main() {
    Project prj = makeDefaultProject();
    prj.assemblies.push_back(makeDefaultCabinet(prj));
    Assembly& a = prj.assemblies[0];

    // --- исходное изделие ---
    GeneratedAssembly g1 = generateCabinet(prj, a);
    for (const auto& d : g1.diag.items) std::printf("  [%s] %s\n", severityName(d.severity), d.message.c_str());
    CHECK(!g1.diag.hasErrors());
    CHECK_NEAR(a.params.get("sections"), 3, 0);
    CHECK(countRole(g1, PartRole::Door) == 3);                 // три двери
    CHECK(countRole(g1, PartRole::Side) == 2);
    CHECK(countRole(g1, PartRole::Partition) == 2);
    CHECK(countRole(g1, PartRole::DrawerFront) == 2);          // ящики в секции 1
    CHECK(countRole(g1, PartRole::Shelf) > 0);
    const Part* side = byKey(g1, "side.L");
    CHECK(side && side->thickness == 16);
    CHECK(side && side->width == 2400);
    const Part* back = byKey(g1, "back");
    CHECK(back && back->thickness == 3);
    const Part* door2 = byKey(g1, "door.s2");
    CHECK(door2 && door2->thickness == 19);
    // габарит изделия: 1800 × 600 (корпус + задняя стенка) × 2400
    {
        double xmax = 0, ymax = 0, zmax = 0;
        for (const auto& p : g1.parts) {
            Box3 b = partBox(p);
            xmax = std::max(xmax, b.hi[0]); ymax = std::max(ymax, b.hi[1]); zmax = std::max(zmax, b.hi[2]);
        }
        CHECK_NEAR(xmax, 1800, 1e-9);
        CHECK_NEAR(ymax, 600, 1e-9);
        CHECK_NEAR(zmax, 2400, 1e-9);
    }
    // петли по высоте двери: 2400 − 80 − 3 = 2317 мм → 5 петель
    {
        int cups = 0;
        for (const auto& op : door2->ops) cups += op.purpose == "чашка петли";
        CHECK(cups == 5);
    }

    // --- проверки: корректное изделие проходит без ошибок ---
    Diagnostics chk = runChecks(prj, {g1});
    for (const auto& d : chk.items)
        if (d.severity == Severity::Error) std::printf("  ОШИБКА: %s\n", d.message.c_str());
    CHECK(!chk.hasErrors());

    // --- меняем ширину: 1800 → 2400 ---
    const double doorW1 = door2->length;
    const Id sideId = side->id, door1Id = byKey(g1, "door.s1")->id;
    setFormula(a, "W", "2400");
    GeneratedAssembly g2 = generateCabinet(prj, a);
    CHECK(!g2.diag.hasErrors());
    CHECK_NEAR(a.params.get("sections"), 4, 0);               // секции пересчитаны по правилу
    CHECK(countRole(g2, PartRole::Door) == 4);
    CHECK(byKey(g2, "side.L")->id == sideId);                  // ID стабильны
    CHECK(byKey(g2, "door.s1")->id == door1Id);
    CHECK(byKey(g2, "side.L")->thickness == 16);               // толщины не растягиваются
    CHECK(byKey(g2, "door.s2")->thickness == 19);
    CHECK(byKey(g2, "back.1") && byKey(g2, "back.1")->thickness == 3);  // стенка разделена по правилу back.split
    CHECK(byKey(g2, "back.2") && !byKey(g2, "back"));
    // ширина двери не растянута пропорционально (×1,333), а пересчитана по секциям
    const double doorW2 = byKey(g2, "door.s2")->length;
    CHECK(std::fabs(doorW2 - doorW1 * 2400.0 / 1800.0) > 50);
    CHECK(doorW2 < 650);
    ModelDiff diff = diffGenerated(g1, g2);
    CHECK(!diff.added.empty());
    CHECK(diff.removed.size() == 1 && diff.removed[0] == byKey(g1, "back")->id);  // целая стенка заменена частями
    std::printf("  изменение ширины: %s\n", diff.summary().c_str());
    {
        Diagnostics c2 = runChecks(prj, {g2});
        for (const auto& d : c2.items) if (d.severity == Severity::Error) std::printf("  ОШИБКА (W=2400): %s\n", d.message.c_str());
        CHECK(!c2.hasErrors());
    }

    // --- узкий шкаф: две двери в одной секции ---
    setFormula(a, "W", "1400");
    setFormula(a, "sections", "1");
    setFormula(a, "drawerSection", "0");
    GeneratedAssembly g3 = generateCabinet(prj, a);
    CHECK(countRole(g3, PartRole::Door) == 2);
    CHECK(byKey(g3, "door.s1.L") && byKey(g3, "door.s1.R"));
    CHECK(!runChecks(prj, {g3}).hasErrors());

    // --- система не исправляет молча: невозможная конструкция даёт ошибку ---
    setFormula(a, "W", "1800");
    setFormula(a, "sections", "10");
    GeneratedAssembly g4 = generateCabinet(prj, a);
    CHECK(g4.diag.hasCode("rule.sectionWidth"));
    CHECK(g4.parts.empty());
    setFormula(a, "sections", "3");
    setFormula(a, "drawerSection", "5");
    GeneratedAssembly g5 = generateCabinet(prj, a);
    CHECK(g5.diag.hasCode("rule.drawerSection"));
    CHECK(countRole(g5, PartRole::DrawerFront) == 0);
    setFormula(a, "W", "50000");
    CHECK(generateCabinet(prj, a).diag.hasCode("param.range"));
    setFormula(a, "W", "1800");
    setFormula(a, "drawerSection", "1");

    // --- правила редактируются: зазор дверей ---
    prj.rules["door.gap"].value = 0.5;
    GeneratedAssembly g6 = generateCabinet(prj, a);
    CHECK(runChecks(prj, {g6}).hasCode("geom.facadeGap"));
    prj.rules["door.gap"].value = 3;

    // --- проверка присадки: конфликт отверстий находится ---
    GeneratedAssembly g7 = generateCabinet(prj, a);
    {
        Part* d = nullptr;
        for (auto& p : g7.parts) if (p.roleKey == "door.s2") d = &p;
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
    setFormula(a, "plinth", "0");
    prj.materials[3].sheetLength = 2440;  // МДФ 19 — формат 2440×1220
    prj.materials[3].sheetWidth = 1220;
    GeneratedAssembly g8 = generateCabinet(prj, a);
    CHECK(runChecks(prj, {g8}).hasCode("machine.sheet"));
    prj.materials[3].sheetLength = 2800;
    prj.materials[3].sheetWidth = 2070;
    setFormula(a, "H", "2400");
    setFormula(a, "plinth", "rule.plinth.height");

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
        if (r.name == "Бок левый") CHECK_NEAR(r.cutLength, r.length - 2.0, 1e-9);  // кромка 2 мм по переднему торцу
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
        const Part* dn = byKey(n, "dfront.s1.d1");
        const Part* dm = byKey(m, "dfront.s1.d1");
        CHECK(dn && dm && dn->id == dm->id);
        CHECK_NEAR(dm->x0, 1800 - (dn->x0 + dn->length), 1e-9);
        CHECK(dm->x0 > 900);
        CHECK(byKey(m, "side.L")->name == "Бок правый");
        // чашки петель левой двери оказались у правого края
        const Part* d1 = byKey(m, "door.s1");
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
                    a.params.find("sections")->formula = std::to_string(n);
                    a.params.find("drawerSection")->formula = std::to_string(ds);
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
