#pragma once
// Соединения и присадка (ТЗ, модуль 10; этап 3.2).
// По фактической геометрии деталей (после правил и ручных правок) находятся стыки «торец в пласть»,
// и на них ставится крепёж выбранного типа: конфирматы, эксцентрики со шкантами или шканты.
// Полкодержатели ставятся под фактическое положение полок. Затем применяются ручные правки
// отверстий (добавленные/удалённые). Отверстия получают устойчивые ID.
#include "furniture/Model.h"

namespace f3d {

struct JointInfo {
    Id facePartId;      // деталь, в пласть которой входит крепёж («стенка»)
    Id edgePartId;      // деталь, торец которой упирается («полка», «крыша»)
    HwCategory type = HwCategory::Confirmat;
    int fasteners = 0;  // сколько единиц крепежа
    double length = 0;  // длина стыка
};

// Поставить крепёж на все стыки изделия; joints — что найдено (для свойств и тестов)
void applyJoints(const Project& prj, const Assembly& a, GeneratedAssembly& g, std::vector<JointInfo>* joints = nullptr);
// Ручные правки отверстий (PartEdit::opsAdded / opsRemoved)
void applyManualOps(const Assembly& a, GeneratedAssembly& g);

// Габарит детали в координатах изделия и оси локальных u, v, w
struct PartFrame {
    double lo[3], hi[3];
    int u, v, w;  // индексы осей изделия (0 X, 1 Y, 2 Z)
};
PartFrame partFrame(const Part& p);

}  // namespace f3d
