// Связи «точка к точке» (сопряжения деталей): применение, следование за целью, цепочки, кольцо, файл
#include <QTemporaryDir>

#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "io/ProjectFile.h"

using namespace f3d;

static const Part* byKey(const GeneratedAssembly& g, const std::string& k) {
    for (const auto& p : g.parts) if (p.roleKey == k) return &p;
    return nullptr;
}
static std::array<double, 3> pt(const Part& p, std::array<double, 3> f) {
    const auto e = p.extent();
    return {p.x0 + f[0] * e[0], p.y0 + f[1] * e[1], p.z0 + f[2] * e[2]};
}

int main() {
    Project prj = makeDefaultProject();
    prj.assemblies.push_back(makeDefaultCabinet(prj));
    auto gen = regenerateAll(prj);
    std::vector<std::string> shelves;
    for (const auto& p : gen[0].parts) if (p.role == PartRole::Shelf) shelves.push_back(p.roleKey);
    CHECK(shelves.size() >= 3);
    const std::string A = shelves[0], B = shelves[1], C = shelves[2];
    std::string side;
    for (const auto& p : gen[0].parts) if (p.role == PartRole::Side) { side = p.roleKey; break; }
    CHECK(!side.empty());

    // левый передний нижний угол полки A — в центр грани боковины + 50 мм по Z
    PartMate m;
    m.id = "m1"; m.part = A; m.target = side;
    m.pf = {0, 0, 0}; m.tf = {1, 0.5, 0.5}; m.off = {0, 0, 50};
    prj.assemblies[0].mates.push_back(m);
    gen = regenerateAll(prj);
    {
        const Part* a = byKey(gen[0], A);
        const Part* s = byKey(gen[0], side);
        CHECK(a && s);
        const auto pa = pt(*a, m.pf), ps = pt(*s, m.tf);
        CHECK_NEAR(pa[0], ps[0], 1e-6);
        CHECK_NEAR(pa[1], ps[1], 1e-6);
        CHECK_NEAR(pa[2], ps[2] + 50, 1e-6);
        CHECK(a->edited);
        CHECK(!gen[0].diag.hasCode("mate.orphan"));
        CHECK(!gen[0].diag.hasCode("mate.loop"));
    }
    // цель стала выше (шкаф выше) — деталь едет следом, 50 мм остаются
    prj.assemblies[0].params.find("H")->formula = "2300";
    gen = regenerateAll(prj);
    {
        const Part* a = byKey(gen[0], A);
        const Part* s = byKey(gen[0], side);
        CHECK(a && s);
        CHECK_NEAR(pt(*a, m.pf)[2], pt(*s, m.tf)[2] + 50, 1e-6);
    }
    // цепочка: B к A (верх-перед-лево B — в низ A, −100 по Z)
    PartMate m2;
    m2.id = "m2"; m2.part = B; m2.target = A;
    m2.pf = {0, 0, 1}; m2.tf = {0, 0, 0}; m2.off = {0, 0, -100};
    prj.assemblies[0].mates.insert(prj.assemblies[0].mates.begin(), m2);   // порядок не важен
    gen = regenerateAll(prj);
    {
        const Part* a = byKey(gen[0], A);
        const Part* b = byKey(gen[0], B);
        CHECK(a && b);
        CHECK_NEAR(pt(*b, m2.pf)[2], pt(*a, m2.tf)[2] - 100, 1e-6);
        CHECK_NEAR(pt(*b, m2.pf)[0], pt(*a, m2.tf)[0], 1e-6);
        CHECK(!gen[0].diag.hasCode("mate.loop"));
    }
    // сохранение и чтение
    {
        QTemporaryDir dir;
        const QString fn = dir.filePath("m.f3d");
        CHECK(saveProject(prj, fn));
        Project back;
        Diagnostics dg;
        CHECK(loadProject(fn, back, dg));
        CHECK(back.assemblies[0].mates.size() == 2);
        const PartMate* r = back.assemblies[0].mateOf(A);
        CHECK(r && r->target == side);
        CHECK_NEAR(r->tf[1], 0.5, 1e-12);
        CHECK_NEAR(r->off[2], 50, 1e-12);
        CHECK(!dg.hasCode("file.mate"));
    }
    // кольцо: A к B при B к A — предупреждение
    {
        Project q = prj;
        PartMate x;
        x.id = "m3"; x.part = side; x.target = B; x.off = {5, 0, 0};
        q.assemblies[0].mates.push_back(x);
        auto g2 = regenerateAll(q);
        CHECK(g2[0].diag.hasCode("mate.loop"));
    }
    // цели больше нет — связь не применена, сообщение
    {
        Project q = prj;
        q.assemblies[0].mates[0].target = "shelf.nope";
        auto g2 = regenerateAll(q);
        CHECK(g2[0].diag.hasCode("mate.orphan"));
    }
    // имена точек
    CHECK(matePointName({0, 1, 0}) == "угол");
    CHECK(matePointName({0.5, 1, 0}) == "середина ребра");
    CHECK(matePointName({0.5, 0.5, 1}) == "центр грани");
    CHECK(matePointName({0.5, 0.5, 0.5}) == "центр");
    return testResult("test_mates");
}
