#include "Room.h"

#include "core/Diagnostics.h"

#include <algorithm>
#include <cmath>

namespace f3d {

Room makeRectRoom(double w, double l, double h, double t, double x0, double y0) {
    Room r;
    r.id = newId();
    r.name = "Помещение";
    r.points = {{x0, y0}, {x0 + w, y0}, {x0 + w, y0 + l}, {x0, y0 + l}};
    r.height = h;
    r.thickness = t;
    return r;
}

Room makeLRoom(double w, double l, double cw, double cl, double h, double t) {
    Room r;
    r.id = newId();
    r.name = "Помещение";
    r.points = {{0, 0}, {w, 0}, {w, l - cl}, {w - cw, l - cl}, {w - cw, l}, {0, l}};
    r.height = h;
    r.thickness = t;
    return r;
}

bool isRectRoom(const Room& r, double* width, double* length) {
    if (r.points.size() != 4) return false;
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
    for (const auto& p : r.points) {
        x0 = std::min(x0, p[0]); x1 = std::max(x1, p[0]);
        y0 = std::min(y0, p[1]); y1 = std::max(y1, p[1]);
    }
    for (const auto& p : r.points) {
        const bool onX = std::fabs(p[0] - x0) < 1e-6 || std::fabs(p[0] - x1) < 1e-6;
        const bool onY = std::fabs(p[1] - y0) < 1e-6 || std::fabs(p[1] - y1) < 1e-6;
        if (!onX || !onY) return false;
    }
    if (width) *width = x1 - x0;
    if (length) *length = y1 - y0;
    return true;
}

OpeningFrame openingFrame(const Room& r0, const RoomOpening& o) {
    OpeningFrame f;
    Room r = r0;
    const bool flipped = signedArea(r) < 0;
    normalizeRoom(r);
    const size_t n = r.points.size();
    if (n < 3 || o.wall < 0 || o.wall >= int(n)) return f;
    // номер стены задан для исходного обхода; при развороте контура — пересчитываем
    const int wi = flipped ? int(n) - 2 - o.wall < 0 ? int(n) - 1 : int(n) - 2 - o.wall : o.wall;
    const auto& a = r.points[wi];
    const auto& b = r.points[(wi + 1) % n];
    const double dx = b[0] - a[0], dy = b[1] - a[1], len = std::hypot(dx, dy);
    if (len < 1e-9) return f;
    f.ux = dx / len; f.uy = dy / len;
    f.nx = f.uy; f.ny = -f.ux;  // наружу (контур против часовой)
    f.ox = a[0] + f.ux * o.offset;
    f.oy = a[1] + f.uy * o.offset;
    const double z0 = o.kind == OpeningKind::Window ? o.sill : 0.0, z1 = z0 + o.height;
    auto box = [&](double nearOff, double farOff) {  // от nearOff до farOff по нормали (наружу +)
        Box3 bb{{1e300, 1e300, z0}, {-1e300, -1e300, z1}};
        for (double s : {0.0, o.width})
            for (double t : {nearOff, farOff}) {
                const double x = f.ox + f.ux * s + f.nx * t, y = f.oy + f.uy * s + f.ny * t;
                bb.lo[0] = std::min(bb.lo[0], x); bb.hi[0] = std::max(bb.hi[0], x);
                bb.lo[1] = std::min(bb.lo[1], y); bb.hi[1] = std::max(bb.hi[1], y);
            }
        return bb;
    };
    f.hole = box(0, r.thickness);
    f.clearance = box(-(o.kind == OpeningKind::Window ? 100.0 : std::min(o.width, 900.0)), 0);
    f.valid = true;
    return f;
}

Box3 columnBox(const Room& r, const RoomColumn& c) { return Box3{{c.x, c.y, 0}, {c.x + c.w, c.y + c.d, r.height}}; }

void validateRoom(const Room& r0, Diagnostics& d) {
    Room r = r0;
    normalizeRoom(r);
    const auto walls = roomWalls(r0);
    for (const auto& o : r0.openings) {
        const std::string nm = std::string(openingKindName(o.kind)) + " на стене " + std::to_string(o.wall + 1) + " («" + r0.name + "»)";
        if (o.wall < 0 || o.wall >= int(walls.size())) { d.add(Severity::Error, "room.opening", nm + ": нет такой стены", r0.id); continue; }
        const double len = walls[o.wall].length;
        if (o.offset < 0 || o.offset + o.width > len + 1e-6)
            d.add(Severity::Error, "room.opening", nm + ": выходит за пределы стены (длина " + std::to_string(int(len)) + " мм)", r0.id);
        const double top = (o.kind == OpeningKind::Window ? o.sill : 0) + o.height;
        if (top > r0.height + 1e-6) d.add(Severity::Error, "room.opening", nm + ": выше потолка", r0.id);
    }
}

double signedArea(const Room& r) {
    double a = 0;
    const size_t n = r.points.size();
    for (size_t i = 0; i < n; ++i) {
        const auto& p = r.points[i];
        const auto& q = r.points[(i + 1) % n];
        a += p[0] * q[1] - q[0] * p[1];
    }
    return a / 2;
}

void normalizeRoom(Room& r) {
    if (signedArea(r) < 0) std::reverse(r.points.begin(), r.points.end());
}

std::vector<WallGeom> roomWalls(const Room& r0) {
    Room r = r0;
    normalizeRoom(r);
    const size_t n = r.points.size();
    std::vector<WallGeom> out;
    if (n < 3) return out;
    const double t = r.thickness;
    // наружная нормаль стороны i (контур против часовой → наружу — вправо от направления обхода)
    auto normal = [&](size_t i, double& nx, double& ny) {
        const auto& a = r.points[i];
        const auto& b = r.points[(i + 1) % n];
        const double dx = b[0] - a[0], dy = b[1] - a[1], len = std::hypot(dx, dy);
        nx = dy / len;
        ny = -dx / len;
    };
    // наружная вершина i — пересечение смещённых сторон (i−1) и i (скос угла)
    std::vector<std::array<double, 2>> outer(n);
    for (size_t i = 0; i < n; ++i) {
        const size_t pi = (i + n - 1) % n;
        double n1x, n1y, n2x, n2y;
        normal(pi, n1x, n1y);
        normal(i, n2x, n2y);
        double bx = n1x + n2x, by = n1y + n2y;
        const double bl = std::hypot(bx, by);
        const double cosHalf = bl / 2;  // косинус половины угла между нормалями
        if (bl < 1e-9 || cosHalf < 0.2) { bx = n2x; by = n2y; outer[i] = {r.points[i][0] + bx * t, r.points[i][1] + by * t}; continue; }
        bx /= bl;
        by /= bl;
        outer[i] = {r.points[i][0] + bx * t / cosHalf, r.points[i][1] + by * t / cosHalf};
    }
    for (size_t i = 0; i < n; ++i) {
        WallGeom w;
        w.index = int(i);
        const auto& a = r.points[i];
        const auto& b = r.points[(i + 1) % n];
        w.quad = {a, b, outer[(i + 1) % n], outer[i]};
        w.length = std::hypot(b[0] - a[0], b[1] - a[1]);
        w.axisAligned = std::fabs(b[0] - a[0]) < 1e-6 || std::fabs(b[1] - a[1]) < 1e-6;
        Box3 bb{{1e300, 1e300, 0}, {-1e300, -1e300, r.height}};
        for (const auto& q : w.quad) {
            bb.lo[0] = std::min(bb.lo[0], q[0]); bb.hi[0] = std::max(bb.hi[0], q[0]);
            bb.lo[1] = std::min(bb.lo[1], q[1]); bb.hi[1] = std::max(bb.hi[1], q[1]);
        }
        w.box = bb;
        out.push_back(w);
    }
    return out;
}

}  // namespace f3d
