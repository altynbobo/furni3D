// Правки в единой модели: свойства деталей (материал, кромка), удаление по месту в модели (разделитель — слияние ниш,
// ящик — пустая ниша), свободные детали, проверки и сохранение.
#include <QTemporaryDir>

#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "furniture/Checks.h"
#include "furniture/Layout.h"
#include "io/ProjectFile.h"

using namespace f3d;

static const Part* byKey(const GeneratedAssembly& g, const std::string& k) {
    for (const auto& p : g.parts) if (p.roleKey == k) return &p;
    return nullptr;
}
static int countRole(const GeneratedAssembly& g, PartRole r) {
    int n = 0;
    for (const auto& p : g.parts) n += p.role == r;
    return n;
}

int main() {
    Project prj = makeDefaultProject();
    prj.assemblies.push_back(makeDefaultCabinet(prj));
    Assembly& a = prj.assemblies[0];
    auto g = regenerateAll(prj)[0];
    CHECK(!g.diag.hasErrors());

    // полка знает своё место в дереве ниш
    const Part* shelf = nullptr;
    for (const auto& p : g.parts) if (p.role == PartRole::Shelf) { shelf = &p; break; }
    CHECK(shelf && shelf->divider >= 0 && a.root.find(shelf->zoneId));
    const std::string shelfKey = shelf->roleKey;

    // материал и кромка — свойства поверх метода; геометрия не меняется
    {
        Id mdf;
        for (const auto& m : prj.materials) if (m.thickness == 19) mdf = m.id;
        PartOverride& e = a.overrides[shelfKey];
        e.materialId = mdf;
        e.edgesSet = true;
        e.edges = {Id{}, Id{}, Id{}, Id{}};
        auto g2 = regenerateAll(prj)[0];
        const Part* s2 = byKey(g2, shelfKey);
        CHECK(s2 && s2->materialId == mdf && s2->thickness == 19 && s2->edited);
        CHECK(s2->edges[2].empty());
        CHECK_NEAR(s2->length, shelf->length, 1e-9);
        a.overrides.erase(shelfKey);
    }
    // свойства у детали, которой больше нет, — сообщение, а не ошибка
    {
        a.overrides["shelf.nope"].materialId = prj.materials[0].id;
        auto g2 = regenerateAll(prj)[0];
        CHECK(g2.diag.hasCode("edit.orphan") && !g2.diag.hasErrors());
        a.overrides.erase("shelf.nope");
    }
    // удалить полку = убрать разделитель: соседние пустые ниши сливаются, полок на одну меньше
    {
        const Zone saved = a.root;
        const int before = countRole(g, PartRole::Shelf);
        CHECK(removeDivider(a.root, shelf->zoneId, shelf->divider));
        auto g2 = regenerateAll(prj)[0];
        CHECK(countRole(g2, PartRole::Shelf) == before - 1);
        CHECK(!g2.diag.hasErrors());
        a.root = saved;
    }
    // удалить последнюю полку в нише — ниша снова лист
    {
        Zone z;
        z.id = newId();
        CHECK(makeShelves(z, z.id, 1));
        CHECK(!z.leaf());
        CHECK(removeDivider(z, z.id, 0));
        CHECK(z.leaf() && z.kids.empty());
    }
    // ящик убрать — ниша пустая, деталей ящика нет, присадки направляющих нет
    {
        const Zone saved = a.root;
        std::vector<Id> drawers;
        for (const auto& p : g.parts) if (p.role == PartRole::DrawerFront) drawers.push_back(p.zoneId);
        CHECK(drawers.size() == 2);
        for (const auto& z : drawers) CHECK(setFill(a.root, z, ZoneFill::Empty));
        auto g2 = regenerateAll(prj)[0];
        CHECK(countRole(g2, PartRole::DrawerFront) == 0 && countRole(g2, PartRole::DrawerSide) == 0);
        int runners = 0;
        for (const auto& p : g2.parts) for (const auto& o : p.ops) runners += o.purpose == "направляющая";
        CHECK(runners == 0);
        a.root = saved;
    }
    // штанга в нише — позиция фурнитуры
    {
        const Zone saved = a.root;
        const Id s2 = a.root.kids[1].id;
        CHECK(clearZone(a.root, s2));
        CHECK(setFill(a.root, s2, ZoneFill::Rod));
        auto g2 = regenerateAll(prj)[0];
        bool rod = false;
        for (const auto& h : g2.hardware) rod |= h.name.find("Штанга") != std::string::npos;
        CHECK(rod);
        a.root = saved;
    }
    // свободная деталь: строится как есть, видна проверкам (внутри боковины — пересечение)
    {
        CustomPart c;
        c.id = newId();
        c.name = "Планка";
        c.orient = PanelOrient::Vertical;
        c.x0 = 0; c.y0 = 100; c.z0 = 500;
        c.length = 300; c.width = 300;
        a.customParts.push_back(c);
        auto gen = regenerateAll(prj);
        const Part* cp = nullptr;
        for (const auto& p : gen[0].parts) if (p.id == c.id) cp = &p;
        CHECK(cp && cp->custom);
        CHECK(runChecks(prj, gen).hasCode("geom.overlap"));
        a.customParts.clear();
    }
    // сохранение: свойства и ниши переживают файл
    {
        a.overrides[shelfKey].materialId = prj.materials[0].id;
        QTemporaryDir dir;
        const QString fn = dir.filePath("e.f3d");
        CHECK(saveProject(prj, fn));
        Project back;
        Diagnostics d;
        CHECK(loadProject(fn, back, d));
        CHECK(back.assemblies[0].overrides.count(shelfKey));
        CHECK(zoneIds(back.assemblies[0].root) == zoneIds(a.root));
    }
    return testResult("test_edits");
}
