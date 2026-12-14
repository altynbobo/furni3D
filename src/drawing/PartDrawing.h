#pragma once
// Чертёж детали (этап «Чертежи», первая часть): лист А4 альбомный с видами пласти и торцов,
// габаритными размерами, отверстиями и пазами (с таблицей координат), кромкой и штампом.
// Построение не зависит от Qt Gui: лист — набор примитивов в миллиметрах бумаги (ось Y вверх),
// которые рисуются на экране/в PDF (QPainter) или пишутся в DXF.
#include "furniture/Model.h"

#include <string>
#include <vector>

namespace f3d {

enum class LineStyle { Contour, Thin, Hidden, Axis, Edge, Frame };

// key — устойчивый ключ элемента для выделения и ручных правок (пусто — не выбирается)
struct DLine { double x1, y1, x2, y2; LineStyle style = LineStyle::Thin; std::string key; };
struct DCircle { double cx, cy, r; LineStyle style = LineStyle::Contour; std::string key; };
struct DText {
    double x, y, h;   // точка привязки и высота шрифта, мм
    std::string text;
    int halign = 0;   // 0 — влево, 1 — по центру, 2 — вправо
    int valign = 0;   // 0 — по низу, 1 — по центру, 2 — по верху
    double angle = 0; // градусы, против часовой
    std::string key;
};

struct Sheet {
    double width = 297, height = 210;  // А4 альбомный
    std::vector<DLine> lines;
    std::vector<DCircle> circles;
    std::vector<DText> texts;
};

// Строка таблицы отверстий и пазов
struct HoleRow {
    int number = 0;
    std::string kind;      // «отв.» / «паз»
    std::string face;      // «пласть A», «торец …»
    double x = 0, y = 0;   // координаты от базового угла
    std::string size;      // «Ø5 × 12», «Ø8 сквозн.», «4 × 8, L 560»
    std::string purpose;
};

struct PartDrawing {
    std::vector<Sheet> sheets;
    std::vector<HoleRow> rows;
    int scaleDen = 1;      // масштаб 1:scaleDen
    std::string title;     // «Бок левый — Шкаф 1800×2400×600»
};

struct DrawingInfo {
    std::string assemblyName;
    std::string projectName;
    std::string date;      // «14.12.2026»
};

PartDrawing makePartDrawing(const Project& prj, const Part& part, const DrawingInfo& info);

// DXF (R12, ASCII): лист в натуральную величину изделия — размеры модели в мм 1:1
std::string sheetToDxf(const Sheet& s, double factor);

}  // namespace f3d
