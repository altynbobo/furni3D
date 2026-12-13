// Привязки при перемещении (этап 2.2)
#include "TestUtil.h"
#include "furniture/Model.h"
#include "furniture/Snap.h"

using namespace f3d;

static Box3 box(double x0, double y0, double x1, double y1) { return Box3{{x0, y0, 0}, {x1, y1, 2400}}; }

int main() {
    const Box3 moving = box(0, 0, 1800, 619);              // шкаф 1800, глубина с фасадом 619
    const std::vector<Box3> others = {box(3000, 0, 4800, 619)};  // сосед в том же ряду
    SnapOptions opt;
    opt.tolerance = 30;

    // тянем вправо почти вплотную (не хватает 20 мм) — встаёт вплотную
    {
        SnapResult r = snapMove(moving, others, 1180, 0, opt);
        CHECK_NEAR(r.dx, 1200, 1e-9);
        CHECK(r.x.kind == SnapKind::Touch);
        CHECK(r.x.target == 0);
        CHECK_NEAR(r.x.line, 3000, 1e-9);
        CHECK(r.y.kind == SnapKind::Edge);  // фасады в одну линию
        CHECK_NEAR(r.dy, 0, 1e-9);
    }
    // далеко от соседа — без привязки, сдвиг как есть
    {
        SnapResult r = snapMove(moving, others, 500, 7, opt);
        CHECK(r.x.kind == SnapKind::None);
        CHECK_NEAR(r.dx, 500, 1e-9);
        CHECK(r.y.kind == SnapKind::Edge);  // y: 7 мм от края соседа — выравнивается
        CHECK_NEAR(r.dy, 0, 1e-9);
    }
    // сосед в другом ряду (далеко по Y): «вплотную» не срабатывает, но выравнивание краёв — да
    {
        const std::vector<Box3> far = {box(3000, 2000, 4800, 2619)};
        SnapResult r = snapMove(moving, far, 2990, 0, opt);  // левый край в 10 мм от левого края соседа
        CHECK(r.x.kind == SnapKind::Edge);
        CHECK_NEAR(r.dx, 3000, 1e-9);
        SnapResult t = snapMove(moving, far, 1190, 0, opt);  // правый край у левого края соседа, но в другом ряду
        CHECK(t.x.kind != SnapKind::Touch);
    }
    // по центру
    {
        const std::vector<Box3> o = {box(5000, 0, 5600, 619)};  // узкий модуль, центр 5300
        SnapResult c = snapMove(box(0, 1000, 600, 1600), o, 5010, 0, opt);  // края совпадают раньше центра
        CHECK(c.x.kind == SnapKind::Edge);
        CHECK_NEAR(c.dx, 5000, 1e-9);
        const std::vector<Box3> wide = {box(5000, 0, 7000, 619)};  // центр 6000
        SnapResult w = snapMove(box(0, 1000, 600, 1600), wide, 5720, 0, opt);  // центр 300+5720 = 6020
        CHECK(w.x.kind == SnapKind::Center);
        CHECK_NEAR(w.dx, 5700, 1e-9);
    }
    // сетка: без соседей край встаёт на узел
    {
        SnapOptions g = opt;
        g.grid = 50;
        SnapResult r = snapMove(moving, {}, 1234, 77, g);
        CHECK(r.x.kind == SnapKind::Grid);
        CHECK_NEAR(r.dx, 1250, 1e-9);
        CHECK_NEAR(r.dy, 100, 1e-9);
        // привязка к изделию важнее сетки
        SnapResult s = snapMove(moving, others, 1185, 0, g);
        CHECK(s.x.kind == SnapKind::Touch);
        CHECK_NEAR(s.dx, 1200, 1e-9);
    }
    // «вдавили» в соседа на 92 мм — выталкивается вплотную с той стороны, где центр
    {
        const std::vector<Box3> left = {box(0, 0, 1800, 619)};
        SnapResult r = snapMove(box(1850, 0, 3650, 619), left, -142, 0, opt);  // левый край на 1708 — внутри соседа
        CHECK(r.x.kind == SnapKind::Touch);
        CHECK_NEAR(r.dx, -50, 1e-9);  // встал на 1800
        // заехал глубоко (950 мм) — всё равно не пересекает: выталкивается вплотную
        SnapResult deep = snapMove(box(1850, 0, 3650, 619), left, -1000, 0, opt);
        CHECK(deep.x.kind == SnapKind::Touch);
        CHECK_NEAR(deep.dx, -50, 1e-9);
        // почти насквозь (центр уже левее центра соседа) — выталкивается с той стороны, где меньше проникновение
        SnapResult through = snapMove(box(1850, 0, 3650, 619), left, -3000, 0, opt);  // x: -1150..650
        const double x0 = 1850 - 3000 + (through.dx + 3000), x1 = x0 + 1800;
        CHECK(x1 <= 0 + 1e-9 || x0 >= 1800 - 1e-9);
        // при выключенном запрете пересечений — как раньше
        SnapOptions ov = opt;
        ov.noOverlap = false;
        CHECK(snapMove(box(1850, 0, 3650, 619), left, -1000, 0, ov).x.kind != SnapKind::Touch);
        // между двумя соседями: не пересекает ни одного
        const std::vector<Box3> two = {box(0, 0, 1800, 619), box(2000, 0, 3800, 619)};
        SnapResult mid = snapMove(box(5000, 0, 5600, 619), two, -3300, 0, opt);  // 1700..2300 — задевает оба
        const double m0 = 5000 + mid.dx, m1 = m0 + 600;
        bool clear = true;
        for (const auto& b : two) clear = clear && (m1 <= b.lo[0] + 1e-6 || m0 >= b.hi[0] - 1e-6 || 619 + mid.dy <= b.lo[1] + 1e-6 || mid.dy >= b.hi[1] - 1e-6);
        CHECK(clear || mid.overlapping);  // либо вытолкнуто, либо честно сообщено, что места нет
        // узкий модуль 150 мм в зазор 200 мм — помещается
        SnapResult fit = snapMove(box(5000, 0, 5150, 619), two, -3100, 0, opt);  // 1900..2050
        CHECK(!fit.overlapping);
        const double f0 = 5000 + fit.dx;
        CHECK(f0 >= 1800 - 1e-6 && f0 + 150 <= 2000 + 1e-6);
    }
    // вспомогательные линии: край или центр изделия липнет к линии
    {
        SnapOptions g = opt;
        g.guidesX = {2400};
        SnapResult r = snapMove(moving, {}, 590, 0, g);  // правый край 1800+590 = 2390 — рядом с линией 2400
        CHECK(r.x.kind == SnapKind::Guide);
        CHECK_NEAR(r.dx, 600, 1e-9);
        g.guidesY = {-500};
        SnapResult y = snapMove(moving, {}, 0, -490, g);  // передний край 0−490 рядом с −500
        CHECK(y.y.kind == SnapKind::Guide);
        CHECK_NEAR(y.dy, -500, 1e-9);
        // «вплотную» к изделию важнее линии
        g.guidesX = {3005};
        SnapResult t = snapMove(moving, others, 1190, 0, g);
        CHECK(t.x.kind == SnapKind::Touch);
        CHECK_NEAR(t.dx, 1200, 1e-9);
    }
    // ограничения линий на плане
    {
        GuideLine h; h.plane = GuidePlane::XY; h.py = 700; h.dx = 1; h.dy = 0;
        int ax = -1; double v = 0;
        CHECK(guideFloorConstraint(h, ax, v) && ax == 1 && v == 700);
        GuideLine fv; fv.plane = GuidePlane::XZ; fv.px = 1200; fv.dx = 0; fv.dz = 1;
        CHECK(guideFloorConstraint(fv, ax, v) && ax == 0 && v == 1200);
        GuideLine fh; fh.plane = GuidePlane::XZ; fh.pz = 900; fh.dx = 1;
        CHECK(!guideFloorConstraint(fh, ax, v));  // горизонталь спереди — высота, на полу не влияет
        GuideLine an; an.plane = GuidePlane::XY; an.dx = 0.7071067811865476; an.dy = 0.7071067811865476;
        CHECK(!guideFloorConstraint(an, ax, v));
    }
    // упор: резкий рывок сквозь стену — изделие останавливается у стены, а не «пролетает»
    {
        const std::vector<Box3> wall = {box(4000, -120, 4120, 3000)};
        double dx = 6244, dy = 0;
        int hx = -2, hy = -2;
        sweepLimit(box(0, 2400, 1800, 3000), wall, 0, 0, dx, dy, &hx, &hy);
        CHECK_NEAR(dx, 2200, 1e-9);
        CHECK(hx == 0 && hy == -1);
        // движение от стены — свободно
        double bx = -500, by = 0;
        sweepLimit(box(2200, 2400, 4000, 3000), wall, 0, 0, bx, by);
        CHECK_NEAR(bx, -500, 1e-9);
        // по диагонали: X упирается, Y проходит
        double cx = 5000, cy = -1000;
        sweepLimit(box(0, 2400, 1800, 3000), wall, 0, 0, cx, cy);
        CHECK_NEAR(cx, 2200, 1e-9);
        CHECK_NEAR(cy, -1000, 1e-9);
        // уже пересекается в начале — это препятствие не мешает выйти
        double ex = 300, ey = 0;
        sweepLimit(box(3900, 2400, 5700, 3000), wall, 0, 0, ex, ey);
        CHECK_NEAR(ex, 300, 1e-9);
    }
    // всё выключено — сдвиг без изменений
    {
        SnapOptions off;
        off.objects = false;
        off.grid = 0;
        SnapResult r = snapMove(moving, others, 1180, 3, off);
        CHECK_NEAR(r.dx, 1180, 1e-12);
        CHECK_NEAR(r.dy, 3, 1e-12);
        CHECK(r.x.kind == SnapKind::None && r.y.kind == SnapKind::None);
    }
    return testResult("test_snap");
}
