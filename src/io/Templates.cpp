#include "io/Templates.h"

#include "io/ProjectFile.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>
#include <functional>
#include <set>

#include "furniture/Layout.h"

namespace f3d {

// Компоненты проекта, на которые ссылается изделие: наполнение ниш, короба ящиков, свои фасады
std::set<Id> usedComponents(const Assembly& a) {
    std::set<Id> out;
    std::function<void(const Zone&)> walk = [&](const Zone& z) {
        if (z.fill == ZoneFill::Component && !z.componentId.empty()) out.insert(z.componentId);
        for (const auto& k : z.kids) walk(k);
    };
    walk(a.root);
    for (const auto& f : a.fronts) {
        if (!f.drawer.componentId.empty()) out.insert(f.drawer.componentId);
        if (!f.look.componentId.empty()) out.insert(f.look.componentId);
    }
    return out;
}

static void collectRefs(const Assembly& a, std::set<Id>& mats, std::set<Id>& edges) {
    for (const auto& [slot, id] : a.materialSlots) mats.insert(id);
    for (const auto& [slot, id] : a.edgeSlots) if (!id.empty()) edges.insert(id);
    for (const auto& [k, e] : a.overrides) {
        if (!e.materialId.empty()) mats.insert(e.materialId);
        if (e.edgesSet) for (const auto& id : e.edges) if (!id.empty()) edges.insert(id);
    }
    for (const auto& c : a.customParts) {
        if (!c.materialId.empty()) mats.insert(c.materialId);
        for (const auto& id : c.edges) if (!id.empty()) edges.insert(id);
    }
    for (const auto& f : a.fronts) {
        if (!f.look.materialId.empty()) mats.insert(f.look.materialId);
        if (!f.look.glassId.empty()) mats.insert(f.look.glassId);
    }
}

QByteArray templateToJson(const Project& prj, const Assembly& a, const std::string& name, const std::string& description) {
    Project t;
    t.info.name = name;
    t.rules = prj.rules;
    // используемые материалы и кромки
    std::set<Id> mats, edges;
    for (const auto& [slot, id] : a.materialSlots) mats.insert(id);
    for (const auto& [slot, id] : a.edgeSlots) if (!id.empty()) edges.insert(id);
    t.methods = {prj.methodOf(a)};   // метод конструирования едет вместе с шаблоном
    for (const auto& [k, e] : a.overrides) {
        if (!e.materialId.empty()) mats.insert(e.materialId);
        if (e.edgesSet) for (const auto& id : e.edges) if (!id.empty()) edges.insert(id);
    }
    for (const auto& c : a.customParts) {
        if (!c.materialId.empty()) mats.insert(c.materialId);
        for (const auto& id : c.edges) if (!id.empty()) edges.insert(id);
    }
    collectRefs(a, mats, edges);
    // компоненты едут вместе с изделием (ящик в модуле, свой фасад)
    for (const Id& cid : usedComponents(a))
        if (const ComponentDef* d = prj.component(cid)) {
            t.components.push_back(*d);
            collectRefs(d->body, mats, edges);
        }
    for (const auto& m : prj.materials) if (mats.count(m.id)) t.materials.push_back(m);
    for (const auto& e : prj.edges) if (edges.count(e.id)) t.edges.push_back(e);
    Assembly copy = a;
    copy.placement = Placement{};
    copy.visible = true;
    copy.locked = false;
    t.assemblies.push_back(copy);
    QJsonObject root = projectToJson(t);
    root["template"] = QJsonObject{{"name", QString::fromStdString(name)},
                                   {"description", QString::fromStdString(description)},
                                   {"created", QDateTime::currentDateTime().toString(Qt::ISODate)}};
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

bool templateFromJson(const QByteArray& bytes, AssemblyTemplate& out, Diagnostics& diag) {
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &err);
    if (!doc.isObject()) {
        diag.add(Severity::Error, "tpl.parse", "Файл шаблона повреждён: " + err.errorString().toStdString());
        return false;
    }
    const QJsonObject root = doc.object();
    const QJsonObject tp = root["template"].toObject();
    if (tp.isEmpty()) {
        diag.add(Severity::Error, "tpl.notTemplate", "Это не шаблон изделия Furni3D");
        return false;
    }
    Project p;
    if (!projectFromJson(root, p, diag)) return false;
    if (p.assemblies.size() != 1) {
        diag.add(Severity::Error, "tpl.content", "В шаблоне должно быть ровно одно изделие");
        return false;
    }
    out.name = tp["name"].toString().toStdString();
    out.description = tp["description"].toString().toStdString();
    out.created = tp["created"].toString().toStdString();
    out.data = std::move(p);
    return true;
}

Id insertTemplate(Project& prj, const AssemblyTemplate& t, double x, double y, std::vector<std::string>* notes) {
    Assembly a = t.data.assemblies.front();
    // метод конструирования шаблона: такого в проекте нет — добавляем
    if (const ConstructionMethod* tm = t.data.method(a.methodId)) {
        bool have = false;
        for (const auto& m : prj.methods) have |= m.id == tm->id;
        if (!have) {
            prj.methods.push_back(*tm);
            if (notes) notes->push_back("Добавлен метод конструирования «" + tm->name + "» из шаблона");
        }
        a.methodId = tm->id;
    }
    std::map<Id, Id> matMap, edgeMap;
    auto mapMaterial = [&](const Material& m) {
        if (prj.material(m.id)) return m.id;
        for (const auto& pm : prj.materials)
            if (pm.name == m.name && std::fabs(pm.thickness - m.thickness) < 1e-6) return pm.id;
        prj.materials.push_back(m);
        if (notes) notes->push_back("Добавлен материал «" + m.name + "» из шаблона");
        return m.id;
    };
    auto mapEdge = [&](const EdgeBand& e) {
        if (prj.edge(e.id)) return e.id;
        for (const auto& pe : prj.edges)
            if (pe.name == e.name && std::fabs(pe.thickness - e.thickness) < 1e-6) return pe.id;
        prj.edges.push_back(e);
        if (notes) notes->push_back("Добавлена кромка «" + e.name + "» из шаблона");
        return e.id;
    };
    for (const auto& m : t.data.materials) matMap[m.id] = mapMaterial(m);
    for (const auto& e : t.data.edges) edgeMap[e.id] = mapEdge(e);
    auto mm = [&](Id& id) { if (auto it = matMap.find(id); it != matMap.end()) id = it->second; };
    auto me = [&](Id& id) { if (auto it = edgeMap.find(id); it != edgeMap.end()) id = it->second; };
    for (auto& [slot, id] : a.materialSlots) mm(id);
    for (auto& [slot, id] : a.edgeSlots) me(id);
    for (auto& [k, e] : a.overrides) {
        if (!e.materialId.empty()) mm(e.materialId);
        for (auto& id : e.edges) me(id);
    }
    // компоненты изделия: такого определения в проекте нет — добавляем (материалы — по тем же правилам)
    auto remapBody = [&](Assembly& b) {
        for (auto& [slot, id] : b.materialSlots) mm(id);
        for (auto& [slot, id] : b.edgeSlots) me(id);
        for (auto& c : b.customParts) {
            if (!c.materialId.empty()) mm(c.materialId);
            for (auto& id : c.edges) me(id);
        }
    };
    for (const auto& d : t.data.components) {
        if (prj.component(d.id)) continue;
        ComponentDef nd = d;
        remapBody(nd.body);
        prj.components.push_back(nd);
        if (notes) notes->push_back("Добавлен компонент «" + nd.body.name + "»");
    }
    for (auto& f : a.fronts) { mm(f.look.materialId); mm(f.look.glassId); }
    // свободные детали получают новые id — связи и свойства, заданные по «custom.<id>», переносим
    std::map<std::string, std::string> keyMap;
    for (auto& c : a.customParts) {
        const Id old = c.id;
        c.id = newId();
        keyMap["custom." + old] = "custom." + c.id;
        if (!c.materialId.empty()) mm(c.materialId);
        for (auto& id : c.edges) me(id);
    }
    auto remap = [&](std::string& k) { if (auto it = keyMap.find(k); it != keyMap.end()) k = it->second; };
    for (auto& m : a.mates) { m.id = newId(); remap(m.part); remap(m.target); }
    {
        std::map<std::string, PartOverride> ov;
        for (auto& [k, e] : a.overrides) { std::string kk = k; remap(kk); ov[kk] = e; }
        a.overrides = std::move(ov);
    }
    {   // замены крепежа: ключи «joint:<деталь>|<деталь>», «pins:<полка>» — со своими деталями новые id
        std::map<std::string, JointOverride> jo;
        for (auto& [k, v] : a.jointOverrides) {
            std::string kk = k;
            for (const auto& [from, to] : keyMap)
                for (size_t pos = kk.find(from); pos != std::string::npos; pos = kk.find(from, pos + to.size())) kk.replace(pos, from.size(), to);
            jo[kk] = v;
        }
        a.jointOverrides = std::move(jo);
    }
    a.kitchenRow.clear();   // ряд исходного проекта здесь не существует
    a.hiddenParts.clear();
    a.id = newId();
    a.name = t.name.empty() ? a.name : t.name;
    a.placement.x = x;
    a.placement.y = y;
    // правила проекта и шаблона различаются — сообщаем (правила проекта не меняются)
    if (notes) {
        int diff = 0;
        for (const auto& [k, r] : t.data.rules)
            if (auto it = prj.rules.find(k); it != prj.rules.end() && std::fabs(it->second.value - r.value) > 1e-9) ++diff;
        if (diff) notes->push_back("Правила проекта отличаются от правил шаблона (" + std::to_string(diff) +
                                   "): изделие пересчитано по правилам этого проекта");
    }
    prj.assemblies.push_back(a);
    return a.id;
}

QString defaultTemplatesDir() {
    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/Furni3D/Шаблоны";
}

std::vector<TemplateInfo> listTemplates(const QString& dir) {
    std::vector<TemplateInfo> out;
    QDirIterator it(dir, {QString("*.") + kTemplateSuffix}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) continue;
        AssemblyTemplate t;
        Diagnostics d;
        if (!templateFromJson(f.readAll(), t, d)) continue;
        TemplateInfo info;
        info.path = path;
        info.name = t.name;
        info.description = t.description;
        const Assembly& a = t.data.assemblies.front();
        if (const Parameter* p = a.params.find("W")) info.W = std::atof(p->formula.c_str());
        if (const Parameter* p = a.params.find("H")) info.H = std::atof(p->formula.c_str());
        if (const Parameter* p = a.params.find("D")) info.D = std::atof(p->formula.c_str());
        info.parts = int(zoneIds(a.root).size());
        info.modified = QFileInfo(path).lastModified();
        out.push_back(info);
    }
    std::sort(out.begin(), out.end(), [](const TemplateInfo& a, const TemplateInfo& b) { return a.name < b.name; });
    return out;
}

bool saveTemplateFile(const QString& path, const QByteArray& data, QString* error) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit()) {
        if (error) *error = f.errorString();
        return false;
    }
    return true;
}

}  // namespace f3d
