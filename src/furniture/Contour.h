#pragma once
// Контур детали в плане (u, v): углы (радиус, фаска, вырез) и дуги сторон → замкнутый обход из отрезков и дуг.
// Без OCCT: площадь, длина кромки по сторонам, точки для чертежа; 3D строит ShapeBuilder по тем же сегментам.
#include <string>
#include <vector>

#include "furniture/Model.h"

namespace f3d {

struct ContourSeg {
    double u0, v0, u1, v1;   // начало и конец
    double bulge = 0;        // дуга: tan(угол/4), > 0 — против часовой (влево от направления)
    int side = -1;           // сторона детали (0…3, как кромка) или −1 — скос/вырез угла
};

// Обход против часовой стрелки от (0,0); проверка: радиусы и вырезы помещаются в деталь
std::vector<ContourSeg> contourSegments(const PartContour& c, double L, double W, std::string* error = nullptr);
double segLength(const ContourSeg& s);
double contourArea(const std::vector<ContourSeg>& segs);
// длина кромки по сторонам (дуги углов и скосы — к соседним сторонам поровну)
std::array<double, 4> sideLengths(const std::vector<ContourSeg>& segs);
// чья лента кромкует участок: сторона участка; срез угла — кромкованная соседняя (предыдущая, иначе следующая); −1 — без кромки
int segmentEdgeSide(const std::vector<ContourSeg>& segs, size_t i, const std::array<bool, 4>& edged);
// длина кромки каждой ленты сторон с учётом срезов углов (угол между двумя кромкованными — пополам)
std::array<double, 4> edgeLengths(const std::vector<ContourSeg>& segs, const std::array<bool, 4>& edged);
// точки обхода для чертежа (дуги — ломаной с шагом ~5°)
std::vector<std::pair<double, double>> contourPolyline(const std::vector<ContourSeg>& segs);
std::pair<double, double> arcMidpoint(const ContourSeg& s);   // середина дуги (для построения в 3D)
std::string contourText(const PartContour& c);   // «R50 у 2 углов, дуга 30»

}  // namespace f3d
