// Столярные соединения пересечением: ус 45°, «одна закрывает другую», шип-паз, вполдерева (ТЗ: свободное проектирование)
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>

#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "furniture/Checks.h"
#include "geom/ShapeBuilder.h"
#include "io/ProjectFile.h"

using namespace f3d;

static double volume(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(s, g);
    return g.Mass();
}

struct Rig {
    Project prj = makeDefaultProject();
    double t = 0;
    Rig() {
        prj.assemblies.push_back(makeComponentBody(prj, ComponentMount::Room, 600, 718, 400, "Рама"));
        prj.assemblies[0].customParts.clear();
        t = prj.materials[0].thickness;
    }
    Assembly& a() { return prj.assemblies[0]; }
    std::string add(const std::string& name, PanelOrient o, double x, double y, double z, double L, double W) {
        CustomPart c;
        c.id = newId(); c.name = name; c.orient = o;
        c.x0 = x; c.y0 = y; c.z0 = z; c.length = L; c.width = W;
        c.materialId = prj.materials[0].id;
        a().customParts.push_back(c);
        return "custom." + c.id;
    }
    GeneratedAssembly gen() { return regenerateAll(prj)[0]; }
    static const Part* part(const GeneratedAssembly& g, const std::string& name) {
        for (const auto& p : g.parts) if (p.name == name) return &p;
        return nullptr;
    }
    bool overlapError() { auto g = regenerateAll(prj); for (const auto& it : runChecks(prj, g).items) if (it.code == "geom.overlap") return true; return false; }
};

static int countOps(const Part& p, const std::string& purpose) {
    int n = 0;
    for (const auto& o : p.ops) if (o.purpose == purpose) ++n;
    return n;
}

