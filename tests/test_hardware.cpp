// Каталог фурнитуры и крепежа (этап 3.1)
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QTemporaryDir>

#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "furniture/Hardware.h"
#include "io/ProjectFile.h"

#include <set>

using namespace f3d;

int main() {
    const auto lib = defaultHardwareCatalog();
    CHECK(lib.size() >= 20);
    std::set<Id> ids;
    std::set<std::string> brands;
    for (const auto& h : lib) { ids.insert(h.id); brands.insert(h.brand); }
    CHECK(ids.size() == lib.size());  // ID уникальны и стабильны
    CHECK(brands.count("Типовая") && brands.count("Blum") && brands.count("Hettich") && brands.count("Boyard"));
    CHECK(defaultHardwareCatalog()[3].id == lib[3].id);
    for (const auto& h : lib) {
        CHECK(!h.verified);                        // стартовые размеры — типовые, не «сверенные»
        if (h.brand != "Типовая") CHECK(h.article.empty());  // артикулы не выдумываются
    }
    // слоты по умолчанию ссылаются на позиции каталога нужной категории
    for (const auto& [slot, id] : defaultHardwareSlots()) {
        const HardwareDef* d = nullptr;
        for (const auto& h : lib) if (h.id == id) d = &h;
        CHECK(d && d->category == hwSlotCategory(slot));
    }
    // параметры: значение позиции или по умолчанию из схемы
    for (const auto& h : lib)
        if (h.name.find("Sensys") != std::string::npos) { CHECK_NEAR(h.p("cupDepth"), 13.5, 1e-9); CHECK_NEAR(h.p("cupDiameter"), 35, 1e-9); }
    // длины направляющих
    for (const auto& h : lib)
        if (h.category == HwCategory::Runner) { auto L = h.lengthList(); CHECK(!L.empty() && std::is_sorted(L.begin(), L.end())); }

    // CSV: экспорт → импорт в пустой каталог даёт то же самое
    {
        const std::string csv = hardwareCatalogCsv(lib);
        std::vector<HardwareDef> back;
        const auto r = importHardwareCsv(csv, back);
        CHECK(r.added == int(lib.size()) && r.errors.empty());
        for (size_t i = 0; i < lib.size(); ++i) {
            CHECK(back[i].name == lib[i].name && back[i].category == lib[i].category && back[i].brand == lib[i].brand);
            CHECK(back[i].params == lib[i].params);
            CHECK(back[i].lengthList() == lib[i].lengthList());
        }
        // повторный импорт — обновление, а не дубли
        const auto r2 = importHardwareCsv(csv, back);
        CHECK(r2.updated == int(lib.size()) && r2.added == 0 && back.size() == lib.size());
    }
    // CSV из Excel: свой заголовок, десятичная запятая, неизвестный параметр, строка без названия
    {
        std::vector<HardwareDef> l2;
        const std::string csv =
            "\xEF\xBB\xBF" "Категория;Бренд;Серия;Артикул;Название;Цена;Ед.;Длины;Параметры;Примечание\n"
            "Петли;Blum;CLIP top;71B3550;Петля Blum 110°;245,50;шт;;cupDepth=13, cupOffset=21,5, foo=1;из каталога 2026\n"
            "Направляющие;Blum;TANDEM;550H5000B;Tandem 500;1200;пара;500;type=1, sideGap=5;\n"
            "Ручки;;;;;10;шт;;;\n";
        const auto r = importHardwareCsv(csv, l2);
        CHECK(r.added == 2 && r.skipped == 1);
        CHECK(r.errors.size() == 2);  // foo и строка без названия
        CHECK(l2[0].category == HwCategory::Hinge && l2[0].article == "71B3550");
        CHECK_NEAR(l2[0].price, 245.5, 1e-9);
        CHECK_NEAR(l2[0].p("cupOffset"), 21.5, 1e-9);
        CHECK(l2[0].verified);
        CHECK(l2[1].lengthList().size() == 1 && l2[1].unit == "пара");
    }
    // проект: каталог и слоты сохраняются; правка позиции меняет присадку
    {
        Project prj = makeDefaultProject();
        prj.assemblies.push_back(makeDefaultCabinet(prj));
        HardwareDef mine;
        mine.id = newId();
        mine.category = HwCategory::Hinge;
        mine.brand = "Свой";
        mine.name = "Петля цеха";
        mine.params = {{"cupDepth", 11}, {"cupOffset", 23}};
        mine.verified = true;
        prj.hardware.push_back(mine);
        prj.assemblies[0].hardwareSlots["hinge"] = mine.id;
        auto g = regenerateAll(prj);
        bool cup11 = false;
        for (const auto& p : g[0].parts) for (const auto& o : p.ops) if (o.purpose == "чашка петли") cup11 = std::fabs(o.depth - 11) < 1e-9;
        CHECK(cup11);
        bool named = false;
        for (const auto& h : g[0].hardware) named |= h.name == "Петля цеха" && h.defId == mine.id;
        CHECK(named);
        QTemporaryDir tmp;
        const QString fn = tmp.path() + "/h.furni3d";
        CHECK(saveProject(prj, fn));
        Project back;
        Diagnostics d;
        CHECK(loadProject(fn, back, d));
        CHECK(back.hardware.size() == prj.hardware.size());
        CHECK(back.hardwareDef(mine.id) && back.hardwareDef(mine.id)->p("cupDepth") == 11);
        CHECK(back.assemblies[0].hardwareSlots.at("hinge") == mine.id);
        // старый проект без каталога: добавляется стартовый, слоты — типовые
        QJsonObject root = projectToJson(prj);
        root.remove("hardware");
        QJsonArray as = root["assemblies"].toArray();
        QJsonObject a0 = as[0].toObject();
        a0.remove("hardwareSlots");
        as[0] = a0;
        root["assemblies"] = as;
        root.remove("integrity");
        Project old;
        Diagnostics d2;
        CHECK(projectFromJson(root, old, d2));
        CHECK(old.hardware.size() == defaultHardwareCatalog().size());
        CHECK(old.hardwareSlot(old.assemblies[0], "hinge") == defaultHardwareSlots().at("hinge"));
        CHECK(d2.hasCode("file.migrate"));
        // ссылка на удалённую позицию — предупреждение при открытии
        Project broken = prj;
        broken.hardware.erase(std::remove_if(broken.hardware.begin(), broken.hardware.end(), [&](const HardwareDef& h) { return h.id == mine.id; }),
                              broken.hardware.end());
        Diagnostics d3;
        validateProject(broken, d3);
        CHECK(d3.hasCode("file.ref") && !d3.hasErrors());
    }
    return testResult("test_hardware");
}
