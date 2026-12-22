// Контроллер проекта: единая модель → пересчёт по правилам → проверки →
// асинхронное построение тел OCCT с кэшем (перестраиваются только
// изменившиеся детали) → отображение. История изменений, ассоциативность
// документов (какие выгрузки устарели).
#pragma once
#include <limits>
#include <QFutureWatcher>
#include <QHash>
#include <QObject>

#include <functional>
#include <QString>

#include "furniture/CabinetGenerator.h"
#include "furniture/Checks.h"
#include "geom/ShapeBuilder.h"
#include "io/ProjectFile.h"
#include "io/Templates.h"
#include "io/ModuleLibrary.h"

namespace f3d {

class SceneController : public QObject {
    Q_OBJECT
public:
    explicit SceneController(QObject* parent = nullptr);

    Project& project() { return prj_; }
    const Project& project() const { return prj_; }
    const std::vector<GeneratedAssembly>& generated() const { return gen_; }
    const Diagnostics& diagnostics() const { return diag_; }
    History& history() { return history_; }
    const QString& filePath() const { return path_; }
    void setFilePath(const QString& p) { path_ = p; }
    bool isModified() const { return history_.isModified(); }
    const Part* findPart(const Id& id, const GeneratedAssembly** owner = nullptr) const;
    const GeneratedAssembly* generatedFor(const Id& asmId) const;
    const std::vector<std::string>& lastNotes() const { return notes_; }

    // ---- файлы ----
    void newProject(bool withSample = true);
    bool open(const QString& path, Diagnostics& diag, QString* error);
    void openProject(Project p);   // готовый проект без файла (примеры приёмки)
    bool save(const QString& path, QString* error);
    bool writeAutosave(const QString& path);

