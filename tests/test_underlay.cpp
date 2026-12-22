// Подложка-картинка: положение точек, калибровка по двум точкам, файл проекта
#include "TestUtil.h"
#include "furniture/Model.h"
#include "io/ProjectFile.h"

using namespace f3d;

int main() {
    Underlay u;
    u.id = newId();
    u.plane = Underlay::Front;
    u.x = 100; u.y = 0; u.z = 50;
    u.width = 1000; u.pxW = 2000; u.pxH = 1000;   // высота 500
    CHECK_NEAR(u.height(), 500, 1e-9);
    double p[3];
    u.at(1, 1, p);
    CHECK_NEAR(p[0], 1100, 1e-9); CHECK_NEAR(p[1], 0, 1e-9); CHECK_NEAR(p[2], 550, 1e-9);
    double s, t;
    u.toImage(p, s, t);
    CHECK_NEAR(s, 1, 1e-9); CHECK_NEAR(t, 1, 1e-9);
    // поворот 90° на полу: ширина уходит по Y
    Underlay f = u;
    f.plane = Underlay::Floor;
    f.z = 0;
    f.rotDeg = 90;
    f.at(1, 0, p);
    CHECK_NEAR(p[0], 100, 1e-9); CHECK_NEAR(p[1], 1000, 1e-9);
    // калибровка: на картинке между точками 250 мм, на деле 600 — масштаб 2.4, первая точка на месте
    {
        double a[3], b[3];
        u.at(0.2, 0.3, a);
        u.at(0.45, 0.3, b);   // 0.25 · 1000 = 250 мм
        CHECK(calibrateUnderlay(u, a, b, 600));
        CHECK_NEAR(u.width, 2400, 1e-9);
        double a2[3], b2[3];
        u.at(0.2, 0.3, a2);
        u.at(0.45, 0.3, b2);
        CHECK_NEAR(a2[0], a[0], 1e-9); CHECK_NEAR(a2[2], a[2], 1e-9);
        CHECK_NEAR(std::hypot(b2[0] - a2[0], b2[2] - a2[2]), 600, 1e-9);
        CHECK(!calibrateUnderlay(u, a, a, 100));   // одна и та же точка — нельзя
    }
    // в файле и обратно (байты картинки сохраняются как есть)
    {
        Project prj = makeDefaultProject();
        u.name = "Эскиз заказчика";
        u.image = std::string("\\x89PNG\\r\\n\\x1a\\n\\0\\1\\2", 11);
        u.opacity = 0.35;
        prj.underlays.push_back(u);
        Project back;
        Diagnostics d;
        CHECK(deserializeProject(serializeProject(prj), back, d));
        CHECK(back.underlays.size() == 1);
        const Underlay& b = back.underlays[0];
        CHECK(b.name == "Эскиз заказчика" && b.plane == Underlay::Front && b.image == u.image);
        CHECK_NEAR(b.width, u.width, 1e-9); CHECK_NEAR(b.opacity, 0.35, 1e-9); CHECK(b.pxW == 2000 && b.pxH == 1000);
    }
    return testResult("test_underlay");
}
