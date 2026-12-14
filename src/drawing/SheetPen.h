#pragma once
// Построение листа: линии, окружности, текст, размеры. Все элементы получают текущий ключ key.
#include "drawing/PartDrawing.h"

#include <cmath>
#include <string>

namespace f3d {

struct Pen {
    Sheet& sh;
    std::string key;     // ключ группы для всех следующих элементов
    double dimFont = 2.5;

    void line(double x1, double y1, double x2, double y2, LineStyle st) { sh.lines.push_back({x1, y1, x2, y2, st, key}); }
    void circle(double cx, double cy, double r, LineStyle st) { sh.circles.push_back({cx, cy, r, st, key}); }
    void rect(double x0, double y0, double x1, double y1, LineStyle st) {
        line(x0, y0, x1, y0, st); line(x1, y0, x1, y1, st); line(x1, y1, x0, y1, st); line(x0, y1, x0, y0, st);
    }
    void text(double x, double y, double h, const std::string& t, int ha = 0, int va = 0, double ang = 0) {
        DText d{x, y, h, t, ha, va, ang};
        d.key = key;
        sh.texts.push_back(d);
    }
    void arrow(double x, double y, double dx, double dy) {  // остриё в (x,y), направление (dx,dy)
        const double L = 2.5, W = 0.6;
        const double n = std::hypot(dx, dy);
        dx /= n; dy /= n;
        line(x, y, x - dx * L - dy * W, y - dy * L + dx * W, LineStyle::Thin);
        line(x, y, x - dx * L + dy * W, y - dy * L - dx * W, LineStyle::Thin);
    }
    // Горизонтальный размер между x1 и x2; объект на высоте yObj, размерная линия на yDim
    void dimH(double x1, double x2, double yObj, double yDim, const std::string& t) {
        const double s = yDim > yObj ? 1 : -1;
        line(x1, yObj + s * 1, x1, yDim + s * 2, LineStyle::Thin);
        line(x2, yObj + s * 1, x2, yDim + s * 2, LineStyle::Thin);
        line(x1, yDim, x2, yDim, LineStyle::Thin);
        if (x2 - x1 > 7) { arrow(x1, yDim, -1, 0); arrow(x2, yDim, 1, 0); }
        else { arrow(x1, yDim, 1, 0); arrow(x2, yDim, -1, 0); }
        text((x1 + x2) / 2, yDim + 0.8, dimFont, t, 1, 0);
    }
    // Вертикальный размер между y1 и y2; объект на xObj, размерная линия на xDim; текст повёрнут
    void dimV(double y1, double y2, double xObj, double xDim, const std::string& t) {
        const double s = xDim > xObj ? 1 : -1;
        line(xObj + s * 1, y1, xDim + s * 2, y1, LineStyle::Thin);
        line(xObj + s * 1, y2, xDim + s * 2, y2, LineStyle::Thin);
        line(xDim, y1, xDim, y2, LineStyle::Thin);
        if (y2 - y1 > 7) { arrow(xDim, y1, 0, -1); arrow(xDim, y2, 0, 1); }
        else { arrow(xDim, y1, 0, 1); arrow(xDim, y2, 0, -1); }
        text(xDim - 0.8, (y1 + y2) / 2, dimFont, t, 1, 0, 90);
    }
};

}  // namespace f3d