    // ---- изменения (каждое — один шаг истории) ----
    bool setParameterFormula(const Id& asmId, const std::string& name, const std::string& formula);
    // свои параметры изделия/компонента: имя — латиница, без пробелов; W, H, D и параметры, от которых зависят другие, не удаляются
    bool addParameter(const Id& asmId, const Parameter& p);
    bool removeParameter(const Id& asmId, const std::string& name);
    bool setParameterMeta(const Id& asmId, const std::string& name, const std::string& label, const std::string& unit, bool exposed,
                          const std::string& category);
    // вставка компонента в нишу: свои значения открытых параметров и смещение
    bool setZoneUse(const Id& asmId, const Id& zoneId, const std::map<std::string, std::string>& params, const std::array<double, 3>& offset);
    void setPlacement(const Id& id, const Placement& pl);
    void setMaterialSlot(const Id& asmId, const std::string& slot, const Id& materialId);
    void setEdgeSlot(const Id& asmId, const std::string& slot, const Id& edgeId);
    void setHardwareSlot(const Id& asmId, const std::string& slot, const Id& defId);
    void setHardwareCatalog(const std::vector<HardwareDef>& lib, const std::string& label);
    void setRule(const std::string& key, double value);
    void setMaterial(const Material& m);
    void setEdge(const EdgeBand& e);
    void rename(const Id& id, const std::string& name);
    void setVisible(const Id& id, bool visible);
    void setLocked(const Id& id, bool locked);
    int showAllHidden();  // показать все скрытые изделия, детали и объекты одним шагом истории, снять изоляцию; возвращает их число
    // ---- скрытие деталей и изоляция ----
    void setPartsHidden(const std::vector<Id>& partIds, bool hidden);   // скрытие сохраняется в проекте
    void isolate(const std::vector<Id>& ids);   // показать только эти детали/изделия (временно, не в файле)
    void clearIsolation();
    bool isolated() const { return !isolated_.empty(); }
    bool partShown(const Assembly& a, const Part& p) const;
    int hiddenCount() const;   // скрытых изделий, деталей, объектов (+1, если есть изоляция)
    Id addCabinet();
    // ---- кухня ----
    Id addKitchenRow(int roomIndex, int wall, const Id& standardId);   // roomIndex < 0 — ряд без помещения
    Id addKitchenModule(const Id& rowId, KitchenModule kind, double width, const Id& after = {});
    bool moveKitchenModule(const Id& moduleId, int delta);
    // библиотека модулей: вставить в ряд (после after) или, без ряда, в помещение рядом с остальными
    // x, y — место на полу (NaN — справа от всего); linked — связанная копия (правка одной меняет все копии из того же файла)
    Id insertLibraryModule(const AssemblyTemplate& t, double width, const Id& rowId, const Id& after, std::vector<std::string>* notes,
                           double x = std::numeric_limits<double>::quiet_NaN(), double y = 0, bool linked = false, const std::string& libFile = {});
    bool unlinkCmd(const Id& asmId);
    Id addEmptyModule(int line, double width, const std::string& name, double ownH, double ownD, const Id& rowId, const Id& after);
    // ---- компоненты (свои модели из панелей) ----
    // Новый компонент: «в помещение»/«в ряд» — свободное изделие; «в нишу»/«короб ящика»/«фасад» — определение проекта
    // и изделие-редактор рядом со всем (правка панелей как обычно, затем «Применить компонент»). Возвращает id изделия.
    Id newComponent(ComponentMount mount, double W, double H, double D, const std::string& name, int line, const Id& rowId, const Id& after);
    Id editComponent(const Id& defId);                       // открыть определение в изделии-редакторе (в проектном габарите)
    bool applyComponentEdit(const Id& editorAsmId);          // записать в определение — обновятся все вставки; редактор убрать
    bool cancelComponentEdit(const Id& editorAsmId);
    Id importLibraryComponent(const AssemblyTemplate& t, const std::string& path);   // определение из файла библиотеки (без дублей)
    bool setZoneComponent(const Id& asmId, const Id& zoneId, const Id& defId);       // пусто — ниша пустая
    bool setZoneHwChoice(const Id& asmId, const Id& zoneId, const std::map<std::string, Id>& choice);
    bool setFreeformSlots(const Id& asmId, const std::vector<HardwareSlot>& hwSlots, const std::map<std::string, Id>& choice);
    bool setDesignToCurrent(const Id& asmId);                // текущий размер свободной модели — проектный (основа растяжения)
    int updateComponentsFromLibrary(std::vector<std::string>* notes);
    // ---- поворот, зеркало, копия детали: свободная — меняется сама; по правилам — появляется свободная копия ----
    Id rotatePartCmd(const Id& partId, int axis, int quarterTurns);          // 90° × n вокруг оси изделия (0 X, 1 Y, 2 Z)
    Id mirrorPartCmd(const Id& partId, bool copyAcrossCenter);              // на месте (перевернуть по X) / зеркальная копия по центру изделия
    std::vector<Id> copyPartCmd(const Id& partId, double dx, double dy, double dz, int count);   // копии со сдвигом (массив)
    bool resizePartCmd(const Id& partId, int axis, double lo, double hi);   // растяжение: грани по оси изделия
        // замена крепежа стыка / полкодержателей полки (пустая замена — как в изделии)
    bool setJointOverride(const Id& asmId, const std::string& key, const JointOverride& o);
        void setComponentSource(const Id& defId, const std::string& libFile, const std::string& group);   // без истории: откуда взят
    // свободная модель другого размера: перед правкой своих панелей их текущая геометрия становится основой
    void rebaseFreeform(Assembly& a);
    bool setKitchenRow(const Id& rowId, const KitchenRowData& d, const std::string& label);
    void setKitchenStandards(const std::vector<KitchenStandard>& lib);
    void addImported(const ImportedObject& o);
    void removeObject(const Id& id);
    void addCamera(const CameraView& c);
    void setRenderSettings(const RenderSettings& r);
    void undo();
    void redo();

