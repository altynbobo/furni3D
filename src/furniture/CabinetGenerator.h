// Генератор корпусного шкафа по правилам (ТЗ, разд. 6, модули 04–10).
// При изменении габарита пересчитываются секции, полки, двери, петли,
// присадка — по правилам; толщины материалов и фурнитура не растягиваются.
#pragma once
#include "Model.h"

namespace f3d {

// Внешние переменные для формул: rule.*, tBody, tBack, tFacade ...
Expression::Resolver makeResolver(const Project& prj, const Assembly& a);

// Пересчитать параметры сборки (значения сохраняются в a.params).
bool evaluateAssembly(const Project& prj, Assembly& a, Diagnostics& diag);

// Полный пересчёт: параметры → детали, операции, фурнитура, диагностика.
GeneratedAssembly generateCabinet(const Project& prj, Assembly& a);

// Зеркальное отражение результата по ширине W (детали, присадка, кромка, имена «левый/правый»).
// ID деталей не меняются. Применяется генератором, если Assembly::mirrored.
void mirrorGenerated(GeneratedAssembly& g, double W);

// Пересчитать все сборки проекта.
std::vector<GeneratedAssembly> regenerateAll(Project& prj);

// Что изменилось между двумя результатами пересчёта (по стабильным ID).
struct ModelDiff {
    std::vector<Id> added, removed, resized, moved, opsChanged;
    bool empty() const { return added.empty() && removed.empty() && resized.empty() && moved.empty() && opsChanged.empty(); }
    std::string summary() const;
};
ModelDiff diffGenerated(const GeneratedAssembly& before, const GeneratedAssembly& after);

// Размер заготовки с учётом кромки (ТЗ, модуль 08).
struct CutSize { double length = 0, width = 0; };
CutSize cutSize(const Project& prj, const Part& p);

// Свойства деталей (материал, кромка) и свободные детали — поверх метода (вызывается генератором)
// Ряд кухни: столешница с вырезами, общий цоколь, стеновая панель, проверки ряда
void generateKitchenRow(const Project& prj, Assembly& a, GeneratedAssembly& g);
// Кромка по правилам метода: класс торца (лицевой / видимый / скрытый / фасад) по геометрии изделия
void applyEdgeRules(const Project& prj, const Assembly& a, GeneratedAssembly& g);
std::string edgeClassOf(const GeneratedAssembly& g, const Part& p, int side, double depth);
void applyOverrides(const Project& prj, const Assembly& a, GeneratedAssembly& g);
// Связи «точка к точке»: деталь ставится к цели со смещением (после ручных правок, до крепежа)
void applyMates(const Assembly& a, GeneratedAssembly& g);

}  // namespace f3d
