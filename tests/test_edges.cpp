// Кромка (этап 3.6): типы и припуски, правила кромления по классам торцов, замена правила в изделии,
// предфрезеровка в заготовке, обозначение и расход кромки, проверки edge.*, сохранение и загрузка.
#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "furniture/Checks.h"
#include "io/ProjectFile.h"
#include "io/Specification.h"

using namespace f3d;

static const Part* byKey(const GeneratedAssembly& g, const std::string& k) {
    for (const auto& p : g.parts) if (p.roleKey == k) return &p;
    return nullptr;
}
static const Part* byRole(const GeneratedAssembly& g, PartRole r) {
    for (const auto& p : g.parts) if (p.role == r) return &p;
    return nullptr;
}
static int count(const Diagnostics& d, const std::string& code) {
    int n = 0;
    for (const auto& x : d.items) n += x.code == code;
    return n;
}
static Id edgeNamed(const Project& prj, const std::string& n) {
    for (const auto& e : prj.edges) if (e.name == n) return e.id;
    return {};
}

int main() {
    Project prj = makeDefaultProject();
    prj.assemblies.push_back(makeDefaultCabinet(prj, "Шкаф"));
    auto gen = regenerateAll(prj);
    CHECK(gen.size() == 1);
    const GeneratedAssembly& g = gen[0];
    const Id e2 = edgeNamed(prj, "ПВХ 2 мм Белая"), e04 = edgeNamed(prj, "ПВХ 0,4 мм Белая");
    CHECK(!e2.empty() && !e04.empty());

    // --- типы и припуски
    const EdgeBand* E2 = prj.edge(e2);
    CHECK(E2->kind == EdgeKind::PVC);
    CHECK_NEAR(E2->premill, 0.5, 1e-9);
    CHECK_NEAR(E2->lengthAllowance, 30, 1e-9);

    // --- правила кромления: бок — передний торец (Д1, v=0 у вертикальной детали — по Y) 2 мм, задний скрыт
    const Part* side = byKey(g, "side.L");
    CHECK(side != nullptr);
    if (side) {
        int n2 = 0, nNone = 0;
        for (const auto& e : side->edges) { n2 += e == e2; nNone += e.empty(); }
        CHECK(n2 >= 1);                         // передний торец — 2 мм
        CHECK(side->edges[0] == e2);            // у вертикальной детали u = Y: передний конец — Ш1
        CHECK(side->edges[1] == e04);           // задний (у стенки) — скрытый, 0,4
        // заготовка: длина − (2 − 0,5) − 0,4, ширина без кромки по длинным сторонам (если их нет)
        const CutSize cs = cutSize(prj, *side);
        CHECK_NEAR(cs.length, side->length - 1.5 - 0.4, 1e-6);
    }
    // задняя стенка и дно ящика не кромятся
    if (const Part* back = byRole(g, PartRole::Back))
        for (const auto& e : back->edges) CHECK(e.empty());

    // --- замена правила в изделии: передний торец без кромки
    prj.assemblies[0].edgeSlots["front"] = Id{};
    gen = regenerateAll(prj);
    if (const Part* s2 = byKey(gen[0], "side.L")) CHECK(s2->edges[0].empty());
    // правило метода: передний класс — 1 мм
    prj.assemblies[0].edgeSlots.erase("front");
    const Id e1 = edgeNamed(prj, "ПВХ 1 мм Белая");
    for (auto& m : prj.methods) m.edges["front"] = e1;
    gen = regenerateAll(prj);
    if (const Part* s3 = byKey(gen[0], "side.L")) CHECK(s3->edges[0] == e1);
    for (auto& m : prj.methods) m.edges["front"] = e2;
    gen = regenerateAll(prj);

    // --- обозначение и расход
    if (const Part* s4 = byKey(gen[0], "side.L")) {
        const std::string code = edgeCode(prj, *s4);
        CHECK(code.find("Ш 2/0,4") != std::string::npos);
        CHECK(code.rfind("Д ", 0) == 0);
    }
    const auto use = edgeConsumption(prj, gen);
    CHECK(!use.empty());
    double net = 0, gross = 0;
    int pieces = 0;
    for (const auto& u : use) { net += u.net; gross += u.meters; pieces += u.pieces; CHECK(u.cost >= 0); }
    CHECK_NEAR(gross - net, pieces * 0.030, 1e-6);   // припуск 30 мм на каждый отрезок
    const auto rows = buildSpecification(prj, gen);
    double specLen = 0;
    for (const auto& r : rows) { specLen += r.edgeLength; if (r.edgeLength > 0) CHECK(!r.edgeCode.empty()); }
    CHECK_NEAR(specLen, gross, 1e-6);
    const QString csv = edgeConsumptionCsv(prj, gen);
    CHECK(csv.contains("ПВХ 2 мм Белая"));
    CHECK(specificationCsv(prj, gen).contains("Обозначение кромки"));

    // --- проверки: стандартный шкаф без замечаний по кромке
    Diagnostics d = runChecks(prj, gen);
    CHECK(count(d, "edge.width") == 0);
    CHECK(count(d, "edge.thin") == 0);
    CHECK(count(d, "edge.groove") == 0);

    // узкая лента: ширина 17 < 16 + 2 → ошибка
    for (auto& e : prj.edges) if (e.id == e04) e.width = 17;
    d = runChecks(prj, gen);
    CHECK(count(d, "edge.width") > 0);
    for (auto& e : prj.edges) if (e.id == e04) e.width = 19;

    // кромка на тонкой детали, мелкая деталь, паз на кромлёный торец
    GeneratedAssembly g2 = gen[0];
    Part thin = *byKey(g2, "side.L");
    thin.id = "thin"; thin.thickness = 6; thin.edges = {e04, Id{}, Id{}, Id{}};
    Part small = *byKey(g2, "side.L");
    small.id = "small"; small.length = 120; small.width = 50; small.ops.clear();
    Part grooved = *byKey(g2, "side.L");
    grooved.id = "grooved"; grooved.edges = {e2, e2, e04, e04}; grooved.ops.clear();
    Operation op; op.type = OpType::Groove; op.face = PartFace::B; op.alongU = true;
    op.offset = 100; op.width = 4; op.depth = 8; op.start = 0; op.end = grooved.length; op.purpose = "паз";
    grooved.ops.push_back(op);
    g2.parts = {thin, small, grooved};
    std::vector<GeneratedAssembly> gen2{g2};
    CheckOptions only; only.geometry = false; only.opening = false; only.completeness = false; only.operations = false;
    d = runChecks(prj, gen2, {}, only);
    CHECK(count(d, "edge.thin") == 1);
    CHECK(count(d, "edge.size") == 1);
    CHECK(count(d, "edge.groove") == 2);    // паз сквозной — выходит на оба торца с кромкой 2 мм

    // --- сохранение и загрузка
    for (auto& e : prj.edges) if (e.id == e1) { e.kind = EdgeKind::ABS; e.color = "#123456"; e.premill = 0.7; e.lengthAllowance = 45; }
    prj.assemblies[0].edgeSlots["visible"] = e1;
    Project back;
    Diagnostics dd;
    CHECK(deserializeProject(serializeProject(prj), back, dd));
    const EdgeBand* l1 = back.edge(e1);
    CHECK(l1 != nullptr);
    if (l1) {
        CHECK(l1->kind == EdgeKind::ABS);
        CHECK(l1->color == "#123456");
        CHECK_NEAR(l1->premill, 0.7, 1e-9);
        CHECK_NEAR(l1->lengthAllowance, 45, 1e-9);
    }
    CHECK(back.assemblies[0].edgeSlots.count("visible") && back.assemblies[0].edgeSlots.at("visible") == e1);
    CHECK(back.methods[0].edges.at("front") == e2);
    CHECK(back.methods[0].edges.count("facade") && back.methods[0].edges.at("facade").empty());
    return testResult("test_edges");
}
