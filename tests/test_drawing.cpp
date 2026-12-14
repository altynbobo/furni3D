// Чертёж детали: виды, отверстия, таблица, штамп, DXF
#include "TestUtil.h"
#include "drawing/AssemblyDrawing.h"
#include "drawing/PartDrawing.h"
#include "io/ProjectFile.h"

#include <QTemporaryDir>
#include <set>
#include "furniture/CabinetGenerator.h"

#include <algorithm>
#include <string>

using namespace f3d;

static size_t count(const std::string& s, const std::string& what) {
    size_t n = 0;
    for (size_t p = s.find(what); p != std::string::npos; p = s.find(what, p + 1)) ++n;
    return n;
}

static bool hasText(const Sheet& sh, const std::string& t) {
    return std::any_of(sh.texts.begin(), sh.texts.end(), [&](const DText& x) { return x.text.find(t) != std::string::npos; });
}

int main() {
    Project prj = makeDefaultProject();
    prj.assemblies.push_back(makeDefaultCabinet(prj));
    auto gen = regenerateAll(prj);
    CHECK(!gen.empty());
    const GeneratedAssembly& g = gen[0];

    // деталь с наибольшим числом операций — обычно бок с полкодержателями
    const Part* side = nullptr;
    for (const auto& p : g.parts) if (!side || p.ops.size() > side->ops.size()) side = &p;
    CHECK(side && !side->ops.empty());

    DrawingInfo info{"Шкаф", "Проект", "14.12.2026"};
    PartDrawing d = makePartDrawing(prj, *side, info);
    CHECK(!d.sheets.empty());
    CHECK(d.rows.size() == side->ops.size());  // каждая операция — строка таблицы
    // номера по порядку
    for (size_t i = 0; i < d.rows.size(); ++i) CHECK(d.rows[i].number == int(i) + 1);
    // все отверстия нарисованы окружностями (на первом листе)
    size_t holes = 0;
    for (const auto& o : side->ops) holes += o.type == OpType::Hole;
    CHECK(d.sheets[0].circles.size() == holes);
    // масштаб стандартный, деталь помещается в область видов
    CHECK(d.scaleDen >= 1);
    const Sheet& s0 = d.sheets[0];
    for (const auto& l : s0.lines) {
        CHECK(l.x1 >= 0 && l.x1 <= s0.width && l.y1 >= 0 && l.y1 <= s0.height);
        CHECK(l.x2 >= 0 && l.x2 <= s0.width && l.y2 >= 0 && l.y2 <= s0.height);
    }
    // штамп
    CHECK(hasText(s0, side->name));
    CHECK(hasText(s0, "Масштаб 1:" + std::to_string(d.scaleDen)));
    CHECK(hasText(s0, "Заготовка"));
    CHECK(hasText(s0, "14.12.2026"));
    // координаты в пределах детали
    for (const auto& r : d.rows) {
        CHECK(r.x >= -0.01 && r.x <= side->length + 0.01);
        CHECK(r.y >= -0.01 && r.y <= side->width + 0.01);
    }

    // DXF: те же сущности, координаты 1:1 к детали
    const std::string dxf = sheetToDxf(s0, d.scaleDen);
    CHECK(count(dxf, "\nCIRCLE\n") == s0.circles.size());
    CHECK(count(dxf, "\nLINE\n") == s0.lines.size());
    CHECK(dxf.find("ANSI_1251") != std::string::npos);
    CHECK(dxf.rfind("EOF") != std::string::npos);
    CHECK(dxf.find("%%c") != std::string::npos);  // знак диаметра

    // деталь без операций — один лист, «отверстий нет»
    for (const auto& p : g.parts)
        if (p.ops.empty()) {
            PartDrawing e = makePartDrawing(prj, p, info);
            CHECK(e.sheets.size() == 1 && e.rows.empty());
            CHECK(hasText(e.sheets[0], "Отверстий и пазов нет"));
            break;
        }

    // много отверстий — таблица продолжается на следующих листах
    Part many = *side;
    many.ops.clear();
    for (int i = 0; i < 80; ++i) {
        Operation o;
        o.type = OpType::Hole;
        o.face = PartFace::A;
        o.p1 = 37 + i * 20;
        o.p2 = 50;
        o.diameter = 5;
        o.depth = 12;
        many.length = std::max(many.length, o.p1 + 50);
        many.ops.push_back(o);
    }
    PartDrawing m = makePartDrawing(prj, many, info);
    CHECK(m.rows.size() == 80);
    CHECK(m.sheets.size() == 2);
    CHECK(hasText(m.sheets[1], "продолжение"));
    CHECK(hasText(m.sheets[1], "Лист 2 из 2"));

    // ================= сборочный чертёж =================
    {
        // невидимые линии: ближняя деталь закрывает дальнюю
        Part nearP, farP;
        nearP.orient = farP.orient = PanelOrient::Frontal;
        nearP.length = 100; nearP.width = 100; nearP.thickness = 10; nearP.y0 = 0;
        farP.length = 300; farP.width = 50; farP.thickness = 10; farP.y0 = 50; farP.x0 = -100; farP.z0 = 25;
        auto segs = visibleOutline({&nearP, &farP}, ViewDir::Front);
        // у дальней детали нижняя кромка (z = 25) видна только вне ближней: [-100, 0] и [100, 200]
        double visLen = 0;
        for (const auto& sg : segs)
            if (sg.part == &farP && std::fabs(sg.y1 - 25) < 1e-9 && sg.y1 == sg.y2) visLen += sg.x2 - sg.x1;
        CHECK_NEAR(visLen, 200, 1e-6);
        // ближняя видна целиком: 4 стороны
        double nearLen = 0;
        for (const auto& sg : segs) if (sg.part == &nearP) nearLen += std::hypot(sg.x2 - sg.x1, sg.y2 - sg.y1);
        CHECK_NEAR(nearLen, 400, 1e-6);
    }
    {
        Project p2 = makeDefaultProject();
        p2.assemblies.push_back(makeDefaultCabinet(p2));
        auto g2 = regenerateAll(p2);
        const auto spec = specification(p2, g2[0]);
        int total = 0;
        std::set<int> posSet;
        for (const auto& r : spec) { total += r.qty; posSet.insert(r.pos); CHECK(r.qty == int(r.parts.size())); }
        CHECK(total == int(g2[0].parts.size()));      // все детали в спецификации
        CHECK(posSet.size() == spec.size());
        int hwTotal = 0, hwSrc = 0;
        for (const auto& h : hardwareList(g2[0])) hwTotal += h.qty;
        for (const auto& h : g2[0].hardware) hwSrc += h.quantity;
        CHECK(hwTotal == hwSrc);

        auto defs = makeAssemblySheets(p2.assemblies[0].id, p2.assemblies[0].name);
        CHECK(defs.size() == 2);
        SheetContext ctx{1, 2, "14.12.2026"};
        BuiltSheet v = buildDrawingSheet(p2, g2, defs[0], ctx);
        CHECK(v.warnings.empty());
        CHECK(v.scaleDen == 20);  // шкаф 1800×2400 на А3 — 1:20
        CHECK(std::fabs(v.sheet.width - 420) < 1e-9 && std::fabs(v.sheet.height - 297) < 1e-9);
        // каждая позиция спецификации отмечена выноской на одном из видов спереди
        std::set<std::string> balloons;
        for (const auto& t : v.sheet.texts)
            if (t.key.find("/pos.") != std::string::npos) balloons.insert(t.text);
        CHECK(balloons.size() == spec.size());
        // всё внутри листа
        for (const auto& l : v.sheet.lines) CHECK(l.x1 >= 0 && l.x2 <= 420 && l.y1 >= 0 && l.y2 <= 297);
        CHECK(hasText(v.sheet, "1:20"));
        CHECK(hasText(v.sheet, "1 из 2"));

        // ручные правки: сдвиг вида, скрытие размера, свой текст в штампе
        double x0 = 1e9;
        for (const auto& l : v.sheet.lines) if (l.key == "view.side") x0 = std::min(x0, l.x1);
        DrawingSheetDef d2 = defs[0];
        d2.overrides["view.side"].dx = 12.5;
        d2.overrides["view.front/dim.W"].hidden = true;
        d2.overrides["title/f0"].hasText = true;
        d2.overrides["title/f0"].text = "Шкаф-купе в прихожую";
        BuiltSheet v2 = buildDrawingSheet(p2, g2, d2, ctx);
        double x1 = 1e9, dimSideX = 1e9, dimSideX0 = 1e9;
        for (const auto& l : v2.sheet.lines) if (l.key == "view.side") x1 = std::min(x1, l.x1);
        for (const auto& l : v2.sheet.lines) if (l.key == "view.side/dim.D") dimSideX = std::min(dimSideX, l.x1);
        for (const auto& l : v.sheet.lines) if (l.key == "view.side/dim.D") dimSideX0 = std::min(dimSideX0, l.x1);
        CHECK_NEAR(x1 - x0, 12.5, 1e-9);
        CHECK_NEAR(dimSideX - dimSideX0, 12.5, 1e-9);  // размер вида едет вместе с видом
        bool dimW = false;
        for (const auto& l : v2.sheet.lines) dimW |= l.key == "view.front/dim.W";
        CHECK(!dimW);
        CHECK(hasText(v2.sheet, "Шкаф-купе в прихожую"));
        // ассоциативность: шкаф стал шире — размер на чертеже тоже
        p2.assemblies[0].params.find("W")->formula = "2000";
        auto g3 = regenerateAll(p2);
        BuiltSheet v3 = buildDrawingSheet(p2, g3, defs[0], ctx);
        CHECK(hasText(v3.sheet, "2000"));
        CHECK(!hasText(v.sheet, "2000"));

        // маленький лист — крупнее масштаб не влезет: либо мельче масштаб, либо предупреждение
        DrawingSheetDef small = defs[0];
        small.paper = PaperSize::A4;
        BuiltSheet v4 = buildDrawingSheet(p2, g3, small, ctx);
        CHECK(v4.scaleDen > 20 || !v4.warnings.empty());
        small.scaleDen = 5;
        BuiltSheet v5 = buildDrawingSheet(p2, g3, small, ctx);
        CHECK(!v5.warnings.empty());

        // спецификация
        BuiltSheet sp = buildDrawingSheet(p2, g3, defs[1], {2, 2, "14.12.2026"});
        CHECK(sp.warnings.empty());
        CHECK(hasText(sp.sheet, "Спецификация"));
        CHECK(hasText(sp.sheet, "Фурнитура"));
        CHECK(hasText(sp.sheet, "Кол."));
        // колонка скрыта в оформлении — пропадает из таблицы
        Project p3 = p2;
        for (auto& c : p3.drawingStyle.specColumns) if (c.key == "material") c.visible = false;
        BuiltSheet sp2 = buildDrawingSheet(p3, g3, defs[1], {2, 2, ""});
        CHECK(!hasText(sp2.sheet, "Материал"));
        CHECK(hasText(sp.sheet, "Материал"));

        // сохранение в проект
        p2.drawings = defs;
        p2.drawings[0].overrides = d2.overrides;
        p2.drawings[0].paper = PaperSize::A2;
        p2.drawings[0].titleValues["Разработал"] = "Алтынбек";
        p2.drawingStyle.fontText = 3;
        p2.drawingStyle.specColumns[1].title = "Деталь";
        QTemporaryDir tmp;
        const QString fn = tmp.path() + "/d.furni3d";
        CHECK(saveProject(p2, fn));
        Project back;
        Diagnostics dg;
        CHECK(loadProject(fn, back, dg));
        CHECK(back.drawings.size() == 2);
        CHECK(back.drawings[0].paper == PaperSize::A2);
        CHECK(back.drawings[1].content == SheetContent::Specification);
        CHECK(back.drawings[0].overrides.size() == d2.overrides.size());
        CHECK_NEAR(back.drawings[0].overrides["view.side"].dx, 12.5, 1e-9);
        CHECK(back.drawings[0].overrides["view.front/dim.W"].hidden);
        CHECK(back.drawings[0].overrides["title/f0"].text == "Шкаф-купе в прихожую");
        CHECK(back.drawings[0].titleValues["Разработал"] == "Алтынбек");
        CHECK_NEAR(back.drawingStyle.fontText, 3, 1e-9);
        CHECK(back.drawingStyle.specColumns[1].title == "Деталь");
    }
    return testResult("test_drawing");
}
