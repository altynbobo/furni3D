// Формат проекта (ТЗ, разд. 13; приёмка: сохранение/открытие без потери связей)
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>

#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "io/ProjectFile.h"

using namespace f3d;

int main() {
    Project prj = makeDefaultProject();
    prj.info.name = "Тест «кавычки»; точка с запятой";
    prj.assemblies.push_back(makeDefaultCabinet(prj));
    prj.assemblies[0].params.find("W")->formula = "2000 + 0,5";
    prj.assemblies[0].placement = {100, 200, 0, 90};
    prj.assemblies[0].mirrored = true;
    prj.rules["door.gap"].value = 2.5;
    prj.cameras.push_back({"Общий вид", {3000, -3000, 2000}, {900, 300, 1200}, {0, 0, 1}, 40, true});
    prj.guides.push_back({newId(), GuidePlane::XZ, 1200, 0, 0, 0, 0, 1});
    auto g0 = regenerateAll(prj);

    QTemporaryDir tmp;
    const QString path = tmp.filePath("проект.furni3d");
    QString err;
    CHECK(saveProject(prj, path, &err));

    Project loaded;
    Diagnostics d;
    CHECK(loadProject(path, loaded, d, &err));
    for (const auto& x : d.items) std::printf("  %s\n", x.message.c_str());
    CHECK(d.items.empty());
    CHECK(loaded.info.name == prj.info.name);
    CHECK(loaded.assemblies.size() == 1);
    CHECK(loaded.assemblies[0].id == prj.assemblies[0].id);
    CHECK(loaded.assemblies[0].params.find("W")->formula == "2000 + 0,5");
    CHECK_NEAR(loaded.assemblies[0].placement.rotZ, 90, 0);
    CHECK(loaded.assemblies[0].mirrored);
    CHECK_NEAR(loaded.rules["door.gap"].value, 2.5, 0);
    CHECK(loaded.cameras.size() == 1 && loaded.cameras[0].name == "Общий вид");
    CHECK(loaded.guides.size() == 1 && loaded.guides[0].plane == GuidePlane::XZ && loaded.guides[0].px == 1200 &&
          loaded.guides[0].dz == 1);
    CHECK(loaded.materials.size() == prj.materials.size());
    // пересчёт после открытия даёт те же детали с теми же ID
    auto g1 = regenerateAll(loaded);
    CHECK(g1[0].parts.size() == g0[0].parts.size());
    CHECK(diffGenerated(g0[0], g1[0]).empty());

    // повреждение: правка вне программы → предупреждение о контрольной сумме
    {
        QFile f(path);
        f.open(QIODevice::ReadOnly);
        QByteArray data = f.readAll();
        f.close();
        data.replace("\"2000 + 0,5\"", "\"2100\"");
        Project p2;
        Diagnostics d2;
        CHECK(deserializeProject(data, p2, d2));
        CHECK(d2.hasCode("file.checksum"));
        Diagnostics d3;
        CHECK(!deserializeProject("{ не json", p2, d3));
        CHECK(d3.hasCode("file.json"));
    }
    // ссылка на отсутствующий материал → ошибка целостности
    {
        Project p3 = prj;
        p3.assemblies[0].materialSlots["body"] = newId();
        Diagnostics d4;
        validateProject(p3, d4);
        CHECK(d4.hasCode("file.ref"));
        p3 = prj;
        p3.materials[1].id = p3.materials[0].id;
        Diagnostics d5;
        validateProject(p3, d5);
        CHECK(d5.hasCode("file.dupId"));
    }
    // миграция со схемы 0
    {
        QJsonObject v0 = projectToJson(prj);
        v0.remove("integrity");
        v0.remove("schemaVersion");
        QJsonArray asms = v0["assemblies"].toArray();
        QJsonObject a = asms[0].toObject();
        a["params"] = QJsonObject{{"W", 1500}, {"H", 2000}, {"D", 550}, {"plinth", "rule.plinth.height"},
                                  {"sections", "2"}, {"shelfPitch", 400}, {"drawerSection", 0}, {"drawerCount", 0}};
        asms[0] = a;
        v0["assemblies"] = asms;
        QJsonObject rules;
        rules["door.gap"] = 4.0;
        v0["rules"] = rules;
        Project p4;
        Diagnostics d6;
        CHECK(projectFromJson(v0, p4, d6));
        CHECK(d6.hasCode("file.migrated"));
        CHECK(p4.assemblies[0].params.find("W")->formula == "1500");
        CHECK_NEAR(p4.rules["door.gap"].value, 4, 0);
        CHECK(p4.rules.count("hinge.cupDiameter") == 1);  // недостающие правила взяты по умолчанию
        auto g = regenerateAll(p4);
        CHECK(!g[0].diag.hasErrors());
        CHECK_NEAR(p4.assemblies[0].params.get("sections"), 2, 0);
    }
    // файл новее программы — отказ с понятным сообщением
    {
        QJsonObject v9 = projectToJson(prj);
        v9["schemaVersion"] = 99;
        Project p5;
        Diagnostics d7;
        CHECK(!projectFromJson(v9, p5, d7));
        CHECK(d7.hasCode("file.newer"));
    }
    // история: отмена/повтор и сравнение версий
    {
        Project p = prj;
        History h;
        h.reset(p);
        CHECK(!h.canUndo());
        p.assemblies[0].params.find("W")->formula = "2400";
        h.commit(p, "Ширина 2400");
        p.rules["door.gap"].value = 4;
        h.commit(p, "Зазор 4");
        CHECK(h.isModified());
        CHECK(h.undoLabel() == "Зазор 4");
        Project before = p;
        CHECK(h.undo(p));
        CHECK_NEAR(p.rules["door.gap"].value, 2.5, 0);
        CHECK(h.undo(p));
        CHECK(p.assemblies[0].params.find("W")->formula == "2000 + 0,5");
        CHECK(!h.canUndo());
        CHECK(h.redo(p));
        CHECK(p.assemblies[0].params.find("W")->formula == "2400");
        auto changes = compareProjects(p, before);
        CHECK(changes.size() == 1);
        for (const auto& c : changes) std::printf("  изменение: %s\n", c.c_str());
        h.markSaved();
        CHECK(!h.isModified());
    }
    return testResult("test_projectfile");
}
