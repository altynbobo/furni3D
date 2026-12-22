// 3D-область на OCCT (V3d/AIS, OpenGL, GPU): навигация, выбор, режимы
// 2D / 3D / Render, PBR-материалы, тени, трассировка лучей (ТЗ, разд. 8–9).
#pragma once
#include <Graphic3d_ClipPlane.hxx>
#include <AIS_InteractiveContext.hxx>
#include <AIS_Shape.hxx>
#include <AIS_ViewController.hxx>
#include <V3d_AmbientLight.hxx>
#include <V3d_DirectionalLight.hxx>
#include <V3d_View.hxx>
#include <V3d_Viewer.hxx>
#include <QHash>
#include <QSet>
#include <QStringList>
class QVariantAnimation;
#include <QImage>
#include <QTimer>
#include <QWidget>

#include "furniture/Checks.h"
#include "furniture/Snap.h"
#include "furniture/Opening.h"
#include "geom/ShapeBuilder.h"

namespace f3d {

enum class WorkMode { Plan2D, Model3D, Render };
// Вид отображения в режимах 2D/3D (как панель видов в Базисе)
enum class DisplayStyle { Wireframe, Shaded, ShadedEdges, HiddenLines, XRay };
// Инструмент построения вспомогательных линий
enum class GuideTool { None, Horizontal, Vertical, Parallel, Angled };

// Точка, указанная линейкой: привязана к детали (доли её габарита в мире) или просто точка в мире
struct DimPick {
    QString partId;
    double fx = 0, fy = 0, fz = 0;
    double x = 0, y = 0, z = 0;
};
struct DimView { QString id; gp_Pnt a, b; };
// Ниша изделия в 3D: габарит в свету в осях изделия и переход в мир
struct ZoneView {
    QString asmId, zoneId, name;
    bool leaf = true;
    double lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};   // координаты изделия
    gp_Trsf toWorld;
};
// Анимация фасадов: дверь поворачивается вокруг оси петель, ящик выдвигается
struct FrontAnim {
    QString partId;
    bool rotate = true;
    gp_Pnt axisPt;           // для двери: точка оси петель
    gp_Dir axisDir{0, 0, 1}; // ось петель: вертикаль у двери, горизонталь у откидного
    double angleDeg = 0;     // для двери: угол открывания со знаком
    gp_Vec slide;            // для ящика: вектор выдвижения
};

class OcctView : public QWidget, public AIS_ViewController {
    Q_OBJECT
public:
    explicit OcctView(QWidget* parent = nullptr);
    ~OcctView() override;

    QPaintEngine* paintEngine() const override { return nullptr; }

    // Сцена: детали (по ID), импортированные объекты
    void setPartShapes(const Project& prj, const std::vector<PartShape>& shapes, bool fit);
    void updatePartShapes(const Project& prj, const std::vector<PartShape>& changed, const std::vector<Id>& removed);
    void setImported(const Project& prj);
    void setRooms(const Project& prj);
    void setWallsTransparent(bool on);
    void setHideNearWalls(bool on);   // «кукольный домик»: стены, обращённые к камере, скрыты
    bool wallsTransparent() const { return wallsXray_; }
    void clearScene();

    void setWorkMode(WorkMode m);
    WorkMode workMode() const { return mode_; }
    void setRenderQuality(int q);       // 0 черновой … 3 максимальный
    void setExposure(double ev);
    void setShadows(bool on);
    void setDarkBackground(bool dark);

    void fitAll();
    void focusSelection();
    void setStandardView(V3d_TypeOfOrientation o);
    void setPerspective(bool on);

