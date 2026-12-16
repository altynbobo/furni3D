// Кухня на общей модели: модуль — обычное изделие (корпус + ниши + метод) с типом и рядом;
// ряд — изделие KitchenRow: порядок модулей, столешница, цоколь, стеновая панель.
// Стандарт кухни задаёт размеры, метод — стыки.
#pragma once
#include "Model.h"

namespace f3d {

// Новый модуль: стартовое дерево ниш и фасады по типу (ширина — мм)
Assembly makeKitchenModule(const Project& prj, KitchenModule kind, double width);
// Новый ряд (пустой)
Assembly makeKitchenRow(const Project& prj, const std::string& name);
// Ряд у стены помещения: начало ряда — в углу стены, модули спиной к стене, фасадами в комнату.
// length — длина стены по внутренней стороне.
bool kitchenRowAtWall(const Room& r, int wall, const KitchenStandard& s, Placement& out, double& length);
// Раскладка всех рядов: положение и размеры модулей по стандарту и порядку, ширина доборной панели.
void layoutKitchens(Project& prj);
// Ряд, в котором модуль (или nullptr)
Assembly* rowOf(Project& prj, const Assembly& module);
// Модули ряда добавить / убрать / переставить (порядок внутри линии)
void addToRow(Assembly& row, Assembly& module, int at = -1);
void removeFromRow(Assembly& row, const Id& moduleId);
bool moveInRow(Assembly& row, const Id& moduleId, int delta);

}  // namespace f3d
