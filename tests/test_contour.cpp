// Фигурные детали: контур из углов (радиус, фаска, вырез) и дуг сторон — площадь, кромка по сторонам, ошибки.
#include <cmath>

#include "TestUtil.h"
#include "furniture/Contour.h"
#include "furniture/CabinetGenerator.h"
#include "furniture/PartTransform.h"
#include "furniture/Checks.h"
#include "io/ProjectFile.h"
#include "io/Specification.h"

using namespace f3d;

int main() {
    const double L = 800, W = 400, pi = 3.14159265358979323846;
    // прямоугольник
    {
        PartContour c;
        auto s = contourSegments(c, L, W);
        CHECK(s.size() == 4);
        CHECK_NEAR(contourArea(s), L * W, 1e-6);
        auto sl = sideLengths(s);
        CHECK_NEAR(sl[0], W, 1e-9); CHECK_NEAR(sl[1], W, 1e-9); CHECK_NEAR(sl[2], L, 1e-9); CHECK_NEAR(sl[3], L, 1e-9);
    }
    // радиус 50 в углу 2 (L, W)
    {
        PartContour c;
        c.corners[2] = {CornerShape::Radius, 50, 0};
        std::string e;
        auto s = contourSegments(c, L, W, &e);
        CHECK(e.empty());
        CHECK_NEAR(contourArea(s), L * W - (50 * 50 - pi * 50 * 50 / 4), 1e-6);
        auto sl = sideLengths(s);
        const double arc = pi * 50 / 2;
        CHECK_NEAR(sl[1], W - 50 + arc / 2, 1e-6);
        CHECK_NEAR(sl[3], L - 50 + arc / 2, 1e-6);
        CHECK_NEAR(sl[0] + sl[1] + sl[2] + sl[3], 2 * (L + W) - 100 + arc, 1e-6);
        // точки обхода на дуге — на окружности радиуса 50 с центром (L−50, W−50)
        for (const auto& [u, v] : contourPolyline(s))
            if (u > L - 50 + 1e-6 && v > W - 50 + 1e-6) CHECK_NEAR(std::hypot(u - (L - 50), v - (W - 50)), 50, 1e-6);
    }
    // фаска 30×20 в углу 0, вырез 100×80 в углу 1 (под цоколь)
    {
        PartContour c;
        c.corners[0] = {CornerShape::Chamfer, 30, 20};
        c.corners[1] = {CornerShape::Notch, 100, 80};
        auto s = contourSegments(c, L, W);
        CHECK_NEAR(contourArea(s), L * W - 30 * 20 / 2 - 100 * 80, 1e-6);
        CHECK(contourText(c).find("вырез 100×80") != std::string::npos);
        // кромка: фаска угла 0 между Ш1 (без кромки) и Д1 (с кромкой) — целиком лентой Д1
        const auto el = edgeLengths(s, {false, false, true, false});
        CHECK_NEAR(el[2], (L - 30 - 100) + std::hypot(30, 20) + 100 + 80, 1e-6);   // и стенки выреза у Д1
        CHECK_NEAR(el[0] + el[1] + el[3], 0, 1e-9);
        // обе соседние кромкованы — пополам
        const auto e2 = edgeLengths(s, {true, false, true, false});
        CHECK_NEAR(e2[0], (W - 20) + std::hypot(30, 20) / 2, 1e-6);
    }
    // дуга стороны v = 0: выпуклая наружу, стрела 40 — площадь больше на сегмент
    {
        PartContour c;
        c.bulge[2] = 40;
        auto s = contourSegments(c, L, W);
        const double h = 40, ch = L, r = (ch * ch / 4 + h * h) / (2 * h), th = 2 * std::asin(ch / 2 / r);
        const double seg = r * r / 2 * (th - std::sin(th));
        CHECK_NEAR(contourArea(s), L * W + seg, 1e-6);
        CHECK_NEAR(sideLengths(s)[2], r * th, 1e-6);
        // середина дуги — снаружи детали (v < 0)
        for (const auto& x : s) if (x.side == 2) CHECK_NEAR(arcMidpoint(x).second, -40, 1e-6);
        PartContour cc;
        cc.bulge[2] = -40;   // вогнутая
        CHECK_NEAR(contourArea(contourSegments(cc, L, W)), L * W - seg, 1e-6);
    }
    // не помещается — понятная ошибка
    {
        PartContour c;
        c.corners[0] = {CornerShape::Radius, 300, 0};
        c.corners[3] = {CornerShape::Radius, 300, 0};
        std::string e;
        contourSegments(c, L, W, &e);
        CHECK(!e.empty());
    }
    // поворот на 90° вокруг оси толщины: длина ↔ ширина, вырез в углу 1 переходит в другой угол и меняет a ↔ b
    {
        CustomPart c;
        c.orient = PanelOrient::Horizontal;
        c.length = 800; c.width = 400;
        c.contour.corners[0] = {CornerShape::Notch, 100, 60};
        c.contour.bulge[2] = 30;
        c.edges = {"", "", "E", ""};
        rotateCustom(c, 16, 2, 1);
        CHECK_NEAR(c.length, 400, 1e-6);
        CHECK_NEAR(c.width, 800, 1e-6);
        int notches = 0, k0 = -1;
        for (int k = 0; k < 4; ++k) if (c.contour.corners[size_t(k)].kind == CornerShape::Notch) { ++notches; k0 = k; }
        CHECK(notches == 1);
        if (k0 >= 0) { CHECK_NEAR(c.contour.corners[size_t(k0)].a, 60, 1e-9); CHECK_NEAR(c.contour.corners[size_t(k0)].b, 100, 1e-9); }
        // дуга и кромка ушли на одну и ту же торцевую сторону (теперь короткую — u = 0 или u = L)
        int arcSide = -1;
        for (int k = 0; k < 4; ++k) if (c.contour.bulge[size_t(k)] != 0) arcSide = k;
        CHECK(arcSide == 0 || arcSide == 1);
        if (arcSide >= 0) CHECK(c.edges[size_t(arcSide)] == "E");
        // площадь не изменилась
        PartContour before;
        before.corners[0] = {CornerShape::Notch, 100, 60};
        before.bulge[2] = 30;
        CHECK_NEAR(contourArea(contourSegments(c.contour, c.length, c.width)), contourArea(contourSegments(before, 800, 400)), 1e-6);
        // зеркало по X: вырез уходит в соседний угол, форма та же
        CustomPart m;
        m.length = 800; m.width = 400;
        m.contour.corners[0] = {CornerShape::Radius, 40, 0};
        mirrorCustom(m, 16, 0, 1000);
        CHECK(m.contour.corners[1].kind == CornerShape::Radius);
        CHECK(m.contour.corners[0].kind == CornerShape::Square);
    }
    // в изделии: своя деталь с формой → деталь, спецификация (кромка по дуге), файл туда-обратно
    {
        Project prj = makeDefaultProject();
        prj.assemblies.push_back(makeDefaultCabinet(prj));
        Assembly& a = prj.assemblies[0];
        CustomPart c;
        c.id = newId();
        c.name = "Полка радиусная";
        c.orient = PanelOrient::Horizontal;
        c.x0 = 0; c.y0 = 0; c.z0 = 900;
        c.length = 600; c.width = 300;
        c.materialId = prj.materials[0].id;
        c.edges = {"", "", prj.edges[0].id, ""};
        c.contour.bulge[2] = 75;   // передняя кромка — дуга
        a.customParts.push_back(c);
        auto gen = regenerateAll(prj);
        const Part* p = nullptr;
        for (const auto& x : gen[0].parts) if (x.name == "Полка радиусная") p = &x;
        CHECK(p != nullptr);
        if (p) {
            CHECK(!p->contour.empty());
            const auto rows = buildSpecification(prj, gen);
            for (const auto& r : rows)
                if (r.partId == p->id) {
                    const double arc = sideLengths(contourSegments(p->contour, 600, 300))[2];
                    CHECK(arc > 600 + 20);
                    CHECK_NEAR(r.edgeLength, (arc + prj.edges[0].lengthAllowance) / 1000.0, 1e-9);
                    CHECK(r.shape.find("дуга 75") != std::string::npos);
                }
        }
        // своя форма у детали корпуса (через свойства детали) — боковина с вырезом под цоколь
        PartOverride o;
        o.contourSet = true;
        o.contour.corners[0] = {CornerShape::Notch, 80, 100};
        a.overrides["side.L"] = o;
        gen = regenerateAll(prj);
        bool sideShaped = false;
        for (const auto& x : gen[0].parts) if (x.roleKey == "side.L") sideShaped = x.contour.corners[0].kind == CornerShape::Notch;
        CHECK(sideShaped);
        const QByteArray js = serializeProject(prj);
        Project back;
        Diagnostics d;
        CHECK(deserializeProject(js, back, d));
        if (!back.assemblies.empty()) {
            const Assembly& b = back.assemblies[0];
            CHECK(!b.customParts.empty() && b.customParts.back().contour.bulge[2] == 75);
            auto it = b.overrides.find("side.L");
            CHECK(it != b.overrides.end() && it->second.contourSet && it->second.contour.corners[0].a == 80 && it->second.contour.corners[0].b == 100);
        }
    }
    // проверка пересечений учитывает форму: брусок в вырезе боковины — не ошибка, за вырезом — ошибка
    {
        Project prj = makeDefaultProject();
        prj.assemblies.push_back(makeDefaultCabinet(prj));
        Assembly& a = prj.assemblies[0];
        auto gen = regenerateAll(prj);
        const Part* side = nullptr;
        for (const auto& x : gen[0].parts) if (x.roleKey == "side.L") side = &x;
        CHECK(side != nullptr && side->orient == PanelOrient::Vertical);
        if (side) {
            // вертикальная деталь: u — по Y (глубина), v — по Z (высота); вырез в углу 1 (u = 0, v = 0): 80 по глубине, 100 по высоте
            PartOverride o;
            o.contourSet = true;
            o.contour.corners[0] = {CornerShape::Notch, 80, 100};
            a.overrides["side.L"] = o;
            CustomPart c;
            c.id = newId(); c.name = "Брусок"; c.orient = PanelOrient::Horizontal;
            c.x0 = side->x0 - 5; c.y0 = side->y0 + 10; c.z0 = side->z0 + 20;
            c.length = 40; c.width = 50;   // толщина 16: z 20…36, внутри выреза по высоте и глубине
            c.materialId = prj.materials[0].id;
            a.customParts.push_back(c);
            gen = regenerateAll(prj);
            auto overlapWith = [&](const std::string& name) {
                for (const auto& it : runChecks(prj, gen).items)
                    if (it.code == "geom.overlap" && it.message.find(name) != std::string::npos && it.message.find("Бок левый") != std::string::npos) return true;
                return false;
            };
            CHECK(!overlapWith("Брусок"));
            // крепёж дна попал в вырез — предупреждение; без выреза — нет
            auto holeWarn = [&] {
                for (const auto& it : runChecks(prj, gen).items) if (it.code == "shape.holeOutside" && it.message.find("Бок левый") != std::string::npos) return true;
                return false;
            };
            CHECK(holeWarn());
            {
                PartOverride keep = a.overrides["side.L"];
                a.overrides["side.L"].contour.corners[0] = {CornerShape::Radius, 5, 0};
                gen = regenerateAll(prj);
                CHECK(!holeWarn());
                a.overrides["side.L"] = keep;
                gen = regenerateAll(prj);
            }
            a.customParts.back().width = 120;   // вылез за вырез по глубине (10 + 120 > 80)
            gen = regenerateAll(prj);
            CHECK(overlapWith("Брусок"));
        }
    }
    return testResult("test_contour");
}
