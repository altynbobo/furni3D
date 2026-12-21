// Связанные копии изделий из библиотеки (перетаскивание с Shift): правка одной — во всех, своё у копии — своё
#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "io/ModuleLibrary.h"
#include "io/ProjectFile.h"

using namespace f3d;

static Assembly* find(Project& p, const Id& id) { return p.assembly(id); }

int main() {
    Project prj = makeDefaultProject();
    AssemblyTemplate t;
    t.name = "Тумба";
    t.data = makeDefaultProject();
    t.data.assemblies.push_back(makeDefaultCabinet(t.data));
    t.data.assemblies[0].name = "Тумба";
    const std::string file = "/lib/Изделия/Тумба.f3dm";

    const Id a1 = insertModule(prj, t, 0, {}, {}, 0, 0);
    const Id d1 = linkAssembly(prj, a1, file);
    const Id a2 = insertModule(prj, t, 0, {}, {}, 2000, 0);
    const Id d2 = linkAssembly(prj, a2, file);
    CHECK(!d1.empty() && d1 == d2);                         // одно определение на файл
    CHECK(linkedCount(prj, d1) == 2);
    const ComponentDef* def = prj.component(d1);
    CHECK(def && def->linked && !def->body.freeform);       // корпус остаётся корпусом
    CHECK(syncLinked(prj) == 0);                            // сразу после вставки всё совпадает
    CHECK(find(prj, a2)->placement.x == 2000);

    // правка первой копии: своя деталь → появляется во второй и в определении
    {
        CustomPart c;
        c.id = newId(); c.name = "Перекладина"; c.orient = PanelOrient::Horizontal;
        c.x0 = 100; c.y0 = 0; c.z0 = 900; c.length = 300; c.width = 100;
        c.materialId = prj.materials[0].id;
        find(prj, a1)->customParts.push_back(c);
    }
    std::vector<std::string> notes;
    CHECK(syncLinked(prj, &notes) >= 1);
    CHECK(!notes.empty());
    CHECK(find(prj, a2)->customParts.size() == 1 && find(prj, a2)->customParts[0].name == "Перекладина");
    CHECK(prj.component(d1)->body.customParts.size() == 1);
    CHECK(find(prj, a2)->placement.x == 2000);              // место второй не тронуто
    CHECK(syncLinked(prj) == 0);                            // устоялось
    CHECK(find(prj, a2)->customParts[0].id != find(prj, a1)->customParts[0].id);   // у каждой копии свои ID деталей

    // своё у копии: ширина, имя, зеркальность — не расходятся
    find(prj, a2)->params.find("W")->formula = "1200";
    find(prj, a2)->name = "Тумба большая";
    find(prj, a2)->mirrored = true;
    CHECK(syncLinked(prj) == 0);
    CHECK(find(prj, a1)->params.find("W")->formula != "1200");
    CHECK(find(prj, a1)->name == "Тумба" && !find(prj, a1)->mirrored);

    // правка второй копии (материал корпуса) — уходит в первую; ширина второй остаётся своей
    const Id other = prj.materials.size() > 1 ? prj.materials[1].id : prj.materials[0].id;
    find(prj, a2)->materialSlots["body"] = other;
    syncLinked(prj);
    CHECK(find(prj, a1)->materialSlots["body"] == other);
    CHECK(find(prj, a2)->params.find("W")->formula == "1200");

    // в файле и обратно: ссылки и определение сохраняются, после загрузки — без расхождений
    {
        Project back;
        Diagnostics d;
        CHECK(deserializeProject(serializeProject(prj), back, d));
        CHECK(back.assembly(a1) && back.assembly(a1)->linkDef == d1);
        const ComponentDef* bd = back.component(d1);
        CHECK(bd && bd->linked && !bd->body.freeform);
        CHECK(syncLinked(back) == 0);
        auto gen = regenerateAll(back);
        CHECK(gen.size() == 2 && !gen[0].diag.hasErrors() && !gen[1].diag.hasErrors());
    }

    // отвязать: дальнейшие правки первой вторую не трогают
    unlinkAssembly(prj, a2);
    find(prj, a1)->customParts.clear();
    syncLinked(prj);
    CHECK(find(prj, a2)->customParts.size() == 1);
    CHECK(linkedCount(prj, d1) == 1);

    // правка определения (как из редактора компонента) — в копию
    prj.component(d1)->body.materialSlots["body"] = prj.materials[0].id;
    syncLinked(prj);
    CHECK(find(prj, a1)->materialSlots["body"] == prj.materials[0].id);

    // определение удалено — копия становится самостоятельной, без ошибок
    prj.components.clear();
    notes.clear();
    syncLinked(prj, &notes);
    CHECK(find(prj, a1)->linkDef.empty() && !notes.empty());
    return testResult("test_linked");
}
