// Приёмка этапа 3 (ТЗ, разд. 16): контрольные проекты A (шкаф) и B (кухня) — сценарии из docs/acceptance/stage3.md.
// Каждый блок помечен номером тест-кейса TC-3.x.
#include <QTemporaryDir>

#include <algorithm>
#include <map>
#include <set>

#include "TestUtil.h"
#include "drawing/AssemblyDrawing.h"
#include "drawing/DrawingDoc.h"
#include "furniture/CabinetGenerator.h"
#include "furniture/Checks.h"
#include "furniture/Kitchen.h"
#include "furniture/Room.h"
#include "io/Examples.h"
#include "io/ProjectFile.h"
#include "io/Specification.h"

using namespace f3d;

static int countRole(const std::vector<GeneratedAssembly>& gen, PartRole r) {
    int n = 0;
    for (const auto& g : gen) for (const auto& p : g.parts) n += p.role == r;
    return n;
}
static int countKind(const std::vector<GeneratedAssembly>& gen, HardwareKind k) {
    int n = 0;
    for (const auto& g : gen) for (const auto& h : g.hardware) n += h.kind == k ? h.quantity : 0;
    return n;
}
static void dump(const Diagnostics& d) {
    for (const auto& x : d.items) std::printf("  [%d] %s: %s\n", int(x.severity), x.code.c_str(), x.message.c_str());
}
static bool clean(const Diagnostics& d) {
    for (const auto& x : d.items) if (x.severity != Severity::Info) { dump(d); return false; }
    return true;
}
// отпечаток проекта: размеры и материалы всех деталей + кромка + операции
static std::multiset<std::string> fingerprint(const std::vector<GeneratedAssembly>& gen) {
    std::multiset<std::string> s;
    for (const auto& g : gen)
        for (const auto& p : g.parts) {
            char b[160];
            std::snprintf(b, sizeof b, "%.2f|%.2f|%.2f|%.2f|%.2f|%.2f|%zu", p.length, p.width, p.thickness, p.x0, p.y0, p.z0, p.ops.size());
            s.insert(p.id + "|" + p.materialId + "|" + b + "|" + p.edges[0] + p.edges[1] + p.edges[2] + p.edges[3]);
        }
    return s;
}
static void roundTrip(const Project& prj, const char* tag) {
    QTemporaryDir dir;
    const QString path = dir.path() + "/" + tag + ".furni3d";
    CHECK(saveProject(prj, path));
    Project back;
    Diagnostics d;
    CHECK(loadProject(path, back, d));
    CHECK(!d.hasErrors());
    Project a = prj;
    auto g1 = regenerateAll(a);
    auto g2 = regenerateAll(back);
    CHECK(fingerprint(g1) == fingerprint(g2));
    CHECK(specificationCsv(a, g1) == specificationCsv(back, g2));
    CHECK(hardwareCsv(a, g1) == hardwareCsv(back, g2));
    CHECK(back.rooms.size() == prj.rooms.size());
    if (!back.rooms.empty()) CHECK(back.rooms[0].openings.size() == prj.rooms[0].openings.size());
}