    void selectObject(const Id& id);    // выделить из дерева/журнала
    // Линейка: два щелчка с привязкой к углам, серединам рёбер и центрам граней деталей
    void setRulerMode(bool on);
    // Рисование деталей мышью: по двум углам или в проём между деталями. Ориентация: 1 — горизонтальная,
    // 2 — вертикальная, 3 — фронтальная; T — толщина (по материалу изделия).
    enum class DrawTool { None, Corners, Opening };
    void setDrawTool(DrawTool t, PanelOrient o, double T);
    DrawTool drawTool() const { return drawTool_; }
    PanelOrient drawOrient() const { return drawOrient_; }
    void setDrawThickness(double T) { drawT_ = T; }
    // Подложки-картинки: показ (без выбора), привязка рисования к их плоскости, калибровка по двум точкам
    void setUnderlays(const std::vector<Underlay>& us);
    void startUnderlayCalibration(const QString& id);
    void setDrawScope(const QString& asmId) { drawScope_ = asmId; drawBoxesDirty_ = true; }   // проём — среди деталей этого изделия
    // Режим выбора: изделие целиком (по умолчанию) или сразу деталь первым щелчком
    void setPartSelectMode(bool on) { partMode_ = on; }
    bool partSelectMode() const { return partMode_; }
    bool rulerMode() const { return ruler_; }
    // Позиционирование «точка к точке»: точка детали → точка другой детали того же изделия
    void setMateMode(bool on);
    bool mateMode() const { return mate_; }
    // Режим «Ниши»: ниши подсвечиваются под курсором, щелчок — выбор, правый щелчок — меню; фасады прозрачные
    void setZoneMode(bool on);
    bool zoneMode() const { return zoneMode_; }
    void setZones(const std::vector<ZoneView>& z, const QSet<QString>& ghostIds);
    void setSelectedZone(const QString& asmId, const QString& zoneId);
    // Растяжение свободной детали мышью: ручки на торцах по длине и ширине (толщина — от материала).
    // Габарит детали и соседей — в осях изделия; partId пусто — ручки убрать.
    struct ResizeBox { double lo[3], hi[3]; QString name; };
    void setResizeHandles(const QString& partId, const QString& asmId, const ResizeBox& part, int thicknessAxis,
                          const std::vector<ResizeBox>& others);
    // Кромка в 3D: цветные полоски на кромлёных торцах (не выбираются)
    void setEdgeStrips(const std::vector<std::pair<TopoDS_Shape, Quantity_Color>>& strips);
    // Фасады: задать список и открыть/закрыть с анимацией (animate=false — сразу)
    void setFrontAnims(const std::vector<FrontAnim>& a);
    void setFrontsOpen(bool open, bool animate = true);
    bool frontsOpen() const { return frontsOpen_; }
    // Закреплённые размеры модели (точки уже в мировых координатах)
    void setModelDims(const std::vector<DimView>& dims);
    // Выбранные изделия и импортированные объекты (верхний уровень, без повторов)
    std::vector<Id> selectedObjects() const;
    void setLockedIds(const QSet<QString>& ids) { lockedIds_ = ids; }
    void setObjectNames(const QHash<QString, QString>& names) { names_ = names; }
    // Привязки при перемещении: к изделиям и к сетке (шаг, мм; 0 — выкл)
    void setSnapObjects(bool on) { snapOpt_.objects = on; }
    void setGridStep(double mm);
    void setDisplayStyle(DisplayStyle s);
    // Доступ к внутренним деталям: внешние (бока, крыша, дно, задняя стенка, фасады, цоколь) полупрозрачные
    // и не выбираются — щелчок попадает в полку за ними
    void setOuterXray(bool on);
    bool outerXray() const { return outerXray_; }
    // Сечение: axis 0 — X, 1 — Y, 2 — Z (мировые оси); оставляется часть до pos (flip — за pos)
    void setSection(bool on, int axis, double pos, bool flip);
    bool sectionOn() const { return !clip_.IsNull() && clip_->IsOn(); }
    // Диапазон сцены по оси (для ползунка сечения)
    bool sceneRange(int axis, double& lo, double& hi) const;
    DisplayStyle displayStyle() const { return style_; }
    void setAxesVisible(bool on);
    // Вспомогательные линии
    void setGuides(const std::vector<GuideLine>& guides);
    void setGuidesVisible(bool on);
    bool guidesVisible() const { return guidesVisible_; }
    void setGuideTool(GuideTool t);
    GuideTool guideTool() const { return guideTool_; }
    GuidePlane currentPlane() const;  // плоскость текущего вида (в аксонометрии — план)
    static void planeAxes(GuidePlane p, gp_Dir& h, gp_Dir& v);  // горизонталь и вертикаль плоскости
    const SnapOptions& snapOptions() const { return snapOpt_; }
    void cancelDrag();
    void setObjectVisible(const Id& id, bool visible);
    void setAssemblyVisible(const Id& asmId, bool visible);

