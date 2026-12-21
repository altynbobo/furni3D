#include "io/ModuleLibrary.h"
#include "io/ProjectFile.h"

#include <QCryptographicHash>
#include <QDir>
#include <QJsonDocument>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "furniture/Kitchen.h"
#include "furniture/Layout.h"

namespace f3d {

QString defaultModulesDir() {
    const QString base = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/Furni3D";
    const QString lib = base + "/Библиотека", old = base + "/Модули";
    if (!QFileInfo::exists(lib) && QFileInfo::exists(old)) QDir().rename(old, lib);   // папка модулей стала библиотекой
    return lib;
}

QString mountGroup(ComponentMount m, KitchenModule k) {
    switch (m) {
        case ComponentMount::DrawerBox: return "Ящики";
        case ComponentMount::Front: return "Фасады";
        case ComponentMount::Niche: return "Наполнение ниш";
        case ComponentMount::Row: return moduleLineGroup(k == KitchenModule::None ? KitchenModule::Base : k);
        default: return moduleLineGroup(k);
    }
}

ComponentMount mountOf(const Assembly& a) {
    if (a.freeform) return a.mount;
    return a.module != KitchenModule::None ? ComponentMount::Row : ComponentMount::Room;
}

QString moduleLineGroup(KitchenModule k) {
    if (k == KitchenModule::None) return "Изделия";
    switch (kitchenLine(k)) {
        case KitchenLine::Base: return "Нижние";
        case KitchenLine::Wall: return "Навесные";
        case KitchenLine::Tall: return "Пеналы";
    }
    return "Изделия";
}

QByteArray moduleToJson(const Project& prj, const Assembly& a0, const std::string& name, const std::string& group,
                        const std::string& description, const QByteArray& previewPng, bool standard) {
    Assembly a = a0;
    a.kitchenRow.clear();       // ряд — свойство проекта, не модуля
    a.hiddenParts.clear();
    QJsonObject root = QJsonDocument::fromJson(templateToJson(prj, a, name, description)).object();
    QJsonObject m{{"group", QString::fromStdString(group)}, {"standard", standard}, {"mount", componentMountKey(mountOf(a))}};
    if (!previewPng.isEmpty()) m["preview"] = QString::fromLatin1(previewPng.toBase64());
    root["module"] = m;
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

static double num(const ParameterSet& ps, const char* n) {
    const Parameter* p = ps.find(n);
    if (!p) return 0;
    return p->value != 0 ? p->value : std::atof(p->formula.c_str());
}

bool moduleFromJson(const QByteArray& bytes, AssemblyTemplate& out, ModuleInfo* info, Diagnostics& diag) {
    if (!templateFromJson(bytes, out, diag)) return false;
    const QJsonObject root = QJsonDocument::fromJson(bytes).object();
    const QJsonObject m = root["module"].toObject();
    if (info) {
        const Assembly& a = out.data.assemblies.front();
        info->name = out.name;
        info->description = out.description;
        info->kind = a.module;
        info->mount = m.contains("mount") ? componentMountFromKey(m["mount"].toString().toStdString()) : mountOf(a);
        info->group = m["group"].toString().toStdString();
        if (info->group.empty()) info->group = mountGroup(info->mount, a.module).toStdString();
        info->standard = m["standard"].toBool(false);
        info->preview = QByteArray::fromBase64(m["preview"].toString().toLatin1());
        info->W = num(a.params, "W");
        info->H = num(a.params, "H");
        info->D = num(a.params, "D");
        if (const Parameter* p = a.params.find("W")) { info->wMin = p->minValue; info->wMax = p->maxValue; }
        info->panels = int(a.customParts.size());
    }
    return true;
}

bool loadModule(const QString& path, AssemblyTemplate& out, ModuleInfo* info, Diagnostics& diag) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        diag.add(Severity::Error, "module.open", "Не удалось открыть модуль: " + path.toStdString());
        return false;
    }
    if (!moduleFromJson(f.readAll(), out, info, diag)) return false;
    if (info) info->path = path;
    return true;
}

