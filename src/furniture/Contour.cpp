#include "furniture/Contour.h"

#include <cmath>

namespace f3d {

namespace {
constexpr double kPi = 3.14159265358979323846;
}

std::vector<ContourSeg> contourSegments(const PartContour& c, double L, double W, std::string* error) {
    std::vector<ContourSeg> out;
    auto err = [&](const std::string& m) { if (error && error->empty()) *error = m; };
    // отступы от углов вдоль каждой стороны: сколько «съедает» угол
    double cu[4], cv[4];   // по u и по v у каждого угла
    for (int k = 0; k < 4; ++k) {
        const CornerShape& s = c.corners[size_t(k)];
        cu[k] = cv[k] = 0;
        if (s.kind == CornerShape::Radius) cu[k] = cv[k] = std::max(0.0, s.a);
        else if (s.kind == CornerShape::Chamfer || s.kind == CornerShape::Notch) { cu[k] = std::max(0.0, s.a); cv[k] = std::max(0.0, s.b > 0 ? s.b : s.a); }
    }
    if (cu[0] + cu[1] > L + 1e-6 || cu[3] + cu[2] > L + 1e-6 || cv[0] + cv[3] > W + 1e-6 || cv[1] + cv[2] > W + 1e-6)
        err("углы не помещаются в деталь " + std::to_string(int(L)) + "×" + std::to_string(int(W)));
    // углы обхода: (0,0) → (L,0) → (L,W) → (0,W); сторона v=0 — 2, u=L — 1, v=W — 3, u=0 — 0
    const double P[4][2] = {{0, 0}, {L, 0}, {L, W}, {0, W}};
    const int sideAfter[4] = {2, 1, 3, 0};   // сторона, идущая от угла k к углу k+1
    // направление стороны от угла k к k+1 (единичное) и внутренняя нормаль
    auto add = [&](double u0, double v0, double u1, double v1, double bulge, int side) {
        if (std::hypot(u1 - u0, v1 - v0) < 1e-9) return;
        out.push_back({u0, v0, u1, v1, bulge, side});
    };
    for (int k = 0; k < 4; ++k) {
        const int n = (k + 1) % 4;
        const double dx = (P[n][0] - P[k][0]), dy = (P[n][1] - P[k][1]);
        const double len = std::hypot(dx, dy), ex = dx / len, ey = dy / len;
        // отступ стороны у угла k и у угла n (вдоль стороны: по u для сторон v=const, по v для u=const)
        const bool alongU = std::fabs(ey) < 0.5;
        const double offK = alongU ? cu[k] : cv[k], offN = alongU ? cu[n] : cv[n];
        const double su = P[k][0] + ex * offK, sv = P[k][1] + ey * offK;
        const double eu = P[n][0] - ex * offN, ev = P[n][1] - ey * offN;
        // дуга стороны: стрела h на хорде c → bulge = 2h/c; обход против часовой — дуга против часовой выгибается наружу
        const double chord = std::hypot(eu - su, ev - sv);
        const double h = c.bulge[size_t(sideAfter[k])];
        if (std::fabs(h) > chord / 2 - 1e-6 && h != 0) err("дуга стороны больше половины её длины");
        add(su, sv, eu, ev, chord > 0 && h != 0 ? 2 * h / chord : 0, sideAfter[k]);
        // угол n: от конца стороны к началу следующей
        const CornerShape& s = c.corners[size_t(n)];
        const int nn = (n + 1) % 4;
        const double fx = (P[nn][0] - P[n][0]), fy = (P[nn][1] - P[n][1]);
        const double fl = std::hypot(fx, fy), gx = fx / fl, gy = fy / fl;
        const bool nextAlongU = std::fabs(gy) < 0.5;
        const double offNext = nextAlongU ? cu[n] : cv[n];
        const double tu = P[n][0] + gx * offNext, tv = P[n][1] + gy * offNext;
        if (s.kind == CornerShape::Radius && s.a > 0) {
            add(eu, ev, tu, tv, std::tan(kPi / 8), -1);   // четверть окружности против часовой
        } else if (s.kind == CornerShape::Chamfer) {
            add(eu, ev, tu, tv, 0, -1);
        } else if (s.kind == CornerShape::Notch) {
            // внутренний угол выреза: точка, сдвинутая внутрь на оба отступа
            const double iu = eu + gx * offNext, iv = ev + gy * offNext;
            add(eu, ev, iu, iv, 0, -1);
            add(iu, iv, tu, tv, 0, -1);
        }
    }
    return out;
}

double segLength(const ContourSeg& s) {
    const double c = std::hypot(s.u1 - s.u0, s.v1 - s.v0);
    if (std::fabs(s.bulge) < 1e-12) return c;
    const double theta = 4 * std::atan(std::fabs(s.bulge));
    const double r = c / (2 * std::sin(theta / 2));
    return r * theta;
}

double contourArea(const std::vector<ContourSeg>& segs) {
    double a = 0;
    for (const auto& s : segs) {
        a += (s.u0 * s.v1 - s.u1 * s.v0) / 2;   // хорды
        if (std::fabs(s.bulge) > 1e-12) {        // сегмент круга: + для дуги против часовой
            const double c = std::hypot(s.u1 - s.u0, s.v1 - s.v0);
            const double theta = 4 * std::atan(std::fabs(s.bulge));
            const double r = c / (2 * std::sin(theta / 2));
            const double seg = r * r / 2 * (theta - std::sin(theta));
            a += s.bulge > 0 ? seg : -seg;
        }
    }
    return std::fabs(a);
}

std::array<double, 4> sideLengths(const std::vector<ContourSeg>& segs) {
    std::array<double, 4> L{0, 0, 0, 0};
    for (size_t i = 0; i < segs.size(); ++i) {
        const double l = segLength(segs[i]);
        if (segs[i].side >= 0) { L[size_t(segs[i].side)] += l; continue; }
        // угол: поровну соседним сторонам (предыдущей и следующей)
        int prev = -1, next = -1;
        for (size_t k = 1; k <= segs.size() && prev < 0; ++k) prev = segs[(i + segs.size() - k) % segs.size()].side;
        for (size_t k = 1; k <= segs.size() && next < 0; ++k) next = segs[(i + k) % segs.size()].side;
        if (prev >= 0) L[size_t(prev)] += l / 2;
        if (next >= 0) L[size_t(next)] += l / 2;
    }
    return L;
}

namespace {
void neighbours(const std::vector<ContourSeg>& segs, size_t i, int& prev, int& next) {
    prev = next = -1;
    for (size_t k = 1; k <= segs.size() && prev < 0; ++k) prev = segs[(i + segs.size() - k) % segs.size()].side;
    for (size_t k = 1; k <= segs.size() && next < 0; ++k) next = segs[(i + k) % segs.size()].side;
}
}  // namespace

int segmentEdgeSide(const std::vector<ContourSeg>& segs, size_t i, const std::array<bool, 4>& edged) {
    const int s = segs[i].side;
    if (s >= 0) return edged[size_t(s)] ? s : -1;
    int prev, next;
    neighbours(segs, i, prev, next);
    if (prev >= 0 && edged[size_t(prev)]) return prev;
    if (next >= 0 && edged[size_t(next)]) return next;
    return -1;
}

std::array<double, 4> edgeLengths(const std::vector<ContourSeg>& segs, const std::array<bool, 4>& edged) {
    std::array<double, 4> out{0, 0, 0, 0};
    for (size_t i = 0; i < segs.size(); ++i) {
        const double l = segLength(segs[i]);
        if (segs[i].side >= 0) { if (edged[size_t(segs[i].side)]) out[size_t(segs[i].side)] += l; continue; }
        int prev, next;
        neighbours(segs, i, prev, next);
        const bool ep = prev >= 0 && edged[size_t(prev)], en = next >= 0 && edged[size_t(next)];
        if (ep && en) { out[size_t(prev)] += l / 2; out[size_t(next)] += l / 2; }
        else if (ep) out[size_t(prev)] += l;
        else if (en) out[size_t(next)] += l;
    }
    return out;
}

std::vector<std::pair<double, double>> contourPolyline(const std::vector<ContourSeg>& segs) {
    std::vector<std::pair<double, double>> pts;
    for (const auto& s : segs) {
        pts.push_back({s.u0, s.v0});
        if (std::fabs(s.bulge) < 1e-12) continue;
        const double c = std::hypot(s.u1 - s.u0, s.v1 - s.v0);
        const double theta = 4 * std::atan(s.bulge);   // со знаком
        const double r = c / (2 * std::sin(std::fabs(theta) / 2));
        // центр: от середины хорды по нормали
        const double mx = (s.u0 + s.u1) / 2, my = (s.v0 + s.v1) / 2;
        const double nx = -(s.v1 - s.v0) / c, ny = (s.u1 - s.u0) / c;   // влево от направления
        const double d = r * std::cos(std::fabs(theta) / 2) * (s.bulge > 0 ? 1 : -1) * (std::fabs(theta) > kPi ? -1 : 1);
        const double cx = mx + nx * d, cy = my + ny * d;
        const double a0 = std::atan2(s.v0 - cy, s.u0 - cx);
        const int n = std::max(2, int(std::fabs(theta) / (kPi / 36)));
        for (int i = 1; i < n; ++i) {
            const double a = a0 + theta * i / n;
            pts.push_back({cx + r * std::cos(a), cy + r * std::sin(a)});
        }
    }
    return pts;
}

std::pair<double, double> arcMidpoint(const ContourSeg& s) {
    const double mx = (s.u0 + s.u1) / 2, my = (s.v0 + s.v1) / 2;
    if (std::fabs(s.bulge) < 1e-12) return {mx, my};
    const double c = std::hypot(s.u1 - s.u0, s.v1 - s.v0);
    const double h = s.bulge * c / 2;   // стрела со знаком: > 0 — вправо от направления
    const double rx = (s.v1 - s.v0) / c, ry = -(s.u1 - s.u0) / c;   // правая нормаль
    return {mx + rx * h, my + ry * h};
}

std::string contourText(const PartContour& c) {
    std::string out;
    static const char* kn[] = {"", "R", "фаска ", "вырез "};
    for (int k = 0; k < 4; ++k) {
        const auto& s = c.corners[size_t(k)];
        if (s.kind == CornerShape::Square) continue;
        if (!out.empty()) out += ", ";
        char b[64];
        if (s.kind == CornerShape::Radius) std::snprintf(b, sizeof b, "R%g", s.a);
        else std::snprintf(b, sizeof b, "%s%g×%g", kn[int(s.kind)], s.a, s.b > 0 ? s.b : s.a);
        out += b;
        out += " (угол " + std::to_string(k + 1) + ")";
    }
    for (int k = 0; k < 4; ++k)
        if (c.bulge[size_t(k)] != 0) {
            if (!out.empty()) out += ", ";
            char b[48];
            std::snprintf(b, sizeof b, "дуга %g", c.bulge[size_t(k)]);
            out += b;
        }
    return out;
}

}  // namespace f3d