    // Камеры (сохранённые ракурсы)
    CameraView currentCamera(const std::string& name) const;
    void applyCamera(const CameraView& c);

    // Изображение заданного размера (рендер вне экрана)
    QImage renderImage(int width, int height, QString* error = nullptr);
    void setRenderPasses(int n) { renderPasses_ = n; }  // проходов трассировки путей при выгрузке

    // Замер: среднее время перерисовки, мс
    double measureRedraw(int frames);
    QString glInfo() const;
    int displayedCount() const { return shapes_.size(); }

signals:
    // модуль/компонент из библиотеки брошен в вид: объект под курсором, точка попадания (или на полу), Shift — связанная копия
    void underlayCalibrated(const QString& id, double ax, double ay, double az, double bx, double by, double bz);
    void panelDrawn(int orient, double x0, double y0, double z0, double x1, double y1, double z1);   // мировые координаты
    void drawToolChanged(int tool, int orient);   // выход из рисования (tool 0) или смена ориентации
    void libraryDropped(const QString& path, const QString& owner, double x, double y, double z, bool hit, bool shift);
    void objectSelected(const QString& id);   // пусто — снято выделение
    void hideRequested();                     // H — скрыть выбранное
    void isolateRequested();                  // Shift+H — показать только выбранное
    void cursorWorld(double x, double y, double z, bool valid);
    void progressiveFrame(int sample);
    // Перетаскивание мышью завершено: сдвиг объектов по полу, мм
    void moveFinished(const QStringList& ids, double dx, double dy);
    void dragInfo(const QString& text);                  // пусто — перетаскивание закончено
    void partResized(const QString& partId, int axis, double lo, double hi);   // растяжение ручкой: новые грани по оси изделия
    void nudgeRequested(double dx, double dy);           // стрелки: сдвиг выбранного
    void standardViewLeft();                              // вид повернули мышью — снять отметку кнопки вида
    // Построение линии: щелчок (точка в мире, что под курсором) или набранное число
    void guidePicked(int tool, int plane, double x, double y, double z, const QString& pickedId);
    void guideTyped(int tool, int plane, double value);
    void guideToolEnded();
    void guideMoved(const QString& id, double dx, double dy, double dz);
    // Деталь внутри изделия сдвинута мышью или стрелками — в координатах изделия, мм
    void partMoveFinished(const QString& partId, double dx, double dy, double dz);
    void dimPicked(const f3d::DimPick& a, const f3d::DimPick& b, int axis);  // линейка → закрепить размер
    void rulerEnded();
    void matePicked(const f3d::DimPick& a, const f3d::DimPick& b);
    void mateEnded();
    // ниша: щелчок (add — Ctrl), меню (точка щелчка в осях изделия — для «панели здесь»)
    void zonePicked(const QString& asmId, const QString& zoneId, bool add);
    void zoneMenuRequested(const QString& asmId, const QString& zoneId, const QPoint& globalPos, double ax, double az);
    void zoneInsertRequested(const QString& asmId, const QString& zoneId, bool vertical, double ax, double az);
    // Контур помещения изменён мышью (углы/стены на плане)
    void roomContourEdited(const QString& roomId, const std::vector<std::array<double, 2>>& points, const QString& what);

protected:
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragMoveEvent(QDragMoveEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void showEvent(QShowEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    bool focusNextPrevChild(bool next) override;   // Tab при выбранной детали — выбор размера, а не переход фокуса

    void OnSelectionChanged(const Handle(AIS_InteractiveContext)& ctx, const Handle(V3d_View)& view) override;
    void handleViewRedraw(const Handle(AIS_InteractiveContext)& ctx, const Handle(V3d_View)& view) override;

private:
    void initViewer();
    void applyMode();
    void applyMaterial(const Handle(AIS_Shape)& s, const Material* m, bool imported = false);
    void applyStyle(const Handle(AIS_Shape)& s);  // вид отображения для одного объекта
    void updateGrid();
    Handle(AIS_Shape) makePresentation(const Project& prj, const PartShape& ps);
    void updateGround();
    void requestRedraw() { update(); }
    QString topOf(const QString& id) const { return partAssembly_.value(id, roomOf_.value(id, id)); }
    bool floorPoint(const Graphic3d_Vec2i& px, double z, gp_Pnt& out) const;
    bool planePoint(const Graphic3d_Vec2i& px, const gp_Pnt& origin, const gp_Dir& normal, gp_Pnt& out) const;
    void applyDragPreview(double dx, double dy);
    void collectDragBoxes();
    void showGuides(const SnapResult& r);
    void clearGuides();
    void finishDrag(double dx, double dy);
    QString snapText(const SnapAxis& a, const char* axis) const;
    QImage renderAccumulated(int width, int height, QString* error);

    Handle(V3d_Viewer) viewer_;
    Handle(V3d_View) view_;
    Handle(AIS_InteractiveContext) ctx_;
    Handle(AIS_Shape) ground_;
    Handle(V3d_DirectionalLight) sun_, fill_;
    Handle(V3d_AmbientLight) amb_;
    QHash<QString, Handle(AIS_Shape)> shapes_;      // ID детали/объекта → представление
    QHash<QString, QString> partAssembly_;          // ID детали → ID изделия
    WorkMode mode_ = WorkMode::Model3D;
    int quality_ = 1;
    double exposure_ = 0;
    bool shadows_ = true;
    bool darkBg_ = false;
    bool initialized_ = false;
    int progressiveSamples_ = 0;
    QSize lastPixelSize_;
    // перетаскивание изделий
    bool dragCandidate_ = false, dragging_ = false, pressShift_ = false;
    QString dragTop_;
    // перетаскивание детали внутри изделия
    bool partCand_ = false, partDrag_ = false;
    QString dragPart_;
    gp_Vec partDelta_;
    int partNormalAxis_ = 1;
    Box3 partBox_;
    std::vector<Box3> partOthers_;
    QStringList partOtherIds_;
    QHash<QString, gp_Trsf> asmTrsf_;   // изделие → мир
    std::vector<Handle(AIS_InteractiveObject)> autoDims_;
    // размеры от выбранной детали до соседей: Tab — выбрать размер, число + Enter — поставить деталь на это расстояние
    struct AutoDimInfo { int axis = 0, side = 1; double gap = 0; };
    std::vector<AutoDimInfo> autoInfo_;
    int activeDim_ = -1;
    QString distPart_;
    void announceActiveDim();
    Box3 worldBox(const QString& key) const;
    void collectPartBoxes(const QString& partId);
    void updatePartDrag(const Graphic3d_Vec2i& pos, Qt::KeyboardModifiers mods);
    // захват за характерную точку и магнит к точкам других деталей
    struct CharPt { gp_Pnt p; int kind; QString owner; };  // kind: 0 угол, 1 середина ребра, 2 центр грани, 3 центр
    static std::vector<CharPt> charPoints(const Box3& b, const QString& owner);
    gp_Pnt grabPt_;
    int grabKind_ = 3;
    std::vector<CharPt> snapTargets_;
    Handle(AIS_InteractiveObject) grabMarker_, targetMarker_;
    void showMarker(Handle(AIS_InteractiveObject)& m, const gp_Pnt& p, const Quantity_Color& c, Aspect_TypeOfMarker t, double scale);
    void clearDragMarkers();
    // характерные точки всех видимых деталей и объектов (для магнита вспомогательных линий)
    std::vector<CharPt> allCharPoints() const;
    bool nearestCharPoint(const Graphic3d_Vec2i& pos, CharPt& out) const;
    std::vector<CharPt> guidePts_;     // кэш на время перетаскивания линии
    void finishPartDrag(const gp_Vec& worldDelta);
    void cancelPartDrag();
    void showPartDistances(const QString& partId, const gp_Vec& offset);
    void clearAutoDims();
    gp_Vec toAssembly(const QString& asmId, const gp_Vec& world) const;
    Handle(AIS_InteractiveObject) makeDim(const gp_Pnt& a, const gp_Pnt& b, const Quantity_Color& col, const QString& owner);
    // линейка
    bool ruler_ = false;
    // рисование
    DrawTool drawTool_ = DrawTool::None;
    PanelOrient drawOrient_ = PanelOrient::Horizontal;
    double drawT_ = 16;
    int drawStage_ = 0, drawDir_ = 1, drawField_ = 0;
    double drawA_[3] = {0, 0, 0};
    QString drawBuf_;
    bool drawFixed_[2] = {false, false};
    double drawFixedV_[2] = {0, 0};
    bool drawHave_ = false;
    DrawBox drawCur_{};
    std::vector<DrawBox> drawBoxes_, drawScoped_;   // все детали (привязки) и детали изделия-приёмника (проём)
    QString drawScope_;
    // подложки
    std::vector<Underlay> underlays_;
    QHash<QString, Handle(AIS_InteractiveObject)> underlayObj_;
    QHash<QString, QString> underlaySig_;
    QString calibId_;
    int calibStage_ = 0;
    gp_Pnt calibA_;
    bool underlayPoint(const Graphic3d_Vec2i& pos, gp_Pnt& out, const Underlay** hit = nullptr) const;
    bool drawBoxesDirty_ = true;
    Handle(AIS_InteractiveObject) drawPreview_, drawMarker_;
    void refreshDrawBoxes();
    void updateDraw(const Graphic3d_Vec2i& pos);
    void showDrawPreview(const DrawBox* b, const gp_Pnt* marker);
    void finishDraw();
    bool drawKey(QKeyEvent* e);
    double snapDrawCoord(int axis, double v, double tolMm) const;
    bool mate_ = false;
    std::vector<Handle(AIS_InteractiveObject)> edgeStrips_;
    // ручки растяжения
    QString resizePart_, resizeAsm_;
    ResizeBox resizeBox_{};
    int resizeThick_ = 2;
    std::vector<ResizeBox> resizeOthers_;
    struct RHandle { int axis, side; gp_Pnt p; Handle(AIS_InteractiveObject) mark; double a[3]; };   // a — точка в осях изделия
    std::vector<RHandle> rHandles_;
    int rActive_ = -1;
    Graphic3d_Vec2i rPress_;
    double rLo_ = 0, rHi_ = 0;
    Handle(AIS_InteractiveObject) rPreview_;
    void showResizeHandles();
    void clearResizeHandles();
    gp_Pnt asmToWorld(const QString& asmId, double x, double y, double z) const;
    bool zoneMode_ = false;
    std::vector<ZoneView> zones_;
    QSet<QString> ghost_;
    int hoverZone_ = -1;
    double hoverLocal_[3] = {0, 0, 0};
    QString selZoneAsm_, selZone_;
    Handle(AIS_InteractiveObject) zoneHover_, zoneSel_;
    int zoneAt(const Graphic3d_Vec2i& pos, double local[3]) const;
    void showZoneBox(Handle(AIS_InteractiveObject)& h, int idx, const Quantity_Color& c, double transp);
    void applyGhost(bool on);
    std::vector<FrontAnim> fronts_;
    bool frontsOpen_ = false;
    double frontsT_ = 0;
    ::QVariantAnimation* frontsAnim_ = nullptr;
    void applyFronts(double t);
    int rulerStage_ = 0, rulerAxis_ = -1;
    DimPick rulerA_, rulerB_;
    Handle(AIS_InteractiveObject) rulerDim_, rulerMarker_;
    QHash<QString, Box3> rulerBoxes_;
    DimPick snapPoint(const Graphic3d_Vec2i& pos, QString* how = nullptr);
    void updateRuler(const Graphic3d_Vec2i& pos);
    void showRulerDim(const DimPick& a, const DimPick& b);
    // правка контура помещения мышью
    QHash<QString, Room> roomData_;
    QString handlesRoom_;
    std::vector<Handle(AIS_InteractiveObject)> roomHandles_, roomPreview_;
    bool roomDrag_ = false, roomCand_ = false;
    int roomDragKind_ = 0, roomDragIndex_ = -1;   // 0 — угол, 1 — стена
    Room roomDragStart_, roomDragNow_;
    gp_Pnt roomDragFrom_;
    void showRoomHandles(const QString& roomId);
    void clearRoomHandles();
    bool pickRoomHandle(const Graphic3d_Vec2i& pos, int& kind, int& index) const;
    void updateRoomDrag(const Graphic3d_Vec2i& pos, Qt::KeyboardModifiers mods);
    void showRoomPreview(const Room& r);
    // закреплённые размеры
    QHash<QString, Handle(AIS_InteractiveObject)> modelDims_;
    std::vector<DimView> modelDimData_;
    // Уровни выбора: щелчок — изделие целиком; двойной щелчок — «вход» в изделие и выбор детали
    QString enteredAsm_;                 // изделие, внутри которого выбираем детали (пусто — уровень изделий)
    bool partMode_ = false;              // режим «Деталь»: щелчок сразу выбирает деталь
    Handle(AIS_Shape) enteredFrame_;     // рамка вокруг изделия, в которое вошли
    QString detectedOwner(const Graphic3d_Vec2i& pos);
    void clickSelect(const QString& ownerId, bool additive);
    void setEnteredAssembly(const QString& asmId);
    QStringList selectedOwners() const;
public:
    bool stepBackSelection();            // Esc: деталь → изделие → ничего; false — нечего отменять
    std::vector<Id> pickedItems() const; // выбранное: детали (внутри изделия) или изделия целиком
    QString enteredAssembly() const { return enteredAsm_; }
private:
    // перетаскивание вспомогательной линии
    bool guideDrag_ = false;
    gp_Vec guidePerp_;        // направление сдвига (перпендикуляр к линии в её плоскости)
    double guideStartC_ = 0;  // координата линии вдоль guidePerp_ в начале
    double guideShift_ = 0;
    bool snapGrid(Qt::KeyboardModifiers m) const;
    double gridForCtrl() const;
    void updateGuideDrag(const Graphic3d_Vec2i& pos, Qt::KeyboardModifiers mods);
    void finishGuideDrag(double shift);
    QStringList dragIds_;
    Graphic3d_Vec2i dragPressPx_;
    gp_Pnt dragStart_;
    double dragZ_ = 0, dragDx_ = 0, dragDy_ = 0;
    QSet<QString> lockedIds_;
    QHash<QString, QString> names_;
    QHash<QString, QString> partNames_;   // имена деталей (для подсказок)
    static bool guideAxisValue(const GuideLine& g, int axis, double& val);
    QHash<QString, int> partRoles_;       // роль детали (PartRole) — для «прозрачных внешних»
    bool outerXray_ = false;
    bool isOuter(const QString& id) const;
    void applySelectable(const QString& id, const Handle(AIS_Shape)& s);
    Handle(Graphic3d_ClipPlane) clip_;
    // выбор сквозь детали: повторный щелчок в ту же точку — следующая деталь под курсором
    QStringList detectedOwners(const Graphic3d_Vec2i& pos);
    QPoint lastClickPos_{-1000, -1000};
    SnapOptions snapOpt_;
    Box3 movingBox_;
    std::vector<Box3> otherBoxes_;
    QStringList otherIds_;
    std::vector<Handle(AIS_Shape)> guides_;
    QString typed_;  // число, набранное во время перетаскивания
    double lastFreeDx_ = 0, lastFreeDy_ = 0;  // последнее положение без пересечений
    DisplayStyle style_ = DisplayStyle::ShadedEdges;
    QHash<QString, Material> mats_;          // материал каждого объекта (для смены вида и обратно)
    QHash<QString, Handle(AIS_Shape)> guideShapes_;
    QHash<QString, QString> roomOf_;   // ID стены/пола → ID помещения
    QSet<QString> floorKeys_;
    bool wallsXray_ = true;
    bool hideNearWalls_ = true;
    QHash<QString, gp_Vec> wallNormal_;   // наружная нормаль стены (на плане)
    QSet<QString> hiddenWalls_;
    std::vector<Handle(AIS_InteractiveObject)> wallLabels_;
    void updateNearWalls();
    std::vector<GuideLine> guideData_;
    bool guidesVisible_ = true;
    GuideTool guideTool_ = GuideTool::None;
    double gridStep_ = 0;
    // текущий стандартный вид (сетка видна только в нём, не в аксонометрии и не при свободном вращении)
    V3d_TypeOfOrientation stdView_ = V3d_XposYnegZpos;
    bool stdViewActive_ = false;
    gp_Dir stdDir_{0, 0, 1};
    gp_Pnt dragOrigin_;
    gp_Dir dragNormal_{0, 0, 1};
    bool axesVisible_ = true;
    int renderPasses_ = 256;
    QTimer progressive_;
};

}  // namespace f3d