std::vector<ModuleInfo> listModules(const QString& dir) {
    std::vector<ModuleInfo> out;
    QDirIterator it(dir, {QString("*.") + kModuleSuffix}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        AssemblyTemplate t;
        ModuleInfo info;
        Diagnostics d;
        if (loadModule(path, t, &info, d)) out.push_back(info);
    }
    // группы в привычном порядке, затем свои; внутри — стандартные первыми, по имени
    auto rank = [](const std::string& g) {
        static const char* order[] = {"Нижние", "Навесные", "Пеналы", "Изделия", "Ящики", "Фасады", "Наполнение ниш"};
        for (int i = 0; i < 7; ++i) if (g == order[i]) return i;
        return 10;
    };
    std::sort(out.begin(), out.end(), [&](const ModuleInfo& a, const ModuleInfo& b) {
        if (rank(a.group) != rank(b.group)) return rank(a.group) < rank(b.group);
        if (a.group != b.group) return a.group < b.group;
        if (a.standard != b.standard) return a.standard;
        return a.name < b.name;
    });
    return out;
}

QString moduleFileName(const QString& dir, const std::string& group, const std::string& name) {
    auto clean = [](QString s) {
        static const QString bad = "\\/:*?\"<>|";
        for (QChar& c : s) if (bad.contains(c)) c = '_';
        return s.trimmed();
    };
    return dir + "/" + clean(QString::fromStdString(group)) + "/" + clean(QString::fromStdString(name)) + "." + kModuleSuffix;
}

Id insertModule(Project& prj, const AssemblyTemplate& t0, double width, const Id& rowId, const Id& after, double x, double y,
                std::vector<std::string>* notes) {
    AssemblyTemplate t = t0;
    Assembly& src = t.data.assemblies.front();
    src.kitchenRow.clear();
    Assembly* row = rowId.empty() ? nullptr : prj.assembly(rowId);
    if (row && row->type != AssemblyType::KitchenRow) row = nullptr;
    // обычное изделие в ряд: высокое — пенал, иначе нижний
    if (row && src.module == KitchenModule::None) src.module = num(src.params, "H") >= 1500 ? KitchenModule::Tall : KitchenModule::Base;
    if (width > 0) {
        if (Parameter* p = src.params.find("W")) {
            double w = width;
            if (p->maxValue > p->minValue) w = std::clamp(w, p->minValue, p->maxValue);
            if (std::fabs(w - width) > 0.5 && notes)
                notes->push_back("Ширина ограничена диапазоном модуля: " + std::to_string(int(std::lround(w))) + " мм");
            char b[32];
            std::snprintf(b, sizeof b, "%g", std::round(w * 10) / 10);
            p->formula = b;
        }
    }
    const bool toRow = row != nullptr;
    const Id id = insertTemplate(prj, t, x, y, notes);   // вектор изделий вырос — указатели заново
    Assembly* a = prj.assembly(id);
    if (!a) return {};
    row = toRow ? prj.assembly(rowId) : nullptr;
    if (row) {
        auto& line = kitchenLine(a->module) == KitchenLine::Wall ? row->row.wall : row->row.base;
        int at = -1;
        if (!after.empty()) {
            auto it = std::find(line.begin(), line.end(), after);
            if (it != line.end()) at = int(it - line.begin()) + 1;
        }
        addToRow(*row, *a, at);
    }
    return id;
}

Id importComponent(Project& prj, const AssemblyTemplate& t, const std::string& libFile, std::vector<std::string>* notes) {
    if (!libFile.empty())
        for (const auto& c : prj.components) if (c.libFile == libFile) return c.id;   // уже в проекте
    const Id aid = insertTemplate(prj, t, 0, 0, notes);   // материалы, кромки, метод — как у шаблона
    auto it = std::find_if(prj.assemblies.begin(), prj.assemblies.end(), [&](const Assembly& a) { return a.id == aid; });
    if (it == prj.assemblies.end()) return {};
    ComponentDef d;
    d.id = newId();
    d.libFile = libFile;
    d.body = *it;
    d.body.freeform = true;
    d.body.editsComponent.clear();
    d.body.placement = Placement{};
    d.description = t.description;
    prj.assemblies.erase(it);
    prj.components.push_back(d);
    return d.id;
}

