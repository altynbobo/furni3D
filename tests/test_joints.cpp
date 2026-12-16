// Соединения и присадка (этап 3.2)
#include <QTemporaryDir>

#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "furniture/Checks.h"
#include "furniture/Joints.h"
#include "furniture/Layout.h"
#include "io/ProjectFile.h"

#include <cmath>
#include <cstdio>

using namespace f3d;

static const Part* byKey(const GeneratedAssembly& g, const std::string& k) {
    for (const auto& p : g.parts) if (p.roleKey == k) return &p;
    return nullptr;
}
static int countOps(const Part& p, const std::string& purpose) {
    int n = 0;
    for (const auto& o : p.ops) n += o.purpose == purpose;
    return n;
}
static bool noErrors(const Project& prj, const std::vector<GeneratedAssembly>& g) {
    bool ok = true;
    for (const auto& x : runChecks(prj, g).items)
        if (x.severity == Severity::Error) { ok = false; std::printf("  ОШИБКА: %s\n", x.message.c_str()); }
    for (const auto& x : g[0].diag.items)
        if (x.severity == Severity::Error) { ok = false; std::printf("  ОШИБКА генератора: %s\n", x.message.c_str()); }
    return ok;
}

static const Part* nth(const GeneratedAssembly& g, PartRole r, int n) {
    std::vector<const Part*> v;
    for (const auto& p : g.parts) if (p.role == r) v.push_back(&p);
    std::sort(v.begin(), v.end(), [](const Part* x, const Part* y) { return x->x0 < y->x0; });
    return n < int(v.size()) ? v[size_t(n)] : nullptr;
}
static void layout(const Project& prj, Assembly& a, int n, int ds) {
    a.root = Zone{};
    a.root.id = newId();
    a.fronts.clear();
    if (n > 1) splitZone(a.root, a.root.id, SplitAxis::X, n);
    for (int i = 0; i < n; ++i) {
        const Id s = n > 1 ? a.root.kids[size_t(i)].id : a.root.id;
        Id doorZone = s;
        if (i + 1 == ds) {
            splitZone(a.root, s, SplitAxis::Z, 2);
            Zone* z = a.root.find(s);
            z->sizes[0] = {ZoneSize::Kind::Mm, 2 * prj.methodOf(a).drawerHeight - 16};
            const Id dz = z->kids[0].id;
            doorZone = z->kids[1].id;
            makeDrawers(a.root, dz, 2);
        }
        makeShelves(a.root, doorZone, 4);
        a.fronts.push_back({newId(), FrontKind::Door, HingeSide::Auto, {doorZone}});
    }
}

