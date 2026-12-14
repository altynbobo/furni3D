#pragma once
// Фурнитура и крепёж (ТЗ, модуль 09; этап 3.1): каталог позиций с параметрами и шаблонами присадки.
// Генератор изделия берёт размеры отверстий, длины направляющих, межосевые ручек и названия
// из выбранных в изделии позиций каталога (слоты), а при их отсутствии — из правил проекта.
#include <map>
#include <string>
#include <vector>

#include "core/Id.h"

namespace f3d {

enum class HwCategory { Hinge, Runner, Lift, Handle, Confirmat, Dowel, Cam, ShelfPin, Leg, Other };
const char* hwCategoryName(HwCategory c);       // «Петли»
const char* hwCategoryKey(HwCategory c);        // «hinge»
HwCategory hwCategoryFromKey(const std::string& k);
std::vector<HwCategory> allHwCategories();

// Параметр позиции каталога: ключ, подпись, значение по умолчанию, единица
struct HwParamInfo {
    std::string key, label;
    double def = 0;
    std::string unit;
};
const std::vector<HwParamInfo>& hwParamSchema(HwCategory c);

struct HardwareDef {
    Id id;
    HwCategory category = HwCategory::Other;
    std::string brand;        // «Типовая», «Blum», «Hettich», «Boyard»
    std::string series;       // серия/линейка
    std::string article;      // артикул (пусто — не указан)
    std::string name;         // как в спецификации
    double price = 0;         // за единицу (для расчёта стоимости)
    std::string unit = "шт";
    std::map<std::string, double> params;  // по схеме категории
    std::string lengths;      // направляющие: «250,300,350»
    std::string note;
    bool verified = false;    // данные сверены с каталогом производителя
    double p(const std::string& key) const;  // значение или значение по умолчанию из схемы
    std::vector<double> lengthList() const;
};

// Стартовый каталог: типовые позиции + серии Blum, Hettich, Boyard (размеры типовые — сверить)
std::vector<HardwareDef> defaultHardwareCatalog();
// ID встроенной позиции по ключу (стабильный — проекты ссылаются на него)
Id builtinHardwareId(const std::string& key);

// Слоты изделия: какая позиция каталога используется для каждого назначения
inline const char* const kHwSlots[] = {"hinge", "runner", "handle", "confirmat", "dowel", "shelfPin"};
const char* hwSlotName(const std::string& slot);   // «Петли», «Направляющие» …
HwCategory hwSlotCategory(const std::string& slot);
// Какие категории подходят слоту: «Крепёж корпуса» — конфирмат, эксцентрик (со шкантами) или шканты
bool hwSlotAccepts(const std::string& slot, HwCategory c);
std::map<std::string, Id> defaultHardwareSlots();

// CSV каталога: «Категория;Бренд;Серия;Артикул;Название;Цена;Ед.;Длины;Параметры;Примечание»,
// параметры — «ключ=значение» через запятую. Импорт объединяет по (бренд, артикул, название).
std::string hardwareCatalogCsv(const std::vector<HardwareDef>& lib);
struct HwImportResult { int added = 0, updated = 0, skipped = 0; std::vector<std::string> errors; };
HwImportResult importHardwareCsv(const std::string& csv, std::vector<HardwareDef>& lib);

}  // namespace f3d