namespace {
// своё у копии: имя, место, видимость, габарит, зеркальность, ряд кухни, ссылка
void stripOwn(Assembly& a) {
    a.id.clear(); a.name.clear(); a.placement = Placement{}; a.visible = true; a.hiddenParts.clear(); a.locked = false;
    a.mirrored = false; a.kitchenRow.clear(); a.moduleH = a.moduleD = 0; a.linkDef.clear(); a.linkSig.clear(); a.editsComponent.clear();
    for (const char* n : {"W", "H", "D"})
        if (Parameter* p = a.params.find(n)) { p->formula.clear(); p->value = 0; }
}
// ID своих деталей → заданные (по порядку), вместе со всеми ссылками (свойства, связи, соединения, крепёж)
Assembly remapCustomIds(const Assembly& a, const std::vector<Id>& ids) {
    QString js = QString::fromUtf8(QJsonDocument(assemblyToJson(a)).toJson(QJsonDocument::Compact));
    // сначала во временные метки, чтобы старые и новые ID не перепутались
    for (size_t i = 0; i < a.customParts.size(); ++i) js.replace(QString::fromStdString(a.customParts[i].id), QString("#cp%1#").arg(i));
    for (size_t i = 0; i < a.customParts.size() && i < ids.size(); ++i) js.replace(QString("#cp%1#").arg(i), QString::fromStdString(ids[i]));
    Diagnostics d;
    Assembly out = assemblyFromJson(QJsonDocument::fromJson(js.toUtf8()).object(), d);
    out.freeform = a.freeform;
    return out;
}

// тело определения → в копию, своё у копии сохраняется; свои детали копии — со своими ID
void applyDef(Assembly& inst, const Assembly& body0, bool freshIds = false) {
    std::vector<Id> ids;
    for (size_t i = 0; i < body0.customParts.size(); ++i) ids.push_back(!freshIds && i < inst.customParts.size() ? inst.customParts[i].id : newId());
    const Assembly body = remapCustomIds(body0, ids);
    Assembly keep = inst;
    inst = body;
    inst.id = keep.id; inst.name = keep.name; inst.placement = keep.placement; inst.visible = keep.visible;
    inst.hiddenParts = keep.hiddenParts; inst.locked = keep.locked; inst.mirrored = keep.mirrored;
    inst.kitchenRow = keep.kitchenRow; inst.moduleH = keep.moduleH; inst.moduleD = keep.moduleD;
    inst.linkDef = keep.linkDef; inst.editsComponent.clear();
    for (const char* n : {"W", "H", "D"}) {
        const Parameter* o = keep.params.find(n);
        Parameter* p = inst.params.find(n);
        if (o && p) { p->formula = o->formula; p->value = o->value; }
    }
}
}  // namespace

std::string linkSignature(const Assembly& a0) {
    Assembly a = a0;
    stripOwn(a);
    QString js = QString::fromUtf8(QJsonDocument(assemblyToJson(a)).toJson(QJsonDocument::Compact));
    for (size_t i = 0; i < a.customParts.size(); ++i) js.replace(QString::fromStdString(a.customParts[i].id), QString("#cp%1#").arg(i));
    return QCryptographicHash::hash(js.toUtf8(), QCryptographicHash::Sha1).toHex().toStdString();
}

int linkedCount(const Project& prj, const Id& defId) {
    int n = 0;
    for (const auto& a : prj.assemblies) if (a.linkDef == defId) ++n;
    return n;
}