    // ---- единая модель изделия: ниши, фасады, метод, свойства деталей (каждая команда — один шаг истории) ----
    bool editAssembly(const Id& asmId, const std::function<bool(Assembly&)>& fn, const std::string& label);
    const ZoneBox* zoneBox(const Id& asmId, const Id& zid) const;
    bool splitZoneCmd(const Id& asmId, const Id& zid, SplitAxis axis, int parts, double at = -1);
    bool shelvesCmd(const Id& asmId, const Id& zid, int count, bool adjustable = true);   // count 0 — по шагу метода
    bool drawersCmd(const Id& asmId, const Id& zid, int count);                           // count 0 — по высоте ящика метода
    bool fillCmd(const Id& asmId, const Id& zid, ZoneFill fill);
    bool clearZoneCmd(const Id& asmId, const Id& zid);
    bool zoneSizeCmd(const Id& asmId, const Id& zid, ZoneSize sz);
    bool dividerCmd(const Id& asmId, const Id& zid, int k, const Divider& d);
    bool removeDividerCmd(const Id& asmId, const Id& zid, int k);
    Id addFrontCmd(const Id& asmId, const std::vector<Id>& zones, FrontKind kind = FrontKind::Door, HingeSide hinge = HingeSide::Auto);
    bool setFrontCmd(const Id& asmId, const Front& f);
    bool removeFrontCmd(const Id& asmId, const Id& frontId);
    bool setMethodCmd(const Id& asmId, const Id& methodId);
    void setMethods(const std::vector<ConstructionMethod>& lib, const std::string& label);
    // Свойства детали поверх метода: материал, кромка, отверстия
    bool editOverride(const Id& partId, const std::function<void(PartOverride&)>& fn, const std::string& label);
    // столярные соединения двух деталей одного изделия (ус, вполдерева, шип-паз, «закрывает»)
    Id addCarpentryCmd(const Id& partA, const Id& partB, CarpentryJoint::Kind kind);
    bool setCarpentryCmd(const Id& asmId, const CarpentryJoint& j);
    bool removeCarpentryCmd(const Id& asmId, const Id& jointId);
    // форма детали в плане: углы R/фаска/вырез, дуги сторон (пустая — прямоугольник)
    bool setPartContourCmd(const Id& partId, const PartContour& c);
    bool movePart(const Id& partId, double dx, double dy, double dz);           // стойка/полка — размеры ниш; свободная — сама
    bool setPartGeometry(const Id& partId, double length, double width, double x0, double y0, double z0);
    bool resetPart(const Id& partId);                                           // свойства — как в методе
    bool removePart(const Id& partId);                                          // по месту в модели
    Id addCustomPart(const Id& asmId, const CustomPart& c);
    // Рисование мышью: панель — мировая коробка → своя деталь изделия asmId (пусто или не найдено — новое изделие с нуля).
    // Габарит свободной модели растёт под нарисованное. Возвращает изделие и деталь.
    std::pair<Id, Id> drawPanelCmd(const Id& asmId, PanelOrient o, const double lo[3], const double hi[3]);
    double drawThickness(const Id& asmId) const;   // толщина рисуемой панели — материал корпуса изделия
    Id newEmptyAssemblyCmd();                      // пустое изделие для рисования с нуля
    // подложки-картинки
    Id addUnderlayCmd(const Underlay& u);
    bool setUnderlayCmd(const Underlay& u, const std::string& label = {});
    bool removeUnderlayCmd(const Id& id);
    // Связь «точка к точке»: точки — мировые координаты (из привязки), смещение — мм в осях изделия
    bool partPointFractions(const Id& partId, const std::array<double, 3>& world, std::array<double, 3>& frac) const;
    std::array<double, 3> worldToAssembly(const Id& asmId, const std::array<double, 3>& world, bool vector = false) const;
    Id addMate(const Id& partId, const std::array<double, 3>& worldA, const Id& targetId, const std::array<double, 3>& worldB,
               const std::array<double, 3>& off);
    bool setMateOffset(const Id& asmId, const Id& mateId, const std::array<double, 3>& off);
    bool removeMate(const Id& asmId, const Id& mateId);
    // Ручная правка присадки детали: добавить, изменить (автоматическое отверстие заменяется ручным), удалить, вернуть
    Id addPartOp(const Id& partId, const Operation& op);
    bool setPartOp(const Id& partId, const Operation& op);
    bool removePartOp(const Id& partId, const Id& opId);
    bool resetPartOps(const Id& partId);
    // Вставить шаблон изделия правее всех изделий (зазор 50 мм); notes — что сделано с материалами и правилами
    Id insertTemplate(const AssemblyTemplate& t, std::vector<std::string>* notes = nullptr);
    bool setCustomPart(const Id& asmId, const CustomPart& c, const std::string& label);
    // формула свободной детали: field 0 — длина, 1 — ширина, 2…4 — X, Y, Z; пусто — снять формулу (остаётся число)
    bool setCustomFormula(const Id& partId, int field, const std::string& text);
    // Ручные размеры в модели
    Id addModelDim(const ModelDim& d);
    bool removeModelDim(const Id& id);

