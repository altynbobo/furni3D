#include "drawing/PartDrawing.h"

#include "drawing/SheetPen.h"
#include "furniture/Contour.h"
#include "furniture/CabinetGenerator.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace f3d {
namespace {

std::string fmt(double v) {
    char b[32];
    if (std::fabs(v - std::round(v)) < 0.05) std::snprintf(b, sizeof b, "%.0f", v);
    else std::snprintf(b, sizeof b, "%.1f", v);
    std::string s = b;
    for (auto& c : s) if (c == '.') c = ',';
    return s;
}

const char* faceTitle(PartFace f) {
    switch (f) {
        case PartFace::A: return "пласть A";
        case PartFace::B: return "пласть B";
        case PartFace::UMin: return "торец лев.";
        case PartFace::UMax: return "торец прав.";
        case PartFace::VMin: return "торец ниж.";
        case PartFace::VMax: return "торец верх.";
    }
    return "";
}

int faceOrder(PartFace f) { return int(f); }

// координаты отверстия в системе «база — левый нижний угол пласти A»: (X вдоль длины, Y вдоль ширины, Z — по толщине)
void holeXYZ(const Part& p, const Operation& o, double& x, double& y, double& z) {
    switch (o.face) {
        case PartFace::A: case PartFace::B: x = o.p1; y = o.p2; z = 0; break;
        case PartFace::UMin: x = 0; y = o.p1; z = o.p2; break;
        case PartFace::UMax: x = p.length; y = o.p1; z = o.p2; break;
        case PartFace::VMin: x = o.p1; y = 0; z = o.p2; break;
        case PartFace::VMax: x = o.p1; y = p.width; z = o.p2; break;
    }
}

}  // namespace

