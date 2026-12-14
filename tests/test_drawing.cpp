// Чертёж детали: виды, отверстия, таблица, штамп, DXF
#include "TestUtil.h"
#include "drawing/PartDrawing.h"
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

    return testResult("test_drawing");
}