Id linkAssembly(Project& prj, const Id& asmId, const std::string& libFile, const std::string& description) {
    auto it = std::find_if(prj.assemblies.begin(), prj.assemblies.end(), [&](const Assembly& a) { return a.id == asmId; });
    if (it == prj.assemblies.end() || it->type == AssemblyType::KitchenRow) return {};
    ComponentDef* def = nullptr;
    if (!libFile.empty())
        for (auto& c : prj.components) if (c.linked && c.libFile == libFile) def = &c;
    if (def) {
        it->linkDef = def->id;
        applyDef(*it, def->body, true);   // вторая и следующие копии — точно как определение, свои детали — со своими ID
    } else {
        ComponentDef d;
        d.id = newId();
        d.libFile = libFile;
        d.linked = true;
        d.group = "Связанные изделия";
        d.description = description;
        d.body = *it;
        d.body.placement = Placement{};
        d.body.linkDef.clear(); d.body.linkSig.clear();
        prj.components.push_back(d);
        def = &prj.components.back();
        it->linkDef = def->id;
    }
    it->linkSig = linkSignature(def->body);
    return def->id;
}

void unlinkAssembly(Project& prj, const Id& asmId) {
    for (auto& a : prj.assemblies)
        if (a.id == asmId) { a.linkDef.clear(); a.linkSig.clear(); }
}

int syncLinked(Project& prj, std::vector<std::string>* notes) {
    int changed = 0;
    for (auto& def : prj.components) {
        if (!def.linked) continue;
        std::string defSig = linkSignature(def.body);
        // 1. копия правлена (определение то же, копия — другая) → её тело становится определением
        for (auto& a : prj.assemblies) {
            if (a.linkDef != def.id || a.linkSig != defSig) continue;
            const std::string cur = linkSignature(a);
            if (cur == a.linkSig) continue;
            Assembly body = a;
            body.placement = Placement{};
            body.linkDef.clear(); body.linkSig.clear();
            body.editsComponent.clear();
            def.body = body;
            defSig = cur;
            a.linkSig = cur;
            if (notes) notes->push_back("«" + a.name + "»: правка перенесена во все связанные копии");
            break;   // за один шаг — одна правленая копия
        }
        // 2. остальные копии — по определению
        for (auto& a : prj.assemblies) {
            if (a.linkDef != def.id) continue;
            if (a.linkSig == defSig && linkSignature(a) == defSig) continue;
            applyDef(a, def.body);
            a.linkSig = defSig;
            ++changed;
        }
    }
    // ссылка на пропавшее определение — копия становится самостоятельной
    for (auto& a : prj.assemblies)
        if (!a.linkDef.empty() && std::none_of(prj.components.begin(), prj.components.end(), [&](const ComponentDef& c) { return c.id == a.linkDef; })) {
            a.linkDef.clear(); a.linkSig.clear();
            if (notes) notes->push_back("«" + a.name + "»: определение связи не найдено — изделие стало самостоятельным");
        }
    return changed;
}

int updateComponentsFromLibrary(Project& prj, std::vector<std::string>* notes) {
    int n = 0;
    for (size_t i = 0; i < prj.components.size(); ++i) {
        const std::string file = prj.components[i].libFile;
        if (file.empty()) continue;
        AssemblyTemplate t;
        Diagnostics d;
        if (!loadModule(QString::fromStdString(file), t, nullptr, d)) {
            if (notes) notes->push_back("«" + prj.components[i].body.name + "»: файл библиотеки недоступен — оставлен как в проекте");
            continue;
        }
        const Id keep = prj.components[i].id;
        const Id tmp = importComponent(prj, t, {}, nullptr);   // новое тело с материалами проекта
        ComponentDef* fresh = prj.component(tmp);
        if (!fresh) continue;
        Assembly body = fresh->body;
        prj.components.erase(std::remove_if(prj.components.begin(), prj.components.end(), [&](const ComponentDef& c) { return c.id == tmp; }),
                             prj.components.end());
        ComponentDef* cur = prj.component(keep);
        if (cur->linked) body.freeform = !t.data.assemblies.empty() && t.data.assemblies.front().freeform;   // связанное изделие — как в файле
        cur->body = body;
        cur->description = t.description;
        ++n;
        if (notes) notes->push_back("Обновлён компонент «" + body.name + "»");
    }
    syncLinked(prj, notes);   // связанные копии — по обновлённым определениям
    return n;
}