    // ---- операции над группой изделий/объектов (этап 2.1), каждая — один шаг истории ----
    bool worldBox(const Id& id, Box3& out) const;            // габарит изделия или объекта в мире
    bool isLocked(const Id& id) const;
    void moveObjects(const std::vector<Id>& ids, double dx, double dy);
    void rotateObjects(const std::vector<Id>& ids, double angleDeg);  // каждое — вокруг своего центра
    std::vector<Id> duplicateObjects(const std::vector<Id>& ids);     // копии справа от группы
    std::vector<Id> pasteObjects(const std::vector<Assembly>& asms, const std::vector<ImportedObject>& objs);
    void mirrorObjects(const std::vector<Id>& ids);
    void removeObjects(const std::vector<Id>& ids);  // изделия, импорт и вспомогательные линии
    // помещения
    Id addRoom(const Room& r);
    void setRoom(const Room& r, const std::string& label);
    // вспомогательные линии
    Id addGuide(const GuideLine& g, const std::string& label);
    void clearGuides();
    bool moveGuide(const Id& id, double dx, double dy, double dz);
    void setDrawings(const std::vector<DrawingSheetDef>& d, const std::string& label);
    void setDrawingStyle(const DrawingStyle& st, const std::string& label);
    const GuideLine* guide(const Id& id) const;

    // Уровень детализации отображения: с присадкой (булевы операции) или бруски
    void setShowOperations(bool on);
    bool showOperations() const { return showOps_; }

    // Все тела с присадкой — для экспорта (синхронно, с кэшем)
    std::vector<PartShape> productionShapes();

    // Ассоциативность документов: отметить выгрузку и узнать устаревшие
    void markDocumentIssued(const QString& name);
    QStringList outdatedDocuments() const;
    quint64 revision() const { return revision_; }

signals:
    void structureChanged();                    // дерево проекта
    void shapesReady(const std::vector<f3d::PartShape>& changed, const std::vector<f3d::Id>& removed, bool full);
    void importedChanged();
    void guidesChanged();
    void drawingsChanged();
    void dimsChanged();
    void roomsChanged();
    void diagnosticsChanged();
    void recomputeState(const QString& text, bool busy);
    void modelChanged(const QString& what);     // для журнала изменений

private:
    void commit(const std::string& label, bool structural = false);
    void regenerate(bool full);
    void startBuild(bool full);
    std::string signature(const Part& p, const Assembly& a) const;

    Project prj_;
    std::vector<GeneratedAssembly> gen_;
    Diagnostics diag_;
    History history_;
    QString path_;
    std::vector<std::string> notes_;
    bool showOps_ = false;
    quint64 revision_ = 0;
    QHash<QString, quint64> issued_;   // документ → ревизия модели при выгрузке
    std::set<Id> isolated_;            // изоляция: показываются только эти детали и изделия

    struct CacheEntry { std::string sig; TopoDS_Shape shape; Id asmId; Id material; PartRole role; std::string name; };
    QHash<QString, CacheEntry> cache_;  // ID детали → тело

    struct BuildJob { std::vector<Part> parts; std::vector<Assembly> asms; std::vector<std::string> sigs; bool ops; };
    struct BuildResult { std::vector<PartShape> shapes; std::vector<std::string> sigs; quint64 rev; };
    QFutureWatcher<BuildResult> watcher_;
    bool pending_ = false, pendingFull_ = false;
    std::vector<Id> pendingRemoved_;
    bool nextFull_ = false;
};

}  // namespace f3d
