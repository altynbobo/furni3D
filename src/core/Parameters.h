// Параметры изделия с формулами и явными зависимостями (ТЗ, модуль 04, разд. 6).
// Пересчёт детерминирован: порядок — топологическая сортировка графа
// зависимостей, при равенстве — порядок объявления. Циклы и ошибки формул
// попадают в журнал, а не исправляются молча.
#pragma once
#include <map>
#include <string>
#include <vector>

#include "Diagnostics.h"
#include "Expression.h"

namespace f3d {

struct Parameter {
    std::string name;         // X, W, sections ...
    std::string formula;      // «1800» или «round((W-2*tBody)/rule.section.targetWidth)»
    std::string unit;         // "мм", "шт", ""
    std::string label;        // подпись в интерфейсе
    double value = 0;         // результат последнего пересчёта
    bool valid = false;
    double minValue = -1e12;  // ограничения (нарушение — ошибка, без молчаливой правки)
    double maxValue = 1e12;
    bool exposed = false;     // открытый: меняется у каждой вставки компонента (число полок, отступ)
    std::string category;     // папка в списке параметров
};

class ParameterSet {
public:
    void add(Parameter p) { params_.push_back(std::move(p)); }
    Parameter* find(const std::string& name);
    const Parameter* find(const std::string& name) const;
    std::vector<Parameter>& all() { return params_; }
    const std::vector<Parameter>& all() const { return params_; }

    // Пересчитать все параметры. external — внешние имена (правила, толщины материалов).
    // ownerId — объект для привязки диагностик.
    bool evaluate(const Expression::Resolver& external, Diagnostics& diag, const Id& ownerId);

    double get(const std::string& name, double fallback = 0) const;

    // Имена параметров, от которых (прямо или косвенно) зависит name.
    std::vector<std::string> dependenciesOf(const std::string& name) const;
    // Имена параметров, которые зависят от name (что пересчитается при его изменении).
    std::vector<std::string> dependentsOf(const std::string& name) const;

private:
    std::vector<Parameter> params_;
};

}  // namespace f3d
