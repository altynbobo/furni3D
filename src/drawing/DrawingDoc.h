#pragma once
// Чертежи проекта (чертёжный модуль, часть 1): листы с форматом и ориентацией, оформление
// (шрифты, штамп, колонки таблиц) и ручные правки поверх автоматически построенного листа.
//
// Лист не хранит геометрию: виды, размеры, позиции и таблицы каждый раз строятся заново из
// модели (ассоциативность). Ручные правки хранятся как «поправки» к элементам с устойчивыми
// ключами: сдвиг, скрытие, свой текст. Если элемент исчез из модели — его поправка просто
// не применяется.
#include <map>
#include <string>
#include <vector>

namespace f3d {

using DrawingId = std::string;

enum class PaperSize { A4, A3, A2, A1, A0, Custom };
const char* paperName(PaperSize p);
// Размер листа в мм с учётом ориентации
void paperDims(PaperSize p, bool landscape, double customW, double customH, double& w, double& h);

struct TableColumn {
    std::string key;     // «pos», «name», «size», «qty», «material», «edge», «note», «article»
    std::string title;
    double width = 20;   // мм
    int align = 0;       // 0 — влево, 1 — по центру, 2 — вправо
    bool visible = true;
};

struct TitleField {
    std::string label;   // «Изделие»
    std::string value;   // шаблон: {project} {assembly} {sheet} {sheets} {scale} {date} {designer} {format}
};

// Оформление чертежей — одно на проект, правится в «Настройках оформления»
struct DrawingStyle {
    double marginLeft = 20, margin = 5;  // рамка по ЕСКД: слева 20 (подшивка), остальные 5
    double fontText = 3.5;               // основной текст и размерные числа
    double fontTable = 2.5;              // текст таблиц
    double fontTitle = 5;                // заголовки, название в штампе
    double rowHeight = 7;                // строка таблиц
    double titleWidth = 185;             // штамп
    double titleRowHeight = 6;
    std::string designer;                // «Разработал»
    std::vector<TitleField> titleFields;
    std::vector<TableColumn> specColumns;
    std::vector<TableColumn> hardwareColumns;
};
DrawingStyle defaultDrawingStyle();

enum class SheetContent { AssemblyViews, Specification, Blank };

// Какие виды есть на листе сборочного чертежа
enum ViewFlags : unsigned {
    ViewFrontNoDoors = 1u << 0,
    ViewFrontDoors = 1u << 1,
    ViewSide = 1u << 2,
    ViewTop = 1u << 3,
};

struct ItemOverride {
    double dx = 0, dy = 0;     // сдвиг на листе, мм
    bool hidden = false;
    bool hasText = false;
    std::string text;
};

struct DrawingSheetDef {
    DrawingId id;
    std::string name;                    // «Сборочный чертёж — Шкаф»
    std::string assemblyId;              // для каких изделий (пусто — нет)
    SheetContent content = SheetContent::AssemblyViews;
    PaperSize paper = PaperSize::A3;
    bool landscape = true;
    double customW = 420, customH = 297;
    int scaleDen = 0;                    // 0 — подобрать автоматически
    unsigned views = ViewFrontNoDoors | ViewFrontDoors | ViewSide | ViewTop;
    bool showSpec = true;                // для листа спецификации
    bool showHardware = true;
    std::map<std::string, std::string> titleValues;  // свои значения полей штампа (по подписи поля)
    std::map<std::string, ItemOverride> overrides;   // ключ элемента → правка
};

// Новый комплект «сборочный чертёж»: лист видов (А3 альбомный) + лист спецификации (А4 книжный)
std::vector<DrawingSheetDef> makeAssemblySheets(const std::string& assemblyId, const std::string& assemblyName);

// Группа для выделения: «table.spec/r3c2» → «table.spec»
inline std::string groupOf(const std::string& key) {
    const auto p = key.find('/');
    return p == std::string::npos ? key : key.substr(0, p);
}

}  // namespace f3d
