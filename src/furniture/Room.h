// Помещение (ТЗ, модуль 02; этап 2): контур комнаты по внутренним размерам, стены наружу
// от контура, высота, толщина. Чистая геометрия без OCCT — для проверок, привязок и тестов.
#pragma once
#include <array>
#include <string>
#include <vector>

#include "Checks.h"
#include "Model.h"

namespace f3d {



// Прямоугольная комната: ширина по X, длина (глубина) по Y, левый передний внутренний угол в (x0, y0)
Room makeRectRoom(double width, double length, double height = 2700, double thickness = 120, double x0 = 0, double y0 = 0);
// Г-образная: общий габарит width × length, вырез cutW × cutL в правом заднем углу
Room makeLRoom(double width, double length, double cutW, double cutL, double height = 2700, double thickness = 120);

// Прямоугольник ли (4 точки, стороны по осям) — тогда в свойствах доступны ширина и длина
bool isRectRoom(const Room& r, double* width = nullptr, double* length = nullptr);

struct WallGeom {
    int index = 0;
    std::array<std::array<double, 2>, 4> quad;  // внутр. начало, внутр. конец, наруж. конец, наруж. начало
    double length = 0;                           // по внутренней стороне
    bool axisAligned = false;
    Box3 box;                                    // габарит стены (точный для стен вдоль осей)
};

// Стены со скосом в углах (наружные углы — пересечение смещённых сторон)
std::vector<WallGeom> roomWalls(const Room& r);
// Ориентированная площадь контура (> 0 — против часовой стрелки)
double signedArea(const Room& r);
// Нормализовать обход: против часовой стрелки (стены уходят наружу)
void normalizeRoom(Room& r);

}  // namespace f3d
