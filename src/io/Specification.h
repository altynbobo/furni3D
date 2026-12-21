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
    std::string edges;                                // «Д1: ПВХ 2 мм; Ш1: …»
    std::string shape;                                // фигурная деталь: «R50 (угол 3), вырез 100×80 (угол 2)»
    std::string edgeCode;                             // обозначение: «Д 2/0,4 · Ш 2/—» (длинные стороны, затем короткие)
    double area = 0, volume = 0, mass = 0, edgeLength = 0;
    int holes = 0, grooves = 0;
};

struct SpecTotals {
    double area = 0, mass = 0, edgeLength = 0, materialCost = 0, edgeCost = 0;
    int parts = 0, holes = 0;
};

// Расход кромки по видам: длина с припуском на торцовку (м), число отрезков, стоимость
struct EdgeUsage {
    Id edgeId;
    std::string name;
    double meters = 0;   // с припуском
    double net = 0;      // по деталям без припуска
    int pieces = 0;
    double cost = 0;
};
std::vector<EdgeUsage> edgeConsumption(const Project& prj, const std::vector<GeneratedAssembly>& gen);
// Обозначение кромки детали: стороны по длине (Д) и по ширине (Ш), толщина или «—»
std::string edgeCode(const Project& prj, const Part& p);
QString edgeConsumptionCsv(const Project& prj, const std::vector<GeneratedAssembly>& gen);

std::vector<SpecRow> buildSpecification(const Project& prj, const std::vector<GeneratedAssembly>& gen, SpecTotals* totals = nullptr);

// CSV (разделитель «;», UTF-8 с BOM — открывается в Excel без настройки)
QString specificationCsv(const Project& prj, const std::vector<GeneratedAssembly>& gen);
QString hardwareCsv(const Project& prj, const std::vector<GeneratedAssembly>& gen);

}  // namespace f3d
