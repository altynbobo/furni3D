#pragma once
// Поворот, зеркало и копия детали (как в Базисе): деталь по правилам становится свободной копией, свободная — меняется.
// Отверстия и пазы детали переходят вместе с ней: грань и координаты пересчитываются через оси изделия.
#include <vector>

#include "furniture/Model.h"

namespace f3d {

// Свободная деталь из любой детали: положение, размеры, материал, кромка, назначение. ops — её операции, кроме
// крепежа стыков и полкодержателей (их ставит пересчёт по фактической геометрии).
CustomPart customFromPart(const Part& p, std::vector<Operation>* ops = nullptr);
bool isAutoJointOp(const Operation& o);

// Поворот на quarterTurns × 90° вокруг оси изделия axis (0 — X, 1 — Y, 2 — Z) относительно центра детали.
// thickness — толщина (от материала). ops — операции детали в её координатах (пересчитываются).
void rotateCustom(CustomPart& c, double thickness, int axis, int quarterTurns, std::vector<Operation>* ops = nullptr);
// Отражение относительно плоскости «axis = plane» в осях изделия (зеркальная копия: plane = W/2 по X)
void mirrorCustom(CustomPart& c, double thickness, int axis, double plane, std::vector<Operation>* ops = nullptr);

}  // namespace f3d
