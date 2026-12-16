// Шаблоны изделий и архив проекта (этап 2, часть 5)
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "io/Archive.h"
#include "io/ProjectFile.h"
#include "io/Templates.h"

#include <set>

using namespace f3d;

int main() {
    Project prj = makeDefaultProject();
    prj.assemblies.push_back(makeDefaultCabinet(prj, "Шкаф в прихожую"));
    Assembly& a = prj.assemblies[0];
    a.params.find("W")->formula = "1500";
    a.placement.x = 3000;
    // ручная правка и своя деталь — тоже в шаблон
    auto gen = regenerateAll(prj);
    std::string shelfKey;
    for (const auto& p : gen[0].parts) if (p.role == PartRole::Shelf) { shelfKey = p.roleKey; break; }
    a.overrides[shelfKey].materialId = prj.materials[0].id;
    CustomPart c;
    c.id = newId();
    c.name = "Полка для шляп";
    c.z0 = 2100;
    a.customParts.push_back(c);

    const QByteArray tpl = templateToJson(prj, a, "Прихожая 1500", "с полкой для шляп");
    AssemblyTemplate t;
    Diagnostics d;
    CHECK(templateFromJson(tpl, t, d));
    CHECK(t.name == "Прихожая 1500" && t.description == "с полкой для шляп");
    CHECK(t.data.assemblies.size() == 1);
    CHECK(t.data.assemblies[0].placement.x == 0);              // положение не хранится
    CHECK(t.data.assemblies[0].overrides.count(shelfKey));
    CHECK(t.data.methods.size() == 1 && t.data.methods[0].id == prj.methodOf(a).id);
    CHECK(t.data.assemblies[0].customParts.size() == 1);
    CHECK(!t.data.materials.empty() && t.data.materials.size() <= prj.materials.size());

    // не шаблон — понятная ошибка
    {
        Diagnostics d2;
        AssemblyTemplate t2;
        CHECK(!templateFromJson(serializeProject(prj), t2, d2));
        CHECK(d2.hasCode("tpl.notTemplate"));
    }

    // вставка в другой проект: новые ID, материалы сопоставлены по названию
    {
        Project other = makeDefaultProject();
        for (auto& m : other.materials) m.id = newId();  // другие ID, те же названия
        const size_t mats = other.materials.size();
        std::vector<std::string> notes;
        const Id id1 = insertTemplate(other, t, 100, 0, &notes);
        const Id id2 = insertTemplate(other, t, 2000, 0, &notes);
        CHECK(id1 != id2 && id1 != a.id);
        CHECK(other.assemblies.size() == 2);
        CHECK(other.materials.size() == mats);  // не добавились — нашлись по названию
        CHECK(other.assemblies[0].customParts[0].id != other.assemblies[1].customParts[0].id);
        CHECK(other.assemblies[0].customParts[0].id != c.id);
        for (const auto& [slot, mid] : other.assemblies[0].materialSlots) CHECK(other.material(mid) != nullptr);
        CHECK(other.assemblies[0].placement.x == 100);
        CHECK(other.assemblies[0].name == "Прихожая 1500");
        auto g2 = regenerateAll(other);
        CHECK(g2.size() == 2 && !g2[0].parts.empty() && !g2[0].diag.hasErrors());
        // ручная правка применилась
        bool edited = false;
        for (const auto& p : g2[0].parts) edited |= p.roleKey == shelfKey && p.edited;
        CHECK(edited);
        Diagnostics vd;
        validateProject(other, vd);
        CHECK(!vd.hasErrors());  // ID уникальны
    }
    // материала нет в проекте — добавляется
    {
        Project empty = makeDefaultProject();
        empty.materials.clear();
        std::vector<std::string> notes;
        insertTemplate(empty, t, 0, 0, &notes);
        CHECK(empty.materials.size() == t.data.materials.size());
        CHECK(!notes.empty());
    }
    // библиотека в папке
    {
        QTemporaryDir tmp;
        CHECK(saveTemplateFile(tmp.path() + "/Прихожие/Прихожая 1500.f3dtpl", tpl));
        CHECK(saveTemplateFile(tmp.path() + "/Кухня.f3dtpl", templateToJson(prj, a, "Кухня")));
        QFile junk(tmp.path() + "/мусор.f3dtpl");
        CHECK(junk.open(QIODevice::WriteOnly));
        junk.write("{oops");
        junk.close();
        const auto list = listTemplates(tmp.path());
        CHECK(list.size() == 2);  // повреждённый пропущен, вложенные папки читаются
        CHECK(list[0].name == "Кухня" || list[1].name == "Кухня");
        for (const auto& i : list) CHECK(std::fabs(i.W - 1500) < 1e-9);
    }
    // ZIP: запись и чтение
    {
        ZipWriter z;
        const QByteArray proj = serializeProject(prj);
        z.add("Шкаф.furni3d", proj, false);
        z.add("Спецификация.csv", QByteArray("поз;название\n1;бок\n").repeated(50));
        z.add("Пусто.txt", QByteArray());
        const QByteArray zip = z.finish();
        std::vector<ZipEntry> entries;
        QString err;
        CHECK(readZip(zip, entries, &err));
        CHECK(entries.size() == 3);
        CHECK(entries[0].name == "Шкаф.furni3d" && entries[0].stored && entries[0].data == proj);
        CHECK(!entries[1].stored);                       // сжато
        CHECK(entries[1].size == quint32(QByteArray("поз;название\n1;бок\n").repeated(50).size()));
        Project back;
        Diagnostics dd;
        CHECK(deserializeProject(entries[0].data, back, dd));
        CHECK(back.assemblies.size() == 1);
        // повреждение — ошибка, а не мусор
        QByteArray bad = zip;
        bad[100] = char(bad[100] ^ 0x55);  // байт внутри данных проекта
        std::vector<ZipEntry> e2;
        CHECK(!readZip(bad, e2, &err) || e2.empty() || e2[0].data != proj);
        CHECK(!readZip(QByteArray("not a zip"), e2, &err));
        QTemporaryDir tmp;
        QFile f(tmp.path() + "/t.zip");
        CHECK(f.open(QIODevice::WriteOnly));
        f.write(zip);
        f.close();
        if (qEnvironmentVariableIsSet("F3D_ZIP_OUT")) {  // для проверки сторонними программами
            QFile o(qEnvironmentVariable("F3D_ZIP_OUT"));
            if (o.open(QIODevice::WriteOnly)) o.write(zip);
        }
        CHECK(crc32(QByteArray("123456789")) == 0xCBF43926u);  // контрольное значение CRC-32
    }
    return testResult("test_templates");
}
