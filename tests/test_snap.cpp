// Привязки при перемещении (этап 2.2)
#include "TestUtil.h"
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
        SnapResult deep = snapMove(box(1850, 0, 3650, 619), left, -1000, 0, opt);  // заехал на 950 мм (> 30 %) — не трогаем
        CHECK(deep.x.kind != SnapKind::Touch);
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
