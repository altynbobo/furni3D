#include "Specification.h"

#include <map>

#include "furniture/CabinetGenerator.h"

namespace f3d {

std::vector<SpecRow> buildSpecification(const Project& prj, const std::vector<GeneratedAssembly>& gen, SpecTotals* totals) {
    std::vector<SpecRow> rows;
    SpecTotals t;
    for (const auto& g : gen) {
        const Assembly* a = prj.assembly(g.assemblyId);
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
            static const char* sides[4] = {"U−", "U+", "V−", "V+"};
            for (int i = 0; i < 4; ++i) {
                const EdgeBand* e = prj.edge(p.edges[i]);
                if (!e) continue;
                if (!r.edges.empty()) r.edges += "; ";
                r.edges += std::string(sides[i]) + ": " + e->name;
                const double len = (i < 2 ? p.width : p.length) / 1000.0;
                r.edgeLength += len;
                t.edgeCost += len * e->pricePerM;
            }
            r.area = p.length * p.width / 1e6;
            r.volume = r.area * p.thickness / 1000.0;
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

QString specificationCsv(const Project& prj, const std::vector<GeneratedAssembly>& gen) {
    SpecTotals t;
    auto rows = buildSpecification(prj, gen, &t);
    QString s = QString::fromUtf8("\xEF\xBB\xBF");
    s += "№;ID;Изделие;Деталь;Материал;Длина;Ширина;Толщина;Заготовка длина;Заготовка ширина;Кромка;"
         "Площадь м²;Масса кг;Кромка м;Отверстий;Пазов\n";
    int i = 1;
    for (const auto& r : rows) {
        s += QString::number(i++) + ";" + QString::fromStdString(r.partId) + ";" + cell(r.assembly) + ";" + cell(r.name) + ";" +
             cell(r.material) + ";" + num(r.length) + ";" + num(r.width) + ";" + num(r.thickness) + ";" + num(r.cutLength) + ";" +
             num(r.cutWidth) + ";" + cell(r.edges) + ";" + num(r.area, 3) + ";" + num(r.mass, 2) + ";" + num(r.edgeLength, 2) + ";" +
             QString::number(r.holes) + ";" + QString::number(r.grooves) + "\n";
    }
    s += ";;;Итого деталей: " + QString::number(t.parts) + ";;;;;;;;" + num(t.area, 3) + ";" + num(t.mass, 2) + ";" +
         num(t.edgeLength, 2) + ";" + QString::number(t.holes) + ";\n";
    return s;
}

QString hardwareCsv(const Project& prj, const std::vector<GeneratedAssembly>& gen) {
    std::map<std::string, std::pair<std::string, int>> agg;  // артикул → (название, кол-во)
    for (const auto& g : gen)
        for (const auto& h : g.hardware) {
            auto& e = agg[h.article];
            e.first = h.name;
            e.second += h.quantity;
        }
    (void)prj;
    QString s = QString::fromUtf8("\xEF\xBB\xBF");
    s += "Артикул;Наименование;Количество\n";
    for (const auto& [art, v] : agg) s += cell(art) + ";" + cell(v.first) + ";" + QString::number(v.second) + "\n";
    return s;
}

}  // namespace f3d
