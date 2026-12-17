// Замена и удаление фурнитуры на деталях: крепёж стыка (тип, позиция, число, сторона корпуса эксцентрика, удалённые
// штуки), эксцентрик внутрь/снаружи в методе, полкодержатели полки, петли, подъёмник, ручка, направляющие; сохранение.
#include <algorithm>

#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "furniture/Checks.h"
#include "furniture/Joints.h"
#include "furniture/Layout.h"
#include "io/ProjectFile.h"

using namespace f3d;

static int qty(const GeneratedAssembly& g, HwCategory cat, const Project& prj) {
    int n = 0;
    for (const auto& h : g.hardware)
        if (const HardwareDef* d = prj.hardwareDef(h.defId); d && d->category == cat) n += h.quantity;
    return n;
}
static int ops(const GeneratedAssembly& g, const char* purpose, const Id& partId = {}) {
    int n = 0;
    for (const auto& p : g.parts)
        if (partId.empty() || p.id == partId)
            for (const auto& o : p.ops) n += o.purpose == purpose;
    return n;
}
static const Part* key(const GeneratedAssembly& g, const std::string& k) {
    for (const auto& p : g.parts) if (p.roleKey == k) return &p;
    return nullptr;
}

int main() {
    Project prj = makeDefaultProject();
    prj.assemblies.push_back(makeDefaultCabinet(prj));
    auto A = [&]() -> Assembly& { return prj.assemblies[0]; };
    A().hardwareSlots["confirmat"] = builtinHardwareId("generic.cam.15");   // корпус на эксцентриках
    auto gen = regenerateAll(prj);
    std::vector<JointInfo> joints;
    {
        GeneratedAssembly g = gen[0];
        for (auto& p : g.parts) p.ops.erase(std::remove_if(p.ops.begin(), p.ops.end(), [](const Operation& o) {
            return o.purpose == "эксцентрик" || o.purpose == "стержень эксцентрика" || o.purpose == "шкант"; }), p.ops.end());
        g.hardware.clear();
        applyJoints(prj, A(), g, &joints);
    }
    CHECK(!joints.empty());
    const int cams0 = ops(gen[0], "эксцентрик");
    CHECK(cams0 > 10);
    CHECK(qty(gen[0], HwCategory::Cam, prj) == cams0);

    // ---- 1. Эксцентрик внутрь/снаружи: метод ----
    // крыша стоит между боками: её корпуса эксцентриков — на пласти, обращённой внутрь (вниз, B у горизонтальной)
    auto housingFaces = [&](const GeneratedAssembly& g, const std::string& k) {
        std::set<PartFace> f;
        if (const Part* p = key(g, k)) for (const auto& o : p->ops) if (o.purpose == "эксцентрик") f.insert(o.face);
        return f;
    };
    const auto inFaces = housingFaces(gen[0], "top");
    CHECK(inFaces.size() == 1 && *inFaces.begin() == PartFace::B);
    for (auto& m : prj.methods) m.camOutside = true;
    gen = regenerateAll(prj);
    const auto outFaces = housingFaces(gen[0], "top");
    CHECK(outFaces.size() == 1 && *outFaces.begin() == PartFace::A);
    for (auto& m : prj.methods) m.camOutside = false;

    // ---- 2. Стык: сторона корпуса, число, удаление штук, тип, позиция, без крепежа ----
    const JointInfo* jt = nullptr;
    for (const auto& j : joints) if (j.key.find("|top") != std::string::npos && j.key.find("side.L") != std::string::npos) jt = &j;
    CHECK(jt != nullptr);
    if (!jt) return testResult("test_hwedit");
    const std::string jk = jt->key;
    const Id topId = key(gen[0], "top")->id;
    const int topCams = ops(gen[0], "эксцентрик", topId);
    {
        A().jointOverrides[jk].housing = 1;   // только этот стык — снаружи
        gen = regenerateAll(prj);
        const auto f = housingFaces(gen[0], "top");
        CHECK(f.size() == 2);                 // один стык снаружи, другой — внутрь по методу
        A().jointOverrides[jk].housing = -1;

        A().jointOverrides[jk].count = 4;
        gen = regenerateAll(prj);
        CHECK(ops(gen[0], "эксцентрик", topId) == topCams - int(jt->at.size()) + 4);
        A().jointOverrides[jk].removed = {0, 3};   // убрать крайние
        gen = regenerateAll(prj);
        CHECK(ops(gen[0], "эксцентрик", topId) == topCams - int(jt->at.size()) + 2);
        CHECK(qty(gen[0], HwCategory::Cam, prj) == cams0 - int(jt->at.size()) + 2);   // ведомость тоже уменьшилась
        CHECK(!runChecks(prj, gen).hasErrors());

        A().jointOverrides[jk] = JointOverride{};
        A().jointOverrides[jk].type = int(HwCategory::Confirmat);
        A().jointOverrides[jk].defId = builtinHardwareId("generic.confirmat.70");
        gen = regenerateAll(prj);
        int c70 = 0;
        for (const auto& h : gen[0].hardware) if (h.defId == builtinHardwareId("generic.confirmat.70")) c70 = h.quantity;
        CHECK(c70 == int(jt->at.size()));
        CHECK(qty(gen[0], HwCategory::Cam, prj) == cams0 - int(jt->at.size()));
        CHECK(ops(gen[0], "конфирмат") == 2 * c70);   // отверстие в пласти и в торце

        A().jointOverrides[jk] = JointOverride{};
        A().jointOverrides[jk].type = 0;   // без крепежа
        gen = regenerateAll(prj);
        CHECK(qty(gen[0], HwCategory::Cam, prj) == cams0 - int(jt->at.size()));
        CHECK(ops(gen[0], "конфирмат") == 0);
        CHECK(gen[0].diag.hasCode("joint.none"));
        A().jointOverrides.clear();
    }

    // ---- 3. Полкодержатели полки ----
    gen = regenerateAll(prj);
    const Part* shelf = nullptr;
    for (const auto& p : gen[0].parts) if (p.role == PartRole::Shelf) { shelf = &p; break; }
    CHECK(shelf != nullptr);
    const int pins0 = ops(gen[0], "полкодержатель");
    const std::string sk = "pins:" + shelf->roleKey;
    A().jointOverrides[sk].type = 0;
    gen = regenerateAll(prj);
    CHECK(ops(gen[0], "полкодержатель") == pins0 - 4);
    CHECK(qty(gen[0], HwCategory::ShelfPin, prj) == pins0 - 4);
    A().jointOverrides.clear();

    // ---- 4. Фасады: петли, ручка, подъёмник — заменить и убрать; направляющие ящика ----
    gen = regenerateAll(prj);
    const int hinges0 = qty(gen[0], HwCategory::Hinge, prj), handles0 = qty(gen[0], HwCategory::Handle, prj);
    Front* door = nullptr;
    for (auto& f : A().fronts) if (f.kind == FrontKind::Door) { door = &f; break; }
    CHECK(door != nullptr);
    const Id doorId = door->id;
    auto doorRef = [&]() -> Front& { for (auto& f : A().fronts) if (f.id == doorId) return f; return A().fronts.front(); };
    doorRef().look.hingeId = builtinHardwareId("hettich.hinge.sensys");
    gen = regenerateAll(prj);
    int sensys = 0;
    for (const auto& h : gen[0].hardware) if (h.defId == builtinHardwareId("hettich.hinge.sensys")) sensys += h.quantity;
    CHECK(sensys >= 2);
    CHECK(qty(gen[0], HwCategory::Hinge, prj) == hinges0);
    doorRef().look.hingeId = kNoHardware;
    doorRef().look.handleId = kNoHardware;
    gen = regenerateAll(prj);
    CHECK(qty(gen[0], HwCategory::Hinge, prj) == hinges0 - sensys);
    CHECK(qty(gen[0], HwCategory::Handle, prj) == handles0 - 1);
    const Part* dp = key(gen[0], "front." + doorId);
    CHECK(dp != nullptr);
    if (dp) { CHECK(ops(gen[0], "чашка петли", dp->id) == 0); CHECK(ops(gen[0], "ручка", dp->id) == 0); }
    // ящик без направляющих: короб есть, позиции и отверстий нет
    {
        auto g0 = regenerateAll(prj)[0];
        Id dz;
        for (const auto& p : g0.parts) if (p.role == PartRole::DrawerFront) { dz = p.zoneId; break; }
        CHECK(!dz.empty());
        const int runners0 = qty(g0, HwCategory::Runner, prj), rholes0 = ops(g0, "направляющая");
        Front f;
        f.id = newId(); f.kind = FrontKind::Drawer; f.zones = {dz};
        f.drawer.runnerId = kNoHardware;
        A().fronts.push_back(f);
        gen = regenerateAll(prj);
        CHECK(qty(gen[0], HwCategory::Runner, prj) == runners0 - 1);
        CHECK(ops(gen[0], "направляющая") == rholes0 - 4);
        CHECK(key(gen[0], "dside.L." + dz) != nullptr);
    }
    // откидной без подъёмника
    {
        doorRef().kind = FrontKind::Flap;
        doorRef().hinge = HingeSide::Top;
        doorRef().look.hingeId.clear();
        doorRef().look.liftId = builtinHardwareId("blum.lift.aventos");
        gen = regenerateAll(prj);
        const int lifts = qty(gen[0], HwCategory::Lift, prj);
        doorRef().look.liftId = kNoHardware;
        gen = regenerateAll(prj);
        CHECK(lifts > 0);
        CHECK(qty(gen[0], HwCategory::Lift, prj) == 0);
    }

    // ---- 5. Сохранение ----
    A().jointOverrides[jk].type = int(HwCategory::Dowel);
    A().jointOverrides[jk].count = 3;
    A().jointOverrides[jk].removed = {1};
    A().jointOverrides[jk].housing = 1;
    A().jointOverrides[sk].defId = builtinHardwareId("generic.shelfpin.5");
    for (auto& m : prj.methods) m.camOutside = true;
    Project back;
    Diagnostics d;
    CHECK(deserializeProject(serializeProject(prj), back, d));
    const JointOverride& bo = back.assemblies[0].jointOverrides[jk];
    CHECK(bo.type == int(HwCategory::Dowel) && bo.count == 3 && bo.removed == std::set<int>{1} && bo.housing == 1);
    CHECK(back.assemblies[0].jointOverrides[sk].defId == builtinHardwareId("generic.shelfpin.5"));
    CHECK(back.methods[0].camOutside);
    bool lift = false, hand = false;
    for (const auto& f : back.assemblies[0].fronts)
        if (f.id == doorId) { lift = f.look.liftId == kNoHardware; hand = f.look.handleId == kNoHardware; }
    CHECK(lift && hand);
    return testResult("test_hwedit");
}
