// Привязки при перемещении изделий (ТЗ, разд. 8; этап 2): к другим изделиям —
// вплотную, по краю, по центру; к сетке. Чистая логика без интерфейса — тестируется отдельно.
#pragma once
#include <string>
#include <vector>

#include "Checks.h"

namespace f3d {

enum class SnapKind { None, Touch, Edge, Center, Guide, Grid };
const char* snapKindName(SnapKind k);

struct SnapAxis {
    SnapKind kind = SnapKind::None;
    int target = -1;        // индекс объекта в others (для Touch/Edge/Center)
    double line = 0;        // координата линии привязки (X для оси X, Y для оси Y)
};

struct SnapResult {
    double dx = 0, dy = 0;  // скорректированный сдвиг
    SnapAxis x, y;
    bool overlapping = false;  // не удалось вытолкнуть (между соседями нет места) — окно оставит последнее свободное положение
};

struct SnapOptions {
    bool objects = true;    // к изделиям и объектам
    double tolerance = 30;  // радиус захвата, мм (окно пересчитывает из пикселей)
    double grid = 0;        // шаг сетки, мм; 0 — выключена
    bool noOverlap = true;  // изделия не заходят друг в друга: попавшее внутрь выталкивается вплотную
    std::vector<double> guidesX, guidesY;  // вспомогательные линии X = const и Y = const (край или центр изделия липнет)
};

// moving — габарит перемещаемой группы до сдвига; (dx, dy) — сдвиг от мыши.
SnapResult snapMove(const Box3& moving, const std::vector<Box3>& others, double dx, double dy, const SnapOptions& opt);

}  // namespace f3d
