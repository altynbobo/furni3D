#include "io/ModuleLibrary.h"

#include <QDir>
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
    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/Furni3D/Модули";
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
    QJsonObject m{{"group", QString::fromStdString(group)}, {"standard", standard}};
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
        info->group = m["group"].toString().toStdString();
        if (info->group.empty()) info->group = moduleLineGroup(a.module).toStdString();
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
        static const char* order[] = {"Нижние", "Навесные", "Пеналы", "Изделия"};
        for (int i = 0; i < 4; ++i) if (g == order[i]) return i;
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

}  // namespace f3d