PartDrawing makePartDrawing(const Project& prj, const Part& part, const DrawingInfo& info) {
    PartDrawing d;
    d.title = part.name + (info.assemblyName.empty() ? "" : " — " + info.assemblyName);

    // ---------- таблица отверстий и пазов ----------
    std::vector<const Operation*> ops;
    for (const auto& o : part.ops) ops.push_back(&o);
    std::stable_sort(ops.begin(), ops.end(), [&](const Operation* a, const Operation* b) {
        if (a->type != b->type) return a->type == OpType::Hole;
        if (faceOrder(a->face) != faceOrder(b->face)) return faceOrder(a->face) < faceOrder(b->face);
        double ax, ay, az, bx, by, bz;
        holeXYZ(part, *a, ax, ay, az);
        holeXYZ(part, *b, bx, by, bz);
        if (std::fabs(ax - bx) > 0.05) return ax < bx;
        return ay < by;
    });
    std::vector<int> number(part.ops.size(), 0);
    for (size_t i = 0; i < ops.size(); ++i) {
        const Operation& o = *ops[i];
        HoleRow r;
        r.number = int(i) + 1;
        r.face = faceTitle(o.face);
        r.purpose = o.purpose;
        if (o.type == OpType::Hole) {
            double z;
            holeXYZ(part, o, r.x, r.y, z);
            r.kind = "отв.";
            r.size = "Ø" + fmt(o.diameter) + (o.through ? " сквозн." : " × " + fmt(o.depth));
            if (o.face != PartFace::A && o.face != PartFace::B) r.size += ", Z " + fmt(z);
        } else {
            r.kind = "паз";
            r.x = o.alongU ? o.start : o.offset - o.width / 2;
            r.y = o.alongU ? o.offset - o.width / 2 : o.start;
            r.size = fmt(o.width) + " × " + fmt(o.depth) + ", L " + fmt(o.end - o.start);
        }
        d.rows.push_back(r);
        number[size_t(ops[i] - part.ops.data())] = r.number;
    }

    // ---------- масштаб ----------
    const double L = part.length, W = part.width, T = part.thickness;
    const double regionX0 = 25, regionX1 = 192, regionY0 = 10, regionY1 = 196;
    const double gap = 7, dimSpace = 13;
    const double stdScales[] = {1, 2, 2.5, 4, 5, 10, 15, 20, 25, 40, 50, 75, 100};
    double s = 1.0 / 100;
    for (double k : stdScales) {
        const double sc = 1.0 / k;
        const double needW = L * sc + 2 * (gap + std::max(T * sc, 1.5)) + dimSpace + 4;
        const double needH = W * sc + 2 * (gap + std::max(T * sc, 1.5)) + dimSpace + 8;
        if (needW <= regionX1 - regionX0 && needH <= regionY1 - regionY0) { s = sc; break; }
    }
    d.scaleDen = int(std::lround(1.0 / s));
    const double t = std::max(T * s, 1.5);  // толщина торца на бумаге (не тоньше 1,5 мм — иначе не видно)

    const double tableX = 197, tableW = 95;
    const int rowsPerBlock = 33;
    const int firstPageRows = rowsPerBlock;
    const int restRows = std::max(0, int(d.rows.size()) - firstPageRows);
    const int extraSheets = (restRows + 3 * rowsPerBlock - 1) / (3 * rowsPerBlock);
    const int nSheets = 1 + extraSheets;

    auto drawFrameAndTitle = [&](Sheet& sh, int sheetNo) {
        Pen pen{sh};
        pen.rect(20, 5, 292, 205, LineStyle::Frame);
        // штамп
        const double x0 = 197, x1 = 292, y0 = 5, y1 = 52;
        pen.rect(x0, y0, x1, y1, LineStyle::Frame);
        pen.text(x0 + 2, y1 - 1.6, 3.5, part.name, 0, 2);
        double y = y1 - 10.5;
        auto row = [&](const std::string& k, const std::string& v) {
            pen.line(x0, y + 3.3, x1, y + 3.3, LineStyle::Thin);
            pen.text(x0 + 2, y, 2.3, k, 0, 0);
            pen.text(x0 + 24, y, 2.3, v, 0, 0);
            y -= 4.6;
        };
        const Material* m = prj.material(part.materialId);
        row("Изделие", info.assemblyName.empty() ? "—" : info.assemblyName);
        row("Материал", m ? m->name : "—");
        row("Размер", fmt(L) + " × " + fmt(W) + " × " + fmt(T) + " мм");
        const CutSize cs = cutSize(prj, part);
        row("Заготовка", fmt(cs.length) + " × " + fmt(cs.width) + " мм (без кромки)");
        {
            static const char* side[] = {"лев.", "прав.", "ниж.", "верх."};
            std::string e;
            for (int i = 0; i < 4; ++i)
                if (!part.edges[size_t(i)].empty()) {
                    const EdgeBand* eb = prj.edge(part.edges[size_t(i)]);
                    if (!e.empty()) e += ", ";
                    e += std::string(side[i]) + " " + (eb ? fmt(eb->thickness) : "?");
                }
            row("Кромка", e.empty() ? "нет" : e + " мм");
        }
        const Material* gm = prj.material(part.materialId);
        row("Текстура", !(gm && gm->hasGrain) ? "без направления"
                                               : part.grainAlongLength ? "вдоль длины (" + fmt(L) + ")" : "вдоль ширины (" + fmt(W) + ")");
        pen.line(x0, y + 3.3, x1, y + 3.3, LineStyle::Thin);
        pen.text(x0 + 2, y, 2.3, "Масштаб 1:" + std::to_string(d.scaleDen), 0, 0);
        pen.text(x0 + 36, y, 2.3, "Лист " + std::to_string(sheetNo) + " из " + std::to_string(nSheets), 0, 0);
        pen.text(x1 - 2, y, 2.3, info.date, 2, 0);
        pen.text(x0 + 2, 6.2, 2, (info.projectName.empty() ? std::string() : info.projectName + " · ") + "Furni3D", 0, 0);
    };

    auto drawTable = [&](Sheet& sh, double x, double yTop, int from, int count) {
        Pen pen{sh};
        const double cw[] = {7, 14, 14, 21, 17, 22};
        const char* hdr[] = {"№", "X", "Y", "Размер", "Грань", "Назнач."};
        const double rh = 4.3;
        double cx = x;
        pen.rect(x, yTop - rh * (count + 1), x + tableW, yTop, LineStyle::Thin);
        for (int c = 0; c < 6; ++c) {
            pen.text(cx + cw[c] / 2, yTop - rh / 2, 2.2, hdr[c], 1, 1);
            if (c > 0) pen.line(cx, yTop, cx, yTop - rh * (count + 1), LineStyle::Thin);
            cx += cw[c];
        }
        for (int i = 0; i < count; ++i) {
            const HoleRow& r = d.rows[size_t(from + i)];
            const double yy = yTop - rh * (i + 1);
            pen.line(x, yy, x + tableW, yy, LineStyle::Thin);
            const std::string cells[] = {std::to_string(r.number), fmt(r.x), fmt(r.y), r.kind == "паз" ? "паз " + r.size : r.size,
                                         r.face, r.purpose};
            cx = x;
            for (int c = 0; c < 6; ++c) {
                std::string v = cells[c];
                // обрезка по символам UTF-8 (средняя ширина знака при высоте 2 мм — около 1,45 мм)
                const size_t maxChars = size_t((cw[c] - 1.5) / 1.6);
                size_t chars = 0, i2 = 0;
                while (i2 < v.size() && chars < maxChars) { i2 += (v[i2] & 0x80) ? ((v[i2] & 0xE0) == 0xC0 ? 2 : 3) : 1; ++chars; }
                if (i2 < v.size()) {
                    size_t cut = 0, k2 = 0;  // на символ короче — место под «…»
                    while (k2 + 1 < chars) { cut += (v[cut] & 0x80) ? ((v[cut] & 0xE0) == 0xC0 ? 2 : 3) : 1; ++k2; }
                    v = v.substr(0, cut) + "…";
                }
                pen.text(c <= 2 ? cx + cw[c] - 1 : cx + 1, yy - rh / 2, 2.0, v, c <= 2 ? 2 : 0, 1);
                cx += cw[c];
            }
        }
    };

    // ---------- лист 1: виды ----------
    Sheet sh1;
    drawFrameAndTitle(sh1, 1);
    Pen pen{sh1};
    // положение главного вида: по центру области с учётом места под размеры слева и снизу
    const double blockW = L * s + 2 * (gap + t), blockH = W * s + 2 * (gap + t);
    const double ox = regionX0 + dimSpace + std::max(0.0, (regionX1 - regionX0 - dimSpace - blockW) / 2) + gap + t;
    const double oy = regionY0 + dimSpace + std::max(0.0, (regionY1 - regionY0 - dimSpace - 6 - blockH) / 2) + gap + t;
    auto X = [&](double u) { return ox + u * s; };
    auto Y = [&](double v) { return oy + v * s; };

    // главный вид — пласть A
    std::string shapeErr;
    const auto segs = part.contour.empty() ? std::vector<ContourSeg>{} : contourSegments(part.contour, L, W, &shapeErr);
    const bool shaped = !segs.empty() && shapeErr.empty();
    if (!shaped) pen.rect(X(0), Y(0), X(L), Y(W), LineStyle::Contour);
    else {
        // фигурная деталь: контур, заготовка — тонким прямоугольником
        const auto pts = contourPolyline(segs);
        for (size_t i = 0; i < pts.size(); ++i) {
            const auto& a0 = pts[i];
            const auto& a1 = pts[(i + 1) % pts.size()];
            pen.line(X(a0.first), Y(a0.second), X(a1.first), Y(a1.second), LineStyle::Contour);
        }
        pen.rect(X(0), Y(0), X(L), Y(W), LineStyle::Thin);
        // подписи углов и дуг
        for (int k = 0; k < 4; ++k) {
            const auto& c = part.contour.corners[size_t(k)];
            if (c.kind == CornerShape::Square) continue;
            const double cu = (k == 1 || k == 2) ? L : 0, cv = (k >= 2) ? W : 0;
            const double du = cu > 0 ? -1 : 1, dv = cv > 0 ? -1 : 1;
            char b[48];
            if (c.kind == CornerShape::Radius) std::snprintf(b, sizeof b, "R%g", c.a);
            else if (c.kind == CornerShape::Chamfer) std::snprintf(b, sizeof b, "%g×%g", c.a, c.b > 0 ? c.b : c.a);
            else std::snprintf(b, sizeof b, "вырез %g×%g", c.a, c.b > 0 ? c.b : c.a);
            // подпись — у середины угла, внутри детали (у выреза — в вырезанной части)
            double tu, tv;
            if (c.kind == CornerShape::Radius) {
                const double k45 = c.a * (1 - std::sqrt(0.5));
                tu = cu + du * (k45 + 4 / s); tv = cv + dv * (k45 + 4 / s);
            } else if (c.kind == CornerShape::Chamfer) {
                const double bb = c.b > 0 ? c.b : c.a;
                tu = cu + du * (c.a / 2 + 4 / s); tv = cv + dv * (bb / 2 + 4 / s);
            } else {   // вырез: подпись на теле детали рядом с вырезом
                const double bb = c.b > 0 ? c.b : c.a;
                tu = cu + du * (c.a + 2 / s); tv = cv + dv * bb / 2;
                pen.text(X(tu), Y(tv), 2.2, b, du > 0 ? 0 : 2, 1);
                continue;
            }
            pen.text(X(tu), Y(tv), 2.2, b, 1, 1);
        }
        for (const auto& sg : segs)
            if (sg.side >= 0 && std::fabs(sg.bulge) > 1e-12) {
                const auto m = arcMidpoint(sg);
                char b[48];
                std::snprintf(b, sizeof b, "дуга f=%g", part.contour.bulge[size_t(sg.side)]);
                pen.text(X(m.first), Y(m.second) + (m.second > W / 2 ? 2.5 : -2.5), 2.2, b, 1, 1);
            }
    }
    // ус: линия начала скоса на пласти A (видима, если короткая — A; иначе штриховая) и подпись
    for (int k = 0; k < 4; ++k) {
        const double d = part.bevel[size_t(k)];
        if (d <= 0) continue;
        const LineStyle st = part.bevelShortA[size_t(k)] ? LineStyle::Thin : LineStyle::Hidden;
        char b[48];
        std::snprintf(b, sizeof b, "ус %g", std::round(std::atan2(part.thickness, d) * 180 / M_PI));
        if (k < 2) {
            const double u = k == 0 ? d : L - d;
            pen.line(X(u), Y(0), X(u), Y(W), st);
            pen.text(X(u) + (k == 0 ? 1.5 : -1.5), Y(W / 2), 2.2, std::string(b) + "°", k == 0 ? 0 : 2, 1, 90);
        } else {
            const double v = k == 2 ? d : W - d;
            pen.line(X(0), Y(v), X(L), Y(v), st);
            pen.text(X(L / 2), Y(v) + (k == 2 ? 1.5 : -1.5), 2.2, std::string(b) + "°", 1, k == 2 ? 0 : 2);
        }
    }
    pen.text(X(0), Y(W) + gap + t + 1.5, 2.5, "Пласть A", 0, 0);
    // базовый угол
    pen.line(X(0) - 1.5, Y(0) - 1.5, X(0) + 3, Y(0) - 1.5, LineStyle::Thin);
    pen.text(X(0) - 1.5, Y(0) - 2.2, 2, "0", 2, 2);
    // кромка — толстая линия вдоль кромкованного торца снаружи
    const double eo = 0.9;
    if (!shaped) {
        if (!part.edges[0].empty()) pen.line(X(0) - eo, Y(0), X(0) - eo, Y(W), LineStyle::Edge);
        if (!part.edges[1].empty()) pen.line(X(L) + eo, Y(0), X(L) + eo, Y(W), LineStyle::Edge);
        if (!part.edges[2].empty()) pen.line(X(0), Y(0) - eo, X(L), Y(0) - eo, LineStyle::Edge);
        if (!part.edges[3].empty()) pen.line(X(0), Y(W) + eo, X(L), Y(W) + eo, LineStyle::Edge);
    } else {
        // кромка по контуру: участок стороны и прилегающие скругления/скосы — по кромке этой стороны
        std::array<bool, 4> edged;
        for (int k = 0; k < 4; ++k) edged[size_t(k)] = !part.edges[size_t(k)].empty();
        for (size_t i = 0; i < segs.size(); ++i) {
            if (segmentEdgeSide(segs, i, edged) < 0) continue;
            std::vector<ContourSeg> one{segs[i]};
            auto pts = contourPolyline(one);
            pts.push_back({segs[i].u1, segs[i].v1});
            for (size_t k = 0; k + 1 < pts.size(); ++k) {
                const double du = pts[k + 1].first - pts[k].first, dv = pts[k + 1].second - pts[k].second;
                const double l = std::hypot(du, dv);
                if (l < 1e-9) continue;
                const double nx = dv / l * eo, ny = -du / l * eo;   // наружу (обход против часовой)
                pen.line(X(pts[k].first) + nx, Y(pts[k].second) + ny, X(pts[k + 1].first) + nx, Y(pts[k + 1].second) + ny, LineStyle::Edge);
            }
        }
    }

    // торцы: снизу (VMin), сверху (VMax), слева (UMin), справа (UMax)
    const double yB0 = Y(0) - gap - t, yT0 = Y(W) + gap, xL0 = X(0) - gap - t, xR0 = X(L) + gap;
    pen.rect(X(0), yB0, X(L), yB0 + t, LineStyle::Contour);
    pen.rect(X(0), yT0, X(L), yT0 + t, LineStyle::Contour);
    pen.rect(xL0, Y(0), xL0 + t, Y(W), LineStyle::Contour);
    pen.rect(xR0, Y(0), xR0 + t, Y(W), LineStyle::Contour);
    // направление текстуры — стрелка над верхним торцом, правее подписи вида (только у материалов с рисунком)
    const Material* grainMat = prj.material(part.materialId);
    if (grainMat && grainMat->hasGrain) {
        const double ax = std::max(X(0) + 20, X(L) - 30), ay = yT0 + t + 3;
        if (part.grainAlongLength) {
            pen.line(ax, ay, ax + 16, ay, LineStyle::Thin);
            pen.arrow(ax + 16, ay, 1, 0);
            pen.arrow(ax, ay, -1, 0);
        } else {
            pen.line(ax + 8, ay - 1, ax + 8, ay + 7, LineStyle::Thin);
            pen.arrow(ax + 8, ay + 7, 0, 1);
            pen.arrow(ax + 8, ay - 1, 0, -1);
        }
        pen.text(ax + 18, ay, 2, "текстура", 0, 1);
    }

    // габаритные размеры
    pen.dimH(X(0), X(L), yB0, yB0 - 8, fmt(L));
    pen.dimV(Y(0), Y(W), xL0, xL0 - 8, fmt(W));
    pen.dimH(xR0, xR0 + t, Y(0), Y(0) - 5, fmt(T));  // толщина — под правым торцом

    // отверстия и пазы
    std::vector<std::pair<double, double>> labels;
    auto label = [&](double x, double y, int n) {
        const double lx = x + 1.2, ly = y + 1.2;
        for (auto& [px, py] : labels)
            if (std::fabs(px - lx) < 3.2 && std::fabs(py - ly) < 2.4) return;  // не налезать на соседние номера
        labels.push_back({lx, ly});
        pen.text(lx, ly, 1.8, std::to_string(n), 0, 0);
    };
    auto hole = [&](double cx, double cy, double dia, bool hidden, bool through) {
        const double r = std::max(dia * s / 2, 0.4);
        pen.circle(cx, cy, r, hidden ? LineStyle::Hidden : LineStyle::Contour);
        const double a = r + 0.8;
        pen.line(cx - a, cy, cx + a, cy, LineStyle::Axis);
        pen.line(cx, cy - a, cx, cy + a, LineStyle::Axis);
        if (through && r > 1) {
            const double q = r * 0.7;
            pen.line(cx - q, cy - q, cx + q, cy + q, LineStyle::Thin);
        }
    };
    for (size_t i = 0; i < part.ops.size(); ++i) {
        const Operation& o = part.ops[i];
        const int n = number[i];
        if (o.type == OpType::Hole) {
            switch (o.face) {
                case PartFace::A: case PartFace::B:
                    hole(X(o.p1), Y(o.p2), o.diameter, o.face == PartFace::B && !o.through, o.through);
                    label(X(o.p1), Y(o.p2), n);
                    break;
                case PartFace::VMin: case PartFace::VMax: {
                    const double yy = (o.face == PartFace::VMin ? yB0 : yT0) + std::clamp(o.p2 * s, 0.0, t);
                    hole(X(o.p1), yy, o.diameter, false, false);
                    label(X(o.p1), o.face == PartFace::VMin ? yB0 - 3 : yT0 + t + 0.3, n);
                    // глубина — скрытыми линиями в главном виде
                    const double dep = o.depth * s, r = o.diameter * s / 2;
                    const double y0 = o.face == PartFace::VMin ? Y(0) : Y(W), sg = o.face == PartFace::VMin ? 1 : -1;
                    pen.line(X(o.p1) - r, y0, X(o.p1) - r, y0 + sg * dep, LineStyle::Hidden);
                    pen.line(X(o.p1) + r, y0, X(o.p1) + r, y0 + sg * dep, LineStyle::Hidden);
                    break;
                }
                case PartFace::UMin: case PartFace::UMax: {
                    const double xx = (o.face == PartFace::UMin ? xL0 : xR0) + std::clamp(o.p2 * s, 0.0, t);
                    hole(xx, Y(o.p1), o.diameter, false, false);
                    label(o.face == PartFace::UMin ? xL0 - 4 : xR0 + t + 0.3, Y(o.p1), n);
                    const double dep = o.depth * s, r = o.diameter * s / 2;
                    const double x0 = o.face == PartFace::UMin ? X(0) : X(L), sg = o.face == PartFace::UMin ? 1 : -1;
                    pen.line(x0, Y(o.p1) - r, x0 + sg * dep, Y(o.p1) - r, LineStyle::Hidden);
                    pen.line(x0, Y(o.p1) + r, x0 + sg * dep, Y(o.p1) + r, LineStyle::Hidden);
                    break;
                }
            }
        } else {
            const LineStyle st = o.face == PartFace::B ? LineStyle::Hidden : LineStyle::Thin;
            if (o.alongU) pen.rect(X(o.start), Y(o.offset - o.width / 2), X(o.end), Y(o.offset + o.width / 2), st);
            else pen.rect(X(o.offset - o.width / 2), Y(o.start), X(o.offset + o.width / 2), Y(o.end), st);
            label(o.alongU ? X(o.start) : X(o.offset + o.width / 2), o.alongU ? Y(o.offset + o.width / 2) : Y(o.start), n);
        }
    }

    // таблица на первом листе — справа над штампом
    const int firstCount = std::min(int(d.rows.size()), firstPageRows);
    if (firstCount > 0) {
        pen.text(tableX, 202, 2.5, "Отверстия и пазы (от угла «0», мм)", 0, 2);
        drawTable(sh1, tableX, 197, 0, firstCount);
    } else {
        pen.text(tableX, 197, 2.5, "Отверстий и пазов нет", 0, 2);
    }
    if (!d.rows.empty()) {
        pen.text(regionX0, 6.5, 2, "Скрытые линии — отверстия с обратной стороны (пласть B) и глубина торцевых отверстий.", 0, 0);
    }
    d.sheets.push_back(std::move(sh1));

    // продолжение таблицы
    int from = firstCount;
    for (int k = 0; k < extraSheets; ++k) {
        Sheet sh;
        drawFrameAndTitle(sh, k + 2);
        Pen p2{sh};
        p2.text(25, 202, 2.5, "Отверстия и пазы — продолжение", 0, 2);
        for (double bx : {25.0, 112.0, 197.0}) {
            const double top = bx == 197.0 ? 197 : 197;
            const int cnt = std::min(rowsPerBlock, int(d.rows.size()) - from);
            if (cnt <= 0) break;
            drawTable(sh, bx, top, from, cnt);
            from += cnt;
        }
        d.sheets.push_back(std::move(sh));
    }
    return d;
}

