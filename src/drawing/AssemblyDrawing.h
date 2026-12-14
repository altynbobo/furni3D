#pragma once
// Сборочный чертёж и спецификация изделия: построение листа из модели (ассоциативно).
#include "drawing/DrawingDoc.h"
#include "drawing/PartDrawing.h"
#include "furniture/Model.h"

#include <string>
#include <vector>

namespace f3d {

// ---- спецификация и фурнитура ----
struct DrawSpecRow {
    int pos = 0;
    std::string name, size, material, edge, note;
    int qty = 0;
    PartRole role = PartRole::Side;
    std::vector<const Part*> parts;
};
std::vector<DrawSpecRow> specification(const Project& prj, const GeneratedAssembly& g);

struct DrawHardwareRow {
    int pos = 0;
    std::string name, article, note;
    int qty = 0;
};
std::vector<DrawHardwareRow> hardwareList(const GeneratedAssembly& g);

// ---- виды с удалением невидимых линий ----
enum class ViewDir { Front, Side, Top };
struct Seg2 {
    double x1, y1, x2, y2;  // в мм модели, координаты вида (h — вправо, v — вверх)
    const Part* part = nullptr;
};
struct Rect2 { double h0 = 0, v0 = 0, h1 = 0, v1 = 0; };
// Видимые отрезки контуров деталей (детали — прямоугольные бруски в координатах изделия)
std::vector<Seg2> visibleOutline(const std::vector<const Part*>& parts, ViewDir dir, Rect2* bounds = nullptr);
Rect2 projectPart(const Part& p, ViewDir dir, double* nearDepth = nullptr);

// ---- лист ----
struct BuiltSheet {
    Sheet sheet;
    int scaleDen = 0;
    std::vector<std::string> warnings;
};
struct SheetContext {
    int sheetNo = 1, sheetCount = 1;
    std::string date;
};
BuiltSheet buildDrawingSheet(const Project& prj, const std::vector<GeneratedAssembly>& gen, const DrawingSheetDef& def,
                             const SheetContext& ctx);

// Единица выделения в редакторе: ячейки таблиц и штампа выделяются всей таблицей/штампом
std::string selectUnit(const std::string& key);

}  // namespace f3d