// ---------- примеры компонентов ----------
static CustomPart pnl(const char* name, PanelOrient o, double x, double y, double z, double len, double wid) {
    CustomPart c;
    c.id = newId();
    c.name = name;
    c.orient = o;
    c.x0 = x; c.y0 = y; c.z0 = z;
    c.length = len; c.width = wid;
    c.edgesAuto = true;
    return c;
}

std::vector<std::pair<std::string, Assembly>> exampleComponents(const Project& prj) {
    std::vector<std::pair<std::string, Assembly>> out;
    {   // короб ЛДСП: лоб и задняя стенка между боками над дном, дно (ХДФ) в пазах боков; на любые направляющие
        Assembly b = makeComponentBody(prj, ComponentMount::DrawerBox, 400, 150, 450, "Ящик ЛДСП, дно в паз");
        b.customParts = {pnl("Бок левый", PanelOrient::Vertical, 0, 0, 0, 450, 150), pnl("Бок правый", PanelOrient::Vertical, 384, 0, 0, 450, 150),
                         pnl("Лоб", PanelOrient::Frontal, 16, 0, 20, 368, 130), pnl("Задняя стенка", PanelOrient::Frontal, 16, 434, 20, 368, 130),
                         pnl("Дно", PanelOrient::Horizontal, 8, 0, 10, 384, 450)};
        b.customParts[4].role = PartRole::DrawerBottom;
        b.customParts[4].roleSet = true;
        // пазы под дно: на внутренних пластях боков, во всю длину (тянутся с длиной направляющей)
        for (int k = 0; k < 2; ++k) {
            Operation g;
            g.id = "groove.bottom";
            g.type = OpType::Groove;
            g.face = k == 0 ? PartFace::A : PartFace::B;
            g.alongU = true;
            g.offset = 11.5; g.width = 3.5; g.depth = 8; g.start = 0; g.end = 450;
            g.purpose = "паз под дно";
            b.overrides["custom." + b.customParts[size_t(k)].id].opsAdded.push_back(g);
        }
        out.push_back({"Ящики", b});
    }
    {   // короб с дном снизу на саморезах: всё в габарите, дно под боками
        Assembly b = makeComponentBody(prj, ComponentMount::DrawerBox, 400, 150, 450, "Ящик ЛДСП, дно снизу");
        b.customParts = {pnl("Бок левый", PanelOrient::Vertical, 0, 0, 4, 450, 146), pnl("Бок правый", PanelOrient::Vertical, 384, 0, 4, 450, 146),
                         pnl("Лоб", PanelOrient::Frontal, 16, 0, 4, 368, 146), pnl("Задняя стенка", PanelOrient::Frontal, 16, 434, 4, 368, 146),
                         pnl("Дно", PanelOrient::Horizontal, 0, 0, 0, 400, 450)};
        HardwareSlot sc;
        sc.key = "screw"; sc.name = "Саморез дна"; sc.category = HwCategory::Confirmat; sc.quantity = "2*ceil(W/150) + 2*ceil(D/150)";
        b.hwSlots.push_back(sc);
        out.push_back({"Ящики", b});
    }
    {   // наполнение ниши: две полки на полкодержателях
        Assembly b = makeComponentBody(prj, ComponentMount::Niche, 600, 900, 520, "Две полки");
        b.customParts = {pnl("Полка 1", PanelOrient::Horizontal, 0, 0, 292, 600, 500), pnl("Полка 2", PanelOrient::Horizontal, 0, 0, 592, 600, 500)};
        for (auto& c : b.customParts) { c.formula[0] = "W - 2"; c.formula[2] = "1"; c.role = PartRole::Shelf; c.roleSet = true; }
        out.push_back({"Наполнение ниш", b});
    }
    {   // наполнение ниши: стойка посередине и полка справа
        Assembly b = makeComponentBody(prj, ComponentMount::Niche, 800, 900, 520, "Стойка и полка справа");
        b.customParts = {pnl("Стойка", PanelOrient::Vertical, 392, 0, 0, 500, 900), pnl("Полка", PanelOrient::Horizontal, 408, 0, 442, 392, 500)};
        out.push_back({"Наполнение ниш", b});
    }
    {   // фасад рамочный: стойки и перемычки 60 мм, филёнка — ХДФ в четверти
        Assembly b = makeComponentBody(prj, ComponentMount::Front, 400, 700, 19, "Фасад рамочный");
        b.customParts = {pnl("Стойка левая", PanelOrient::Frontal, 0, 0, 0, 60, 700), pnl("Стойка правая", PanelOrient::Frontal, 340, 0, 0, 60, 700),
                         pnl("Перемычка нижняя", PanelOrient::Frontal, 60, 0, 0, 280, 60), pnl("Перемычка верхняя", PanelOrient::Frontal, 60, 0, 640, 280, 60),
                         pnl("Филёнка", PanelOrient::Frontal, 50, 10, 50, 300, 600)};
        for (const auto& m : prj.materials) if (m.name.find("ХДФ") != std::string::npos) { b.customParts[4].materialId = m.id; break; }
        b.customParts[4].formula = {"W - 100", "H - 100", "50", "10", "50"};
        // четверть под филёнку с тыльной пласти: 10 мм в ширину, 13 мм в глубину, во всю длину бруска
        auto rebate = [&](int k, bool alongU, double offset, double len) {
            Operation g;
            g.id = "rebate";
            g.type = OpType::Groove; g.face = PartFace::B; g.alongU = alongU;
            g.offset = offset; g.width = 10; g.depth = 13; g.start = 0; g.end = len;
            g.purpose = "четверть под филёнку";
            b.overrides["custom." + b.customParts[size_t(k)].id].opsAdded.push_back(g);
        };
        rebate(0, false, 55, 700);   // стойка левая: у внутреннего края (u 50…60)
        rebate(1, false, 5, 700);    // стойка правая: u 0…10
        rebate(2, true, 55, 280);    // перемычка нижняя: v 50…60
        rebate(3, true, 5, 280);     // перемычка верхняя: v 0…10
        out.push_back({"Фасады", b});
    }
    {   // стеллаж открытый: изделие из панелей для помещения
        Assembly b = makeComponentBody(prj, ComponentMount::Room, 800, 1800, 300, "Стеллаж открытый");
        b.customParts = {pnl("Бок левый", PanelOrient::Vertical, 0, 0, 0, 300, 1800), pnl("Бок правый", PanelOrient::Vertical, 784, 0, 0, 300, 1800),
                         pnl("Дно", PanelOrient::Horizontal, 16, 0, 60, 768, 300), pnl("Крыша", PanelOrient::Horizontal, 16, 0, 1784, 768, 300),
                         pnl("Полка", PanelOrient::Horizontal, 16, 0, 600, 768, 300), pnl("Полка", PanelOrient::Horizontal, 16, 0, 1192, 768, 300),
                         pnl("Цоколь", PanelOrient::Frontal, 16, 40, 0, 768, 60)};
        b.customParts[4].role = b.customParts[5].role = PartRole::Shelf;
        b.customParts[4].roleSet = b.customParts[5].roleSet = true;
        b.customParts[6].role = PartRole::Plinth; b.customParts[6].roleSet = true;
        HardwareSlot pins;
        pins.key = "pin"; pins.name = "Полкодержатели"; pins.category = HwCategory::ShelfPin; pins.quantity = "8";
        b.hwSlots.push_back(pins);
        out.push_back({"Изделия", b});
    }
    return out;
}

