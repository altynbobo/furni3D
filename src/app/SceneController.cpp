#include "SceneController.h"
#include "furniture/Contour.h"
#include "furniture/Opening.h"
#include "geom/ShapeBuilder.h"
#include <cctype>
#include "furniture/PartTransform.h"
#include "io/ModuleLibrary.h"
#include "io/Templates.h"
#include "furniture/Layout.h"
#include "furniture/Kitchen.h"

#include "furniture/Room.h"

#include <OSD_Parallel.hxx>
#include <TopLoc_Location.hxx>
#include <QtConcurrent/QtConcurrent>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

namespace f3d {

SceneController::SceneController(QObject* parent) : QObject(parent) {
    connect(&watcher_, &QFutureWatcher<BuildResult>::finished, this, [this] {
        BuildResult r = watcher_.result();
        std::vector<PartShape> changed;
        for (size_t i = 0; i < r.shapes.size(); ++i) {
            const PartShape& ps = r.shapes[i];
            cache_.insert(QString::fromStdString(ps.partId),
                          CacheEntry{r.sigs[i], ps.shape, ps.assemblyId, ps.materialId, ps.role, ps.name});
            changed.push_back(ps);
        }
        const bool full = nextFull_;
        nextFull_ = false;
        if (full) {
            changed.clear();
            for (auto it = cache_.cbegin(); it != cache_.cend(); ++it) {
                PartShape ps;
                ps.partId = it.key().toStdString();
                ps.assemblyId = it->asmId; ps.materialId = it->material; ps.role = it->role; ps.name = it->name; ps.shape = it->shape;
                changed.push_back(ps);
            }
        }
        std::vector<Id> removed;
        removed.swap(pendingRemoved_);
        emit shapesReady(changed, removed, full);
        emit recomputeState(QString("Готово · деталей %1").arg(cache_.size()), false);
        if (pending_) {
            const bool f = pendingFull_;
            pending_ = pendingFull_ = false;
            startBuild(f);
        }
    });
}

const Part* SceneController::findPart(const Id& id, const GeneratedAssembly** owner) const {
    for (const auto& g : gen_)
        if (const Part* p = g.part(id)) {
            if (owner) *owner = &g;
            return p;
        }
    return nullptr;
}

const GeneratedAssembly* SceneController::generatedFor(const Id& asmId) const {
    for (const auto& g : gen_) if (g.assemblyId == asmId) return &g;
    return nullptr;
}

// ---------- файлы ----------

void SceneController::newProject(bool withSample) {
    prj_ = makeDefaultProject();
    if (withSample) prj_.assemblies.push_back(makeDefaultCabinet(prj_, "Шкаф 1800×2400×600"));
    path_.clear();
    cache_.clear();
    history_.reset(prj_);
    regenerate(true);
    emit structureChanged();
    emit importedChanged();
    emit guidesChanged();
    emit roomsChanged();
    emit drawingsChanged();
    emit dimsChanged();
}

bool SceneController::open(const QString& path, Diagnostics& diag, QString* error) {
    Project p;
    if (!loadProject(path, p, diag, error)) return false;
    prj_ = std::move(p);
    path_ = path;
    cache_.clear();
    issued_.clear();
    history_.reset(prj_);
    regenerate(true);
    emit structureChanged();
    emit importedChanged();
    emit guidesChanged();
    emit roomsChanged();
    emit drawingsChanged();
    emit dimsChanged();
    return true;
}

void SceneController::openProject(Project p) {
    prj_ = std::move(p);
    path_.clear();
    cache_.clear();
    issued_.clear();
    history_.reset(prj_);
    regenerate(true);
    emit structureChanged();
    emit importedChanged();
    emit guidesChanged();
    emit roomsChanged();
    emit drawingsChanged();
    emit dimsChanged();
}

bool SceneController::save(const QString& path, QString* error) {
    if (!saveProject(prj_, path, error)) return false;
    path_ = path;
    history_.markSaved();
    return true;
}

bool SceneController::writeAutosave(const QString& path) { return saveProject(prj_, path); }

// ---------- изменения ----------

void SceneController::commit(const std::string& label, bool structural) {
    // связанные вставки: правка одной копии — в определение и во все копии
    std::vector<std::string> notes;
    if (syncLinked(prj_, &notes) > 0) structural = true;
    history_.commit(prj_, label);
    regenerate(false);
    std::string msg = label;
    for (const auto& n : notes) msg += " · " + n;
    emit modelChanged(QString::fromStdString(msg));
    if (structural) emit structureChanged();
}

static bool lockedMsg(SceneController* c, bool locked, const std::string& name) {
    if (locked) emit c->modelChanged(QString::fromStdString("«" + name + "» заблокирован — изменение не выполнено"));
    return locked;
}

bool SceneController::setParameterFormula(const Id& asmId, const std::string& name, const std::string& formula) {
    Assembly* a = prj_.assembly(asmId);
    if (!a) return false;
    if (lockedMsg(this, a->locked, a->name)) return false;
    Parameter* p = a->params.find(name);
    if (!p || p->formula == formula) return false;
    try {
        Expression::parse(formula);
    } catch (const ExprError& e) {
        emit modelChanged(QString::fromStdString(e.what()));
        return false;
    }
    const std::string old = p->formula;
    p->formula = formula;
    // если пересчёт даёт ошибку параметров — значение остаётся, ошибка видна в журнале (без молчаливой правки)
    commit("«" + a->name + "»: " + name + " " + old + " → " + formula, true);
    return true;
}

bool SceneController::addParameter(const Id& asmId, const Parameter& p0) {
    Assembly* a = prj_.assembly(asmId);
    if (!a || lockedMsg(this, a->locked, a->name)) return false;
    Parameter p = p0;
    auto ok = !p.name.empty() && (std::isalpha((unsigned char)p.name[0]) || p.name[0] == '_');
    for (char ch : p.name) ok = ok && (std::isalnum((unsigned char)ch) || ch == '_');
    if (!ok) { emit modelChanged("Имя параметра — латиница, цифры и «_», начинается с буквы: «" + QString::fromStdString(p.name) + "»"); return false; }
    if (a->params.find(p.name)) { emit modelChanged("Параметр «" + QString::fromStdString(p.name) + "» уже есть"); return false; }
    try { Expression::parse(p.formula.empty() ? "0" : p.formula); }
    catch (const ExprError& e) { emit modelChanged(QString::fromStdString(e.what())); return false; }
    if (p.formula.empty()) p.formula = "0";
    a->params.add(p);
    commit("«" + a->name + "»: новый параметр " + p.name + " = " + p.formula, true);
    return true;
}

bool SceneController::removeParameter(const Id& asmId, const std::string& name) {
    Assembly* a = prj_.assembly(asmId);
    if (!a || lockedMsg(this, a->locked, a->name)) return false;
    if (name == "W" || name == "H" || name == "D") return false;
    const auto deps = a->params.dependentsOf(name);
    if (!deps.empty()) {
        QStringList l;
        for (const auto& d : deps) l << QString::fromStdString(d);
        emit modelChanged("Параметр «" + QString::fromStdString(name) + "» используется в: " + l.join(", ") + " — сначала измените их");
        return false;
    }
    auto& v = a->params.all();
    const auto n0 = v.size();
    v.erase(std::remove_if(v.begin(), v.end(), [&](const Parameter& p) { return p.name == name; }), v.end());
    if (v.size() == n0) return false;
    commit("«" + a->name + "»: параметр " + name + " удалён", true);
    return true;
}

bool SceneController::setParameterMeta(const Id& asmId, const std::string& name, const std::string& label, const std::string& unit, bool exposed,
                                       const std::string& category) {
    return editAssembly(asmId, [&](Assembly& a) {
        Parameter* p = a.params.find(name);
        if (!p) return false;
        p->label = label; p->unit = unit; p->exposed = exposed; p->category = category;
        return true;
    }, "параметр " + name + (exposed ? " — открытый" : ""));
}

bool SceneController::setZoneUse(const Id& asmId, const Id& zoneId, const std::map<std::string, std::string>& params,
                                 const std::array<double, 3>& offset) {
    return editAssembly(asmId, [&](Assembly& a) {
        Zone* z = a.root.find(zoneId);
        if (!z) return false;
        z->cmpParams = params;
        z->cmpOffset = offset;
        return true;
    }, "компонент в нише: параметры вставки");
}

void SceneController::setPlacement(const Id& id, const Placement& pl) {
    if (Assembly* a = prj_.assembly(id)) {
        if (lockedMsg(this, a->locked, a->name)) return;
        a->placement = pl;
        commit("«" + a->name + "»: перемещение");
        return;
    }
    for (auto& o : prj_.imported)
        if (o.id == id) {
            if (lockedMsg(this, o.locked, o.name)) return;
            o.placement = pl;
            history_.commit(prj_, "«" + o.name + "»: перемещение");
            regenerate(false);
            emit importedChanged();
            return;
        }
}

void SceneController::setMaterialSlot(const Id& asmId, const std::string& slot, const Id& materialId) {
    Assembly* a = prj_.assembly(asmId);
    if (!a || lockedMsg(this, a->locked, a->name)) return;
    a->materialSlots[slot] = materialId;
    const Material* m = prj_.material(materialId);
    commit("«" + a->name + "»: материал " + slot + " → " + (m ? m->name : "?"), true);
}

void SceneController::setHardwareSlot(const Id& asmId, const std::string& slot, const Id& defId) {
    Assembly* a = prj_.assembly(asmId);
    if (!a || lockedMsg(this, a->locked, a->name)) return;
    a->hardwareSlots[slot] = defId;   // замена фурнитуры метода для этого изделия
    const HardwareDef* d = prj_.hardwareDef(defId);
    commit("«" + a->name + "»: " + hwSlotName(slot) + " → " + (d ? d->name : "по правилам"), true);
}

void SceneController::setHardwareCatalog(const std::vector<HardwareDef>& lib, const std::string& label) {
    prj_.hardware = lib;
    commit(label, true);
}

void SceneController::setEdgeSlot(const Id& asmId, const std::string& slot, const Id& edgeId) {
    Assembly* a = prj_.assembly(asmId);
    if (!a || lockedMsg(this, a->locked, a->name)) return;
    if (edgeId == "method") a->edgeSlots.erase(slot);   // как в методе
    else a->edgeSlots[slot] = edgeId;
    commit("«" + a->name + "»: кромка " + slot, true);
}

void SceneController::setRule(const std::string& key, double value) {
    auto it = prj_.rules.find(key);
    if (it == prj_.rules.end() || it->second.value == value) return;
    char b[96];
    std::snprintf(b, sizeof b, "%g → %g", it->second.value, value);
    it->second.value = value;
    commit("Правило " + key + ": " + b, true);
}

void SceneController::setMaterial(const Material& m) {
    for (auto& x : prj_.materials)
        if (x.id == m.id) { x = m; commit("Материал «" + m.name + "» изменён", true); return; }
    prj_.materials.push_back(m);
    commit("Добавлен материал «" + m.name + "»", true);
}

void SceneController::setEdge(const EdgeBand& e) {
    for (auto& x : prj_.edges)
        if (x.id == e.id) { x = e; commit("Кромка «" + e.name + "» изменена", true); return; }
    prj_.edges.push_back(e);
    commit("Добавлена кромка «" + e.name + "»", true);
}

void SceneController::rename(const Id& id, const std::string& name) {
    if (Room* r = prj_.room(id)) { r->name = name; commit("Переименование в «" + name + "»", true); emit roomsChanged(); return; }
    if (Assembly* a = prj_.assembly(id)) { a->name = name; commit("Переименование в «" + name + "»", true); return; }
    for (auto& o : prj_.imported)
        if (o.id == id) { o.name = name; commit("Переименование в «" + name + "»", true); return; }
}

void SceneController::setVisible(const Id& id, bool visible) {
    if (Room* r = prj_.room(id)) {
        if (r->visible == visible) return;
        r->visible = visible;
        commit(std::string(visible ? "Показать «" : "Скрыть «") + r->name + "»", true);
        emit roomsChanged();
        return;
    }
    if (Assembly* a = prj_.assembly(id)) {
        if (a->visible == visible) return;
        a->visible = visible;
        history_.commit(prj_, std::string(visible ? "Показать «" : "Скрыть «") + a->name + "»");
        regenerate(false);
        emit structureChanged();
        return;
    }
    for (auto& o : prj_.imported)
        if (o.id == id && o.visible != visible) {
            o.visible = visible;
            history_.commit(prj_, std::string(visible ? "Показать «" : "Скрыть «") + o.name + "»");
            regenerate(false);
            emit importedChanged();
            emit structureChanged();
        }
}

bool SceneController::partShown(const Assembly& a, const Part& p) const {
    if (!a.visible || a.hiddenParts.count(p.id)) return false;
    if (!isolated_.empty() && !isolated_.count(p.id) && !isolated_.count(a.id)) return false;
    return true;
}

int SceneController::hiddenCount() const {
    int n = isolated_.empty() ? 0 : 1;
    for (const auto& r : prj_.rooms) n += !r.visible;
    for (const auto& a : prj_.assemblies) n += !a.visible + int(a.hiddenParts.size());
    for (const auto& o : prj_.imported) n += !o.visible;
    return n;
}

void SceneController::setPartsHidden(const std::vector<Id>& ids, bool hidden) {
    int n = 0;
    for (const auto& id : ids) {
        const Part* p = findPart(id);
        if (!p) continue;
        Assembly* a = prj_.assembly(p->assemblyId);
        if (!a) continue;
        if (hidden ? a->hiddenParts.insert(id).second : a->hiddenParts.erase(id) > 0) ++n;
    }
    if (n == 0) return;
    history_.commit(prj_, (hidden ? "Скрыть детали (" : "Показать детали (") + std::to_string(n) + ")");
    startBuild(false);
    emit structureChanged();
    emit modelChanged(QString(hidden ? "Скрыто деталей: %1 · показать — Ctrl+Shift+H" : "Показано деталей: %1").arg(n));
}

void SceneController::isolate(const std::vector<Id>& ids) {
    isolated_.clear();
    for (const auto& id : ids) if (findPart(id) || prj_.assembly(id)) isolated_.insert(id);
    startBuild(false);
    emit structureChanged();
    emit modelChanged(isolated_.empty() ? QString() : QString("Изоляция: показано только выбранное · вернуть всё — Ctrl+Shift+H"));
}

void SceneController::clearIsolation() {
    if (isolated_.empty()) return;
    isolated_.clear();
    startBuild(false);
    emit structureChanged();
}

int SceneController::showAllHidden() {
    int n = 0;
    if (!isolated_.empty()) { isolated_.clear(); ++n; }
    int parts = 0;
    for (auto& a : prj_.assemblies) { parts += int(a.hiddenParts.size()); a.hiddenParts.clear(); }
    n += parts;
    bool imported = false;
    bool rooms = false;
    for (auto& r : prj_.rooms) if (!r.visible) { r.visible = true; ++n; rooms = true; }
    for (auto& a : prj_.assemblies) if (!a.visible) { a.visible = true; ++n; }
    for (auto& o : prj_.imported) if (!o.visible) { o.visible = true; ++n; imported = true; }
    if (n == 0) return 0;
    if (parts > 0 || n > 0) history_.commit(prj_, "Показать все скрытые (" + std::to_string(n) + ")");
    regenerate(false);
    if (imported) emit importedChanged();
    if (rooms) emit roomsChanged();
    emit structureChanged();
    emit modelChanged(QString("Показаны скрытые объекты: %1").arg(n));
    return n;
}

void SceneController::setLocked(const Id& id, bool locked) {
    if (Room* r = prj_.room(id)) { r->locked = locked; history_.commit(prj_, locked ? "Блокировка" : "Разблокировка"); }
    if (Assembly* a = prj_.assembly(id)) { a->locked = locked; history_.commit(prj_, locked ? "Блокировка" : "Разблокировка"); }
    for (auto& o : prj_.imported) if (o.id == id) { o.locked = locked; history_.commit(prj_, locked ? "Блокировка" : "Разблокировка"); }
    emit structureChanged();
}

Id SceneController::addCabinet() {
    Assembly a = makeDefaultCabinet(prj_, "Шкаф " + std::to_string(prj_.assemblies.size() + 1));
    // ставим справа от существующих изделий
    double maxX = 0;
    for (const auto& g : gen_) {
        const Assembly* o = prj_.assembly(g.assemblyId);
        if (!o) continue;
        for (const auto& p : g.parts) maxX = std::max(maxX, toWorld(o->placement, partBox(p)).hi[0]);
    }
    a.placement.x = gen_.empty() ? 0 : maxX + 100;
    const Id id = a.id;
    prj_.assemblies.push_back(std::move(a));
    commit("Добавлен шкаф", true);
    return id;
}

Id SceneController::addKitchenRow(int roomIndex, int wall, const Id& standardId) {
    int n = 1;
    for (const auto& a : prj_.assemblies) n += a.type == AssemblyType::KitchenRow;
    Assembly r = makeKitchenRow(prj_, "Кухня " + std::to_string(n));
    if (!standardId.empty()) r.row.standardId = standardId;
    if (roomIndex >= 0 && roomIndex < int(prj_.rooms.size())) {
        double len = 0;
        if (!kitchenRowAtWall(prj_.rooms[size_t(roomIndex)], wall, prj_.kitchenStandard(r.row.standardId), r.placement, len)) return {};
        r.row.length = len;
        r.name += " (стена " + std::to_string(wall + 1) + ")";
    } else {
        double maxX = 0;
        for (const auto& g : gen_)
            if (const Assembly* o = prj_.assembly(g.assemblyId))
                for (const auto& p : g.parts) maxX = std::max(maxX, toWorld(o->placement, partBox(p)).hi[0]);
        r.placement.x = gen_.empty() ? 0 : maxX + 300;
    }
    const Id id = r.id;
    prj_.assemblies.push_back(std::move(r));
    commit("Добавлен ряд кухни", true);
    return id;
}

Id SceneController::addKitchenModule(const Id& rowId, KitchenModule kind, double width, const Id& after) {
    Assembly* row = prj_.assembly(rowId);
    if (!row || row->type != AssemblyType::KitchenRow || lockedMsg(this, row->locked, row->name)) return {};
    Assembly m = makeKitchenModule(prj_, kind, width);
    auto& line = kitchenLine(kind) == KitchenLine::Wall ? row->row.wall : row->row.base;
    int at = -1;
    if (!after.empty()) {
        auto it = std::find(line.begin(), line.end(), after);
        if (it != line.end()) at = int(it - line.begin()) + 1;
    }
    addToRow(*row, m, at);
    const Id id = m.id;
    const std::string nm = m.name;
    prj_.assemblies.push_back(std::move(m));
    commit("Добавлен модуль «" + nm + "»", true);
    return id;
}

static double freeX(const Project& p) {
    double x = 0;
    bool any = false;
    for (const auto& a : p.assemblies)
        if (a.kitchenRow.empty() && a.type == AssemblyType::Cabinet) { x = std::max(x, a.placement.x + a.params.get("W")); any = true; }
    return any ? x + 50 : 0;
}

Id SceneController::insertLibraryModule(const AssemblyTemplate& t, double width, const Id& rowId, const Id& after, std::vector<std::string>* notes,
                                        double x, double y, bool linked, const std::string& libFile) {
    if (const Assembly* row = prj_.assembly(rowId); row && lockedMsg(this, row->locked, row->name)) return {};
    const Id id = f3d::insertModule(prj_, t, width, rowId, after, std::isnan(x) ? freeX(prj_) : x, y, notes);
    if (id.empty()) return {};
    int copies = 0;
    if (linked) {
        const Id def = linkAssembly(prj_, id, libFile, t.description);
        copies = linkedCount(prj_, def);
    }
    commit((linked ? "Связанная копия «" : "Добавлен модуль «") + prj_.assembly(id)->name + "» из библиотеки" +
               (linked ? " (связанных: " + std::to_string(copies) + ")" : std::string()), true);
    return id;
}

bool SceneController::unlinkCmd(const Id& asmId) {
    const Assembly* a = prj_.assembly(asmId);
    if (!a || a->linkDef.empty()) return false;
    const std::string nm = a->name;
    unlinkAssembly(prj_, asmId);
    commit("«" + nm + "» отвязана — дальше правится отдельно", true);
    return true;
}

Id SceneController::addEmptyModule(int line, double width, const std::string& name, double ownH, double ownD, const Id& rowId, const Id& after) {
    Assembly m = makeEmptyModule(prj_, line, width, name);
    m.moduleH = ownH;
    m.moduleD = ownD;
    if (Assembly* row = prj_.assembly(rowId); row && row->type == AssemblyType::KitchenRow) {
        if (lockedMsg(this, row->locked, row->name)) return {};
        auto& v = kitchenLine(m.module) == KitchenLine::Wall ? row->row.wall : row->row.base;
        int at = -1;
        if (auto it = std::find(v.begin(), v.end(), after); !after.empty() && it != v.end()) at = int(it - v.begin()) + 1;
        addToRow(*row, m, at);
    } else {
        applyStandardSize(prj_, m);
        m.placement.x = freeX(prj_);
    }
    const Id id = m.id;
    const std::string nm = m.name;
    prj_.assemblies.push_back(std::move(m));
    commit("Добавлен пустой модуль «" + nm + "»", true);
    return id;
}

// ===================== Компоненты =====================
void SceneController::rebaseFreeform(Assembly& a) {
    if (!a.freeform) return;
    const double W = a.params.get("W"), H = a.params.get("H"), D = a.params.get("D");
    if (std::fabs(W - a.design[0]) < 0.01 && std::fabs(D - a.design[1]) < 0.01 && std::fabs(H - a.design[2]) < 0.01) return;
    const GeneratedAssembly* g = generatedFor(a.id);
    if (!g) return;
    for (auto& c : a.customParts)
        for (const auto& p : g->parts) {
            if (p.id != c.id) continue;
            double* dst[5] = {&c.length, &c.width, &c.x0, &c.y0, &c.z0};
            const double v[5] = {p.length, p.width, p.x0, p.y0, p.z0};
            for (int i = 0; i < 5; ++i) if (c.formula[size_t(i)].empty()) *dst[i] = v[i];
            if (auto it = a.overrides.find(p.roleKey); it != a.overrides.end())   // ручные отверстия — как сейчас стоят
                for (auto& o : it->second.opsAdded)
                    for (const auto& q : p.ops) if (q.id == o.id) o = q;
        }
    a.design = {W, D, H};
}

Id SceneController::newComponent(ComponentMount mount, double W, double H, double D, const std::string& name, int line, const Id& rowId,
                                 const Id& after) {
    Assembly b = makeComponentBody(prj_, mount, W, H, D, name.empty() ? std::string("Свой компонент") : name);
    if (mount == ComponentMount::Row) {
        b.module = line == 1 ? KitchenModule::Wall : line == 2 ? KitchenModule::Tall : KitchenModule::Base;
        if (Assembly* row = prj_.assembly(rowId); row && row->type == AssemblyType::KitchenRow) {
            if (lockedMsg(this, row->locked, row->name)) return {};
            auto& v = kitchenLine(b.module) == KitchenLine::Wall ? row->row.wall : row->row.base;
            int at = -1;
            if (auto it = std::find(v.begin(), v.end(), after); !after.empty() && it != v.end()) at = int(it - v.begin()) + 1;
            addToRow(*row, b, at);
        } else {
            b.placement.x = freeX(prj_);
        }
    } else {
        b.placement.x = freeX(prj_);
    }
    if (mount == ComponentMount::Niche || mount == ComponentMount::DrawerBox || mount == ComponentMount::Front) {
        ComponentDef d;
        d.id = newId();
        d.body = b;
        d.group = mountGroup(mount, KitchenModule::None).toStdString();
        prj_.components.push_back(d);
        b.editsComponent = d.id;
        b.name = "✎ " + b.name;
    }
    const Id id = b.id;
    const std::string nm = b.name;
    prj_.assemblies.push_back(std::move(b));
    commit("Новый компонент «" + nm + "» (" + componentMountName(mount) + ")", true);
    return id;
}

Id SceneController::editComponent(const Id& defId) {
    const ComponentDef* d = prj_.component(defId);
    if (!d) return {};
    for (const auto& a : prj_.assemblies) if (a.editsComponent == defId) return a.id;   // уже открыт
    Assembly b = d->body;
    b.id = newId();
    b.freeform = true;
    b.editsComponent = defId;
    b.name = "✎ " + d->body.name;
    b.kitchenRow.clear();
    b.placement = Placement{};
    b.placement.x = freeX(prj_);
    auto set = [&](const char* n, double v) {
        if (Parameter* p = b.params.find(n); p && v > 0) { char s[32]; std::snprintf(s, sizeof s, "%g", v); p->formula = s; }
    };
    set("W", d->body.design[0]); set("D", d->body.design[1]); set("H", d->body.design[2]);
    const Id id = b.id;
    prj_.assemblies.push_back(std::move(b));
    commit("Редактирование компонента «" + d->body.name + "»", true);
    return id;
}

bool SceneController::applyComponentEdit(const Id& editorAsmId) {
    Assembly* a = prj_.assembly(editorAsmId);
    if (!a || a->editsComponent.empty()) return false;
    ComponentDef* d = prj_.component(a->editsComponent);
    if (!d) return false;
    rebaseFreeform(*a);   // редактор мог быть другого размера — основа = как видно сейчас
    Assembly body = *a;
    body.id = d->body.id.empty() ? newId() : d->body.id;
    body.editsComponent.clear();
    body.placement = Placement{};
    body.visible = true;
    body.locked = false;
    body.hiddenParts.clear();
    if (body.name.rfind("✎ ", 0) == 0) body.name = body.name.substr(std::string("✎ ").size());
    body.design = {body.params.get("W"), body.params.get("D"), body.params.get("H")};
    d->body = body;
    const std::string nm = body.name;
    prj_.assemblies.erase(std::remove_if(prj_.assemblies.begin(), prj_.assemblies.end(), [&](const Assembly& x) { return x.id == editorAsmId; }),
                          prj_.assemblies.end());
    int uses = 0;
    for (const auto& x : prj_.assemblies) uses += int(usedComponents(x).count(d->id));
    commit("Компонент «" + nm + "» применён" + (uses ? " (изделий с ним: " + std::to_string(uses) + ")" : std::string()), true);
    return true;
}

bool SceneController::cancelComponentEdit(const Id& editorAsmId) {
    Assembly* a = prj_.assembly(editorAsmId);
    if (!a || a->editsComponent.empty()) return false;
    const Id def = a->editsComponent;
    const std::string nm = a->name;
    prj_.assemblies.erase(std::remove_if(prj_.assemblies.begin(), prj_.assemblies.end(), [&](const Assembly& x) { return x.id == editorAsmId; }),
                          prj_.assemblies.end());
    // новый компонент без панелей и без вставок — убираем и определение
    if (const ComponentDef* d = prj_.component(def); d && d->body.customParts.empty()) {
        bool used = false;
        for (const auto& x : prj_.assemblies) used |= usedComponents(x).count(def) > 0;
        if (!used) prj_.components.erase(std::remove_if(prj_.components.begin(), prj_.components.end(), [&](const ComponentDef& c) { return c.id == def; }),
                                         prj_.components.end());
    }
    commit("Редактирование «" + nm + "» отменено", true);
    return true;
}

Id SceneController::importLibraryComponent(const AssemblyTemplate& t, const std::string& path) {
    const size_t before = prj_.components.size();
    std::vector<std::string> notes;
    const Id id = importComponent(prj_, t, path, &notes);
    if (id.empty()) return {};
    if (prj_.components.size() != before) commit("Компонент «" + prj_.component(id)->body.name + "» взят из библиотеки", true);
    return id;
}

bool SceneController::setZoneComponent(const Id& asmId, const Id& zoneId, const Id& defId) {
    const ComponentDef* d = defId.empty() ? nullptr : prj_.component(defId);
    return editAssembly(asmId, [&](Assembly& a) {
        Zone* z = a.root.find(zoneId);
        if (!z || !z->leaf()) return false;
        z->fill = d ? ZoneFill::Component : ZoneFill::Empty;
        z->componentId = d ? defId : Id{};
        z->hwChoice.clear();
        return true;
    }, d ? "в нише компонент «" + d->body.name + "»" : std::string("ниша пустая"));
}

bool SceneController::setZoneHwChoice(const Id& asmId, const Id& zoneId, const std::map<std::string, Id>& choice) {
    return editAssembly(asmId, [&](Assembly& a) {
        Zone* z = a.root.find(zoneId);
        if (!z) return false;
        z->hwChoice = choice;
        return true;
    }, "фурнитура компонента в нише");
}

bool SceneController::setFreeformSlots(const Id& asmId, const std::vector<HardwareSlot>& hwSlots, const std::map<std::string, Id>& choice) {
    return editAssembly(asmId, [&](Assembly& a) {
        if (!a.freeform) return false;
        a.hwSlots = hwSlots;
        a.hwChoice = choice;
        return true;
    }, "фурнитура компонента");
}

bool SceneController::setDesignToCurrent(const Id& asmId) {
    Assembly* a = prj_.assembly(asmId);
    if (!a || !a->freeform || lockedMsg(this, a->locked, a->name)) return false;
    rebaseFreeform(*a);
    a->design = {a->params.get("W"), a->params.get("D"), a->params.get("H")};
    commit("«" + a->name + "»: текущий размер — основа растяжения", true);
    return true;
}

// ---------- поворот, зеркало, копия детали ----------
namespace {
struct PartSrc {
    CustomPart c;
    std::vector<Operation> ops;
    double T = 16;
    bool custom = false;
};
}  // namespace

static bool partSource(const Project& prj, const Part& p, PartSrc& s) {
    const Assembly* a = prj.assembly(p.assemblyId);
    if (!a) return false;
    s.T = p.thickness;
    s.custom = p.custom;
    if (p.custom) {
        for (const auto& c : a->customParts) if (c.id == p.id) s.c = c;
        if (s.c.id.empty()) return false;
        if (auto it = a->overrides.find(p.roleKey); it != a->overrides.end()) s.ops = it->second.opsAdded;
        // размеры и положение — как сейчас видно (формулы и растяжение уже посчитаны)
        s.c.x0 = p.x0; s.c.y0 = p.y0; s.c.z0 = p.z0; s.c.length = p.length; s.c.width = p.width;
        return true;
    }
    s.c = customFromPart(p, &s.ops);
    return true;
}

// записать результат: свободная деталь — на её место (связи с ней убираются), иначе — новая свободная деталь
static Id storePart(Assembly& a, PartSrc& s, bool replace) {
    const std::string key = "custom." + s.c.id;
    if (replace) {
        for (auto& c : a.customParts) if (c.id == s.c.id) c = s.c;
        a.mates.erase(std::remove_if(a.mates.begin(), a.mates.end(), [&](const PartMate& m) { return m.part == key || m.target == key; }), a.mates.end());
    } else {
        a.customParts.push_back(s.c);
    }
    PartOverride& o = a.overrides[key];
    o.opsAdded = s.ops;
    o.opsRemoved.clear();
    if (o.empty()) a.overrides.erase(key);
    return s.c.id;
}

Id SceneController::rotatePartCmd(const Id& partId, int axis, int quarterTurns) {
    const Part* p = findPart(partId);
    if (!p) return {};
    Assembly* a = prj_.assembly(p->assemblyId);
    if (!a || lockedMsg(this, a->locked, a->name)) return {};
    rebaseFreeform(*a);
    PartSrc s;
    if (!partSource(prj_, *p, s)) return {};
    const std::string name = p->name;
    const bool custom = s.custom;
    if (!custom) { s.c.id = newId(); s.c.name = name + " (копия)"; }
    rotateCustom(s.c, s.T, axis, quarterTurns, &s.ops);
    const Id id = storePart(*a, s, custom);
    static const char* ax[] = {"X", "Y", "Z"};
    commit("«" + name + "»: " + (quarterTurns % 4 == 2 ? std::string("перевёрнута") : std::string("повёрнута на 90° вокруг ") + ax[axis]) +
           (custom ? "" : " — свободная копия на месте детали"), true);
    return id;
}

Id SceneController::mirrorPartCmd(const Id& partId, bool copyAcrossCenter) {
    const Part* p = findPart(partId);
    if (!p) return {};
    Assembly* a = prj_.assembly(p->assemblyId);
    if (!a || lockedMsg(this, a->locked, a->name)) return {};
    rebaseFreeform(*a);
    PartSrc s;
    if (!partSource(prj_, *p, s)) return {};
    const std::string name = p->name;
    const bool replace = s.custom && !copyAcrossCenter;
    if (!replace) { s.c.id = newId(); s.c.name = name + (copyAcrossCenter ? " (зеркальная)" : " (копия)"); }
    const double plane = copyAcrossCenter ? a->params.get("W") / 2 : s.c.x0 + (s.c.orient == PanelOrient::Vertical ? s.T : s.c.length) / 2;
    mirrorCustom(s.c, s.T, 0, plane, &s.ops);
    const Id id = storePart(*a, s, replace);
    commit("«" + name + "»: " + (copyAcrossCenter ? "зеркальная копия по центру изделия" : "отражена"), true);
    return id;
}

std::vector<Id> SceneController::copyPartCmd(const Id& partId, double dx, double dy, double dz, int count) {
    std::vector<Id> out;
    const Part* p = findPart(partId);
    if (!p || count < 1) return out;
    Assembly* a = prj_.assembly(p->assemblyId);
    if (!a || lockedMsg(this, a->locked, a->name)) return out;
    rebaseFreeform(*a);
    PartSrc s0;
    if (!partSource(prj_, *p, s0)) return out;
    const std::string name = p->name;
    for (int i = 1; i <= count; ++i) {
        PartSrc s = s0;
        s.c.id = newId();
        s.c.name = name + (count > 1 ? " " + std::to_string(i + 1) : std::string(" (копия)"));
        s.c.x0 += dx * i; s.c.y0 += dy * i; s.c.z0 += dz * i;
        s.c.formula = {};
        for (auto& o : s.ops) o.id = newId();
        out.push_back(storePart(*a, s, false));
    }
    commit("«" + name + "»: копий " + std::to_string(count), true);
    return out;
}

bool SceneController::resizePartCmd(const Id& partId, int axis, double lo, double hi) {
    const Part* p = findPart(partId);
    if (!p || !p->custom || hi - lo < 1) return false;
    const Part q = *p;
    double L = q.length, W = q.width, X = q.x0, Y = q.y0, Z = q.z0;
    static const int map[3][3] = {{0, 1, 2}, {0, 2, 1}, {1, 2, 0}};
    const int uAx = map[int(q.orient)][0], vAx = map[int(q.orient)][1];
    if (axis == uAx) L = hi - lo;
    else if (axis == vAx) W = hi - lo;
    else return false;   // толщина — от материала
    (axis == 0 ? X : axis == 1 ? Y : Z) = lo;
    return setPartGeometry(partId, L, W, X, Y, Z);
}

bool SceneController::setJointOverride(const Id& asmId, const std::string& key, const JointOverride& o) {
    return editAssembly(asmId, [&](Assembly& a) {
        if (o.empty()) return a.jointOverrides.erase(key) > 0;
        a.jointOverrides[key] = o;
        return true;
    }, key.rfind("pins:", 0) == 0 ? "полкодержатели полки" : "крепёж стыка");
}

void SceneController::setComponentSource(const Id& defId, const std::string& libFile, const std::string& group) {
    if (ComponentDef* d = prj_.component(defId)) { d->libFile = libFile; d->group = group; }
}

int SceneController::updateComponentsFromLibrary(std::vector<std::string>* notes) {
    const int n = f3d::updateComponentsFromLibrary(prj_, notes);
    if (n > 0) commit("Компоненты обновлены из библиотеки: " + std::to_string(n), true);
    return n;
}

bool SceneController::moveKitchenModule(const Id& moduleId, int delta) {
    Assembly* m = prj_.assembly(moduleId);
    if (!m) return false;
    Assembly* row = rowOf(prj_, *m);
    if (!row || lockedMsg(this, row->locked, row->name)) return false;
    if (!moveInRow(*row, moduleId, delta)) return false;
    commit("«" + m->name + "» переставлен в ряду", true);
    return true;
}

bool SceneController::setKitchenRow(const Id& rowId, const KitchenRowData& d, const std::string& label) {
    Assembly* row = prj_.assembly(rowId);
    if (!row || row->type != AssemblyType::KitchenRow || lockedMsg(this, row->locked, row->name)) return false;
    row->row = d;
    commit("«" + row->name + "»: " + label, true);
    return true;
}

void SceneController::setKitchenStandards(const std::vector<KitchenStandard>& lib) {
    if (lib.empty()) return;
    prj_.kitchenStandards = lib;
    commit("Стандарты кухни изменены", true);
}

void SceneController::addImported(const ImportedObject& o) {
    prj_.imported.push_back(o);
    history_.commit(prj_, "Импорт «" + o.name + "»");
    regenerate(false);
    emit importedChanged();
    emit structureChanged();
}

void SceneController::removeObject(const Id& id) {
    for (size_t i = 0; i < prj_.assemblies.size(); ++i)
        if (prj_.assemblies[i].id == id) {
            if (lockedMsg(this, prj_.assemblies[i].locked, prj_.assemblies[i].name)) return;
            const std::string n = prj_.assemblies[i].name;
            prj_.assemblies.erase(prj_.assemblies.begin() + long(i));
            commit("Удалено «" + n + "»", true);
            return;
        }
    for (size_t i = 0; i < prj_.imported.size(); ++i)
        if (prj_.imported[i].id == id) {
            if (lockedMsg(this, prj_.imported[i].locked, prj_.imported[i].name)) return;
            const std::string n = prj_.imported[i].name;
            prj_.imported.erase(prj_.imported.begin() + long(i));
            history_.commit(prj_, "Удалено «" + n + "»");
            regenerate(false);
            emit importedChanged();
            emit structureChanged();
            return;
        }
}

void SceneController::addCamera(const CameraView& c) {
    prj_.cameras.push_back(c);
    history_.commit(prj_, "Камера «" + c.name + "»");
    emit structureChanged();
}

void SceneController::setRenderSettings(const RenderSettings& r) {
    prj_.render = r;
    history_.commit(prj_, "Настройки рендера");
}

void SceneController::undo() {
    if (!history_.canUndo()) return;
    const std::string label = history_.undoLabel();
    history_.undo(prj_);
    regenerate(false);
    emit structureChanged();
    emit importedChanged();
    emit guidesChanged();
    emit roomsChanged();
    emit drawingsChanged();
    emit dimsChanged();
    emit modelChanged(QString::fromStdString("Отменено: " + label));
}

void SceneController::redo() {
    if (!history_.canRedo()) return;
    const std::string label = history_.redoLabel();
    history_.redo(prj_);
    regenerate(false);
    emit structureChanged();
    emit importedChanged();
    emit guidesChanged();
    emit roomsChanged();
    emit drawingsChanged();
    emit dimsChanged();
    emit modelChanged(QString::fromStdString("Повторено: " + label));
}

// ---------- операции над группой ----------

bool SceneController::worldBox(const Id& id, Box3& out) const {
    Box3 bb{{1e300, 1e300, 1e300}, {-1e300, -1e300, -1e300}};
    bool any = false;
    auto grow = [&](const Box3& b) {
        for (int i = 0; i < 3; ++i) { bb.lo[i] = std::min(bb.lo[i], b.lo[i]); bb.hi[i] = std::max(bb.hi[i], b.hi[i]); }
        any = true;
    };
    if (const Assembly* a = prj_.assembly(id)) {
        if (const GeneratedAssembly* g = generatedFor(id))
            for (const auto& p : g->parts) grow(toWorld(a->placement, partBox(p)));
    } else {
        for (const auto& e : externalObjects(prj_)) if (e.id == id) grow(e.worldBox);
    }
    if (any) out = bb;
    return any;
}

bool SceneController::isLocked(const Id& id) const {
    if (const Room* r = prj_.room(id)) return r->locked;
    if (const Assembly* a = prj_.assembly(id)) return a->locked;
    for (const auto& o : prj_.imported) if (o.id == id) return o.locked;
    return false;
}

static Placement* placementOf(Project& p, const Id& id, std::string* name, bool* locked) {
    if (Assembly* a = p.assembly(id)) { *name = a->name; *locked = a->locked; return &a->placement; }
    for (auto& o : p.imported) if (o.id == id) { *name = o.name; *locked = o.locked; return &o.placement; }
    return nullptr;
}

static std::string fmtMm(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.0f", v);
    return b;
}

void SceneController::moveObjects(const std::vector<Id>& ids, double dx, double dy) {
    if (std::fabs(dx) < 1e-6 && std::fabs(dy) < 1e-6) return;
    int n = 0, skipped = 0;
    bool imported = false;
    std::string name;
    for (const auto& id : ids) {
        bool locked = false;
        Placement* pl = placementOf(prj_, id, &name, &locked);
        if (!pl) continue;
        if (locked) { ++skipped; continue; }
        pl->x += dx;
        pl->y += dy;
        ++n;
        imported = imported || !prj_.assembly(id);
    }
    if (skipped) emit modelChanged(QString("Заблокированные объекты не перемещены: %1").arg(skipped));
    if (!n) return;
    commit((n == 1 ? "«" + name + "»" : std::to_string(n) + " объектов") + ": сдвиг X " + fmtMm(dx) + ", Y " + fmtMm(dy) + " мм", true);
    if (imported) emit importedChanged();
}

void SceneController::rotateObjects(const std::vector<Id>& ids, double angleDeg) {
    int n = 0;
    bool imported = false;
    std::string name;
    const double t = angleDeg * M_PI / 180.0, c = std::cos(t), s = std::sin(t);
    for (const auto& id : ids) {
        Box3 bb;
        if (!worldBox(id, bb)) continue;
        bool locked = false;
        Placement* pl = placementOf(prj_, id, &name, &locked);
        if (!pl || locked) continue;
        // поворот точки привязки вокруг центра габарита: изделие поворачивается на месте
        const double cx = (bb.lo[0] + bb.hi[0]) / 2, cy = (bb.lo[1] + bb.hi[1]) / 2;
        const double x = pl->x - cx, y = pl->y - cy;
        pl->x = cx + c * x - s * y;
        pl->y = cy + s * x + c * y;
        pl->rotZ = std::fmod(pl->rotZ + angleDeg + 720.0, 360.0);
        ++n;
        imported = imported || !prj_.assembly(id);
    }
    if (!n) return;
    commit((n == 1 ? "«" + name + "»" : std::to_string(n) + " объектов") + ": поворот на " + fmtMm(angleDeg) + "°", true);
    if (imported) emit importedChanged();
}

std::vector<Id> SceneController::pasteObjects(const std::vector<Assembly>& asms0, const std::vector<ImportedObject>& objs0) {
    // габарит копируемой группы → вставка справа от всего, что уже стоит в этом ряду
    std::vector<Assembly> asms = asms0;
    std::vector<ImportedObject> objs = objs0;
    if (asms.empty() && objs.empty()) return {};
    double gx0 = 1e300, gx1 = -1e300;
    for (const auto& a : asms) { Box3 b; if (worldBox(a.id, b)) { gx0 = std::min(gx0, b.lo[0]); gx1 = std::max(gx1, b.hi[0]); } }
    for (const auto& o : objs) { Box3 b; if (worldBox(o.id, b)) { gx0 = std::min(gx0, b.lo[0]); gx1 = std::max(gx1, b.hi[0]); } }
    const double shift = gx1 > gx0 ? (gx1 - gx0) + 50 : 1000;  // 50 мм зазор
    std::vector<Id> out;
    for (auto a : asms) {
        a.id = newId();
        a.placement.x += shift;
        a.locked = false;
        if (a.name.find("(копия)") == std::string::npos) a.name += " (копия)";
        out.push_back(a.id);
        prj_.assemblies.push_back(std::move(a));
    }
    for (auto o : objs) {
        o.id = newId();
        o.placement.x += shift;
        o.locked = false;
        out.push_back(o.id);
        prj_.imported.push_back(std::move(o));
    }
    commit("Копирование: " + std::to_string(out.size()) + " объектов", true);
    if (!objs.empty()) emit importedChanged();
    return out;
}

std::vector<Id> SceneController::duplicateObjects(const std::vector<Id>& ids) {
    std::vector<Assembly> asms;
    std::vector<ImportedObject> objs;
    for (const auto& id : ids) {
        if (const Assembly* a = prj_.assembly(id)) asms.push_back(*a);
        for (const auto& o : prj_.imported) if (o.id == id) objs.push_back(o);
    }
    return pasteObjects(asms, objs);
}

void SceneController::mirrorObjects(const std::vector<Id>& ids) {
    int n = 0;
    std::string name;
    for (const auto& id : ids) {
        Assembly* a = prj_.assembly(id);
        if (!a || a->locked) continue;
        a->mirrored = !a->mirrored;
        name = a->name;
        ++n;
    }
    if (n) commit((n == 1 ? "«" + name + "»" : std::to_string(n) + " изделий") + ": зеркальное исполнение", true);
}

Id SceneController::addRoom(const Room& r0) {
    Room r = r0;
    if (r.id.empty()) r.id = newId();
    normalizeRoom(r);
    // имя: «Помещение», «Помещение 2» …
    if (!prj_.rooms.empty()) r.name += " " + std::to_string(prj_.rooms.size() + 1);
    prj_.rooms.push_back(r);
    commit("Добавлено помещение «" + r.name + "»", true);
    emit roomsChanged();
    return r.id;
}

void SceneController::setRoom(const Room& r0, const std::string& label) {
    Room* r = prj_.room(r0.id);
    if (!r) return;
    Room n = r0;
    normalizeRoom(n);
    *r = n;
    commit(label, true);
    emit roomsChanged();
}

const GuideLine* SceneController::guide(const Id& id) const {
    for (const auto& g : prj_.guides) if (g.id == id) return &g;
    return nullptr;
}

Id SceneController::addGuide(const GuideLine& g0, const std::string& label) {
    GuideLine g = g0;
    if (g.id.empty()) g.id = newId();
    prj_.guides.push_back(g);
    history_.commit(prj_, label);
    emit guidesChanged();
    emit modelChanged(QString::fromStdString(label));
    return g.id;
}

// ---------- единая модель: ниши, фасады, свойства деталей ----------

bool SceneController::editAssembly(const Id& asmId, const std::function<bool(Assembly&)>& fn, const std::string& label) {
    Assembly* a = prj_.assembly(asmId);
    if (!a || lockedMsg(this, a->locked, a->name)) return false;
    Assembly backup = *a;
    if (!fn(*a)) { *a = backup; return false; }
    pruneFronts(*a);
    commit("«" + a->name + "»: " + label, true);
    return true;
}

const ZoneBox* SceneController::zoneBox(const Id& asmId, const Id& zid) const {
    if (const GeneratedAssembly* g = generatedFor(asmId))
        for (const auto& z : g->zones) if (z.id == zid) return &z;
    return nullptr;
}

bool SceneController::splitZoneCmd(const Id& asmId, const Id& zid, SplitAxis axis, int parts, double at) {
    const char* what = axis == SplitAxis::X ? "стойками" : "полками";
    return editAssembly(asmId, [&](Assembly& a) { return splitZone(a.root, zid, axis, parts, at); },
                        "ниша разделена " + std::string(what) + " на " + std::to_string(parts));
}

bool SceneController::shelvesCmd(const Id& asmId, const Id& zid, int count, bool adjustable) {
    if (count <= 0) {   // по шагу метода
        const ZoneBox* z = zoneBox(asmId, zid);
        const Assembly* a = prj_.assembly(asmId);
        if (!z || !a) return false;
        const double pitch = prj_.methodOf(*a).shelfPitch;
        count = std::max(1, int(std::lround((z->z1 - z->z0) / pitch)) - 1);
    }
    return editAssembly(asmId, [&](Assembly& a) { return makeShelves(a.root, zid, count, adjustable); },
                        "полок в нише: " + std::to_string(count));
}

bool SceneController::drawersCmd(const Id& asmId, const Id& zid, int count) {
    if (count <= 0) {
        const ZoneBox* z = zoneBox(asmId, zid);
        const Assembly* a = prj_.assembly(asmId);
        if (!z || !a) return false;
        count = std::max(1, int(std::floor((z->z1 - z->z0 + 16) / prj_.methodOf(*a).drawerHeight)));
    }
    return editAssembly(asmId, [&](Assembly& a) {
        // ящики в нише под дверью — внутренние; обычно дверь с ниши снимают
        return makeDrawers(a.root, zid, count);
    }, "ящиков в нише: " + std::to_string(count));
}

bool SceneController::fillCmd(const Id& asmId, const Id& zid, ZoneFill fill) {
    static const char* names[] = {"пусто", "ящик", "штанга"};
    return editAssembly(asmId, [&](Assembly& a) { return setFill(a.root, zid, fill); }, std::string("наполнение ниши: ") + names[int(fill)]);
}

bool SceneController::clearZoneCmd(const Id& asmId, const Id& zid) {
    return editAssembly(asmId, [&](Assembly& a) { return clearZone(a.root, zid); }, "ниша очищена");
}

bool SceneController::zoneSizeCmd(const Id& asmId, const Id& zid, ZoneSize sz) {
    return editAssembly(asmId, [&](Assembly& a) { return setZoneSize(a.root, zid, sz); }, "размер ниши изменён");
}

bool SceneController::dividerCmd(const Id& asmId, const Id& zid, int k, const Divider& d) {
    return editAssembly(asmId, [&](Assembly& a) { return setDivider(a.root, zid, k, d); }, "разделитель изменён");
}

bool SceneController::removeDividerCmd(const Id& asmId, const Id& zid, int k) {
    std::string why;
    const bool ok = editAssembly(asmId, [&](Assembly& a) { return removeDivider(a.root, zid, k, &why); }, "разделитель убран, ниши слиты");
    if (!ok && !why.empty()) emit modelChanged(QString::fromStdString(why));
    return ok;
}

Id SceneController::addFrontCmd(const Id& asmId, const std::vector<Id>& zones, FrontKind kind, HingeSide hinge) {
    Front f;
    f.id = newId();
    f.kind = kind;
    f.hinge = hinge;
    f.zones = zones;
    const bool ok = editAssembly(asmId, [&](Assembly& a) {
        // ниша может быть только под одним фасадом (фасады ящиков — отдельно: ящик может стоять за дверью)
        for (auto& x : a.fronts)
            if (x.kind != FrontKind::Drawer)
            x.zones.erase(std::remove_if(x.zones.begin(), x.zones.end(),
                                         [&](const Id& z) { return std::find(zones.begin(), zones.end(), z) != zones.end(); }),
                          x.zones.end());
        a.fronts.push_back(f);
        return true;
    }, kind == FrontKind::Flap ? "откидной фасад" : kind == FrontKind::DoorPair ? "пара дверей" : "дверь");
    return ok ? f.id : Id{};
}

bool SceneController::setFrontCmd(const Id& asmId, const Front& f) {
    return editAssembly(asmId, [&](Assembly& a) {
        for (auto& x : a.fronts) if (x.id == f.id) { x = f; return true; }
        if (f.kind != FrontKind::Drawer || f.zones.empty()) return false;
        a.fronts.push_back(f);   // фасад ящика: запись со свойствами появляется при первой правке
        return true;
    }, "фасад изменён");
}

bool SceneController::removeFrontCmd(const Id& asmId, const Id& frontId) {
    return editAssembly(asmId, [&](Assembly& a) {
        const auto n = a.fronts.size();
        a.fronts.erase(std::remove_if(a.fronts.begin(), a.fronts.end(), [&](const Front& f) { return f.id == frontId; }), a.fronts.end());
        return n != a.fronts.size();
    }, "фасад убран");
}

bool SceneController::setMethodCmd(const Id& asmId, const Id& methodId) {
    const ConstructionMethod* m = prj_.method(methodId);
    if (!m) return false;
    return editAssembly(asmId, [&](Assembly& a) { a.methodId = methodId; return true; }, "метод конструирования «" + m->name + "»");
}

void SceneController::setMethods(const std::vector<ConstructionMethod>& lib, const std::string& label) {
    if (lib.empty()) return;
    prj_.methods = lib;
    commit(label, true);
}

bool SceneController::editOverride(const Id& partId, const std::function<void(PartOverride&)>& fn, const std::string& label) {
    const Part* p = findPart(partId);
    if (!p) return false;
    Assembly* a = prj_.assembly(p->assemblyId);
    if (!a || lockedMsg(this, a->locked, a->name)) return false;
    const std::string key = p->roleKey;
    if (p->custom) {   // свободная деталь: материал и кромка — в ней самой, отверстия — в общем слое
        auto it = std::find_if(a->customParts.begin(), a->customParts.end(), [&](const CustomPart& c) { return c.id == partId; });
        if (it == a->customParts.end()) return false;
        PartOverride e = a->overrides[key];
        e.materialId = it->materialId; e.edgesSet = true; e.edges = it->edges;
        e.contourSet = !it->contour.empty(); e.contour = it->contour;
        fn(e);
        it->materialId = e.materialId;
        if (e.edgesSet) it->edges = e.edges;
        it->contour = e.contourSet ? e.contour : PartContour{};
        PartOverride& keep = a->overrides[key];
        keep.opsAdded = e.opsAdded; keep.opsRemoved = e.opsRemoved;
        if (keep.empty()) a->overrides.erase(key);
        commit(label, true);
        return true;
    }
    PartOverride& e = a->overrides[key];
    fn(e);
    if (e.empty()) a->overrides.erase(key);
    commit(label, true);
    return true;
}

Id SceneController::addCarpentryCmd(const Id& partA, const Id& partB, CarpentryJoint::Kind kind) {
    const Part* pa = findPart(partA);
    const Part* pb = findPart(partB);
    if (!pa || !pb || pa == pb) return {};
    if (pa->assemblyId != pb->assemblyId) { emit modelChanged("Соединение возможно только между деталями одного изделия"); return {}; }
    Assembly* a = prj_.assembly(pa->assemblyId);
    if (!a || lockedMsg(this, a->locked, a->name)) return {};
    CarpentryJoint j;
    j.id = newId();
    j.kind = kind;
    j.a = pa->roleKey;
    j.b = pb->roleKey;
    // одна пара — одно соединение: прежнее заменяется
    a->carpentry.erase(std::remove_if(a->carpentry.begin(), a->carpentry.end(), [&](const CarpentryJoint& x) {
        return (x.a == j.a && x.b == j.b) || (x.a == j.b && x.b == j.a);
    }), a->carpentry.end());
    a->carpentry.push_back(j);
    commit("«" + pa->name + "» и «" + pb->name + "»: соединение " + carpentryKindName(kind), true);
    return j.id;
}

bool SceneController::setCarpentryCmd(const Id& asmId, const CarpentryJoint& j) {
    Assembly* a = prj_.assembly(asmId);
    if (!a || lockedMsg(this, a->locked, a->name)) return false;
    for (auto& x : a->carpentry)
        if (x.id == j.id) {
            x = j;
            commit(std::string("Соединение ") + carpentryKindName(j.kind) + " изменено", true);
            return true;
        }
    return false;
}

bool SceneController::removeCarpentryCmd(const Id& asmId, const Id& jointId) {
    Assembly* a = prj_.assembly(asmId);
    if (!a || lockedMsg(this, a->locked, a->name)) return false;
    const auto n = a->carpentry.size();
    a->carpentry.erase(std::remove_if(a->carpentry.begin(), a->carpentry.end(), [&](const CarpentryJoint& x) { return x.id == jointId; }), a->carpentry.end());
    if (n == a->carpentry.size()) return false;
    commit("Соединение убрано", true);
    return true;
}

bool SceneController::setPartContourCmd(const Id& partId, const PartContour& c) {
    const Part* p = findPart(partId);
    if (!p) return false;
    std::string err;
    contourSegments(c, p->length, p->width, &err);
    if (!err.empty()) { emit modelChanged(QString::fromStdString("Форма не применена: " + err)); return false; }
    const std::string label = "«" + p->name + "»: " + (c.empty() ? std::string("прямоугольная форма") : "форма — " + contourText(c));
    return editOverride(partId, [&](PartOverride& e) {
        e.contourSet = !c.empty();
        e.contour = c.empty() ? PartContour{} : c;
    }, label);
}

// Сдвиг детали — по её месту в модели: свободная деталь двигается сама (или меняет смещение связи),
// стойка/полка — меняет размеры соседних ниш, остальные детали задаются нишами и корпусом.
bool SceneController::movePart(const Id& partId, double dx, double dy, double dz) {
    const Part* p = findPart(partId);
    if (!p) return false;
    Assembly* a = prj_.assembly(p->assemblyId);
    if (!a || lockedMsg(this, a->locked, a->name)) return false;
    const std::string name = p->name;
    char buf[128];
    std::snprintf(buf, sizeof buf, " сдвинута на %.0f; %.0f; %.0f мм", dx, dy, dz);
    if (p->custom) {
        rebaseFreeform(*a);
        if (a->mateOf(p->roleKey)) {
            for (auto& m : a->mates)
                if (m.part == p->roleKey) { m.off[0] += dx; m.off[1] += dy; m.off[2] += dz; break; }
            commit("«" + name + "»: смещение связи изменено", true);
            return true;
        }
        // положение по формуле: сдвиг дописывается к формуле — привязка к размерам изделия сохраняется
        auto shift = [](std::string& f, double& v, double d) {
            if (std::fabs(d) < 0.05) return;
            v += d;
            if (f.empty()) return;
            char b[48];
            std::snprintf(b, sizeof b, d < 0 ? " - %g" : " + %g", std::fabs(std::round(d * 10) / 10));
            f = "(" + f + ")" + b;
        };
        for (auto& c : a->customParts)
            if (c.id == partId) { shift(c.formula[2], c.x0, dx); shift(c.formula[3], c.y0, dy); shift(c.formula[4], c.z0, dz); }
        commit("«" + name + "»" + buf, true);
        return true;
    }
    if (p->divider >= 0) {
        Zone* z = a->root.find(p->zoneId);
        if (!z || p->divider + 1 >= int(z->kids.size())) return false;
        const bool X = z->split == SplitAxis::X;
        double d = X ? dx : dz;
        if (X && a->mirrored) d = -d;   // в зеркальном изделии ось ниш обратна
        if (std::fabs(d) < 0.05) {
            emit modelChanged(QString::fromStdString("«" + name + "» двигается только " + (X ? "по ширине (X)" : "по высоте (Z)")));
            return false;
        }
        const ZoneBox* ka = zoneBox(a->id, z->kids[p->divider].id);
        const ZoneBox* kb = zoneBox(a->id, z->kids[p->divider + 1].id);
        if (!ka || !kb) return false;
        const double la = (X ? ka->x1 - ka->x0 : ka->z1 - ka->z0) + d, lb = (X ? kb->x1 - kb->x0 : kb->z1 - kb->z0) - d;
        const double minZ = prj_.methodOf(*a).minZone;
        if (la < minZ || lb < minZ) {
            emit modelChanged(QString::fromStdString("Нельзя: ниша станет меньше " + std::to_string(int(minZ)) + " мм"));
            return false;
        }
        const Id idA = z->kids[p->divider].id, idB = z->kids[p->divider + 1].id;
        const bool bRest = z->sizes[p->divider + 1].kind == ZoneSize::Kind::Rest;
        return editAssembly(a->id, [&](Assembly& asmb) {
            setZoneSize(asmb.root, idA, {ZoneSize::Kind::Mm, la});
            if (!bRest) setZoneSize(asmb.root, idB, {ZoneSize::Kind::Mm, lb});
            return true;
        }, "«" + name + "»" + buf);
    }
    emit modelChanged(QString::fromStdString("Положение «" + name + "» задаётся нишами и методом: двигайте стойки и полки или меняйте размеры ниш"));
    return false;
}

std::array<double, 3> SceneController::worldToAssembly(const Id& asmId, const std::array<double, 3>& w, bool vector) const {
    const Assembly* a = prj_.assembly(asmId);
    if (!a) return w;
    const Placement& pl = a->placement;
    const double ang = pl.rotZ * M_PI / 180.0, c = std::cos(ang), s = std::sin(ang);
    const double X = w[0] - (vector ? 0 : pl.x), Y = w[1] - (vector ? 0 : pl.y);
    return {c * X + s * Y, -s * X + c * Y, w[2] - (vector ? 0 : pl.z)};
}

bool SceneController::partPointFractions(const Id& partId, const std::array<double, 3>& world, std::array<double, 3>& f) const {
    const Part* p = findPart(partId);
    if (!p) return false;
    const auto l = worldToAssembly(p->assemblyId, world);
    const auto e = p->extent();
    const double o[3] = {p->x0, p->y0, p->z0};
    for (int i = 0; i < 3; ++i) {
        double v = e[i] > 1e-9 ? (l[i] - o[i]) / e[i] : 0.5;
        v = std::clamp(v, 0.0, 1.0);
        const double r = std::round(v * 2) / 2;
        if (std::fabs(v - r) < 0.01) v = r;
        f[i] = v;
    }
    return true;
}

// Позиционирование «точка к точке». Свободная деталь получает связь (едет за целью).
// Стойка/полка ставится сдвигом разделителя: в дереве ниш она и так следует за соседями.
Id SceneController::addMate(const Id& partId, const std::array<double, 3>& wa, const Id& targetId, const std::array<double, 3>& wb,
                            const std::array<double, 3>& off) {
    const Part* p = findPart(partId);
    const Part* t = findPart(targetId);
    if (!p || !t || p == t) return {};
    if (p->assemblyId != t->assemblyId) {
        emit modelChanged("Связь «точка к точке» — только между деталями одного изделия");
        return {};
    }
    Assembly* a = prj_.assembly(p->assemblyId);
    if (!a || lockedMsg(this, a->locked, a->name)) return {};
    if (!p->custom) {
        const auto la = worldToAssembly(a->id, wa), lb = worldToAssembly(a->id, wb);
        const double d[3] = {lb[0] + off[0] - la[0], lb[1] + off[1] - la[1], lb[2] + off[2] - la[2]};
        if (p->divider < 0) {
            emit modelChanged(QString::fromStdString("«" + p->name + "» стоит по нишам и методу — позиционировать можно стойки, полки и свободные детали"));
            return {};
        }
        return movePart(partId, d[0], d[1], d[2]) ? Id{"divider"} : Id{};
    }
    for (std::string k = t->roleKey; const PartMate* m = a->mateOf(k); k = m->target)
        if (m->target == p->roleKey) {
            emit modelChanged(QString::fromStdString("Нельзя: «" + t->name + "» уже привязана к этой детали — получилось бы кольцо связей"));
            return {};
        }
    PartMate m;
    m.id = newId();
    m.part = p->roleKey;
    m.target = t->roleKey;
    partPointFractions(partId, wa, m.pf);
    partPointFractions(targetId, wb, m.tf);
    m.off = off;
    const std::string pn = p->name, tn = t->name;
    a->mates.erase(std::remove_if(a->mates.begin(), a->mates.end(), [&](const PartMate& x) { return x.part == m.part; }), a->mates.end());
    a->mates.push_back(m);
    commit("«" + pn + "» привязана к «" + tn + "»", true);
    return m.id;
}

bool SceneController::setMateOffset(const Id& asmId, const Id& mateId, const std::array<double, 3>& off) {
    Assembly* a = prj_.assembly(asmId);
    if (!a || lockedMsg(this, a->locked, a->name)) return false;
    for (auto& m : a->mates)
        if (m.id == mateId) {
            m.off = off;
            commit("Смещение связи изменено", true);
            return true;
        }
    return false;
}

bool SceneController::removeMate(const Id& asmId, const Id& mateId) {
    Assembly* a = prj_.assembly(asmId);
    if (!a || lockedMsg(this, a->locked, a->name)) return false;
    auto it = std::find_if(a->mates.begin(), a->mates.end(), [&](const PartMate& m) { return m.id == mateId; });
    if (it == a->mates.end()) return false;
    const std::string key = it->part;
    a->mates.erase(it);
    if (const GeneratedAssembly* g = generatedFor(asmId))   // деталь остаётся там, где её держала связь
        for (const auto& q : g->parts)
            if (q.roleKey == key)
                for (auto& c : a->customParts)
                    if (c.id == q.id) { c.x0 = q.x0; c.y0 = q.y0; c.z0 = q.z0; }
    commit("Связь удалена — деталь оставлена на месте", true);
    return true;
}

bool SceneController::setPartGeometry(const Id& partId, double length, double width, double x0, double y0, double z0) {
    const Part* p = findPart(partId);
    if (!p) return false;
    const Part q = *p;
    if (q.custom) {
        Assembly* a = prj_.assembly(q.assemblyId);
        if (!a || lockedMsg(this, a->locked, a->name)) return false;
        rebaseFreeform(*a);
        // поле, изменённое числом, теряет формулу; остальные формулы остаются
        const double nv[5] = {std::max(1.0, length), std::max(1.0, width), x0, y0, z0};
        const double ov[5] = {q.length, q.width, q.x0, q.y0, q.z0};
        for (auto& c : a->customParts)
            if (c.id == partId) {
                double* dst[5] = {&c.length, &c.width, &c.x0, &c.y0, &c.z0};
                for (int i = 0; i < 5; ++i)
                    if (std::fabs(nv[i] - ov[i]) > 0.05) { *dst[i] = nv[i]; c.formula[size_t(i)].clear(); }
            }
        commit("«" + q.name + "»: размер и положение", true);
        return true;
    }
    if (q.divider >= 0) return movePart(partId, x0 - q.x0, 0, z0 - q.z0);
    emit modelChanged(QString::fromStdString("Размер «" + q.name + "» задаётся нишами и методом"));
    return false;
}

bool SceneController::setCustomFormula(const Id& partId, int field, const std::string& text) {
    const Part* p = findPart(partId);
    if (!p || !p->custom || field < 0 || field > 4) return false;
    Assembly* a = prj_.assembly(p->assemblyId);
    if (!a || lockedMsg(this, a->locked, a->name)) return false;
    const std::string name = p->name;
    try {
        if (!text.empty()) (void)Expression::parse(text);
    } catch (const std::exception& e) {
        emit modelChanged(QString::fromStdString("Формула «" + text + "»: " + e.what()));
        return false;
    }
    for (auto& c : a->customParts)
        if (c.id == partId) c.formula[size_t(field)] = text;
    static const char* what[5] = {"длина", "ширина", "X", "Y", "Z"};
    commit("«" + name + "»: " + what[field] + (text.empty() ? " — числом" : " = " + text), true);
    return true;
}

bool SceneController::resetPart(const Id& partId) {
    const Part* p = findPart(partId);
    if (!p || p->custom) return false;
    Assembly* a = prj_.assembly(p->assemblyId);
    if (!a || lockedMsg(this, a->locked, a->name)) return false;
    if (!a->overrides.erase(p->roleKey)) return false;
    commit("«" + p->name + "»: свойства — как в методе", true);
    return true;
}

// Удаление детали — по её месту в модели
bool SceneController::removePart(const Id& partId) {
    const Part* p = findPart(partId);
    if (!p) return false;
    const Part q = *p;
    Assembly* a = prj_.assembly(q.assemblyId);
    if (!a) return false;
    if (q.custom)
        return editAssembly(a->id, [&](Assembly& x) {
            x.customParts.erase(std::remove_if(x.customParts.begin(), x.customParts.end(), [&](const CustomPart& c) { return c.id == partId; }),
                                x.customParts.end());
            x.mates.erase(std::remove_if(x.mates.begin(), x.mates.end(), [&](const PartMate& m) { return m.part == q.roleKey || m.target == q.roleKey; }),
                          x.mates.end());
            x.overrides.erase(q.roleKey);
            return true;
        }, "удалена деталь «" + q.name + "»");
    if (q.divider >= 0) return removeDividerCmd(a->id, q.zoneId, q.divider);
    if (!q.frontId.empty()) return removeFrontCmd(a->id, q.frontId);
    if (q.role == PartRole::DrawerFront || q.role == PartRole::DrawerSide || q.role == PartRole::DrawerBack || q.role == PartRole::DrawerBottom)
        return fillCmd(a->id, q.zoneId, ZoneFill::Empty);
    emit modelChanged(QString::fromStdString("«" + q.name + "» — деталь корпуса: она задаётся методом конструирования"));
    return false;
}

Id SceneController::insertTemplate(const AssemblyTemplate& t, std::vector<std::string>* notes) {
    double x = 0;
    bool any = false;
    for (const auto& a : prj_.assemblies) {
        Box3 b;
        if (worldBox(a.id, b)) { x = any ? std::max(x, b.hi[0]) : b.hi[0]; any = true; }
    }
    const Id id = f3d::insertTemplate(prj_, t, any ? x + 50 : 0, 0, notes);
    commit("Вставлен шаблон «" + t.name + "»", true);
    return id;
}

// ---------- ручная присадка (общий слой свойств детали) ----------
Id SceneController::addPartOp(const Id& partId, const Operation& op0) {
    const Part* p = findPart(partId);
    if (!p) return {};
    Operation op = op0;
    if (op.id.empty()) op.id = newId();
    const std::string label = "«" + p->name + "»: добавлено отверстие Ø" + std::to_string(int(std::lround(op.diameter)));
    return editOverride(partId, [&](PartOverride& e) { e.opsAdded.push_back(op); }, label) ? op.id : Id{};
}

bool SceneController::setPartOp(const Id& partId, const Operation& op) {
    const Part* p = findPart(partId);
    if (!p) return false;
    return editOverride(partId, [&](PartOverride& e) {
        auto it = std::find_if(e.opsAdded.begin(), e.opsAdded.end(), [&](const Operation& o) { return o.id == op.id; });
        if (it != e.opsAdded.end()) { *it = op; return; }
        e.opsRemoved.push_back(op.id);   // автоматическое — убрать и поставить ручное на его место
        Operation m = op;
        m.id = derivedId(op.id, "manual");
        e.opsAdded.push_back(m);
    }, "«" + p->name + "»: отверстие изменено вручную");
}

bool SceneController::removePartOp(const Id& partId, const Id& opId) {
    const Part* p = findPart(partId);
    if (!p) return false;
    return editOverride(partId, [&](PartOverride& e) {
        const auto n = e.opsAdded.size();
        e.opsAdded.erase(std::remove_if(e.opsAdded.begin(), e.opsAdded.end(), [&](const Operation& o) { return o.id == opId; }), e.opsAdded.end());
        if (n == e.opsAdded.size()) e.opsRemoved.push_back(opId);
    }, "«" + p->name + "»: отверстие удалено вручную");
}

bool SceneController::resetPartOps(const Id& partId) {
    const Part* p = findPart(partId);
    if (!p) return false;
    return editOverride(partId, [](PartOverride& e) { e.opsAdded.clear(); e.opsRemoved.clear(); },
                        "«" + p->name + "»: присадка возвращена к автоматической");
}

Id SceneController::addCustomPart(const Id& asmId, const CustomPart& c0) {
    Assembly* a = prj_.assembly(asmId);
    if (!a || lockedMsg(this, a->locked, a->name)) return {};
    CustomPart c = c0;
    if (c.id.empty()) c.id = newId();
    rebaseFreeform(*a);
    if (a->freeform) c.edgesAuto = true;   // в своей модели кромка по умолчанию — по правилам (передний, видимый, скрытый)
    a->customParts.push_back(c);
    commit("«" + a->name + "»: добавлена деталь «" + c.name + "»", true);
    return c.id;
}

namespace {
Id bodyMaterial(const Project& prj, const Assembly* a) {
    if (a)
        if (auto it = a->materialSlots.find("body"); it != a->materialSlots.end() && prj.material(it->second)) return it->second;
    for (const auto& m : prj.materials) if (m.kind != MaterialKind::Glass && m.thickness >= 10) return m.id;
    return prj.materials.empty() ? Id{} : prj.materials[0].id;
}
Assembly emptyFreeform(const Project& prj, int n) {
    Assembly b = makeComponentBody(prj, ComponentMount::Room, 1, 1, 1, "Изделие " + std::to_string(n));
    b.customParts.clear();
    b.mates.clear();
    for (const char* n : {"W", "H", "D"})   // пустое изделие — габарит растёт под нарисованное
        if (Parameter* p = b.params.find(n)) p->minValue = 0;
    return b;
}
}  // namespace

Id SceneController::addUnderlayCmd(const Underlay& u0) {
    Underlay u = u0;
    if (u.id.empty()) u.id = newId();
    prj_.underlays.push_back(u);
    commit("Подложка «" + u.name + "» добавлена", false);
    return u.id;
}

bool SceneController::setUnderlayCmd(const Underlay& u, const std::string& label) {
    for (auto& x : prj_.underlays)
        if (x.id == u.id) {
            x = u;
            commit(label.empty() ? "Подложка «" + u.name + "» изменена" : label, false);
            return true;
        }
    return false;
}

bool SceneController::removeUnderlayCmd(const Id& id) {
    const auto n = prj_.underlays.size();
    prj_.underlays.erase(std::remove_if(prj_.underlays.begin(), prj_.underlays.end(), [&](const Underlay& x) { return x.id == id; }), prj_.underlays.end());
    if (n == prj_.underlays.size()) return false;
    commit("Подложка удалена", false);
    return true;
}

double SceneController::drawThickness(const Id& asmId) const {
    const Material* m = prj_.material(bodyMaterial(prj_, prj_.assembly(asmId)));
    return m ? m->thickness : 16;
}

Id SceneController::newEmptyAssemblyCmd() {
    int n = 1;
    for (const auto& a : prj_.assemblies) if (a.type != AssemblyType::KitchenRow) ++n;
    Assembly b = emptyFreeform(prj_, n);
    b.placement.x = prj_.assemblies.empty() ? 0 : freeX(prj_);
    prj_.assemblies.push_back(b);
    commit("Новое изделие «" + b.name + "» — рисуйте панели мышью", true);
    return b.id;
}

std::pair<Id, Id> SceneController::drawPanelCmd(const Id& asmId, PanelOrient o, const double lo[3], const double hi[3]) {
    Assembly* a = prj_.assembly(asmId);
    if (a && (a->type == AssemblyType::KitchenRow || lockedMsg(this, a->locked, a->name))) a = nullptr;
    if (!a) {   // с нуля: новое изделие, начало — у нарисованного
        int n = 1;
        for (const auto& x : prj_.assemblies) if (x.type != AssemblyType::KitchenRow) ++n;
        Assembly b = emptyFreeform(prj_, n);
        b.placement.x = std::floor(lo[0]);
        b.placement.y = std::floor(lo[1]);
        b.placement.z = 0;
        prj_.assemblies.push_back(b);
        a = &prj_.assemblies.back();
    }
    // мир → изделие (поворот на 90° меняет вертикальную и фронтальную)
    const gp_Trsf inv = assemblyTrsf(a->placement).Inverted();
    gp_Pnt p0(lo[0], lo[1], lo[2]), p1(hi[0], hi[1], hi[2]);
    p0.Transform(inv);
    p1.Transform(inv);
    DrawBox box{{std::min(p0.X(), p1.X()), std::min(p0.Y(), p1.Y()), std::min(p0.Z(), p1.Z())},
                {std::max(p0.X(), p1.X()), std::max(p0.Y(), p1.Y()), std::max(p0.Z(), p1.Z())}};
    const double r = std::fmod(std::fabs(a->placement.rotZ), 180.0);
    if (o != PanelOrient::Horizontal && std::fabs(r - 90) < 1) o = o == PanelOrient::Vertical ? PanelOrient::Frontal : PanelOrient::Vertical;
    // нарисованная панель — нейтральная: назначение (дно, полка, бок…) выбирает конструктор в свойствах
    int cnt = 1;
    for (const auto& c : a->customParts) if (c.roleSet && c.role == PartRole::Panel) ++cnt;
    CustomPart c = customFromBox(o, box, "Панель " + std::to_string(cnt));
    c.roleSet = true;
    c.role = PartRole::Panel;
    c.edgesAuto = false;
    c.materialId = bodyMaterial(prj_, a);   // толщина — как в превью
    rebaseFreeform(*a);
    a->customParts.push_back(c);
    if (a->freeform) {
        // габарит растёт под нарисованное; ушло в минус — изделие сдвигается, детали остаются на месте
        const int kAx[3][3] = {{0, 1, 2}, {0, 2, 1}, {1, 2, 0}};
        double mn[3] = {0, 0, 0}, mx[3] = {0, 0, 0};
        bool any = false;
        for (const auto& x : a->customParts) {
            if (!x.formula[0].empty() || !x.formula[1].empty() || !x.formula[2].empty() || !x.formula[3].empty() || !x.formula[4].empty()) continue;
            const Material* m = prj_.material(x.materialId.empty() ? bodyMaterial(prj_, a) : x.materialId);
            const double ext[3] = {x.length, x.width, m ? m->thickness : 16};
            double l[3] = {x.x0, x.y0, x.z0}, h[3] = {x.x0, x.y0, x.z0};
            for (int i = 0; i < 3; ++i) h[kAx[int(x.orient)][i]] += ext[i];
            for (int k = 0; k < 3; ++k) {
                mn[k] = any ? std::min(mn[k], l[k]) : l[k];
                mx[k] = any ? std::max(mx[k], h[k]) : h[k];
            }
            any = true;
        }
        if (any) {
            double sh[3] = {std::min(0.0, mn[0]), std::min(0.0, mn[1]), std::min(0.0, mn[2])};
            if (sh[0] != 0 || sh[1] != 0 || sh[2] != 0) {
                for (auto& x : a->customParts) { x.x0 -= sh[0]; x.y0 -= sh[1]; x.z0 -= sh[2]; }
                gp_Pnt o0(sh[0], sh[1], sh[2]);
                o0.Transform(assemblyTrsf(a->placement));
                a->placement.x = o0.X(); a->placement.y = o0.Y(); a->placement.z = o0.Z();
                for (int k = 0; k < 3; ++k) mx[k] -= sh[k];
            }
            const char* nm[3] = {"W", "D", "H"};
            for (int k = 0; k < 3; ++k) {
                Parameter* p = a->params.find(nm[k]);
                if (!p) continue;
                const double cur = a->params.get(nm[k]);
                if (mx[k] > cur + 0.05) {
                    char b[32];
                    std::snprintf(b, sizeof b, "%g", std::round(mx[k] * 10) / 10);
                    p->formula = b;
                    p->maxValue = std::max(p->maxValue, mx[k] + 1000);
                }
            }
            a->design = {std::max(a->params.get("W"), mx[0]), std::max(a->params.get("D"), mx[1]), std::max(a->params.get("H"), mx[2])};
        }
    }
    const Id aid = a->id;
    commit("«" + a->name + "»: нарисована «" + c.name + "» " + std::to_string(int(std::round(c.length))) + "×" +
               std::to_string(int(std::round(c.width))),
           true);
    return {aid, c.id};
}

bool SceneController::setCustomPart(const Id& asmId, const CustomPart& c, const std::string& label) {
    Assembly* a = prj_.assembly(asmId);
    if (!a || lockedMsg(this, a->locked, a->name)) return false;
    for (auto& x : a->customParts)
        if (x.id == c.id) {
            x = c;
            commit(label, true);
            return true;
        }
    return false;
}

Id SceneController::addModelDim(const ModelDim& d0) {
    ModelDim d = d0;
    if (d.id.empty()) d.id = newId();
    prj_.dims.push_back(d);
    history_.commit(prj_, "Размер в модели");
    emit dimsChanged();
    emit modelChanged("Добавлен размер");
    return d.id;
}

bool SceneController::removeModelDim(const Id& id) {
    const auto n = prj_.dims.size();
    prj_.dims.erase(std::remove_if(prj_.dims.begin(), prj_.dims.end(), [&](const ModelDim& d) { return d.id == id; }), prj_.dims.end());
    if (n == prj_.dims.size()) return false;
    history_.commit(prj_, "Удалён размер");
    emit dimsChanged();
    emit modelChanged("Удалён размер");
    return true;
}

void SceneController::setDrawings(const std::vector<DrawingSheetDef>& d, const std::string& label) {
    prj_.drawings = d;
    history_.commit(prj_, label);
    emit drawingsChanged();
    emit dimsChanged();
    emit modelChanged(QString::fromStdString(label));
}

void SceneController::setDrawingStyle(const DrawingStyle& st, const std::string& label) {
    prj_.drawingStyle = st;
    history_.commit(prj_, label);
    emit drawingsChanged();
    emit dimsChanged();
    emit modelChanged(QString::fromStdString(label));
}

bool SceneController::moveGuide(const Id& id, double dx, double dy, double dz) {
    for (auto& g : prj_.guides)
        if (g.id == id) {
            g.px += dx; g.py += dy; g.pz += dz;
            history_.commit(prj_, "Перемещена вспомогательная линия");
            emit guidesChanged();
            emit modelChanged(QString("Линия сдвинута на %1 мм").arg(std::hypot(dx, dy, dz), 0, 'f', 0));
            return true;
        }
    return false;
}

void SceneController::clearGuides() {
    if (prj_.guides.empty()) return;
    const size_t n = prj_.guides.size();
    prj_.guides.clear();
    history_.commit(prj_, "Удалены все вспомогательные линии");
    emit guidesChanged();
    emit modelChanged(QString("Удалены вспомогательные линии: %1").arg(n));
}

void SceneController::removeObjects(const std::vector<Id>& ids) {
    int n = 0, skipped = 0;
    bool imported = false;
    {  // ручные размеры
        const auto before = prj_.dims.size();
        prj_.dims.erase(std::remove_if(prj_.dims.begin(), prj_.dims.end(), [&](const ModelDim& d) {
            return std::find(ids.begin(), ids.end(), d.id) != ids.end();
        }), prj_.dims.end());
        if (prj_.dims.size() != before) {
            n += int(before - prj_.dims.size());
            emit dimsChanged();
        }
    }
    {  // помещения
        bool roomsRemoved = false;
        for (const auto& id : ids)
            for (size_t i = 0; i < prj_.rooms.size(); ++i)
                if (prj_.rooms[i].id == id) {
                    if (prj_.rooms[i].locked) { ++skipped; break; }
                    prj_.rooms.erase(prj_.rooms.begin() + long(i));
                    ++n;
                    roomsRemoved = true;
                    break;
                }
        if (roomsRemoved) emit roomsChanged();
    }
    {  // вспомогательные линии удаляются без пересчёта изделий
        const size_t before = prj_.guides.size();
        prj_.guides.erase(std::remove_if(prj_.guides.begin(), prj_.guides.end(),
                                         [&](const GuideLine& g) { return std::find(ids.begin(), ids.end(), g.id) != ids.end(); }),
                          prj_.guides.end());
        if (prj_.guides.size() != before) {
            history_.commit(prj_, "Удалено вспомогательных линий: " + std::to_string(before - prj_.guides.size()));
            emit guidesChanged();
            emit modelChanged(QString("Удалено вспомогательных линий: %1").arg(before - prj_.guides.size()));
        }
    }
    for (const auto& id : ids) {
        if (isLocked(id)) { ++skipped; continue; }
        const size_t before = prj_.assemblies.size() + prj_.imported.size();
        prj_.assemblies.erase(std::remove_if(prj_.assemblies.begin(), prj_.assemblies.end(), [&](const Assembly& a) { return a.id == id; }),
                              prj_.assemblies.end());
        const size_t mid = prj_.imported.size();
        prj_.imported.erase(std::remove_if(prj_.imported.begin(), prj_.imported.end(), [&](const ImportedObject& o) { return o.id == id; }),
                            prj_.imported.end());
        imported = imported || prj_.imported.size() != mid;
        n += int(before - prj_.assemblies.size() - prj_.imported.size());
    }
    if (skipped) emit modelChanged(QString("Заблокированные объекты не удалены: %1").arg(skipped));
    if (!n) return;
    commit("Удалено объектов: " + std::to_string(n), true);
    if (imported) emit importedChanged();
}

void SceneController::setShowOperations(bool on) {
    if (showOps_ == on) return;
    showOps_ = on;
    startBuild(false);  // подписи изменились — перестроятся все детали
}

// ---------- пересчёт и построение ----------

void SceneController::regenerate(bool full) {
    gen_ = regenerateAll(prj_);
    notes_.clear();
    for (const auto& g : gen_) {
        const Assembly* a = prj_.assembly(g.assemblyId);
        for (const auto& n : g.notes) notes_.push_back((a ? a->name + ": " : std::string()) + n);
    }
    diag_ = runChecks(prj_, gen_, externalObjects(prj_));
    ++revision_;
    emit diagnosticsChanged();
    startBuild(full);
}

std::string SceneController::signature(const Part& p, const Assembly& a) const {
    char b[512];
    std::snprintf(b, sizeof b, "%d|%.4f|%.4f|%.4f|%.4f|%.4f|%.4f|%.4f|%.4f|%.4f|%.4f|%s|%d|%zu", int(p.orient), p.x0, p.y0, p.z0,
                  p.length, p.width, p.thickness, a.placement.x, a.placement.y, a.placement.z, a.placement.rotZ, p.materialId.c_str(),
                  int(showOps_), p.ops.size());
    std::string s = b;
    for (const auto& op : p.ops)
        if (showOps_ || op.purpose == "окно под стекло" || op.purpose == "фрезеровка" || op.purpose == "четверть под стекло") {
            std::snprintf(b, sizeof b, "|%d%d%.3f,%.3f,%.3f,%.3f,%d,%.3f,%.3f,%.3f", int(op.type), int(op.face), op.p1, op.p2,
                          op.diameter, op.depth, int(op.through), op.offset, op.width, op.end);
            s += b;
        }
    for (int k = 0; k < 4; ++k)   // скос торца (ус)
        if (p.bevel[size_t(k)] > 0) { std::snprintf(b, sizeof b, "|b%d,%.3f,%d", k, p.bevel[size_t(k)], int(p.bevelShortA[size_t(k)])); s += b; }
    if (!p.contour.empty()) {   // форма в плане меняет тело
        for (const auto& c : p.contour.corners) { std::snprintf(b, sizeof b, "|c%d,%.3f,%.3f", int(c.kind), c.a, c.b); s += b; }
        for (double v : p.contour.bulge) { std::snprintf(b, sizeof b, "|g%.3f", v); s += b; }
    }
    // материал влияет на цвет, а не на геометрию, но цвет назначается при отображении — учитываем
    if (const Material* m = prj_.material(p.materialId)) s += "|" + m->color + std::to_string(m->roughness);
    return s;
}

void SceneController::startBuild(bool full) {
    if (watcher_.isRunning()) {
        pending_ = true;
        pendingFull_ = pendingFull_ || full;
        return;
    }
    BuildJob job;
    job.ops = showOps_;
    std::set<QString> current;
    for (const auto& g : gen_) {
        const Assembly* a = prj_.assembly(g.assemblyId);
        if (!a || !a->visible) continue;
        for (const auto& p : g.parts) {
            if (!partShown(*a, p)) continue;
            const QString id = QString::fromStdString(p.id);
            current.insert(id);
            const std::string sig = signature(p, *a);
            auto it = cache_.find(id);
            if (it == cache_.end() || it->sig != sig || full) {
                job.parts.push_back(p);
                job.asms.push_back(*a);
                job.sigs.push_back(sig);
            }
        }
    }
    for (auto it = cache_.begin(); it != cache_.end();) {
        if (!current.count(it.key())) {
            pendingRemoved_.push_back(it.key().toStdString());
            it = cache_.erase(it);
        } else ++it;
    }
    if (full) {
        cache_.clear();
        nextFull_ = true;
    }
    if (job.parts.empty() && !full) {
        std::vector<Id> removed;
        removed.swap(pendingRemoved_);
        emit shapesReady({}, removed, false);
        emit recomputeState(QString("Готово · деталей %1").arg(cache_.size()), false);
        return;
    }
    emit recomputeState(QString("Построение тел: %1 дет.%2…").arg(job.parts.size()).arg(job.ops ? " с присадкой" : ""), true);
    const quint64 rev = revision_;
    watcher_.setFuture(QtConcurrent::run([job = std::move(job), rev]() {
        BuildResult r;
        r.rev = rev;
        r.sigs = job.sigs;
        r.shapes.resize(job.parts.size());
        OSD_Parallel::For(0, int(job.parts.size()), [&](int i) {
            const Part& p = job.parts[i];
            PartShape& ps = r.shapes[i];
            ps.partId = p.id; ps.assemblyId = p.assemblyId; ps.role = p.role; ps.name = p.name; ps.materialId = p.materialId;
            bool failed = false;
            TopoDS_Shape local = buildPartLocal(p, job.ops, &failed);
            ps.shape = local.Moved(TopLoc_Location(assemblyTrsf(job.asms[i].placement).Multiplied(partLocalTrsf(p))));
            ps.opsFailed = failed;
        });
        return r;
    }));
}

std::vector<PartShape> SceneController::productionShapes() {
    return buildShapes(prj_, gen_, {true, true});
}

void SceneController::markDocumentIssued(const QString& name) { issued_[name] = revision_; }

QStringList SceneController::outdatedDocuments() const {
    QStringList out;
    for (auto it = issued_.cbegin(); it != issued_.cend(); ++it)
        if (it.value() != revision_) out << it.key();
    return out;
}

}  // namespace f3d
