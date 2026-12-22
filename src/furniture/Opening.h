#pragma once
// Рисование деталей: «панель в проём» — по точке под курсором найти пустое место между деталями
// и вписать в него панель заданной ориентации; «панель по двум углам» — габарит по двум точкам.
// Всё в одних координатах (мировых или изделия), детали — габаритные коробки.
#include <vector>

#include "furniture/Model.h"

namespace f3d {

struct DrawBox {
    double lo[3], hi[3];
};

// оси панели в координатах: [0], [1] — в плоскости (длина, ширина), [2] — толщина
const int* panelAxes(PanelOrient o);

// Проём вокруг точки p для панели ориентации o толщиной T. Положение по толщине: низ/зад/левый край — в точке
// (если точка на грани детали, перпендикулярной толщине, — панель прилегает к грани снаружи).
// Границы — ближайшие детали по каждой оси плоскости; где соседа нет — по габариту соседей с другой оси.
bool findOpening(const std::vector<DrawBox>& parts, PanelOrient o, const double p[3], double T, DrawBox& out, std::string* why = nullptr);

// Панель по двум углам a, b в плоскости ориентации o: толщина T от плоскости a в сторону dir (+1 / −1)
DrawBox panelFromCorners(PanelOrient o, const double a[3], const double b[3], double T, int dir);

// Сторона по толщине для первой точки: если точка на грани детали, перпендикулярной толщине, — наружу от детали
int thicknessDir(const std::vector<DrawBox>& parts, PanelOrient o, const double p[3]);

// Деталь изделия из коробки (координаты изделия): ориентация, длина, ширина, начало
CustomPart customFromBox(PanelOrient o, const DrawBox& b, const std::string& name);

}  // namespace f3d
