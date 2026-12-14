#include "drawing/DrawingDoc.h"

#include "core/Id.h"

#include <utility>

namespace f3d {

const char* paperName(PaperSize p) {
    switch (p) {
        case PaperSize::A4: return "A4";
        case PaperSize::A3: return "A3";
        case PaperSize::A2: return "A2";
        case PaperSize::A1: return "A1";
        case PaperSize::A0: return "A0";
        case PaperSize::Custom: return "свой";
    }
    return "";
}

void paperDims(PaperSize p, bool landscape, double cw, double ch, double& w, double& h) {
    double a = 210, b = 297;  // короткая, длинная сторона
    switch (p) {
        case PaperSize::A4: a = 210; b = 297; break;
        case PaperSize::A3: a = 297; b = 420; break;
        case PaperSize::A2: a = 420; b = 594; break;
        case PaperSize::A1: a = 594; b = 841; break;
        case PaperSize::A0: a = 841; b = 1189; break;
        case PaperSize::Custom: w = cw; h = ch; return;
    }
    w = landscape ? b : a;
    h = landscape ? a : b;
}

DrawingStyle defaultDrawingStyle() {
    DrawingStyle s;
    s.titleFields = {
        {"Наименование", "{assembly}"},
        {"Проект", "{project}"},
        {"Разработал", "{designer}"},
        {"Дата", "{date}"},
        {"Масштаб", "1:{scale}"},
        {"Лист", "{sheet} из {sheets}"},
        {"Формат", "{format}"},
    };
    s.specColumns = {
        {"pos", "Поз.", 10, 1, true},
        {"name", "Наименование", 48, 0, true},
        {"size", "Размер Д×Ш×Т, мм", 36, 1, true},
        {"qty", "Кол.", 11, 1, true},
        {"material", "Материал", 38, 0, true},
        {"edge", "Кромка", 22, 0, true},
        {"note", "Примечание", 20, 0, false},
    };
    s.hardwareColumns = {
        {"pos", "№", 10, 1, true},
        {"name", "Наименование", 70, 0, true},
        {"article", "Артикул", 40, 0, true},
        {"qty", "Кол.", 15, 1, true},
        {"note", "Примечание", 35, 0, true},
    };
    return s;
}

std::vector<DrawingSheetDef> makeAssemblySheets(const std::string& asmId, const std::string& asmName) {
    DrawingSheetDef views;
    views.id = newId();
    views.name = "Сборочный чертёж — " + asmName;
    views.assemblyId = asmId;
    views.content = SheetContent::AssemblyViews;
    views.paper = PaperSize::A3;
    views.landscape = true;

    DrawingSheetDef spec;
    spec.id = newId();
    spec.name = "Спецификация — " + asmName;
    spec.assemblyId = asmId;
    spec.content = SheetContent::Specification;
    spec.paper = PaperSize::A4;
    spec.landscape = false;
    return {std::move(views), std::move(spec)};
}

}  // namespace f3d
