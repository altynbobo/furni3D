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
// Проём в мировых координатах: начало (внутренняя сторона стены), направление вдоль стены (u),
// наружная нормаль (n). Габарит отверстия сквозь стену и зона перед проёмом внутри комнаты.
struct OpeningFrame {
    double ox = 0, oy = 0;   // нижний угол проёма на внутренней стороне стены (z = sill)
    double ux = 1, uy = 0;   // вдоль стены
    double nx = 0, ny = -1;  // наружу
    Box3 hole;               // отверстие сквозь стену (габарит)
    Box3 clearance;          // зона перед проёмом внутри комнаты (окно — 100 мм, дверь — ширина полотна)
    bool valid = false;
};
OpeningFrame openingFrame(const Room& r, const RoomOpening& o);
// Препятствия-колонны
Box3 columnBox(const Room& r, const RoomColumn& c);
// Ошибки задания проёмов (выходит за стену, выше потолка) — для журнала
void validateRoom(const Room& r, Diagnostics& d);

// Ориентированная площадь контура (> 0 — против часовой стрелки)
double signedArea(const Room& r);
// Нормализовать обход: против часовой стрелки (стены уходят наружу)
void normalizeRoom(Room& r);

// ---- правка контура (этап 2): стена i — от точки i к точке i+1 ----
double wallLength(const Room& r, int wall);
// Внутренний угол в точке i (между стеной i−1 и стеной i), градусы
double cornerAngle(const Room& r, int corner);
// Длина стены: конец стены сдвигается вдоль неё, следующая стена подстраивается
bool setWallLength(Room& r, int wall, double length);
// Внутренний угол в начале стены: стена поворачивается вокруг своего начала, длина сохраняется
bool setCornerAngle(Room& r, int corner, double degrees);
// Сдвинуть угол / всю стену (по нормали); проёмы остаются на своих стенах
void moveCorner(Room& r, int corner, double x, double y);
void moveWall(Room& r, int wall, double dist);   // > 0 — наружу (комната больше)
// Добавить угол посередине стены / убрать угол; номера стен у проёмов пересчитываются
bool insertCorner(Room& r, int wall, double t = 0.5);
bool removeCorner(Room& r, int corner);
// Контур допустим: не меньше 3 точек, стены не короче 10 мм, без самопересечений, площадь > 0
bool contourValid(const Room& r, std::string* why = nullptr);

}  // namespace f3d