Assembly makeEmptyModule(const Project& prj, int line, double width, const std::string& name) {
    const KitchenModule kind = line == 1 ? KitchenModule::Wall : line == 2 ? KitchenModule::Tall : KitchenModule::Base;
    Assembly a = makeKitchenModule(prj, kind, width);
    a.root = Zone{};
    a.root.id = newId();
    a.fronts.clear();
    a.name = name.empty() ? std::string("Свой модуль (") + (line == 1 ? "навесной" : line == 2 ? "пенал" : "нижний") + ")" : name;
    return a;
}

void applyStandardSize(const Project& prj, Assembly& a) {
    if (a.module == KitchenModule::None) return;
    const KitchenStandard& s = prj.kitchenStandard({});
    const KitchenLine l = kitchenLine(a.module);
    const double h = a.moduleH > 0 ? a.moduleH
                     : l == KitchenLine::Tall ? s.tallHeight
                     : l == KitchenLine::Wall ? (a.module == KitchenModule::WallHood ? std::min(s.wallHeight, 360.0) : s.wallHeight)
                                              : s.counterTop - s.counterThickness;
    const double d = a.moduleD > 0 ? a.moduleD : l == KitchenLine::Wall ? s.wallDepth : s.baseDepth;
    char b[32];
    if (Parameter* p = a.params.find("H")) { std::snprintf(b, sizeof b, "%g", h); p->formula = b; }
    if (Parameter* p = a.params.find("D")) { std::snprintf(b, sizeof b, "%g", d); p->formula = b; }
}

