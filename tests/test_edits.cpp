// Ручная правка деталей поверх правил (этап 2, часть 4)
#include <QTemporaryDir>

#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "furniture/Checks.h"
#include "io/ProjectFile.h"

#include <algorithm>

using namespace f3d;

static const Part* byKey(const GeneratedAssembly& g, const std::string& k) {
    for (const auto& p : g.parts) if (p.roleKey == k) return &p;
    return nullptr;
}

static PartEdit editFor(const Part& p) {
    PartEdit e;
    e.baseLength = p.ruleLength; e.baseWidth = p.ruleWidth;
    e.baseX = p.ruleX; e.baseY = p.ruleY; e.baseZ = p.ruleZ;
    return e;
}

int main() {
    Project prj = makeDefaultProject();
    prj.assemblies.push_back(makeDefaultCabinet(prj));
    auto gen = regenerateAll(prj);
    const size_t nParts = gen[0].parts.size();

    // полка: найдём первую
    std::string shelfKey;
    for (const auto& p : gen[0].parts) if (p.role == PartRole::Shelf) { shelfKey = p.roleKey; break; }
    CHECK(!shelfKey.empty());
    const Part shelf0 = *byKey(gen[0], shelfKey);
    CHECK(!shelf0.edited);
    CHECK(shelf0.ruleZ == shelf0.z0);

    // сдвиг и укорачивание
    {
        PartEdit e = editFor(shelf0);
        e.dz = 50;
        e.dLength = -20;
        prj.assemblies[0].partEdits[shelfKey] = e;
        gen = regenerateAll(prj);
        const Part* s = byKey(gen[0], shelfKey);
        CHECK(s && s->edited);
        CHECK_NEAR(s->z0, shelf0.z0 + 50, 1e-9);
        CHECK_NEAR(s->length, shelf0.length - 20, 1e-9);
        CHECK_NEAR(s->ruleZ, shelf0.z0, 1e-9);           // значение по правилу помнится
        CHECK(!gen[0].diag.hasCode("edit.conflict"));     // правило не менялось — конфликта нет
        CHECK(!gen[0].diag.hasCode("edit.moved"));        // полка: полкодержатели пересчитаны — предупреждать не о чем
        CHECK(s->id == shelf0.id);                        // ID детали тот же
    }
    // правило пересчитало деталь (шкаф шире) — правка сохранена поверх, предупреждение
    {
        prj.assemblies[0].params.find("W")->formula = "2100";
        gen = regenerateAll(prj);
        const Part* s = byKey(gen[0], shelfKey);
        CHECK(s);
        CHECK(gen[0].diag.hasCode("edit.conflict"));
        CHECK_NEAR(s->length, s->ruleLength - 20, 1e-9);  // −20 от нового размера по правилу
        // «Принять»: база = новое правило — предупреждение уходит
        PartEdit& e = prj.assemblies[0].partEdits[shelfKey];
        e.baseLength = s->ruleLength; e.baseWidth = s->ruleWidth; e.baseX = s->ruleX; e.baseY = s->ruleY; e.baseZ = s->ruleZ;
        gen = regenerateAll(prj);
        CHECK(!gen[0].diag.hasCode("edit.conflict"));
        prj.assemblies[0].params.find("W")->formula = "1800";
        gen = regenerateAll(prj);
    }
    // материал и кромка
    {
        const Material* other = nullptr;
        for (const auto& m : prj.materials) if (m.id != byKey(gen[0], shelfKey)->materialId && m.thickness != 16) { other = &m; break; }
        CHECK(other != nullptr);
        PartEdit& e = prj.assemblies[0].partEdits[shelfKey];
        e.materialId = other->id;
        e.edgesSet = true;
        e.edges = {Id{}, Id{}, Id{}, Id{}};
        gen = regenerateAll(prj);
        const Part* s = byKey(gen[0], shelfKey);
        CHECK(s->materialId == other->id);
        CHECK_NEAR(s->thickness, other->thickness, 1e-9);  // толщина — от материала
        CHECK(std::all_of(s->edges.begin(), s->edges.end(), [](const Id& x) { return x.empty(); }));
    }
    // удаление детали
    std::string doorKey;
    for (const auto& p : gen[0].parts) if (p.role == PartRole::Door) { doorKey = p.roleKey; break; }
    {
        PartEdit e;
        e.removed = true;
        prj.assemblies[0].partEdits[doorKey] = e;
        gen = regenerateAll(prj);
        CHECK(byKey(gen[0], doorKey) == nullptr);
        CHECK(gen[0].parts.size() == nParts - 1);
    }
    // своя деталь
    {
        CustomPart c;
        c.id = newId();
        c.name = "Полка под ТВ";
        c.orient = PanelOrient::Horizontal;
        c.x0 = 16; c.y0 = 0; c.z0 = 1000; c.length = 500; c.width = 400;
        prj.assemblies[0].customParts.push_back(c);
        gen = regenerateAll(prj);
        const Part* p = nullptr;
        for (const auto& x : gen[0].parts) if (x.id == c.id) p = &x;
        CHECK(p && p->custom && p->name == "Полка под ТВ");
        CHECK_NEAR(p->z0, 1000, 1e-9);
        CHECK(!p->materialId.empty());                  // материал корпуса по умолчанию
        CHECK(gen[0].parts.size() == nParts);           // −1 дверь +1 своя
    }
    // правка исчезнувшей детали — сообщение, не ошибка
    {
        PartEdit e;
        e.dz = 10;
        prj.assemblies[0].partEdits["shelf.s9.n9"] = e;
        gen = regenerateAll(prj);
        CHECK(gen[0].diag.hasCode("edit.orphan"));
        CHECK(!gen[0].diag.hasErrors());
        prj.assemblies[0].partEdits.erase("shelf.s9.n9");
    }
    // проверки видят ручные правки (своя деталь внутри боковины — пересечение)
    {
        prj.assemblies[0].customParts[0].x0 = 0;  // залезла в левую боковину
        gen = regenerateAll(prj);
        Diagnostics d = runChecks(prj, gen);
        CHECK(d.hasCode("geom.intersect") || d.hasCode("geom.overlap"));
        prj.assemblies[0].customParts[0].x0 = 16;
        gen = regenerateAll(prj);
    }
    // сохранение и открытие
    {
        QTemporaryDir tmp;
        const QString fn = tmp.path() + "/e.furni3d";
        CHECK(saveProject(prj, fn));
        Project back;
        Diagnostics dg;
        CHECK(loadProject(fn, back, dg));
        const Assembly& a = back.assemblies[0];
        CHECK(a.partEdits.count(shelfKey) && a.partEdits.at(shelfKey).dz == 50 && a.partEdits.at(shelfKey).dLength == -20);
        CHECK(a.partEdits.at(shelfKey).edgesSet && !a.partEdits.at(shelfKey).materialId.empty());
        CHECK(a.partEdits.count(doorKey) && a.partEdits.at(doorKey).removed);
        CHECK(a.customParts.size() == 1 && a.customParts[0].name == "Полка под ТВ" && a.customParts[0].z0 == 1000);
        auto g2 = regenerateAll(back);
        CHECK(g2[0].parts.size() == gen[0].parts.size());
        // сравнение версий видит ручные правки
        Project noEdits = back;
        noEdits.assemblies[0].partEdits.clear();
        noEdits.assemblies[0].customParts.clear();
        const auto changes = compareProjects(noEdits, back);
        bool seen = false;
        for (const auto& c : changes) seen |= c.find("ручных правок") != std::string::npos;
        CHECK(seen);
    }
    return testResult("test_edits");
}