// ---------- DXF ----------
namespace {

// UTF-8 → CP1251 для кириллицы; Ø → %%c (знак диаметра в DXF)
std::string toDxfText(const std::string& u) {
    std::string out;
    for (size_t i = 0; i < u.size();) {
        unsigned char c = u[i];
        unsigned cp = c;
        size_t n = 1;
        if (c >= 0xF0) { cp = ((c & 0x07u) << 18) | ((u[i + 1] & 0x3Fu) << 12) | ((u[i + 2] & 0x3Fu) << 6) | (u[i + 3] & 0x3Fu); n = 4; }
        else if (c >= 0xE0) { cp = ((c & 0x0Fu) << 12) | ((u[i + 1] & 0x3Fu) << 6) | (u[i + 2] & 0x3Fu); n = 3; }
        else if (c >= 0xC0) { cp = ((c & 0x1Fu) << 6) | (u[i + 1] & 0x3Fu); n = 2; }
        i += n;
        if (cp < 0x80) out += char(cp);
        else if (cp >= 0x410 && cp <= 0x44F) out += char(0xC0 + (cp - 0x410));
        else if (cp == 0x401) out += char(0xA8);
        else if (cp == 0x451) out += char(0xB8);
        else if (cp == 0xD8 || cp == 0x2300) out += "%%c";
        else if (cp == 0xD7) out += 'x';
        else if (cp == 0xAB || cp == 0xBB) out += '"';
        else if (cp == 0x2014 || cp == 0x2013) out += '-';
        else if (cp == 0xB7) out += char(0xB7);
        else if (cp == 0x2026) out += "...";
        else out += '?';
    }
    return out;
}

const char* layerOf(LineStyle s) {
    switch (s) {
        case LineStyle::Contour: return "CONTOUR";
        case LineStyle::Thin: return "THIN";
        case LineStyle::Hidden: return "HIDDEN";
        case LineStyle::Axis: return "AXIS";
        case LineStyle::Edge: return "EDGE";
        case LineStyle::Frame: return "FRAME";
    }
    return "0";
}

}  // namespace