int seedStandardModules(const QString& dir, const Project& prj,
                        const std::function<QByteArray(const Project&, const Assembly&)>& preview) {
    const QString marker = dir + "/.standard";
    if (QFileInfo::exists(marker)) return 0;   // уже записаны: удалённые пользователем не возвращаем
    QDir().mkpath(dir);
    static const KitchenModule kinds[] = {KitchenModule::Base,   KitchenModule::BaseDrawers, KitchenModule::Sink,      KitchenModule::Oven,
                                          KitchenModule::Dishwasher, KitchenModule::Corner,  KitchenModule::Filler,    KitchenModule::Wall,
                                          KitchenModule::WallDryer,  KitchenModule::WallHood, KitchenModule::WallCorner, KitchenModule::Tall,
                                          KitchenModule::Fridge};
    int n = 0;
    for (KitchenModule k : kinds) {
        const double w = k == KitchenModule::Corner ? 1000 : k == KitchenModule::Filler ? 100 : 600;
        Assembly a = makeKitchenModule(prj, k, w);
        applyStandardSize(prj, a);
        const std::string group = moduleLineGroup(k).toStdString();
        const QString path = moduleFileName(dir, group, a.name);
        if (QFileInfo::exists(path)) continue;
        const QByteArray png = preview ? preview(prj, a) : QByteArray();
        if (saveTemplateFile(path, moduleToJson(prj, a, a.name, group, "Стандартный модуль: можно изменить и сохранить под своим именем", png, true)))
            ++n;
    }
    QFile f(marker);
    if (f.open(QIODevice::WriteOnly)) f.write("Стандартные модули записаны. Удалённые не восстанавливаются автоматически.\n");
    return n;
}

// примеры компонентов — отдельной меткой: у тех, у кого стандартные модули уже записаны, примеры тоже появятся один раз
int seedExampleComponents(const QString& dir, const Project& prj,
                          const std::function<QByteArray(const Project&, const Assembly&)>& preview) {
    const QString marker = dir + "/.components-1";
    if (QFileInfo::exists(marker)) return 0;
    QDir().mkpath(dir);
    int n = 0;
    for (const auto& [group, body] : exampleComponents(prj)) {
        const QString path = moduleFileName(dir, group, body.name);
        if (QFileInfo::exists(path)) continue;
        const QByteArray png = preview ? preview(prj, body) : QByteArray();
        if (saveTemplateFile(path, moduleToJson(prj, body, body.name, group, "Пример: откройте, измените и сохраните под своим именем", png, true)))
            ++n;
    }
    QFile f(marker);
    if (f.open(QIODevice::WriteOnly)) f.write("Примеры компонентов записаны. Удалённые не восстанавливаются автоматически.\n");
    return n;
}

}  // namespace f3d