int main() {
    // ключ роли свободной детали — уточняем по генерации
    auto keyOf = [](Rig& r, const std::string& name) {
        const GeneratedAssembly g = r.gen();
        const Part* p = Rig::part(g, name);
        return p ? p->roleKey : std::string();
    };

    // 1. угол рамы на ус: стойка и перекладина доходят до наружного угла
    {
        Rig r;
        r.add("Стойка", PanelOrient::Vertical, 0, 0, 0, 400, 718);
        r.add("Верх", PanelOrient::Horizontal, 0, 0, 718 - r.t, 600, 400);
        CHECK(r.overlapError());   // без соединения — пересечение
        CarpentryJoint j;
        j.id = newId(); j.kind = CarpentryJoint::Miter; j.a = keyOf(r, "Стойка"); j.b = keyOf(r, "Верх");
        r.a().carpentry.push_back(j);
        auto g = r.gen();
        const Part* s = Rig::part(g, "Стойка");
        const Part* v = Rig::part(g, "Верх");
        CHECK(s && v);
        if (s && v) {
            CHECK_NEAR(s->bevel[3], r.t, 1e-9);   // стойка: торец v = H, короткая — пласть A (к перекладине)
            CHECK(s->bevelShortA[3]);
            CHECK_NEAR(v->bevel[0], r.t, 1e-9);   // перекладина: торец u = 0, короткая — пласть B (вниз, к стойке)
            CHECK(!v->bevelShortA[0]);
            CHECK(s->edges[3].empty() && v->edges[0].empty());
            // тело: брусок минус клин t×t/2 по ширине
            const double full = s->length * s->width * s->thickness;
            CHECK_NEAR(volume(buildPartLocal(*s, false, nullptr)), full - r.t * r.t / 2 * s->length, full * 1e-6);
            // крепежа на стыке нет
            CHECK(s->ops.empty() || countOps(*s, "конфирмат") == 0);
        }
        CHECK(!r.overlapError());
        // зазор уса — короткая пласть короче на зазор
        r.a().carpentry[0].gap = 0.5;
        g = r.gen();
        if (const Part* s2 = Rig::part(g, "Стойка")) CHECK_NEAR(s2->bevel[3], r.t + 0.5, 1e-9);
    }
    // 2. «верх закрывает стойку»: стойка обрезается по верху (+ зазор); «не обрезать» — только снимает ошибку
    {
        Rig r;
        r.add("Стойка", PanelOrient::Vertical, 0, 0, 0, 400, 718);
        r.add("Верх", PanelOrient::Horizontal, 0, 0, 718 - r.t, 600, 400);
        CarpentryJoint j;
        j.id = newId(); j.kind = CarpentryJoint::Butt; j.a = keyOf(r, "Верх"); j.b = keyOf(r, "Стойка"); j.gap = 1;
        r.a().carpentry.push_back(j);
        auto g = r.gen();
        if (const Part* s = Rig::part(g, "Стойка")) { CHECK_NEAR(s->width, 718 - r.t - 1, 1e-9); CHECK_NEAR(s->z0, 0, 1e-9); }
        CHECK(!r.overlapError());
        // наоборот: стойка закрывает верх — верх укорачивается с начала (x0 сдвигается)
        r.a().carpentry[0].a = keyOf(r, "Стойка"); r.a().carpentry[0].b = keyOf(r, "Верх"); r.a().carpentry[0].gap = 0;
        g = r.gen();
        if (const Part* v = Rig::part(g, "Верх")) { CHECK_NEAR(v->length, 600 - r.t, 1e-9); CHECK_NEAR(v->x0, r.t, 1e-9); }
        r.a().carpentry[0].noTrim = true;
        g = r.gen();
        if (const Part* v = Rig::part(g, "Верх")) CHECK_NEAR(v->length, 600, 1e-9);
        CHECK(!r.overlapError());
    }
    // 3. шип-паз: перекладина упирается торцом в пласть стойки
    {
        Rig r;
        r.add("Стойка", PanelOrient::Vertical, 0, 0, 0, 400, 718);
        r.add("Царга", PanelOrient::Horizontal, r.t, 0, 300, 600 - r.t, 300);
        auto g0 = r.gen();
        const Part* c0 = Rig::part(g0, "Царга");
        CHECK(c0 && countOps(*c0, "конфирмат") > 0);   // без соединения — обычный крепёж
        CarpentryJoint j;
        j.id = newId(); j.kind = CarpentryJoint::Tenon; j.a = keyOf(r, "Стойка"); j.b = keyOf(r, "Царга"); j.count = 2; j.gap = 0.2;
        j.tenonT = std::round(r.t / 3);   // шип со щёчками (по умолчанию — во всю толщину)
        r.a().carpentry.push_back(j);
        auto g = r.gen();
        const Part* s = Rig::part(g, "Стойка");
        const Part* c = Rig::part(g, "Царга");
        CHECK(s && c);
        if (s && c) {
            const double L = std::round(r.t * 2 / 3);
            CHECK_NEAR(c->length, 600 - r.t + L, 1e-9);   // удлинена на шип
            CHECK_NEAR(c->x0, r.t - L, 1e-9);
            CHECK(countOps(*c, "щёчка шипа") == 2);
            CHECK(countOps(*c, "между шипами") == 3);
            CHECK(countOps(*s, "гнездо под шип") == 2);
            CHECK(countOps(*c, "конфирмат") == 0);
            for (const auto& o : s->ops)
                if (o.purpose == "гнездо под шип") {
                    CHECK(o.face == PartFace::A);   // царга — со стороны пласти A стойки (+X)
                    CHECK_NEAR(o.depth, L + 0.2, 1e-9);
                    CHECK_NEAR(std::min(o.width, o.end - o.start), std::round(r.t / 3) + 0.4, 1e-9);
                }
            // объём царги: сняты щёчки и промежутки на длине шипа
            const double tw = 300.0 / 5, tT = std::round(r.t / 3);
            const double expect = c->length * c->width * r.t - L * 300 * r.t + 2 * L * tw * tT;
            CHECK_NEAR(volume(buildPartLocal(*c, true, nullptr)), expect, expect * 1e-4);
        }
        CHECK(!r.overlapError());
        // узкий шип под фрезу R3 — предупреждение
        bool narrow = false;
        for (const auto& it : g.diag.items) if (it.code == "carpentry.narrow") narrow = true;
        CHECK(narrow);
        // по умолчанию — шип во всю толщину: без щёчек, гнездо t + 2·зазор, без предупреждения
        r.a().carpentry[0].tenonT = 0;
        g = r.gen();
        if (const Part* c2 = Rig::part(g, "Царга")) CHECK(countOps(*c2, "щёчка шипа") == 0);
        if (const Part* s2 = Rig::part(g, "Стойка"))
            for (const auto& o : s2->ops)
                if (o.purpose == "гнездо под шип") CHECK_NEAR(std::min(o.width, o.end - o.start), r.t + 0.4, 1e-9);
        narrow = false;
        for (const auto& it : g.diag.items) if (it.code == "carpentry.narrow") narrow = true;
        CHECK(!narrow);
    }
    // 4. решётка вполдерева: две перегородки крест-накрест, прорези навстречу до середины высоты
    {
        Rig r;
        r.add("Продольная", PanelOrient::Frontal, 0, 192, 0, 600, 300);
        r.add("Поперечная", PanelOrient::Vertical, 292, 0, 0, 400, 300);
        CHECK(r.overlapError());
        CarpentryJoint j;
        j.id = newId(); j.kind = CarpentryJoint::HalfLap; j.a = keyOf(r, "Продольная"); j.b = keyOf(r, "Поперечная"); j.toolR = 0;
        r.a().carpentry.push_back(j);
        auto g = r.gen();
        const Part* A = Rig::part(g, "Продольная");
        const Part* B = Rig::part(g, "Поперечная");
        CHECK(A && B);
        if (A && B) {
            CHECK(countOps(*A, "прорезь вполдерева") == 1 && countOps(*B, "прорезь вполдерева") == 1);
            const double cut = r.t * r.t * 150;   // прорезь t (ширина другой) × t (насквозь) × половина высоты
            CHECK_NEAR(volume(buildPartLocal(*A, true, nullptr)), 600 * 300 * r.t - cut, 1);
            CHECK_NEAR(volume(buildPartLocal(*B, true, nullptr)), 400 * 300 * r.t - cut, 1);
            // прорези с разных краёв: у одной сверху, у другой снизу
            double za = 0, zb = 0;
            for (const auto& o : A->ops) if (o.purpose == "прорезь вполдерева") za = o.alongU ? o.offset : (o.start + o.end) / 2;
            for (const auto& o : B->ops) if (o.purpose == "прорезь вполдерева") zb = o.alongU ? o.offset : (o.start + o.end) / 2;
            CHECK((za - 150) * (zb - 150) < 0);
        }
        CHECK(!r.overlapError());
        // подрезка под фрезу R3 — по отверстию в каждом внутреннем углу прорези
        r.a().carpentry[0].toolR = 3;
        g = r.gen();
        if (const Part* A2 = Rig::part(g, "Продольная")) CHECK(countOps(*A2, "подрезка под фрезу") == 2);
        // в файле и обратно
        Project back;
        Diagnostics d;
        CHECK(deserializeProject(serializeProject(r.prj), back, d));
        CHECK(back.assemblies[0].carpentry.size() == 1 && back.assemblies[0].carpentry[0].kind == CarpentryJoint::HalfLap &&
              back.assemblies[0].carpentry[0].a == j.a && back.assemblies[0].carpentry[0].toolR == 3);
    }
    // 5. детали не встречаются — понятное предупреждение, без падения
    {
        Rig r;
        r.add("Одна", PanelOrient::Horizontal, 0, 0, 0, 300, 300);
        r.add("Другая", PanelOrient::Horizontal, 0, 0, 500, 300, 300);
        CarpentryJoint j;
        j.id = newId(); j.kind = CarpentryJoint::Miter; j.a = keyOf(r, "Одна"); j.b = keyOf(r, "Другая");
        r.a().carpentry.push_back(j);
        auto g = r.gen();
        bool warned = false;
        for (const auto& it : g.diag.items) if (it.code.rfind("carpentry.", 0) == 0) warned = true;
        CHECK(warned);
    }
    return testResult("test_carpentry");
}
