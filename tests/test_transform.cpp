// Поворот, зеркало и копия детали: ориентация, габарит, отверстия и пазы переходят вместе с деталью.
#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "furniture/PartTransform.h"

using namespace f3d;

int main() {
    // полка 800×400×16 на высоте 500; отверстие на пласти A у левого переднего угла, паз вдоль длины на B
    CustomPart c;
    c.id = newId();
    c.orient = PanelOrient::Horizontal;
    c.x0 = 100; c.y0 = 0; c.z0 = 500; c.length = 800; c.width = 400;
    c.formula[0] = "W - 32";
    std::vector<Operation> ops(2);
    ops[0].type = OpType::Hole; ops[0].face = PartFace::A; ops[0].p1 = 50; ops[0].p2 = 30; ops[0].diameter = 8; ops[0].depth = 10;
    ops[1].type = OpType::Groove; ops[1].face = PartFace::B; ops[1].alongU = true; ops[1].offset = 380; ops[1].width = 4; ops[1].depth = 8;
    ops[1].start = 0; ops[1].end = 800;
    const double T = 16;

    // поворот 90° вокруг Y: горизонтальная → вертикальная, центр на месте
    {
        CustomPart r = c;
        auto o = ops;
        rotateCustom(r, T, 1, 1, &o);
        CHECK(r.orient == PanelOrient::Vertical);
        CHECK_NEAR(r.length, 400, 1e-9);   // вертикальная: длина — по Y (глубина)
        CHECK_NEAR(r.width, 800, 1e-9);    // ширина — по Z
        CHECK_NEAR(r.x0 + T / 2, 100 + 400, 1e-9);   // центр детали не сдвинулся
        CHECK_NEAR(r.z0 + 400, 500 + 8, 1e-9);
        CHECK(r.formula[0].empty());
        // точка отверстия: мир до и после — повёрнута вокруг центра; на грани A или B, в пределах детали
        CHECK(o[0].face == PartFace::A || o[0].face == PartFace::B);
        CHECK(o[0].p1 >= 0 && o[0].p1 <= r.length && o[0].p2 >= 0 && o[0].p2 <= r.width);
        CHECK(o[1].face == PartFace::A || o[1].face == PartFace::B);
        CHECK(!o[1].alongU);                 // паз вдоль бывшей длины (X) — теперь по Z = ширина вертикальной
        CHECK_NEAR(o[1].end - o[1].start, 800, 1e-9);
        // четыре поворота — исходная деталь
        CustomPart b = c;
        auto o4 = ops;
        rotateCustom(b, T, 1, 4, &o4);
        CHECK_NEAR(b.x0, c.x0, 1e-9);
        CustomPart d = c;
        auto od = ops;
        for (int i = 0; i < 4; ++i) rotateCustom(d, T, 1, 1, &od);
        CHECK(d.orient == c.orient);
        CHECK_NEAR(d.x0, c.x0, 1e-6); CHECK_NEAR(d.z0, c.z0, 1e-6); CHECK_NEAR(d.length, c.length, 1e-6);
        CHECK(od[0].face == ops[0].face);
        CHECK_NEAR(od[0].p1, ops[0].p1, 1e-6); CHECK_NEAR(od[0].p2, ops[0].p2, 1e-6);
        CHECK_NEAR(od[1].offset, ops[1].offset, 1e-6);
    }
    // переворот на 180° вокруг X: пласти A и B меняются, отверстие на A — теперь на B
    {
        CustomPart r = c;
        auto o = ops;
        rotateCustom(r, T, 0, 2, &o);
        CHECK(r.orient == PanelOrient::Horizontal);
        CHECK(o[0].face == PartFace::B);
        CHECK_NEAR(o[0].p1, 50, 1e-6);
        CHECK_NEAR(o[0].p2, 400 - 30, 1e-6);   // по ширине — с другой стороны
        CHECK(o[1].face == PartFace::A);
        CHECK_NEAR(o[1].offset, 20, 1e-6);
    }
    // зеркальная копия по X = 1000/2: деталь справа, отверстие у правого края
    {
        CustomPart m = c;
        auto o = ops;
        mirrorCustom(m, T, 0, 500, &o);
        CHECK_NEAR(m.x0, 1000 - 900, 1e-9);
        CHECK(o[0].face == PartFace::A);
        CHECK_NEAR(o[0].p1, 800 - 50, 1e-9);
        CHECK_NEAR(o[0].p2, 30, 1e-9);
        // вертикальный бок слева → справа: отверстие на пласти A переходит на B
        CustomPart s;
        s.orient = PanelOrient::Vertical; s.x0 = 0; s.length = 500; s.width = 700;
        std::vector<Operation> so(1);
        so[0].type = OpType::Hole; so[0].face = PartFace::A; so[0].p1 = 37; so[0].p2 = 100;
        mirrorCustom(s, T, 0, 500, &so);
        CHECK_NEAR(s.x0, 1000 - T, 1e-9);
        CHECK(so[0].face == PartFace::B);
        CHECK_NEAR(so[0].p1, 37, 1e-9);
    }
    // свободная копия детали по правилам: геометрия, роль, операции без крепежа стыков
    {
        Project prj = makeDefaultProject();
        prj.assemblies.push_back(makeDefaultCabinet(prj));
        auto g = regenerateAll(prj)[0];
        const Part* side = nullptr;
        for (const auto& p : g.parts) if (p.roleKey == "side.L") side = &p;
        CHECK(side != nullptr);
        if (side) {
            std::vector<Operation> o;
            const CustomPart cp = customFromPart(*side, &o);
            CHECK(cp.orient == side->orient && cp.roleSet && cp.role == PartRole::Side);
            CHECK_NEAR(cp.width, side->width, 1e-9);
            int joint = 0;
            for (const auto& x : o) joint += isAutoJointOp(x);
            CHECK(joint == 0);
            CHECK(o.size() < side->ops.size());
            CHECK(!o.empty());   // присадка под петли/направляющие/полкодержатели не крепёж стыка — переходит
        }
    }
    return testResult("test_transform");
}
