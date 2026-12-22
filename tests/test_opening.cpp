// Рисование деталей: панель в проём между деталями, панель по двум углам, сторона по толщине
#include "TestUtil.h"
#include "furniture/Opening.h"
#include "furniture/CabinetGenerator.h"
#include "io/ProjectFile.h"

using namespace f3d;

static DrawBox B(double x0, double y0, double z0, double x1, double y1, double z1) { return DrawBox{{x0, y0, z0}, {x1, y1, z1}}; }

int main() {
    const double T = 16;
    // два бока 16 мм, глубина 300, высота 1800, ширина 800; дно; задняя стенка за боками
    std::vector<DrawBox> parts = {B(0, 0, 0, 16, 300, 1800), B(784, 0, 0, 800, 300, 1800), B(16, 0, 0, 784, 300, 16)};
    DrawBox r;
    // полка: курсор между боками на высоте 600, в глубине 150
    {
        const double p[3] = {400, 150, 600};
        CHECK(findOpening(parts, PanelOrient::Horizontal, p, T, r));
        CHECK_NEAR(r.lo[0], 16, 1e-9); CHECK_NEAR(r.hi[0], 784, 1e-9);   // между боками
        CHECK_NEAR(r.lo[1], 0, 1e-9); CHECK_NEAR(r.hi[1], 300, 1e-9);    // глубина — по бокам
        CHECK_NEAR(r.lo[2], 600, 1e-9); CHECK_NEAR(r.hi[2], 616, 1e-9);
    }
    // полка на дне: точка на верхней грани дна — полка ложится на него
    {
        const double p[3] = {400, 150, 16};
        CHECK(thicknessDir(parts, PanelOrient::Horizontal, p) == +1);
        CHECK(findOpening(parts, PanelOrient::Horizontal, p, T, r));
        CHECK_NEAR(r.lo[2], 16, 1e-9);
    }
    // с задней стенкой внутри (между боками, 4 мм в глубине 296…300): полка упирается в стенку
    {
        auto pp = parts;
        pp.push_back(B(16, 296, 16, 784, 300, 1800));
        const double p[3] = {400, 150, 600};
        CHECK(findOpening(pp, PanelOrient::Horizontal, p, T, r));
        CHECK_NEAR(r.hi[1], 296, 1e-9);
        CHECK_NEAR(r.lo[1], 0, 1e-9);
    }
    // вертикальная перегородка: между дном и крышей, по глубине боков
    {
        auto pp = parts;
        pp.push_back(B(16, 0, 1784, 784, 300, 1800));   // крыша
        const double p[3] = {400, 150, 900};
        CHECK(findOpening(pp, PanelOrient::Vertical, p, T, r));
        CHECK_NEAR(r.lo[2], 16, 1e-9); CHECK_NEAR(r.hi[2], 1784, 1e-9);
        CHECK_NEAR(r.lo[1], 0, 1e-9); CHECK_NEAR(r.hi[1], 300, 1e-9);
        CHECK_NEAR(r.hi[0] - r.lo[0], T, 1e-9);
        // задняя стенка: фронтальная во всю нишу между боками, дном и крышей
        const double q[3] = {400, 284, 900};
        CHECK(findOpening(pp, PanelOrient::Frontal, q, T, r));
        CHECK_NEAR(r.lo[0], 16, 1e-9); CHECK_NEAR(r.hi[0], 784, 1e-9);
        CHECK_NEAR(r.lo[2], 16, 1e-9); CHECK_NEAR(r.hi[2], 1784, 1e-9);
    }
    // пусто — нет проёма, с понятной причиной
    {
        const double p[3] = {2000, 150, 600};
        std::string why;
        CHECK(!findOpening(parts, PanelOrient::Horizontal, p, T, r, &why));
        CHECK(!why.empty());
    }
    // по двум углам: вертикальная панель от пола, толщина в +X; на левой грани бока — в −X
    {
        const double a[3] = {0, 0, 0}, b[3] = {0, 300, 1800};
        DrawBox v = panelFromCorners(PanelOrient::Vertical, a, b, T, +1);
        CHECK_NEAR(v.hi[0], 16, 1e-9); CHECK_NEAR(v.hi[1], 300, 1e-9); CHECK_NEAR(v.hi[2], 1800, 1e-9);
        const double c[3] = {0, 100, 500};
        CHECK(thicknessDir(parts, PanelOrient::Vertical, c) == -1);
        CustomPart cp = customFromBox(PanelOrient::Vertical, v, "Бок");
        CHECK(cp.orient == PanelOrient::Vertical);
        CHECK_NEAR(cp.length, 300, 1e-9);   // вертикальная: длина — в глубину
        CHECK_NEAR(cp.width, 1800, 1e-9);   // ширина — по высоте
        // углы в обратном порядке — то же
        DrawBox v2 = panelFromCorners(PanelOrient::Vertical, b, a, T, +1);
        CHECK_NEAR(v2.lo[1], 0, 1e-9); CHECK_NEAR(v2.lo[2], 0, 1e-9);
    }
    // нарисованная панель — нейтральное назначение «Панель», сохраняется в файле и не превращается в полку
    {
        Project prj = makeDefaultProject();
        Assembly a = makeComponentBody(prj, ComponentMount::Room, 800, 600, 500, "Изделие");
        a.customParts.clear();
        CustomPart c = customFromBox(PanelOrient::Horizontal, B(0, 0, 0, 558, 643, 16), "Панель 1");
        c.roleSet = true;
        c.role = PartRole::Panel;
        c.materialId = prj.materials[0].id;
        a.customParts.push_back(c);
        prj.assemblies.push_back(a);
        auto gen = regenerateAll(prj);
        CHECK(gen[0].parts.size() == 1 && gen[0].parts[0].role == PartRole::Panel);
        CHECK(std::string(roleName(PartRole::Panel)).find("не задано") != std::string::npos);
        Project back;
        Diagnostics d;
        CHECK(deserializeProject(serializeProject(prj), back, d));
        CHECK(back.assemblies[0].customParts[0].roleSet && back.assemblies[0].customParts[0].role == PartRole::Panel);
    }
    return testResult("test_opening");
}