int main() {
    // ================= Контрольный проект A — шкаф =================
    Project A = controlProjectA();
    auto gA = regenerateAll(A);
    CHECK(gA.size() == 1);
    Assembly& cab = A.assemblies[0];

    // TC-3.1 Шкаф по габаритам: корпус, полки, двери, ящики, фурнитура
    CHECK_NEAR(cab.params.get("W"), 1800, 1e-9);
    CHECK_NEAR(cab.params.get("H"), 2400, 1e-9);
    CHECK_NEAR(cab.params.get("D"), 600, 1e-9);
    CHECK(countRole(gA, PartRole::Side) == 2);
    CHECK(countRole(gA, PartRole::Shelf) >= 10);
    CHECK(countRole(gA, PartRole::Door) == 3);
    CHECK(countRole(gA, PartRole::DrawerFront) == 2);
    CHECK(countRole(gA, PartRole::Back) >= 1);
    CHECK(countKind(gA, HardwareKind::Hinge) >= 6);
    CHECK(countKind(gA, HardwareKind::Runner) == 2);

    // TC-3.2 Проверки: зазоры, столкновения, присадка, открывание, помещение — без ошибок и предупреждений
    CHECK(clean(runChecks(A, gA)));

    // TC-3.3 Изменение ширины 1800 → 2400: пересчёт по правилам
    {
        auto lenOf = [](const std::vector<GeneratedAssembly>& g, PartRole r) {
            double m = 0;
            for (const auto& p : g[0].parts) if (p.role == r) m = std::max(m, p.length);
            return m;
        };
        const double top0 = lenOf(gA, PartRole::Top), side0 = lenOf(gA, PartRole::Side);
        const size_t parts0 = gA[0].parts.size();
        cab.params.find("W")->formula = "2400";
        auto g2 = regenerateAll(A);
        CHECK_NEAR(lenOf(g2, PartRole::Top) - top0, 600, 1e-6);    // крыша длиннее на 600
        CHECK_NEAR(lenOf(g2, PartRole::Side), side0, 1e-6);        // бока не изменились
        // секции 800 мм > 600 — по правилу двери становятся парными; задняя стенка 2400 делится по листу
        CHECK(countRole(g2, PartRole::Door) == 6);
        CHECK(countRole(g2, PartRole::Back) == 2);
        CHECK(g2[0].parts.size() == parts0 + 4);
        CHECK(!g2[0].diag.hasErrors());
        // спецификация обновилась: площадь больше
        SpecTotals t1, t2;
        buildSpecification(A, g2, &t2);
        cab.params.find("W")->formula = "1800";
        gA = regenerateAll(A);
        buildSpecification(A, gA, &t1);
        CHECK(t2.area > t1.area + 1);
        // предельная ширина вне диапазона — понятное сообщение, геометрия не меняется молча
        cab.params.find("W")->formula = "5000";
        auto g3 = regenerateAll(A);
        CHECK(g3[0].diag.hasErrors() || g3[0].diag.hasCode("param.range"));
        cab.params.find("W")->formula = "1800";
        gA = regenerateAll(A);
    }

    // TC-3.4 Ошибки привязаны к объекту: второй шкаф поверх первого
    {
        Project q = A;
        Assembly b = makeDefaultCabinet(q, "Шкаф-дубль");
        b.placement = cab.placement;
        b.placement.x += 300;
        q.assemblies.push_back(b);
        auto gq = regenerateAll(q);
        const Diagnostics d = runChecks(q, gq);
        bool bound = false;
        for (const auto& x : d.items)
            if (x.code == "geom.asmOverlap") bound = !x.objectId.empty() && !x.otherId.empty() && !x.message.empty();
        CHECK(bound);
        // шкаф, загородивший дверь помещения
        Project r = A;
        r.assemblies[0].placement = {300, 0, 0, 0};
        auto gr = regenerateAll(r);
        CHECK(runChecks(r, gr).hasCode("room.doorBlocked"));
    }

    // TC-3.5 Документы: спецификация, расход кромки, комплектующие, чертёж
    {
        SpecTotals t;
        const auto rows = buildSpecification(A, gA, &t);
        CHECK(int(rows.size()) == t.parts);
        CHECK(t.parts > 30);
        for (const auto& r : rows) { CHECK(!r.material.empty()); CHECK(r.cutLength > 0 && r.cutWidth > 0); }
        CHECK(t.edgeLength > 10);
        CHECK(!edgeConsumption(A, gA).empty());
        int hw = 0;
        for (const auto& h : hardwareList(gA[0])) hw += h.qty;
        CHECK(hw > 20);
        CHECK(hardwareCsv(A, gA).contains("Петля"));
        CHECK(hardwareCsv(A, gA).contains("Направляющ"));
        // каждая позиция ведомости — отдельная строка: сумма количеств равна фурнитуре изделия
        {
            int src = 0, csv = 0;
            for (const auto& h : gA[0].hardware) src += h.quantity;
            for (const QString& line : hardwareCsv(A, gA).split('\n').mid(1)) {
                const QStringList c = line.split(';');
                if (c.size() >= 3 && c[1] != "Итого") csv += c[2].toInt();
            }
            CHECK(csv == src);
        }
        auto defs = makeAssemblySheets(cab.id, cab.name);
        CHECK(!defs.empty());
        SheetContext ctx{1, int(defs.size()), "16.12.2026"};
        for (const auto& def : defs) {
            BuiltSheet s = buildDrawingSheet(A, gA, def, ctx);
            CHECK(s.warnings.empty());
            CHECK(!s.sheet.lines.empty());
        }
    }

    // TC-3.6 Сохранение и открытие без потерь
    roundTrip(A, "A");

    // ================= Контрольный проект B — кухня =================
    Project B = controlProjectB();
    auto gB = regenerateAll(B);

    // TC-3.7 Помещение с углами, окном и дверью
    CHECK(B.rooms.size() == 1);
    CHECK(B.rooms[0].points.size() == 6);
    {
        int win = 0, door = 0;
        for (const auto& o : B.rooms[0].openings) { win += o.kind == OpeningKind::Window; door += o.kind == OpeningKind::Door; }
        CHECK(win == 1 && door == 1);
    }

    // TC-3.8 Нижние и верхние модули, фасады, столешница, техника
    {
        int rows = 0, base = 0, wall = 0, tall = 0;
        for (const auto& a : B.assemblies) {
            if (a.type == AssemblyType::KitchenRow) { ++rows; continue; }
            switch (kitchenLine(a.module)) {
                case KitchenLine::Base: ++base; break;
                case KitchenLine::Wall: ++wall; break;
                case KitchenLine::Tall: ++tall; break;
            }
        }
        CHECK(rows == 2);
        CHECK(base >= 8 && wall >= 7 && tall == 1);
        CHECK(countRole(gB, PartRole::Countertop) >= 2);
        CHECK(countRole(gB, PartRole::Plinth) >= 2);
        CHECK(countRole(gB, PartRole::Door) >= 12);
        CHECK(countRole(gB, PartRole::DrawerFront) >= 6);
        CHECK(countRole(gB, PartRole::Appliance) >= 6);   // мойка, варочная, духовка, вытяжка, ПММ, холодильник
        int cuts = 0;
        for (const auto& g : gB)
            for (const auto& p : g.parts)
                if (p.role == PartRole::Countertop)
                    for (const auto& o : p.ops) cuts += o.purpose == "вырез под мойку" || o.purpose == "вырез под варочную панель";
        CHECK(cuts == 2);
        // техника не в раскрое
        for (const auto& r : buildSpecification(B, gB)) CHECK(r.name.find("Холодильник") == std::string::npos);
    }

    // TC-3.9 Открывание фасадов и ящиков, пересечения, доступность — без замечаний
    CHECK(clean(runChecks(B, gB)));

    // TC-3.10 Негативные сценарии кухни дают понятные сообщения
    {
        // дверь навесного у пенала открывается в его сторону
        Project q = B;
        for (auto& a : q.assemblies)
            if (a.module == KitchenModule::Wall) {
                for (auto& f : a.fronts) f.hinge = HingeSide::Left;
                break;
            }
        auto gq = regenerateAll(q);
        CHECK(runChecks(q, gq).hasCode("open.hinge"));
        // пенал без зазора у стены — петли упираются в стену
        Project w = B;
        for (auto& a : w.assemblies)
            if (a.type == AssemblyType::KitchenRow && a.row.baseStart > 0 && a.row.baseStart < 200) { a.row.baseStart = 0; break; }
        for (auto& a : w.assemblies) if (a.module == KitchenModule::Base && a.params.get("W") < 350) a.params.find("W")->formula = "400";
        auto gw = regenerateAll(w);
        CHECK(runChecks(w, gw).hasCode("open.hinge"));
    }

    // TC-3.11 Ведомости кухни
    {
        SpecTotals t;
        const auto rows = buildSpecification(B, gB, &t);
        CHECK(t.parts > 100);
        CHECK(t.area > 10);
        CHECK(hardwareCsv(B, gB).contains("ойк"));   // мойка, посудомойка
        CHECK(edgeConsumptionCsv(B, gB).contains("Итого"));
    }

    // TC-3.12 Сохранение и открытие кухни без потерь (ряды, модули, стандарт, помещение)
    roundTrip(B, "B");
    {
        Project back;
        Diagnostics d;
        CHECK(deserializeProject(serializeProject(B), back, d));
        int linked = 0;
        for (const auto& a : back.assemblies) linked += !a.kitchenRow.empty();
        CHECK(linked == int(B.assemblies.size()) - 2);
    }
    return testResult("test_acceptance3");
}