std::string sheetToDxf(const Sheet& s, double f) {
    std::ostringstream o;
    o.setf(std::ios::fixed);
    o.precision(3);
    auto g = [&](int code, const auto& v) { o << code << "\n" << v << "\n"; };
    g(0, "SECTION"); g(2, "HEADER");
    g(9, "$ACADVER"); g(1, "AC1009");
    g(9, "$DWGCODEPAGE"); g(3, "ANSI_1251");
    g(9, "$INSUNITS"); g(70, 4);
    g(0, "ENDSEC");
    g(0, "SECTION"); g(2, "TABLES");
    g(0, "TABLE"); g(2, "LTYPE"); g(70, 3);
    g(0, "LTYPE"); g(2, "CONTINUOUS"); g(70, 0); g(3, "Solid"); g(72, 65); g(73, 0); g(40, 0.0);
    g(0, "LTYPE"); g(2, "DASHED"); g(70, 0); g(3, "__ __"); g(72, 65); g(73, 2); g(40, 4.0 * f / 4); g(49, 3.0 * f / 4); g(49, -1.0 * f / 4);
    g(0, "LTYPE"); g(2, "CENTER"); g(70, 0); g(3, "__ . __"); g(72, 65); g(73, 4); g(40, 10.0 * f / 4);
    g(49, 7.0 * f / 4); g(49, -1.0 * f / 4); g(49, 1.0 * f / 4); g(49, -1.0 * f / 4);
    g(0, "ENDTAB");
    g(0, "TABLE"); g(2, "LAYER"); g(70, 6);
    struct L { const char* n; int color; const char* lt; };
    for (const L& l : {L{"CONTOUR", 7, "CONTINUOUS"}, L{"THIN", 8, "CONTINUOUS"}, L{"HIDDEN", 8, "DASHED"}, L{"AXIS", 1, "CENTER"},
                       L{"EDGE", 4, "CONTINUOUS"}, L{"FRAME", 7, "CONTINUOUS"}}) {
        g(0, "LAYER"); g(2, l.n); g(70, 0); g(62, l.color); g(6, l.lt);
    }
    g(0, "ENDTAB");
    g(0, "ENDSEC");
    g(0, "SECTION"); g(2, "ENTITIES");
    for (const auto& l : s.lines) {
        g(0, "LINE"); g(8, layerOf(l.style));
        g(10, l.x1 * f); g(20, l.y1 * f); g(30, 0.0); g(11, l.x2 * f); g(21, l.y2 * f); g(31, 0.0);
    }
    for (const auto& c : s.circles) {
        g(0, "CIRCLE"); g(8, layerOf(c.style)); g(10, c.cx * f); g(20, c.cy * f); g(30, 0.0); g(40, c.r * f);
    }
    for (const auto& t : s.texts) {
        g(0, "TEXT"); g(8, "TEXT");
        g(10, t.x * f); g(20, t.y * f); g(30, 0.0); g(40, t.h * f); g(1, toDxfText(t.text));
        if (t.angle != 0) g(50, t.angle);
        if (t.halign != 0 || t.valign != 0) {
            g(72, t.halign); g(73, t.valign == 0 ? 1 : t.valign == 1 ? 2 : 3);
            g(11, t.x * f); g(21, t.y * f); g(31, 0.0);
        }
    }
    g(0, "ENDSEC");
    g(0, "EOF");
    return o.str();
}

}  // namespace f3d