int main() {
    Project prj = makeDefaultProject();
    prj.assemblies.push_back(makeDefaultCabinet(prj));
    Assembly& a = prj.assemblies[0];
    auto g = regenerateAll(prj);
    CHECK(noErrors(prj, g));
    const std::string P1 = nth(g[0], PartRole::Partition, 0)->roleKey;

    // стыки шкафа найдены по геометрии
    std::vector<JointInfo> joints;
    {
        GeneratedAssembly copy = g[0];
        for (auto& p : copy.parts) p.ops.clear();
        copy.hardware.clear();
        applyJoints(prj, a, copy, &joints);
    }
    auto has = [&](const std::string& f, const std::string& e) {
        const Part* pf = byKey(g[0], f);
        const Part* pe = byKey(g[0], e);
        for (const auto& j : joints) if (pf && pe && j.facePartId == pf->id && j.edgePartId == pe->id && j.fasteners > 0) return true;
        return false;
    };
    CHECK(has("side.L", "top") && has("side.R", "top") && has("side.L", "bottom") && has("side.R", "bottom"));
    CHECK(has("bottom", P1) && has("top", P1));
    CHECK(has("side.L", "plinth") && has("side.R", "plinth"));
    // съёмные полки, задняя стенка, двери — не на крепёж корпуса
    for (const auto& j : joints) {
        for (const auto& p : g[0].parts)
            if (p.id == j.edgePartId || p.id == j.facePartId)
                CHECK(p.role != PartRole::Back && p.role != PartRole::Door && p.role != PartRole::Shelf);
    }
    // бок: конфирматы к крыше/дну — пласть насквозь с наружной стороны
    for (const auto& o : byKey(g[0], "side.L")->ops)
        if (o.purpose == "конфирмат") CHECK(o.through && o.face == PartFace::B);
    int cf = 0;
    for (const auto& h : g[0].hardware) if (h.kind == HardwareKind::Confirmat) cf += h.quantity;
    CHECK(cf >= 20);

    // стойку сдвинули (ниша слева шире на 40) — конфирматы в крыше и дне за ней, полки соседей следуют за стойкой
    {
        double u0 = 0;
        for (const auto& o : byKey(g[0], "top")->ops) if (o.purpose == "конфирмат" && o.face == PartFace::A) { u0 = o.p1; break; }
        const Zone saved = a.root;
        const double w0 = g[0].zones[1].x1 - g[0].zones[1].x0;   // ниша 1
        CHECK(setZoneSize(a.root, a.root.kids[0].id, {ZoneSize::Kind::Mm, w0 + 40}));
        auto g2 = regenerateAll(prj);
        int found = 0;
        for (const auto& o : byKey(g2[0], "top")->ops)
            if (o.purpose == "конфирмат" && o.face == PartFace::A && std::fabs(o.p1 - (u0 + 40)) < 1e-6) ++found;
        CHECK(found >= 2);
        CHECK(noErrors(prj, g2));   // в дереве ниш соседние полки укорачиваются — пересечений нет
        a.root = saved;
    }
    // полку подняли на 96 мм (нижняя ниша выше) — полкодержатели под ней
    {
        const Part* s0 = nullptr;
        for (const auto& p : g[0].parts) if (p.role == PartRole::Shelf) { s0 = &p; break; }
        const std::string shelfKey = s0->roleKey;
        const Zone saved = a.root;
        Zone* z = a.root.find(s0->zoneId);
        double len = 0;
        for (const auto& zb : g[0].zones) if (zb.id == z->kids[size_t(s0->divider)].id) len = zb.z1 - zb.z0;
        CHECK(setZoneSize(a.root, z->kids[size_t(s0->divider)].id, {ZoneSize::Kind::Mm, len + 96}));
        auto g2 = regenerateAll(prj);
        const Part* s1 = byKey(g2[0], shelfKey);
        CHECK(s1 && std::fabs(s1->z0 - s0->z0 - 96) < 1e-6);
        int under = 0;
        for (const auto& p : g2[0].parts)
            for (const auto& o : p.ops)
                if (o.purpose == "полкодержатель" && std::fabs(p.z0 + o.p2 - (s1->z0 - 3.5)) < 1e-6) ++under;
        CHECK(under == 4);
        CHECK(noErrors(prj, g2));
        a.root = saved;
    }
    // эксцентрики со шкантами и только шканты — при любых раскладках без конфликтов
    for (const char* key : {"generic.cam.15", "generic.dowel.8x30"}) {
        a.hardwareSlots["confirmat"] = builtinHardwareId(key);
        int combos = 0;
        for (int n = 2; n <= 4; ++n)
            for (int ds = 0; ds <= n; ++ds)
                for (bool mir : {false, true}) {
                    a.params.find("W")->formula = std::to_string(n * 550);
                    layout(prj, a, n, ds);
                    a.mirrored = mir;
                    auto g2 = regenerateAll(prj);
                    if (!noErrors(prj, g2)) std::printf("  ↑ %s n=%d ds=%d mir=%d\n", key, n, ds, int(mir));
                    CHECK(noErrors(prj, g2));
                    ++combos;
                }
        CHECK(combos == 2 * (3 + 4 + 5));
    }
    {
        a.hardwareSlots["confirmat"] = builtinHardwareId("generic.cam.15");
        a.params.find("W")->formula = "1800";
        layout(prj, a, 3, 1);
        a.mirrored = false;
        auto g2 = regenerateAll(prj);
        const Part* top = byKey(g2[0], "top");
        CHECK(countOps(*top, "эксцентрик") > 0 && countOps(*top, "конфирмат") == 0);
        for (const auto& o : top->ops)
            if (o.purpose == "эксцентрик") { CHECK(o.face == PartFace::B); CHECK(std::fabs(o.diameter - 15) < 1e-9); }  // крыша: снизу, внутри
        for (const auto& o : byKey(g2[0], "bottom")->ops)
            if (o.purpose == "эксцентрик") CHECK(o.face == PartFace::A);  // дно: сверху, внутри
        CHECK(countOps(*byKey(g2[0], "side.L"), "стержень эксцентрика") > 0);
        CHECK(countOps(*byKey(g2[0], "side.L"), "шкант") > 0);
        int cams = 0, dowels = 0;
        for (const auto& h : g2[0].hardware) {
            if (h.name.find("минификс") != std::string::npos) cams += h.quantity;
            if (h.name.find("Шкант") != std::string::npos) dowels += h.quantity;
        }
        CHECK(cams > 0 && dowels > 0 && dowels <= cams);
        a.hardwareSlots["confirmat"] = builtinHardwareId("generic.confirmat.50");
    }
    // своя неподвижная полка между боками — крепится к ним
    {
        CustomPart c;
        c.id = newId();
        c.name = "Полка жёсткая";
        c.orient = PanelOrient::Horizontal;
        c.x0 = 16; c.y0 = 0; c.z0 = 1200;
        c.length = 578.7; c.width = 597;  // от левого бока до первой перегородки
        a.customParts.push_back(c);
        auto g2 = regenerateAll(prj);
        const Part* cp = nullptr;
        for (const auto& p : g2[0].parts) if (p.id == c.id) cp = &p;
        CHECK(cp && countOps(*cp, "конфирмат") >= 4);
        a.customParts.clear();
    }
    // ручная присадка: изменить автоматическое, добавить своё, убрать; сохраняется и переживает пересчёт
    {
        g = regenerateAll(prj);   // раскладка изменена перебором выше — берём текущие фасады
        const std::string DK = nth(g[0], PartRole::Door, 1)->roleKey;
        const Part* door = byKey(g[0], DK);
        CHECK(door != nullptr);
        Operation cup;
        for (const auto& o : door->ops) if (o.purpose == "чашка петли") { cup = o; break; }
        Operation handle;
        for (const auto& o : door->ops) if (o.purpose == "ручка") { handle = o; break; }
        PartOverride e;
        Operation moved = cup;
        e.opsRemoved.push_back(cup.id);
        moved.id = derivedId(cup.id, "manual");
        moved.p2 += 50;
        e.opsAdded.push_back(moved);
        Operation extra;
        extra.id = newId();
        extra.face = PartFace::B; extra.p1 = 100; extra.p2 = 200; extra.diameter = 8; extra.depth = 10; extra.purpose = "вручную";
        e.opsAdded.push_back(extra);
        e.opsRemoved.push_back(handle.id);
        a.overrides[DK] = e;
        auto g2 = regenerateAll(prj);
        const Part* d2 = byKey(g2[0], DK);
        bool hasMoved = false, hasExtra = false, oldGone = true, handleGone = true;
        for (const auto& o : d2->ops) {
            hasMoved |= o.id == moved.id && std::fabs(o.p2 - (cup.p2 + 50)) < 1e-9;
            hasExtra |= o.id == extra.id;
            if (o.id == cup.id) oldGone = false;
            if (o.id == handle.id) handleGone = false;
        }
        CHECK(hasMoved && hasExtra && oldGone && handleGone);
        CHECK(d2->edited);
        // шкаф шире (дверь та же, одна в секции) — ручная присадка на месте
        a.params.find("W")->formula = "1900";
        auto g3 = regenerateAll(prj);
        const Part* d3 = byKey(g3[0], DK);
        CHECK(d3 != nullptr);
        bool still = false;
        if (d3) for (const auto& o : d3->ops) still |= o.id == extra.id;
        CHECK(still);
        // при 2000 мм секции шире 650 — по две двери; правка исчезнувшей двери — сообщение, без потерь в проекте
        a.params.find("W")->formula = "2000";
        auto g4 = regenerateAll(prj);
        CHECK(byKey(g4[0], DK) == nullptr && g4[0].diag.hasCode("edit.orphan"));
        CHECK(a.overrides.count(DK));
        a.params.find("W")->formula = "1800";
        QTemporaryDir tmp;
        CHECK(saveProject(prj, tmp.path() + "/j.furni3d"));
        Project back;
        Diagnostics d;
        CHECK(loadProject(tmp.path() + "/j.furni3d", back, d));
        const PartOverride& be = back.assemblies[0].overrides.at(DK);
        CHECK(be.opsAdded.size() == 2 && be.opsRemoved.size() == 2);
        CHECK(be.opsAdded[1].face == PartFace::B && std::fabs(be.opsAdded[1].diameter - 8) < 1e-9 && be.opsAdded[1].purpose == "вручную");
    }
    return testResult("test_joints");
}
