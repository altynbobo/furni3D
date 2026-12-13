// Автоматическая спецификация (ТЗ, модуль 11) — ведомость деталей и
// фурнитуры из той же производной модели. Ассоциативна: строится заново
// после каждого пересчёта.
#pragma once
#include <QString>

#include "furniture/Model.h"

namespace f3d {

struct SpecRow {
    Id partId;
    std::string assembly, name, material;
    double length = 0, width = 0, thickness = 0;      // чистовые
    double cutLength = 0, cutWidth = 0;               // заготовка
    std::string edges;                                // «U−: ПВХ 2; …»
    double area = 0, volume = 0, mass = 0, edgeLength = 0;
    int holes = 0, grooves = 0;
};

struct SpecTotals {
    double area = 0, mass = 0, edgeLength = 0, materialCost = 0, edgeCost = 0;
    int parts = 0, holes = 0;
};

std::vector<SpecRow> buildSpecification(const Project& prj, const std::vector<GeneratedAssembly>& gen, SpecTotals* totals = nullptr);

// CSV (разделитель «;», UTF-8 с BOM — открывается в Excel без настройки)
QString specificationCsv(const Project& prj, const std::vector<GeneratedAssembly>& gen);
QString hardwareCsv(const Project& prj, const std::vector<GeneratedAssembly>& gen);

}  // namespace f3d
