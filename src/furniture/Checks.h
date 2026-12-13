// Инженерные проверки (ТЗ, разд. 7). Ничего не исправляют — только сообщают,
// с привязкой к объекту.
#pragma once
#include <array>

#include "Model.h"

namespace f3d {

struct Box3 {
    std::array<double, 3> lo{0, 0, 0}, hi{0, 0, 0};
    bool intersects(const Box3& o, double tol = 1e-6) const;  // пересечение с ненулевым объёмом
    double overlapVolume(const Box3& o) const;
    Box3 intersection(const Box3& o) const;
    bool contains(const Box3& o, double tol = 1e-6) const;
    std::array<double, 3> size() const { return {hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]}; }
};

// Габарит детали в координатах сборки
Box3 partBox(const Part& p);
// Перевод бокса из координат сборки в мировые (поворот вокруг Z, консервативно)
Box3 toWorld(const Placement& pl, const Box3& b);
// Габарит операции (паза или отверстия) в координатах сборки
Box3 operationBox(const Part& p, const Operation& op);

struct ExternalObject {  // импортированная геометрия, стены и т. п.
    Id id;
    std::string name;
    Box3 worldBox;
};

struct CheckOptions {
    bool geometry = true;
    bool operations = true;
    bool machine = true;
    bool opening = true;
    bool completeness = true;  // полнота данных перед выпуском документов/CNC
};

// Стены помещений как препятствия (для проверок и привязок)
std::vector<ExternalObject> roomObstacles(const Project& prj);

Diagnostics runChecks(const Project& prj, const std::vector<GeneratedAssembly>& gen,
                      const std::vector<ExternalObject>& external = {}, const CheckOptions& opt = {});

}  // namespace f3d
