#include "Specification.h"

#include "furniture/Contour.h"
#include <cstdio>
#include <algorithm>

#include <map>

#include "furniture/CabinetGenerator.h"

namespace f3d {

std::vector<SpecRow> buildSpecification(const Project& prj, const std::vector<GeneratedAssembly>& gen, SpecTotals* totals) {
    std::vector<SpecRow> rows;
    SpecTotals t;
    for (const auto& g : gen) {
        const Assembly* a = prj.assembly(g.assemblyId);
        if (a && !a->editsComponent.empty()) continue;   // редактор компонента — не изделие
        for (const auto& p : g.parts) {
            if (p.role == PartRole::Appliance) continue;   // техника — в ведомости фурнитуры, не в деталях
            SpecRow r;
            r.partId = p.id;
            r.assembly = a ? a->name : "";
            r.name = p.name;
            const Material* m = prj.material(p.materialId);
            r.material = m ? m->name : "—";
            r.length = p.length; r.width = p.width; r.thickness = p.thickness;
            const CutSize cs = cutSize(prj, p);
            r.cutLength = cs.length; r.cutWidth = cs.width;
            // стороны: edges[2], edges[3] идут вдоль длины (Д1, Д2), edges[0], edges[1] — вдоль ширины (Ш1, Ш2)
            static const char* sides[4] = {"Ш1", "Ш2", "Д1", "Д2"};
            // фигурная деталь: кромка — по развёртке контура (дуги, скосы), масса — по площади фигуры
            std::array<double, 4> sideLen{p.width, p.width, p.length, p.length};
            double shapeArea = p.length * p.width;
            if (!p.contour.empty()) {
                std::string err;
                const auto segs = contourSegments(p.contour, p.length, p.width, &err);
                std::array<bool, 4> edged;
                for (int k = 0; k < 4; ++k) edged[size_t(k)] = prj.edge(p.edges[size_t(k)]) != nullptr;
                if (err.empty()) { sideLen = edgeLengths(segs, edged); shapeArea = contourArea(segs); }
                r.shape = contourText(p.contour);
            }
            for (int k : {2, 3, 0, 1})
                if (p.bevel[size_t(k)] > 0) {
                    if (!r.shape.empty()) r.shape += ", ";
                    r.shape += std::string("ус ") + sides[k];
                }
            for (int i : {2, 3, 0, 1}) {
                const EdgeBand* e = prj.edge(p.edges[size_t(i)]);
                if (!e) continue;
                if (!r.edges.empty()) r.edges += "; ";
                r.edges += std::string(sides[i]) + ": " + e->name;
                const double len = (sideLen[size_t(i)] + e->lengthAllowance) / 1000.0;
                r.edgeLength += len;
                t.edgeCost += len * e->pricePerM;
            }
            r.edgeCode = edgeCode(prj, p);
            r.area = p.length * p.width / 1e6;   // расход — по заготовке (описанный прямоугольник)
            r.volume = shapeArea / 1e6 * p.thickness / 1000.0;
            r.mass = m ? r.volume * m->density : 0;
            for (const auto& op : p.ops) (op.type == OpType::Hole ? r.holes : r.grooves)++;
            t.area += r.area; t.mass += r.mass; t.edgeLength += r.edgeLength; t.holes += r.holes; ++t.parts;
            if (m) t.materialCost += r.area * m->pricePerM2;
            rows.push_back(r);
        }
    }
    if (totals) *totals = t;
    return rows;
}

static QString num(double v, int prec = 1) { return QString::number(v, 'f', prec).replace('.', ','); }
static QString cell(const std::string& s) {
    QString q = QString::fromStdString(s);
    if (q.contains(';') || q.contains('"')) q = '"' + q.replace("\"", "\"\"") + '"';
    return q;
}

std::string edgeCode(const Project& prj, const Part& p) {
    auto t = [&](int i) -> std::string {
        const EdgeBand* e = prj.edge(p.edges[size_t(i)]);
        if (!e) return "—";
        char b[16];
        std::snprintf(b, sizeof b, "%g", e->thickness);
        std::string s = b;
        for (auto& c : s) if (c == '.') c = ',';
        return s;
    };
    return "Д " + t(2) + "/" + t(3) + " · Ш " + t(0) + "/" + t(1);
}

std::vector<EdgeUsage> edgeConsumption(const Project& prj, const std::vector<GeneratedAssembly>& gen) {
    std::map<Id, EdgeUsage> m;
    for (const auto& g : gen)
        for (const auto& p : g.parts) {
            if (const Assembly* a = prj.assembly(g.assemblyId); a && !a->editsComponent.empty()) break;
            if (p.role == PartRole::Appliance) continue;
            for (int i = 0; i < 4; ++i) {
                const EdgeBand* e = prj.edge(p.edges[size_t(i)]);
                if (!e) continue;
                EdgeUsage& u = m[e->id];
                u.edgeId = e->id;
                u.name = e->name;
                double side = i < 2 ? p.width : p.length;
                if (!p.contour.empty()) {
                    std::string err;
                    const auto segs = contourSegments(p.contour, p.length, p.width, &err);
                    std::array<bool, 4> edged;
                    for (int k = 0; k < 4; ++k) edged[size_t(k)] = prj.edge(p.edges[size_t(k)]) != nullptr;
                    if (err.empty()) side = edgeLengths(segs, edged)[size_t(i)];
                }
                u.net += side / 1000.0;
                u.meters += (side + e->lengthAllowance) / 1000.0;
                ++u.pieces;
            }
        }
    std::vector<EdgeUsage> out;
    for (auto& [id, u] : m) {
        if (const EdgeBand* e = prj.edge(id)) u.cost = u.meters * e->pricePerM;
        out.push_back(u);
    }
    std::sort(out.begin(), out.end(), [](const EdgeUsage& a, const EdgeUsage& b) { return a.name < b.name; });
    return out;
}

QString edgeConsumptionCsv(const Project& prj, const std::vector<GeneratedAssembly>& gen) {
    QString s = QString::fromUtf8("\xEF\xBB\xBF");
    s += "Кромка;Отрезков;По деталям м;С припуском м;Цена/м;Стоимость\n";
    double total = 0;
    for (const auto& u : edgeConsumption(prj, gen)) {
        const EdgeBand* e = prj.edge(u.edgeId);
        s += cell(u.name) + ";" + QString::number(u.pieces) + ";" + num(u.net, 2) + ";" + num(u.meters, 2) + ";" +
             num(e ? e->pricePerM : 0, 2) + ";" + num(u.cost, 2) + "\n";
        total += u.cost;
    }
    s += ";;;;Итого;" + num(total, 2) + "\n";
    return s;
}

QString specificationCsv(const Project& prj, const std::vector<GeneratedAssembly>& gen) {
    SpecTotals t;
    auto rows = buildSpecification(prj, gen, &t);
    QString s = QString::fromUtf8("\xEF\xBB\xBF");
    s += "№;ID;Изделие;Деталь;Материал;Длина;Ширина;Толщина;Заготовка длина;Заготовка ширина;Кромка;Обозначение кромки;"
         "Площадь м²;Масса кг;Кромка м;Отверстий;Пазов\n";
    int i = 1;
    for (const auto& r : rows) {
        s += QString::number(i++) + ";" + QString::fromStdString(r.partId) + ";" + cell(r.assembly) + ";" + cell(r.name) + ";" +
             cell(r.material) + ";" + num(r.length) + ";" + num(r.width) + ";" + num(r.thickness) + ";" + num(r.cutLength) + ";" +
             num(r.cutWidth) + ";" + cell(r.edges) + ";" + cell(r.edgeCode) + ";" + num(r.area, 3) + ";" + num(r.mass, 2) + ";" + num(r.edgeLength, 2) + ";" +
             QString::number(r.holes) + ";" + QString::number(r.grooves) + "\n";
    }
    s += ";;;Итого деталей: " + QString::number(t.parts) + ";;;;;;;;;" + num(t.area, 3) + ";" + num(t.mass, 2) + ";" +
         num(t.edgeLength, 2) + ";" + QString::number(t.holes) + ";\n";
    return s;
}

QString hardwareCsv(const Project& prj, const std::vector<GeneratedAssembly>& gen) {
    // группировка по артикулу И названию: позиции без артикула не должны сливаться в одну строку
    struct Row { std::string article, name; int qty = 0; double price = 0; };
    std::map<std::pair<std::string, std::string>, Row> agg;
    for (const auto& g : gen)
        for (const auto& h : g.hardware) {
            if (const Assembly* a = prj.assembly(g.assemblyId); a && !a->editsComponent.empty()) break;
            Row& r = agg[{h.article, h.name}];
            r.article = h.article;
            r.name = h.name;
            r.qty += h.quantity;
            r.price = h.price;
        }
    QString s = QString::fromUtf8("\xEF\xBB\xBF");
    s += "Артикул;Наименование;Количество;Цена;Сумма\n";
    double total = 0;
    for (const auto& [k, r] : agg) {
        s += cell(r.article) + ";" + cell(r.name) + ";" + QString::number(r.qty) + ";" + num(r.price, 2) + ";" + num(r.price * r.qty, 2) + "\n";
        total += r.price * r.qty;
    }
    s += ";Итого;;;" + num(total, 2) + "\n";
    return s;
}

}  // namespace f3d
