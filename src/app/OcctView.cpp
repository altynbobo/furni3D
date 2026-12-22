#include "OcctView.h"

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEasingCurve>
#include <QMimeData>
#include <QVariantAnimation>

#include <AIS_InteractiveObject.hxx>
#include <AIS_TextLabel.hxx>
#include <gp_Pln.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <Prs3d_PointAspect.hxx>
#include <Prs3d_DimensionAspect.hxx>
#include <PrsDim_LengthDimension.hxx>
#include <SelectMgr_EntityOwner.hxx>
#include <Graphic3d_ClipPlane.hxx>
#include <TopoDS.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <Aspect_DisplayConnection.hxx>
#include <Aspect_Grid.hxx>
#include <Aspect_ScrollDelta.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <Bnd_Box.hxx>
#include <Graphic3d_BSDF.hxx>
#include <Graphic3d_MaterialAspect.hxx>
#include <Graphic3d_PBRMaterial.hxx>
#include <Image_PixMap.hxx>
#include <OpenGl_GraphicDriver.hxx>
#include <Prs3d_Drawer.hxx>
#include <Prs3d_LineAspect.hxx>
#include <Prs3d_ShadingAspect.hxx>
#include <Quantity_Color.hxx>
#include <SelectMgr_ViewerSelector.hxx>
#include <StdSelect_ViewerSelector3d.hxx>
#include <TCollection_HAsciiString.hxx>
#include <TColStd_IndexedDataMapOfStringString.hxx>
#include <V3d_AmbientLight.hxx>
#include <V3d_DirectionalLight.hxx>
#include <V3d_ImageDumpOptions.hxx>
#include <QApplication>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <set>
#include <QMouseEvent>
#include <QWheelEvent>
#include <cmath>
#include <cstdio>

#include "OffscreenWindow.h"
#include "furniture/Room.h"

#ifdef _WIN32
#include <WNT_Window.hxx>
#else
#include <Xw_Window.hxx>
#endif

namespace f3d {

namespace {

Quantity_Color hexColor(const std::string& hex) {
    unsigned r = 200, g = 200, b = 200;
    if (hex.size() == 7 && hex[0] == '#') std::sscanf(hex.c_str() + 1, "%02x%02x%02x", &r, &g, &b);
    return Quantity_Color(r / 255.0, g / 255.0, b / 255.0, Quantity_TOC_sRGB);
}

Aspect_VKeyMouse qtButtons(Qt::MouseButtons b) {
    Aspect_VKeyMouse r = Aspect_VKeyMouse_NONE;
    if (b & Qt::LeftButton) r |= Aspect_VKeyMouse_LeftButton;
    if (b & Qt::MiddleButton) r |= Aspect_VKeyMouse_MiddleButton;
    return r;  // правая кнопка — контекстное меню, в OCCT не передаём
}

Aspect_VKeyFlags qtMods(Qt::KeyboardModifiers m) {
    Aspect_VKeyFlags f = Aspect_VKeyFlags_NONE;
    if (m & Qt::ShiftModifier) f |= Aspect_VKeyFlags_SHIFT;
    if (m & Qt::ControlModifier) f |= Aspect_VKeyFlags_CTRL;
    if (m & Qt::AltModifier) f |= Aspect_VKeyFlags_ALT;
    return f;
}

constexpr int kMaxProgressiveSamples = 512;

}  // namespace

OcctView::OcctView(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_NativeWindow);
    setMouseTracking(true);
    setAcceptDrops(true);   // модули и компоненты из боковой панели библиотеки
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(200, 200);
    progressive_.setInterval(0);
    connect(&progressive_, &QTimer::timeout, this, [this] {
        if (++progressiveSamples_ >= kMaxProgressiveSamples) progressive_.stop();
        // Каждый вызов Redraw добавляет один проход трассировки путей; через update() OCCT
        // перерисовывает только «испорченный» вид, и накопление стояло на первом кадре.
        if (!view_.IsNull()) view_->Redraw();
        emit progressiveFrame(progressiveSamples_);
    });
}

OcctView::~OcctView() {
    progressive_.stop();
    if (!view_.IsNull()) view_->Remove();
}

void OcctView::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    if (!initialized_) initViewer();
}

void OcctView::initViewer() {
    Handle(Aspect_DisplayConnection) disp = new Aspect_DisplayConnection();
    Handle(OpenGl_GraphicDriver) drv = new OpenGl_GraphicDriver(disp, false);
    viewer_ = new V3d_Viewer(drv);
    viewer_->SetDefaultShadingModel(Graphic3d_TypeOfShadingModel_Phong);

    // Свет: солнце (с тенями в режиме Render), заполняющий и рассеянный
    sun_ = new V3d_DirectionalLight(gp_Dir(-0.45, 0.55, -0.7), Quantity_NOC_WHITE);
    Handle(V3d_DirectionalLight)& sun = sun_;
    sun->SetName("sun");
    sun->SetIntensity(1.0);
    fill_ = new V3d_DirectionalLight(gp_Dir(0.6, 0.4, -0.3), Quantity_NOC_WHITE);
    Handle(V3d_DirectionalLight)& fill = fill_;
    fill->SetIntensity(0.35);
    amb_ = new V3d_AmbientLight(Quantity_NOC_WHITE);
    Handle(V3d_AmbientLight)& amb = amb_;
    amb->SetIntensity(0.45);
    viewer_->AddLight(sun);
    viewer_->AddLight(fill);
    viewer_->AddLight(amb);
    viewer_->SetLightOn();

    ctx_ = new AIS_InteractiveContext(viewer_);
    ctx_->SetDisplayMode(AIS_Shaded, false);
    ctx_->SetAutomaticHilight(true);
    Handle(Prs3d_Drawer) dd = ctx_->DefaultDrawer();
    dd->SetFaceBoundaryDraw(true);
    dd->SetFaceBoundaryAspect(new Prs3d_LineAspect(Quantity_Color(0.25, 0.27, 0.3, Quantity_TOC_RGB), Aspect_TOL_SOLID, 1.0));
    ctx_->HighlightStyle(Prs3d_TypeOfHighlight_Selected)->SetColor(Quantity_Color(0.13, 0.76, 0.90, Quantity_TOC_sRGB));
    ctx_->HighlightStyle(Prs3d_TypeOfHighlight_Selected)->SetTransparency(0.45f);
    ctx_->HighlightStyle(Prs3d_TypeOfHighlight_Dynamic)->SetColor(Quantity_Color(0.3, 0.65, 1.0, Quantity_TOC_sRGB));
    ctx_->HighlightStyle(Prs3d_TypeOfHighlight_Selected)->SetDisplayMode(AIS_Shaded);

    view_ = viewer_->CreateView();
#ifdef _WIN32
    Handle(WNT_Window) wnd = new WNT_Window((Aspect_Handle)winId());
#else
    Handle(Xw_Window) wnd = new Xw_Window(disp, (Aspect_Drawable)winId());
#endif
    view_->SetWindow(wnd);
    if (!wnd->IsMapped()) wnd->Map();
    view_->SetImmediateUpdate(false);
    view_->ChangeRenderingParams().NbMsaaSamples = 4;
    view_->ChangeRenderingParams().IsAntialiasingEnabled = true;
    view_->ChangeRenderingParams().ToneMappingMethod = Graphic3d_ToneMappingMethod_Filmic;
    if (axesVisible_) view_->TriedronDisplay(Aspect_TOTP_LEFT_LOWER, Quantity_NOC_GRAY40, 0.08, V3d_ZBUFFER);
    view_->SetProj(V3d_XposYnegZpos);
    view_->Camera()->SetProjectionType(Graphic3d_Camera::Projection_Orthographic);

    // Мышь: ЛКМ — вращение, СКМ и Shift+ЛКМ — сдвиг, Ctrl+ЛКМ — масштаб, колесо — масштаб
    AIS_MouseGestureMap& gm = ChangeMouseGestureMap();
    gm.Clear();
    gm.Bind(Aspect_VKeyMouse_LeftButton, AIS_MouseGesture_RotateOrbit);
    gm.Bind(Aspect_VKeyMouse_MiddleButton, AIS_MouseGesture_Pan);
    gm.Bind(Aspect_VKeyMouse_LeftButton | Aspect_VKeyFlags_SHIFT, AIS_MouseGesture_Pan);
    gm.Bind(Aspect_VKeyMouse_LeftButton | Aspect_VKeyFlags_CTRL, AIS_MouseGesture_Zoom);
    SetLockOrbitZUp(true);  // мебель стоит на полу: вращение без «переворотов»

    initialized_ = true;
    view_->MustBeResized();  // окно могло получить размер до создания вида
    setDarkBackground(darkBg_);
    applyMode();
}

void OcctView::setDarkBackground(bool dark) {
    darkBg_ = dark;
    if (view_.IsNull()) return;
    if (dark)
        view_->SetBgGradientColors(Quantity_Color(0.20, 0.25, 0.31, Quantity_TOC_sRGB), Quantity_Color(0.07, 0.09, 0.12, Quantity_TOC_sRGB),
                                   Aspect_GradientFillMethod_Vertical);
    else
        view_->SetBgGradientColors(Quantity_Color(0.93, 0.95, 0.97, Quantity_TOC_sRGB), Quantity_Color(0.78, 0.81, 0.85, Quantity_TOC_sRGB),
                                   Aspect_GradientFillMethod_Vertical);
    updateGrid();
    view_->Invalidate();
    update();
}

void OcctView::applyMaterial(const Handle(AIS_Shape)& s, const Material* m, bool imported) {
    Quantity_Color c = m ? hexColor(m->color) : Quantity_Color(0.6, 0.63, 0.66, Quantity_TOC_sRGB);
    const double rough = m ? m->roughness : 0.5, metal = m ? m->metallic : 0.0;
    Graphic3d_MaterialAspect mat(Graphic3d_NameOfMaterial_UserDefined);
    mat.SetColor(c);
    mat.SetAmbientColor(Quantity_Color(c.Rgb() * 0.35));
    mat.SetSpecularColor(Quantity_Color(Graphic3d_Vec3(float(0.25 * (1.0 - rough)))));
    mat.SetShininess(float(std::max(0.05, 1.0 - rough)));
    Graphic3d_PBRMaterial pbr;
    pbr.SetColor(c);
    pbr.SetMetallic(float(metal));
    pbr.SetRoughness(float(std::max(0.05, rough)));
    mat.SetPBRMaterial(pbr);
    mat.SetBSDF(Graphic3d_BSDF::CreateMetallicRoughness(pbr));
    if (m && m->kind == MaterialKind::Glass) mat.SetTransparency(0.7f);
    (void)imported;
    s->SetMaterial(mat);
    s->SetColor(c);
    if (Handle(TCollection_HAsciiString) o = Handle(TCollection_HAsciiString)::DownCast(s->GetOwner()); !o.IsNull())
        mats_.insert(QString::fromUtf8(o->ToCString()), m ? *m : Material{});
    if (m && m->kind == MaterialKind::Glass) s->SetTransparency(0.7);
}

Handle(AIS_Shape) OcctView::makePresentation(const Project& prj, const PartShape& ps) {
    Handle(AIS_Shape) s = new AIS_Shape(ps.shape);
    s->SetOwner(new TCollection_HAsciiString(ps.partId.c_str()));
    applyMaterial(s, prj.material(ps.materialId));
    return s;
}

void OcctView::clearScene() {
    if (ctx_.IsNull()) return;
    ctx_->RemoveAll(false);
    enteredFrame_.Nullify();
    grabMarker_.Nullify();
    targetMarker_.Nullify();
    zoneHover_.Nullify();
    zoneSel_.Nullify();
    edgeStrips_.clear();
    roomHandles_.clear();
    roomPreview_.clear();
    handlesRoom_.clear();
    autoDims_.clear();
    modelDims_.clear();
    rulerDim_.Nullify();
    rulerMarker_.Nullify();
    enteredAsm_.clear();
    shapes_.clear();
    partAssembly_.clear();
    roomOf_.clear();
    floorKeys_.clear();
    guideShapes_.clear();
    ground_.Nullify();
    update();
}

void OcctView::setPartShapes(const Project& prj, const std::vector<PartShape>& shapes, bool fit) {
    drawBoxesDirty_ = true;
    if (!initialized_) initViewer();
    asmTrsf_.clear();
    for (const auto& a : prj.assemblies) asmTrsf_.insert(QString::fromStdString(a.id), assemblyTrsf(a.placement));
    for (auto it = shapes_.begin(); it != shapes_.end();) {
        if (partAssembly_.contains(it.key())) {
            ctx_->Remove(it.value(), false);
            partAssembly_.remove(it.key());
            it = shapes_.erase(it);
        } else ++it;
    }
    for (const auto& ps : shapes) {
        if (ps.shape.IsNull()) continue;
        Handle(AIS_Shape) s = makePresentation(prj, ps);
        const QString id = QString::fromStdString(ps.partId);
        shapes_.insert(id, s);
        partAssembly_.insert(id, QString::fromStdString(ps.assemblyId));
        partNames_.insert(id, QString::fromStdString(ps.name));
        partRoles_.insert(id, int(ps.role));
        applyStyle(s);
        ctx_->Display(s, s->DisplayMode(), 0, false);
        applySelectable(id, s);
    }
    updateGround();
    updateGrid();
    if (fit) fitAll();
    view_->Invalidate();
    update();
}

void OcctView::updatePartShapes(const Project& prj, const std::vector<PartShape>& changed, const std::vector<Id>& removed) {
    drawBoxesDirty_ = true;
    if (!initialized_) return;
    asmTrsf_.clear();
    for (const auto& a : prj.assemblies) asmTrsf_.insert(QString::fromStdString(a.id), assemblyTrsf(a.placement));
    for (const auto& id : removed) {
        const QString q = QString::fromStdString(id);
        if (auto it = shapes_.find(q); it != shapes_.end()) {
            ctx_->Remove(it.value(), false);
            shapes_.erase(it);
            partAssembly_.remove(q);
        }
    }
    for (const auto& ps : changed) {
        const QString q = QString::fromStdString(ps.partId);
        partNames_.insert(q, QString::fromStdString(ps.name));
        partRoles_.insert(q, int(ps.role));
        if (auto it = shapes_.find(q); it != shapes_.end()) {
            ctx_->ResetLocation(it.value());  // снять предпросмотр перетаскивания
            it.value()->SetShape(ps.shape);
            applyMaterial(it.value(), prj.material(ps.materialId));
            applyStyle(it.value());
            ctx_->Redisplay(it.value(), false);
        } else if (!ps.shape.IsNull()) {
            Handle(AIS_Shape) s = makePresentation(prj, ps);
            shapes_.insert(q, s);
            partAssembly_.insert(q, QString::fromStdString(ps.assemblyId));
            partNames_.insert(q, QString::fromStdString(ps.name));
            applyStyle(s);
            ctx_->Display(s, s->DisplayMode(), 0, false);
            applySelectable(q, s);
        }
    }
    updateGround();
    view_->Invalidate();
    update();
}

void OcctView::setImported(const Project& prj) {
    if (!initialized_) initViewer();
    for (auto it = shapes_.begin(); it != shapes_.end();) {
        if (!partAssembly_.contains(it.key()) && !roomOf_.contains(it.key()) && it.value() != ground_) {
            ctx_->Remove(it.value(), false);
            it = shapes_.erase(it);
        } else ++it;
    }
    for (const auto& o : prj.imported) {
        if (!o.visible) continue;
        TopoDS_Shape s = importedWorldShape(o);
        if (s.IsNull()) continue;
        Handle(AIS_Shape) a = new AIS_Shape(s);
        a->SetOwner(new TCollection_HAsciiString(o.id.c_str()));
        Material m;
        m.color = o.color;
        m.roughness = 0.4;
        applyMaterial(a, &m, true);
        shapes_.insert(QString::fromStdString(o.id), a);
        applyStyle(a);
        ctx_->Display(a, a->DisplayMode(), 0, false);
    }
    updateGround();
    update();
}

void OcctView::setRooms(const Project& prj) {
    if (!initialized_) initViewer();
    for (auto it = shapes_.begin(); it != shapes_.end();) {
        if (roomOf_.contains(it.key())) {
            ctx_->Remove(it.value(), false);
            it = shapes_.erase(it);
        } else ++it;
    }
    roomOf_.clear();
    floorKeys_.clear();
    wallNormal_.clear();
    hiddenWalls_.clear();
    roomData_.clear();
    for (const auto& r : prj.rooms) roomData_.insert(QString::fromStdString(r.id), r);
    for (auto& l : wallLabels_) ctx_->Remove(l, false);
    wallLabels_.clear();
    for (const auto& r : prj.rooms) {
        if (!r.visible) continue;
        for (const auto& w : roomWalls(r)) {
            const double nx = (w.quad[3][0] + w.quad[2][0] - w.quad[0][0] - w.quad[1][0]) / 2;  // наружу: от внутренней стороны к наружной
            const double ny = (w.quad[3][1] + w.quad[2][1] - w.quad[0][1] - w.quad[1][1]) / 2;
            if (std::hypot(nx, ny) > 1e-9)
                wallNormal_.insert(QString::fromStdString(derivedId(r.id, "wall." + std::to_string(w.index))), gp_Vec(nx, ny, 0).Normalized());
        }
        // подписи стен: «Стена N · длина» у внутренней стороны, посередине
        for (const auto& w : roomWalls(r)) {
            const double mx = (w.quad[0][0] + w.quad[1][0]) / 2, my = (w.quad[0][1] + w.quad[1][1]) / 2;
            const double nx = (w.quad[3][0] + w.quad[2][0] - w.quad[0][0] - w.quad[1][0]) / 2,
                         ny = (w.quad[3][1] + w.quad[2][1] - w.quad[0][1] - w.quad[1][1]) / 2;
            const double nl = std::max(1e-9, std::hypot(nx, ny));
            Handle(AIS_TextLabel) lbl = new AIS_TextLabel();
            const QString txt = QString("Стена %1 · %2").arg(w.index + 1).arg(qRound(w.length));
            lbl->SetText(TCollection_ExtendedString(txt.toUtf8().constData(), Standard_True));
            lbl->SetPosition(gp_Pnt(mx - nx / nl * 250, my - ny / nl * 250, 5));
            lbl->SetColor(Quantity_Color(0.13, 0.76, 0.90, Quantity_TOC_sRGB));
            lbl->SetHeight(13);
            lbl->SetHJustification(Graphic3d_HTA_CENTER);
            lbl->SetVJustification(Graphic3d_VTA_CENTER);
            lbl->SetZLayer(Graphic3d_ZLayerId_Topmost);
            ctx_->Display(lbl, 0, -1, false);
            wallLabels_.push_back(lbl);
        }
        for (const auto& o : r.openings)  // стекло скрывается вместе со своей стеной
            if (o.kind == OpeningKind::Window) {
                const OpeningFrame f = openingFrame(r, o);
                if (f.valid) wallNormal_.insert(QString::fromStdString(derivedId(r.id, "glass." + o.id)), gp_Vec(f.nx, f.ny, 0));
            }
        for (const auto& rs : buildRoomShapes(r)) {
            Handle(AIS_Shape) a = new AIS_Shape(rs.shape);
            const QString key = QString::fromStdString(rs.id);
            a->SetOwner(new TCollection_HAsciiString(rs.id.c_str()));
            Material m;
            m.color = rs.floor ? "#b9a080" : rs.column ? "#d9d5cc" : "#e6e2da";
            m.roughness = rs.floor ? 0.65 : 0.9;
            if (rs.glass) { m.kind = MaterialKind::Glass; m.color = "#bfe3ee"; m.roughness = 0.05; }
            applyMaterial(a, &m, true);
            roomOf_.insert(key, QString::fromStdString(r.id));
            if (rs.floor) floorKeys_.insert(key);
            shapes_.insert(key, a);
            applyStyle(a);
            ctx_->Display(a, a->DisplayMode(), rs.floor ? -1 : 0, false);  // пол не выбирается
        }
    }
    for (auto& l : wallLabels_) {  // подписи стен — рабочая информация, на «фото» не нужны
        if (mode_ == WorkMode::Render && ctx_->IsDisplayed(l)) ctx_->Erase(l, false);
        else if (mode_ != WorkMode::Render && !ctx_->IsDisplayed(l)) ctx_->Display(l, 0, -1, false);
    }
    updateGround();
    updateGrid();
    updateNearWalls();
    view_->Invalidate();
    update();
    if (!handlesRoom_.isEmpty()) {  // маркеры контура — по новым данным помещения
        const QString h = handlesRoom_;
        if (roomData_.contains(h)) showRoomHandles(h);
        else clearRoomHandles();
    }
}

void OcctView::setHideNearWalls(bool on) {
    hideNearWalls_ = on;
    if (initialized_) { updateNearWalls(); update(); }
}

// Скрыть стены, которые стоят между камерой и комнатой (наружная нормаль смотрит на зрителя).
// На плане сверху и при выключенной опции показываются все стены.
void OcctView::updateNearWalls() {
    if (ctx_.IsNull()) return;
    QSet<QString> hide;
    const gp_Dir d = view_->Camera()->Direction();  // от глаза к центру
    const bool topDown = std::fabs(d.Z()) > 0.95;
    if (hideNearWalls_ && !topDown)
        for (auto it = wallNormal_.cbegin(); it != wallNormal_.cend(); ++it)
            if (it.value().Dot(gp_Vec(-d.X(), -d.Y(), 0)) > 0.15) hide.insert(it.key());
    // применяем состояние целиком (после смены режима объекты могли быть показаны заново)
    for (auto it = wallNormal_.cbegin(); it != wallNormal_.cend(); ++it) {
        auto sh = shapes_.find(it.key());
        if (sh == shapes_.end()) continue;
        const bool shown = ctx_->IsDisplayed(sh.value());
        if (hide.contains(it.key()) && shown) ctx_->Erase(sh.value(), false);
        else if (!hide.contains(it.key()) && !shown) ctx_->Display(sh.value(), sh.value()->DisplayMode(), 0, false);
    }
    hiddenWalls_ = hide;
    view_->Invalidate();
}

void OcctView::setWallsTransparent(bool on) {
    wallsXray_ = on;
    if (!initialized_) return;
    for (auto it = shapes_.cbegin(); it != shapes_.cend(); ++it)
        if (roomOf_.contains(it.key())) { applyStyle(it.value()); ctx_->Redisplay(it.value(), false); }
    view_->Invalidate();
    update();
}

void OcctView::updateGround() {
    if (ctx_.IsNull()) return;
    if (!ground_.IsNull()) ctx_->Remove(ground_, false);
    ground_.Nullify();
    if (mode_ != WorkMode::Render) return;
    if (!floorKeys_.isEmpty()) return;  // есть помещение — свой пол
    Bnd_Box bb;
    for (auto it = shapes_.cbegin(); it != shapes_.cend(); ++it) BRepBndLib::Add(it.value()->Shape(), bb);
    double x0 = -1000, y0 = -1000, z0 = 0, x1 = 1000, y1 = 1000, z1 = 0;
    if (!bb.IsVoid()) bb.Get(x0, y0, z0, x1, y1, z1);
    const double m = std::max(x1 - x0, y1 - y0) * 1.5 + 2000;
    ground_ = new AIS_Shape(BRepPrimAPI_MakeBox(gp_Pnt(x0 - m, y0 - m, -20), gp_Pnt(x1 + m, y1 + m, 0)).Shape());
    Material floor;
    floor.color = "#cfc8bc";
    floor.roughness = 0.75;
    applyMaterial(ground_, &floor);
    ground_->Attributes()->SetFaceBoundaryDraw(false);
    ctx_->Display(ground_, AIS_Shaded, -1, false);  // не выбирается
}

void OcctView::setWorkMode(WorkMode m) {
    mode_ = m;
    if (initialized_) applyMode();
}
void OcctView::setRenderQuality(int q) {
    quality_ = std::clamp(q, 0, 3);
    if (initialized_) applyMode();
}
void OcctView::setExposure(double ev) {
    exposure_ = ev;
    if (initialized_) applyMode();
}
void OcctView::setShadows(bool on) {
    shadows_ = on;
    if (initialized_) applyMode();
}

void OcctView::applyMode() {
    progressive_.stop();
    progressiveSamples_ = 0;
    Graphic3d_RenderingParams& p = view_->ChangeRenderingParams();
    p.Method = Graphic3d_RM_RASTERIZATION;
    p.IsGlobalIlluminationEnabled = false;
    p.IsReflectionEnabled = false;
    p.ShadingModel = Graphic3d_TypeOfShadingModel_Phong;
    p.NbMsaaSamples = 4;
    p.IsShadowEnabled = true;
    p.Exposure = float(exposure_);

    const bool render = mode_ == WorkMode::Render;
    sun_->SetCastShadows(render && shadows_ && quality_ >= 1);
    // Интенсивности: трассировке путей нужен более яркий свет (нет рассеянного «фона»)
    const bool pathTracing = render && quality_ >= 3;
    sun_->SetIntensity(pathTracing ? 3.5f : (render && quality_ == 1 ? 1.6f : 1.0f));
    fill_->SetIntensity(pathTracing ? 0.8f : 0.35f);
    amb_->SetIntensity(render && quality_ == 1 ? 0.7f : 0.45f);
    viewer_->UpdateLights();

    for (auto it = shapes_.cbegin(); it != shapes_.cend(); ++it) {
        applyStyle(it.value());
        ctx_->SetDisplayMode(it.value(), it.value()->DisplayMode(), false);
        ctx_->Redisplay(it.value(), false);
    }
    if (!render && style_ == DisplayStyle::HiddenLines) p.ShadingModel = Graphic3d_TypeOfShadingModel_Unlit;

    if (mode_ == WorkMode::Plan2D) {
        view_->SetProj(V3d_Zpos);
        stdView_ = V3d_Zpos;
        stdViewActive_ = true;
        stdDir_ = view_->Camera()->Direction();
        setGuides(guideData_);
        view_->Camera()->SetProjectionType(Graphic3d_Camera::Projection_Orthographic);
        SetAllowRotation(false);
        AIS_MouseGestureMap& gm = ChangeMouseGestureMap();
        gm.Bind(Aspect_VKeyMouse_LeftButton, AIS_MouseGesture_Pan);
        view_->FitAll(0.08, false);
    } else {
        SetAllowRotation(true);
        ChangeMouseGestureMap().Bind(Aspect_VKeyMouse_LeftButton, AIS_MouseGesture_RotateOrbit);
        if (render) {
            switch (quality_) {
                case 0:  // черновой: быстрое освещение по Фонгу
                    p.ShadingModel = Graphic3d_TypeOfShadingModel_Phong;
                    p.NbMsaaSamples = 0;
                    break;
                case 1:  // стандартный: PBR (металл/шероховатость) + тени
                    p.ShadingModel = Graphic3d_TypeOfShadingModel_Pbr;
                    break;
                case 2:  // высокий: трассировка лучей, отражения, сглаживание
                    p.Method = Graphic3d_RM_RAYTRACING;
                    p.NbMsaaSamples = 0;
                    p.RaytracingDepth = 4;
                    p.IsReflectionEnabled = true;
                    p.IsAntialiasingEnabled = true;
                    p.IsShadowEnabled = shadows_;
                    break;
                default:  // максимальный: трассировка путей (глобальное освещение), накопление
                    p.Method = Graphic3d_RM_RAYTRACING;
                    p.NbMsaaSamples = 0;
                    p.IsGlobalIlluminationEnabled = true;
                    p.RaytracingDepth = 6;
                    p.IsShadowEnabled = shadows_;
                    p.ToneMappingMethod = Graphic3d_ToneMappingMethod_Filmic;
                    p.WhitePoint = 3.0f;
                    p.Exposure = float(exposure_ - 1.0);
                    p.UseEnvironmentMapBackground = true;  // фон освещает сцену
                    progressive_.start();
                    break;
            }
        }
    }
    for (auto& l : wallLabels_) {
        if (render && ctx_->IsDisplayed(l)) ctx_->Erase(l, false);
        else if (!render && !ctx_->IsDisplayed(l)) ctx_->Display(l, 0, -1, false);
    }
    updateGround();
    updateGrid();
    updateNearWalls();
    view_->Invalidate();
    update();
}

// Вид отображения одного объекта. В режиме Render всегда тонированный без рёбер.
void OcctView::applyStyle(const Handle(AIS_Shape)& s) {
    if (s.IsNull() || s == ground_) return;
    const bool render = mode_ == WorkMode::Render;
    const DisplayStyle st = render ? DisplayStyle::Shaded : style_;
    QString id;
    if (Handle(TCollection_HAsciiString) o = Handle(TCollection_HAsciiString)::DownCast(s->GetOwner()); !o.IsNull())
        id = QString::fromUtf8(o->ToCString());
    const Material m = mats_.value(id);
    s->SetDisplayMode(st == DisplayStyle::Wireframe ? AIS_WireFrame : AIS_Shaded);
    s->Attributes()->SetFaceBoundaryDraw(st == DisplayStyle::ShadedEdges || st == DisplayStyle::HiddenLines || st == DisplayStyle::XRay);
    if (st == DisplayStyle::Wireframe) {
        s->Attributes()->SetWireAspect(new Prs3d_LineAspect(darkBg_ ? Quantity_Color(0.75, 0.85, 0.92, Quantity_TOC_sRGB)
                                                                    : Quantity_Color(0.15, 0.18, 0.22, Quantity_TOC_sRGB),
                                                            Aspect_TOL_SOLID, 1.0));
    }
    if (st == DisplayStyle::HiddenLines) {
        // «чертёжный» вид: белые грани без освещения, тёмные рёбра — невидимые линии закрыты гранями
        s->SetColor(Quantity_Color(0.97, 0.97, 0.97, Quantity_TOC_sRGB));
        s->Attributes()->SetFaceBoundaryAspect(new Prs3d_LineAspect(Quantity_Color(0.1, 0.1, 0.1, Quantity_TOC_RGB), Aspect_TOL_SOLID, 1.2));
    } else {
        s->SetColor(hexColor(m.color));
        s->Attributes()->SetFaceBoundaryAspect(
            new Prs3d_LineAspect(Quantity_Color(0.25, 0.27, 0.3, Quantity_TOC_RGB), Aspect_TOL_SOLID, 1.0));
    }
    const bool glass = m.kind == MaterialKind::Glass;
    s->SetTransparency(st == DisplayStyle::XRay ? 0.65 : (glass ? 0.7 : 0.0));
    if (outerXray_ && !render && st != DisplayStyle::XRay && isOuter(id)) s->SetTransparency(0.82);
    if (roomOf_.contains(id)) {
        // стены помещения: в работе полупрозрачные (видно мебель), в рендере сплошные; пол без рёбер
        const bool fl = floorKeys_.contains(id);
        if (fl) s->Attributes()->SetFaceBoundaryDraw(false);
        if (!fl && !render && wallsXray_ && st != DisplayStyle::Wireframe) s->SetTransparency(0.6);
        if (!render && st != DisplayStyle::HiddenLines) s->SetColor(hexColor(m.color));
    }
}

bool OcctView::isOuter(const QString& id) const {
    auto it = partRoles_.find(id);
    if (it == partRoles_.end()) return false;
    switch (PartRole(it.value())) {
        case PartRole::Side: case PartRole::Top: case PartRole::Bottom: case PartRole::Back: case PartRole::Door:
        case PartRole::DrawerFront: case PartRole::Plinth: case PartRole::Filler: case PartRole::Countertop:
        case PartRole::WallPanel: case PartRole::Glass: case PartRole::Appliance:
            return true;
        default:
            return false;
    }
}

void OcctView::applySelectable(const QString& id, const Handle(AIS_Shape)& s) {
    if (s.IsNull() || !ctx_->IsDisplayed(s)) return;
    if (outerXray_ && isOuter(id)) ctx_->Deactivate(s);
    else ctx_->Activate(s, 0);
}

void OcctView::setOuterXray(bool on) {
    outerXray_ = on;
    if (!initialized_) return;
    for (auto it = shapes_.cbegin(); it != shapes_.cend(); ++it) {
        if (!partAssembly_.contains(it.key())) continue;
        applyStyle(it.value());
        ctx_->Redisplay(it.value(), false);
        applySelectable(it.key(), it.value());
    }
    view_->Invalidate();
    update();
}

bool OcctView::sceneRange(int axis, double& lo, double& hi) const {
    Bnd_Box b;
    for (auto it = shapes_.cbegin(); it != shapes_.cend(); ++it)
        if (partAssembly_.contains(it.key()) && ctx_->IsDisplayed(it.value()))
            BRepBndLib::Add(it.value()->Shape(), b, false);
    if (b.IsVoid()) return false;
    double x0, y0, z0, x1, y1, z1;
    b.Get(x0, y0, z0, x1, y1, z1);
    lo = axis == 0 ? x0 : axis == 1 ? y0 : z0;
    hi = axis == 0 ? x1 : axis == 1 ? y1 : z1;
    return true;
}

void OcctView::setSection(bool on, int axis, double pos, bool flip) {
    if (!initialized_) return;
    if (clip_.IsNull()) {
        clip_ = new Graphic3d_ClipPlane();
        clip_->SetCapping(true);
        clip_->SetCappingColor(Quantity_Color(0.86, 0.30, 0.22, Quantity_TOC_sRGB));   // срез — красноватый, как штриховка
        clip_->SetUseObjectMaterial(false);
        view_->AddClipPlane(clip_);
    }
    // плоскость отсекает полупространство, куда смотрит нормаль: оставляем сторону против нормали
    gp_Dir n = axis == 0 ? gp::DX() : axis == 1 ? gp::DY() : gp::DZ();
    if (flip) n.Reverse();
    gp_Pnt p(axis == 0 ? pos : 0, axis == 1 ? pos : 0, axis == 2 ? pos : 0);
    gp_Pln pl(p, n);
    clip_->SetEquation(pl);
    clip_->SetOn(on);
    view_->Invalidate();
    update();
}

QStringList OcctView::detectedOwners(const Graphic3d_Vec2i& pos) {
    QStringList out;
    ctx_->MoveTo(pos.x(), pos.y(), view_, false);
    const Handle(StdSelect_ViewerSelector3d)& sel = ctx_->MainSelector();
    for (int i = 1; i <= sel->NbPicked(); ++i) {
        const Handle(SelectMgr_EntityOwner)& own = sel->Picked(i);
        if (own.IsNull()) continue;
        Handle(AIS_InteractiveObject) obj = Handle(AIS_InteractiveObject)::DownCast(own->Selectable());
        if (obj.IsNull() || obj == ground_) continue;
        if (Handle(TCollection_HAsciiString) o = Handle(TCollection_HAsciiString)::DownCast(obj->GetOwner()); !o.IsNull()) {
            const QString q = QString::fromUtf8(o->ToCString());
            if (!out.contains(q)) out << q;
        }
    }
    return out;
}

void OcctView::setDisplayStyle(DisplayStyle st) {
    style_ = st;
    if (initialized_) applyMode();
}

void OcctView::setAxesVisible(bool on) {
    axesVisible_ = on;
    if (view_.IsNull()) return;
    if (on) view_->TriedronDisplay(Aspect_TOTP_LEFT_LOWER, Quantity_NOC_GRAY40, 0.08, V3d_ZBUFFER);
    else view_->TriedronErase();
    view_->Invalidate();
    update();
}

// ---------- вспомогательные линии ----------

void OcctView::planeAxes(GuidePlane p, gp_Dir& h, gp_Dir& v) {
    switch (p) {
        case GuidePlane::XY: h = gp_Dir(1, 0, 0); v = gp_Dir(0, 1, 0); break;
        case GuidePlane::XZ: h = gp_Dir(1, 0, 0); v = gp_Dir(0, 0, 1); break;
        case GuidePlane::YZ: h = gp_Dir(0, 1, 0); v = gp_Dir(0, 0, 1); break;
    }
}

GuidePlane OcctView::currentPlane() const {
    if (!stdViewActive_) return GuidePlane::XY;
    switch (stdView_) {
        case V3d_Yneg: case V3d_Ypos: return GuidePlane::XZ;
        case V3d_Xneg: case V3d_Xpos: return GuidePlane::YZ;
        default: return GuidePlane::XY;
    }
}

void OcctView::setGuides(const std::vector<GuideLine>& guides) {
    guideData_ = guides;
    if (ctx_.IsNull()) return;
    for (auto it = guideShapes_.cbegin(); it != guideShapes_.cend(); ++it) ctx_->Remove(it.value(), false);
    guideShapes_.clear();
    snapOpt_.guidesX.clear();
    snapOpt_.guidesY.clear();
    for (const auto& g : guides) {
        int axis = 0;
        double val = 0;
        if (guideFloorConstraint(g, axis, val)) (axis == 0 ? snapOpt_.guidesX : snapOpt_.guidesY).push_back(val);
        const double L = 60000;  // «бесконечная» прямая
        gp_Pnt p(g.px, g.py, g.pz);
        gp_Vec d(g.dx, g.dy, g.dz);
        // Линия показывается в том виде, где она что-то значит (как в Базисе):
        // вертикаль «X = c» видна спереди и на плане, линия высоты — спереди и сбоку, но не на плане
        if (stdViewActive_) {
            const GuidePlane cur = currentPlane();
            if (g.plane != cur) {
                const bool heightLine = g.plane != GuidePlane::XY && std::fabs(g.dz) < 1e-9 &&
                                        (std::fabs(std::fabs(g.dx) - 1) < 1e-9 || std::fabs(std::fabs(g.dy) - 1) < 1e-9);
                if (cur == GuidePlane::XY && guideFloorConstraint(g, axis, val)) {
                    p = axis == 0 ? gp_Pnt(val, 0, 0) : gp_Pnt(0, val, 0);
                    d = axis == 0 ? gp_Vec(0, 1, 0) : gp_Vec(1, 0, 0);
                } else if (cur == GuidePlane::XZ && guideFloorConstraint(g, axis, val) && axis == 0) {
                    p = gp_Pnt(val, 0, 0);
                    d = gp_Vec(0, 0, 1);
                } else if (cur == GuidePlane::YZ && guideFloorConstraint(g, axis, val) && axis == 1) {
                    p = gp_Pnt(0, val, 0);
                    d = gp_Vec(0, 0, 1);
                } else if (cur != GuidePlane::XY && heightLine) {
                    p = gp_Pnt(0, 0, g.pz);
                    d = cur == GuidePlane::XZ ? gp_Vec(1, 0, 0) : gp_Vec(0, 1, 0);
                } else {
                    continue;  // в этом виде линия не имеет смысла
                }
            }
        }
        Handle(AIS_Shape) s = new AIS_Shape(BRepBuilderAPI_MakeEdge(p.Translated(-L * d), p.Translated(L * d)).Edge());
        s->SetOwner(new TCollection_HAsciiString(g.id.c_str()));
        Handle(Prs3d_LineAspect) la = new Prs3d_LineAspect(Quantity_Color(0.95, 0.70, 0.25, Quantity_TOC_sRGB), Aspect_TOL_DASH, 1.4);
        s->Attributes()->SetWireAspect(la);
        s->Attributes()->SetLineAspect(la);
        s->Attributes()->SetFreeBoundaryAspect(la);
        s->Attributes()->SetUnFreeBoundaryAspect(la);
        s->SetInfiniteState(true);  // не влияет на «Показать всё»
        s->SetZLayer(Graphic3d_ZLayerId_Topmost);
        s->SetDisplayMode(AIS_WireFrame);
        guideShapes_.insert(QString::fromStdString(g.id), s);
        if (guidesVisible_) ctx_->Display(s, AIS_WireFrame, 0, false);
    }
    if (!guidesVisible_) { snapOpt_.guidesX.clear(); snapOpt_.guidesY.clear(); }
    view_->Invalidate();
    update();
}

void OcctView::setGuidesVisible(bool on) {
    guidesVisible_ = on;
    setGuides(guideData_);  // скрытые линии не участвуют в привязке
}

void OcctView::setGuideTool(GuideTool t) {
    if (!targetMarker_.IsNull()) { ctx_->Remove(targetMarker_, false); targetMarker_.Nullify(); }
    guideTool_ = t;
    typed_.clear();
    setCursor(t == GuideTool::None ? Qt::ArrowCursor : Qt::CrossCursor);
    if (t == GuideTool::None) emit dragInfo(QString());
    else {
        static const char* names[] = {"", "горизонтальная", "вертикальная", "параллельная", "под углом"};
        const char* hint = t == GuideTool::Parallel ? "щёлкните по линии или изделию — затем смещение"
                           : t == GuideTool::Angled ? "щёлкните точку — затем угол"
                                                    : "щёлкните точку или наберите координату и Enter";
        emit dragInfo(QString("Линия %1 (%2): %3 · Esc — выход").arg(names[int(t)], guidePlaneName(currentPlane()), hint));
    }
}

void OcctView::setGridStep(double mm) {
    snapOpt_.grid = mm;
    gridStep_ = mm;
    if (initialized_) { updateGrid(); update(); }
}

// Видимая сетка на полу (плоскость Z = 0) с шагом привязки; на большой площади линии прореживаются
// Сетка — в плоскости текущего стандартного вида (сверху — на полу, спереди/сзади — на задней/передней
// границе сцены, сбоку — на боковой), за изделиями. В аксонометрии и при свободном вращении не показывается.
void OcctView::updateGrid() {
    if (viewer_.IsNull()) return;
    if (!stdViewActive_ || mode_ == WorkMode::Render) {
        viewer_->DeactivateGrid();
        return;
    }
    Bnd_Box bb;
    for (auto it = shapes_.cbegin(); it != shapes_.cend(); ++it)
        if (it.value() != ground_) BRepBndLib::Add(it.value()->Shape(), bb);
    double x0 = -1000, y0 = -1000, z0 = 0, x1 = 1000, y1 = 1000, z1 = 2400;
    if (!bb.IsVoid()) bb.Get(x0, y0, z0, x1, y1, z1);
    gp_Ax3 plane;
    double ua, ub, va, vb;  // границы сцены в осях плоскости
    switch (stdView_) {
        case V3d_Yneg: plane = gp_Ax3(gp_Pnt(0, y1 + 1, 0), gp_Dir(0, 1, 0), gp_Dir(1, 0, 0)); ua = x0; ub = x1; va = z0; vb = z1; break;
        case V3d_Ypos: plane = gp_Ax3(gp_Pnt(0, y0 - 1, 0), gp_Dir(0, -1, 0), gp_Dir(1, 0, 0)); ua = x0; ub = x1; va = z0; vb = z1; break;
        case V3d_Xneg: plane = gp_Ax3(gp_Pnt(x1 + 1, 0, 0), gp_Dir(1, 0, 0), gp_Dir(0, 1, 0)); ua = y0; ub = y1; va = z0; vb = z1; break;
        case V3d_Xpos: plane = gp_Ax3(gp_Pnt(x0 - 1, 0, 0), gp_Dir(-1, 0, 0), gp_Dir(0, 1, 0)); ua = y0; ub = y1; va = z0; vb = z1; break;
        default: plane = gp_Ax3(gp_Pnt(0, 0, std::min(0.0, z0) - 1), gp_Dir(0, 0, 1), gp_Dir(1, 0, 0)); ua = x0; ub = x1; va = y0; vb = y1; break;
    }
    // для левых систем координат (вид сзади/справа) ось V смотрит «не туда» — размер берём симметрично
    const double size = std::max({std::fabs(ua), std::fabs(ub), std::fabs(va), std::fabs(vb)}) + 1500;
    double vis = gridStep_ > 0 ? gridStep_ : 100;  // без привязки к сетке — справочная сетка 100 мм
    while (2 * size / vis > 400) vis *= (vis * 2 == 100 || vis * 2 == 1000 ? 2 : 5);  // не больше ~400 линий
    viewer_->SetPrivilegedPlane(plane);
    viewer_->SetRectangularGridValues(0, 0, vis, vis, 0);
    viewer_->SetRectangularGridGraphicValues(size, size, 0);
    viewer_->SetGridEcho(false);
    viewer_->ActivateGrid(Aspect_GT_Rectangular, Aspect_GDM_Lines);
    if (Handle(Aspect_Grid) g = viewer_->Grid(); !g.IsNull())
        g->SetColors(darkBg_ ? Quantity_Color(0.30, 0.36, 0.43, Quantity_TOC_sRGB) : Quantity_Color(0.72, 0.76, 0.80, Quantity_TOC_sRGB),
                     darkBg_ ? Quantity_Color(0.40, 0.50, 0.60, Quantity_TOC_sRGB) : Quantity_Color(0.55, 0.60, 0.66, Quantity_TOC_sRGB));
    view_->Invalidate();
}

void OcctView::fitAll() {
    if (view_.IsNull()) return;
    view_->FitAll(0.08, false);
    view_->Invalidate();
    update();
}

void OcctView::focusSelection() {
    if (ctx_.IsNull()) return;
    Bnd_Box bb;
    for (ctx_->InitSelected(); ctx_->MoreSelected(); ctx_->NextSelected())
        if (Handle(AIS_Shape) s = Handle(AIS_Shape)::DownCast(ctx_->SelectedInteractive())) BRepBndLib::Add(s->Shape(), bb);
    if (bb.IsVoid()) { fitAll(); return; }
    view_->FitAll(bb, 0.2, false);
    view_->Invalidate();
    update();
}

void OcctView::setStandardView(V3d_TypeOfOrientation o) {
    if (view_.IsNull()) return;
    view_->SetProj(o);
    view_->FitAll(0.08, false);
    stdView_ = o;
    stdViewActive_ = o == V3d_Yneg || o == V3d_Ypos || o == V3d_Xneg || o == V3d_Xpos || o == V3d_Zpos;
    stdDir_ = view_->Camera()->Direction();
    updateGrid();
    setGuides(guideData_);
    updateNearWalls();
    view_->Invalidate();
    update();
}

void OcctView::setPerspective(bool on) {
    if (view_.IsNull()) return;
    view_->Camera()->SetProjectionType(on ? Graphic3d_Camera::Projection_Perspective : Graphic3d_Camera::Projection_Orthographic);
    view_->Invalidate();
    update();
}

void OcctView::selectObject(const Id& id) {
    if (ctx_.IsNull()) return;
    ctx_->ClearSelected(false);
    const QString q = QString::fromStdString(id);
    if (roomData_.contains(q)) showRoomHandles(q);
    else clearRoomHandles();
    const QString wantAsm = partAssembly_.value(q);  // деталь — значит, «внутри» её изделия
    setEnteredAssembly(wantAsm);  // рамка пересчитывается — изделие могло сдвинуться
    if (!wantAsm.isEmpty()) QMetaObject::invokeMethod(this, [this, q] { if (enteredAsm_ == partAssembly_.value(q)) showPartDistances(q, gp_Vec()); }, Qt::QueuedConnection);
    if (auto it = shapes_.find(q); it != shapes_.end()) {
        ctx_->AddOrRemoveSelected(it.value(), false);
    } else {  // ID изделия или помещения — выделяем все его детали/стены
        for (auto pa = partAssembly_.cbegin(); pa != partAssembly_.cend(); ++pa)
            if (pa.value() == q)
                if (auto s = shapes_.find(pa.key()); s != shapes_.end()) ctx_->AddOrRemoveSelected(s.value(), false);
        for (auto ro = roomOf_.cbegin(); ro != roomOf_.cend(); ++ro)
            if (ro.value() == q && !floorKeys_.contains(ro.key()))
                if (auto s = shapes_.find(ro.key()); s != shapes_.end()) ctx_->AddOrRemoveSelected(s.value(), false);
    }
    ctx_->UpdateCurrentViewer();
    update();
}

void OcctView::setObjectVisible(const Id& id, bool visible) {
    if (ctx_.IsNull()) return;
    if (auto it = shapes_.find(QString::fromStdString(id)); it != shapes_.end()) {
        if (visible) ctx_->Display(it.value(), AIS_Shaded, 0, false);
        else ctx_->Erase(it.value(), false);
        update();
    }
}

void OcctView::setAssemblyVisible(const Id& asmId, bool visible) {
    const QString q = QString::fromStdString(asmId);
    for (auto pa = partAssembly_.cbegin(); pa != partAssembly_.cend(); ++pa)
        if (pa.value() == q) setObjectVisible(pa.key().toStdString(), visible);
}

CameraView OcctView::currentCamera(const std::string& name) const {
    CameraView c;
    c.name = name;
    if (view_.IsNull()) return c;
    const Handle(Graphic3d_Camera)& cam = view_->Camera();
    c.eye = {cam->Eye().X(), cam->Eye().Y(), cam->Eye().Z()};
    c.center = {cam->Center().X(), cam->Center().Y(), cam->Center().Z()};
    c.up = {cam->Up().X(), cam->Up().Y(), cam->Up().Z()};
    c.fovDeg = cam->FOVy();
    c.perspective = cam->ProjectionType() == Graphic3d_Camera::Projection_Perspective;
    return c;
}

void OcctView::applyCamera(const CameraView& c) {
    if (view_.IsNull()) return;
    Handle(Graphic3d_Camera) cam = view_->Camera();
    cam->SetEye(gp_Pnt(c.eye[0], c.eye[1], c.eye[2]));
    cam->SetCenter(gp_Pnt(c.center[0], c.center[1], c.center[2]));
    cam->SetUp(gp_Dir(c.up[0], c.up[1], c.up[2]));
    cam->SetFOVy(c.fovDeg);
    cam->SetProjectionType(c.perspective ? Graphic3d_Camera::Projection_Perspective : Graphic3d_Camera::Projection_Orthographic);
    view_->Invalidate();
    update();
}

QImage OcctView::renderImage(int width, int height, QString* error) {
    if (view_.IsNull()) {
        if (error) *error = "Окно просмотра не готово";
        return {};
    }
    const Graphic3d_RenderingParams& rp = view_->RenderingParams();
    if (rp.Method == Graphic3d_RM_RAYTRACING && rp.IsGlobalIlluminationEnabled) return renderAccumulated(width, height, error);
    Image_PixMap img;
    V3d_ImageDumpOptions opt;
    opt.Width = width;
    opt.Height = height;
    opt.BufferType = Graphic3d_BT_RGB;
    opt.ToAdjustAspect = true;
    if (!view_->ToPixMap(img, opt)) {
        if (error) *error = "Не удалось отрисовать изображение (размер больше возможностей видеокарты?)";
        return {};
    }
    QImage q(img.Data(), int(img.Width()), int(img.Height()), int(img.SizeRowBytes()), QImage::Format_RGB888);
    QImage copy = q.copy();
    if (!img.IsTopDown()) copy = copy.mirrored(false, true);
    update();
    return copy;
}

// Трассировка путей накапливает проходы между кадрами одного окна. Для выгрузки
// создаём скрытое окно нужного размера, рисуем в нём renderPasses_ кадров и
// забираем накопленный буфер.
QImage OcctView::renderAccumulated(int width, int height, QString* error) {
    Handle(OpenGl_GraphicDriver) drv = Handle(OpenGl_GraphicDriver)::DownCast(viewer_->Driver());
    Handle(Aspect_Window) wnd = createOffscreenWindow(drv->GetDisplayConnection(), width, height);
    Handle(V3d_View) off = viewer_->CreateView();
    off->SetWindow(wnd);
    off->SetImmediateUpdate(false);
    off->ChangeRenderingParams() = view_->RenderingParams();
    off->Camera()->Copy(view_->Camera());
    off->Camera()->SetAspect(double(width) / double(height));
    Quantity_Color c1, c2;
    view_->GradientBackgroundColors(c1, c2);
    off->SetBgGradientColors(c1, c2, Aspect_GradientFillMethod_Vertical);
    const int passes = std::max(1, renderPasses_);
    for (int i = 0; i < passes; ++i) {
        off->Invalidate();
        off->Redraw();
        if (i % 8 == 7) QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    }
    Image_PixMap img;
    img.InitZero(Image_Format_RGB, width, height);
    const bool ok = off->View()->BufferDump(img, Graphic3d_BT_RGB);
    off->Remove();
    if (!ok) {
        if (error) *error = "Не удалось прочитать изображение трассировки путей";
        return {};
    }
    QImage q(img.Data(), int(img.Width()), int(img.Height()), int(img.SizeRowBytes()), QImage::Format_RGB888);
    QImage copy = q.copy();
    if (!img.IsTopDown()) copy = copy.mirrored(false, true);
    update();
    return copy;
}

double OcctView::measureRedraw(int frames) {
    if (view_.IsNull() || frames <= 0) return 0;
    view_->Redraw();
    QElapsedTimer t;
    t.start();
    for (int i = 0; i < frames; ++i) {
        view_->Invalidate();
        view_->Redraw();
    }
    return double(t.nsecsElapsed()) / 1e6 / frames;
}

QString OcctView::glInfo() const {
    if (view_.IsNull()) return {};
    TColStd_IndexedDataMapOfStringString dict;
    view_->DiagnosticInformation(dict, Graphic3d_DiagnosticInfo_Basic);
    QString s;
    for (TColStd_IndexedDataMapOfStringString::Iterator it(dict); it.More(); it.Next())
        s += QString::fromUtf8(it.Key().ToCString()) + ": " + QString::fromUtf8(it.Value().ToCString()) + "\n";
    return s;
}

// ---------- события ----------

void OcctView::paintEvent(QPaintEvent*) {
    if (!initialized_) initViewer();
    if (view_.IsNull()) return;
    // Размер области вывода OpenGL фиксируется при создании окна; при первом кадре и после
    // любого изменения размера (в т.ч. смены DPI) сообщаем OCCT новый размер.
    const QSize px = size() * devicePixelRatioF();
    if (px != lastPixelSize_) {
        lastPixelSize_ = px;
        view_->MustBeResized();
    }
    FlushViewEvents(ctx_, view_, true);
}

void OcctView::resizeEvent(QResizeEvent*) {
    if (!view_.IsNull()) {
        view_->MustBeResized();
        view_->Invalidate();
    }
}

static Graphic3d_Vec2i pixelPos(const QWidget* w, const QPointF& p) {
    const double r = w->devicePixelRatioF();
    return Graphic3d_Vec2i(int(p.x() * r), int(p.y() * r));
}

// ---------- перетаскивание изделий (этап 2.1) ----------

bool OcctView::floorPoint(const Graphic3d_Vec2i& px, double z, gp_Pnt& out) const {
    double X, Y, Z, Vx, Vy, Vz;
    view_->ConvertWithProj(px.x(), px.y(), X, Y, Z, Vx, Vy, Vz);
    if (std::fabs(Vz) < 1e-6) return false;  // взгляд параллелен полу
    const double t = (z - Z) / Vz;
    out.SetCoord(X + t * Vx, Y + t * Vy, z);
    return true;
}

bool OcctView::planePoint(const Graphic3d_Vec2i& px, const gp_Pnt& o, const gp_Dir& n, gp_Pnt& out) const {
    double X, Y, Z, Vx, Vy, Vz;
    view_->ConvertWithProj(px.x(), px.y(), X, Y, Z, Vx, Vy, Vz);
    const double den = Vx * n.X() + Vy * n.Y() + Vz * n.Z();
    if (std::fabs(den) < 1e-6) return false;
    const double t = ((o.X() - X) * n.X() + (o.Y() - Y) * n.Y() + (o.Z() - Z) * n.Z()) / den;
    out.SetCoord(X + t * Vx, Y + t * Vy, Z + t * Vz);
    return true;
}

void OcctView::applyDragPreview(double dx, double dy) {
    gp_Trsf tr;
    tr.SetTranslation(gp_Vec(dx, dy, 0));
    const TopLoc_Location loc(tr);
    for (auto it = shapes_.cbegin(); it != shapes_.cend(); ++it)
        if (dragIds_.contains(topOf(it.key()))) ctx_->SetLocation(it.value(), loc);
    view_->Invalidate();
    update();
}

std::vector<Id> OcctView::selectedObjects() const {
    std::vector<Id> out;
    if (ctx_.IsNull()) return out;
    QSet<QString> seen;
    for (ctx_->InitSelected(); ctx_->MoreSelected(); ctx_->NextSelected()) {
        Handle(TCollection_HAsciiString) owner = Handle(TCollection_HAsciiString)::DownCast(ctx_->SelectedInteractive()->GetOwner());
        if (owner.IsNull()) continue;
        const QString top = topOf(QString::fromUtf8(owner->ToCString()));
        if (!seen.contains(top)) { seen.insert(top); out.push_back(top.toStdString()); }
    }
    return out;
}

void OcctView::cancelDrag() {
    if (dragging_) applyDragPreview(0, 0);
    dragging_ = dragCandidate_ = false;
    dragIds_.clear();
    typed_.clear();
    clearGuides();
    emit dragInfo(QString());
}

void OcctView::finishDrag(double dx, double dy) {
    const QStringList ids = dragIds_;
    dragging_ = dragCandidate_ = false;
    dragIds_.clear();
    typed_.clear();
    clearGuides();
    emit dragInfo(QString());
    if (std::fabs(dx) < 0.05 && std::fabs(dy) < 0.05) applyDragPreview(0, 0);
    else {
        applyDragPreview(dx, dy);
        emit moveFinished(ids, dx, dy);  // предпросмотр снимется, когда придут новые тела
    }
}

// Габариты перемещаемой группы и всех остальных объектов — один раз в начале перетаскивания
void OcctView::collectDragBoxes() {
    QHash<QString, Bnd_Box> boxes;
    for (auto it = shapes_.cbegin(); it != shapes_.cend(); ++it) {
        if (it.value() == ground_ || floorKeys_.contains(it.key())) continue;
        Bnd_Box& b = boxes[roomOf_.contains(it.key()) ? it.key() : topOf(it.key())];  // стены — каждая отдельно
        BRepBndLib::AddOptimal(it.value()->Shape(), b, false, false);
    }
    auto toBox = [](const Bnd_Box& b) {
        double x0, y0, z0, x1, y1, z1;
        b.Get(x0, y0, z0, x1, y1, z1);
        return Box3{{x0, y0, z0}, {x1, y1, z1}};
    };
    Bnd_Box mv;
    otherBoxes_.clear();
    otherIds_.clear();
    for (auto it = boxes.cbegin(); it != boxes.cend(); ++it) {
        if (it.value().IsVoid()) continue;
        if (dragIds_.contains(it.key())) mv.Add(it.value());
        else {
            otherBoxes_.push_back(toBox(it.value()));
            otherIds_ << it.key();
        }
    }
    movingBox_ = mv.IsVoid() ? Box3{} : toBox(mv);
}

QString OcctView::snapText(const SnapAxis& a, const char* axis) const {
    if (a.kind == SnapKind::None) return {};
    QString t = QString("%1: %2").arg(axis, snapKindName(a.kind));
    if (a.target >= 0 && a.target < otherIds_.size()) {
        const QString n = names_.value(otherIds_[a.target]);
        if (!n.isEmpty()) t += (a.kind == SnapKind::Touch ? " к «" : " с «") + n + "»";
    }
    return t;
}

void OcctView::clearGuides() {
    for (auto& g : guides_) ctx_->Remove(g, false);
    guides_.clear();
}

// Бирюзовые линии привязки на полу
void OcctView::showGuides(const SnapResult& r) {
    clearGuides();
    auto line = [&](const gp_Pnt& a, const gp_Pnt& b) {
        if (a.Distance(b) < 1) return;
        Handle(AIS_Shape) s = new AIS_Shape(BRepBuilderAPI_MakeEdge(a, b).Edge());
        s->SetColor(Quantity_Color(0.13, 0.76, 0.90, Quantity_TOC_sRGB));
        s->SetWidth(2.5);
        s->SetZLayer(Graphic3d_ZLayerId_Topmost);
        ctx_->Display(s, AIS_WireFrame, -1, false);
        guides_.push_back(s);
    };
    const double z = 2;
    for (int axis = 0; axis < 2; ++axis) {
        const SnapAxis& a = axis == 0 ? r.x : r.y;
        if (a.kind == SnapKind::None || a.kind == SnapKind::Grid) continue;
        const int o = 1 - axis;
        double lo = movingBox_.lo[o] + (o == 0 ? r.dx : r.dy), hi = movingBox_.hi[o] + (o == 0 ? r.dx : r.dy);
        if (a.target >= 0 && a.target < int(otherBoxes_.size())) {
            lo = std::min(lo, otherBoxes_[a.target].lo[o]);
            hi = std::max(hi, otherBoxes_[a.target].hi[o]);
        }
        lo -= 150;
        hi += 150;
        if (axis == 0) line(gp_Pnt(a.line, lo, z), gp_Pnt(a.line, hi, z));
        else line(gp_Pnt(lo, a.line, z), gp_Pnt(hi, a.line, z));
    }
}

bool OcctView::snapGrid(Qt::KeyboardModifiers m) const { return (m & Qt::ControlModifier) && !(m & Qt::AltModifier); }

// Шаг для Ctrl: выбранный шаг сетки, а если привязка к сетке выключена — шаг видимой сетки (100 мм)
double OcctView::gridForCtrl() const { return gridStep_ > 0 ? gridStep_ : 100.0; }

void OcctView::updateGuideDrag(const Graphic3d_Vec2i& pos, Qt::KeyboardModifiers mods) {
    gp_Pnt p;
    if (!planePoint(pos, dragOrigin_, dragNormal_, p)) return;
    double shift = gp_Vec(dragStart_, p).Dot(guidePerp_);
    double c = guideStartC_ + shift;  // новая координата линии
    QString how;
    // ось, вдоль которой двигается линия (если она координатная)
    int axis = -1;
    for (int i = 0; i < 3; ++i)
        if (std::fabs(std::fabs(guidePerp_.Coord(i + 1)) - 1) < 1e-6) axis = i;
    if (snapGrid(mods)) {
        const double g = gridForCtrl();
        c = std::round(c / g) * g;
        how = QString("по сетке %1").arg(g, 0, 'f', 0);
    } else if (!(mods & Qt::AltModifier) && snapOpt_.objects && !guidePts_.empty()) {
        // магнит к краям и центрам деталей: линия проходит через угол, середину ребра или центр грани
        const double tol = std::max(3.0, view_->Convert(10));
        double best = tol;
        const double c0 = c;
        const CharPt* hit = nullptr;
        for (const auto& q : guidePts_) {
            const double v = gp_Vec(gp_Pnt(0, 0, 0), q.p).Dot(guidePerp_);
            // при равенстве — край предпочтительнее центра
            const double dd = std::fabs(v - c0) + (q.kind >= 2 ? 0.01 : 0);
            if (dd < best) { best = dd; c = v; hit = &q; }
        }
        if (hit) {
            static const char* kinds[] = {"край", "середина", "центр", "центр"};
            const QString nm = partNames_.value(hit->owner, names_.value(hit->owner, "объекта"));
            // для координатной линии точнее: край/центр по оси
            QString k = kinds[hit->kind];
            if (axis >= 0) {
                Box3 b = worldBox(hit->owner);
                const double lo = b.lo[axis], hi = b.hi[axis];
                k = std::fabs(c - (lo + hi) / 2) < 0.05 && hi - lo > 0.1 ? "центр" : "край";
            }
            how = k + " «" + nm + "»";
            showMarker(targetMarker_, hit->p, Quantity_Color(0.3, 0.9, 0.4, Quantity_TOC_sRGB), Aspect_TOM_RING1, 4.5);
        } else if (!targetMarker_.IsNull()) {
            ctx_->Remove(targetMarker_, false);
            targetMarker_.Nullify();
        }
        if (!hit && std::fabs(c) < tol) { c = 0; how = "к началу координат"; }
    } else if (!(mods & Qt::AltModifier) && axis >= 0) {
        // к краям изделий и стен
        const double tol = std::max(5.0, view_->Convert(12));
        double best = tol;
        for (int k = 0; k < int(otherBoxes_.size()); ++k)
            for (double e : {otherBoxes_[k].lo[axis], otherBoxes_[k].hi[axis]})
                if (std::fabs(e - c) < best) {
                    best = std::fabs(e - c);
                    c = e;  // c меняется — дальше сравниваем с исходной точкой мыши
                    how = "к краю «" + names_.value(otherIds_[k], "объекта") + "»";
                }
        if (how.isEmpty() && std::fabs(c) < tol) { c = 0; how = "к началу координат"; }
    }
    guideShift_ = c - guideStartC_;
    if (Handle(AIS_Shape) s = guideShapes_.value(dragTop_); !s.IsNull()) {
        gp_Trsf tr;
        tr.SetTranslation(guidePerp_ * guideShift_);
        ctx_->SetLocation(s, TopLoc_Location(tr));
    }
    static const char* an[] = {"X", "Y", "Z"};
    emit dragInfo(QString("Линия: %1 = %2 мм (сдвиг %3)%4  ·  число+Enter — точный сдвиг, Ctrl — по сетке, Alt — без привязок, Esc — отмена")
                      .arg(axis >= 0 ? an[axis] : "положение")
                      .arg(QString::number(c, 'f', 0), QString::number(guideShift_, 'f', 0))
                      .arg(how.isEmpty() ? QString() : "  ·  " + how));
    view_->Invalidate();
    update();
}

void OcctView::finishGuideDrag(double shift) {
    guideDrag_ = false;
    clearDragMarkers();
    guidePts_.clear();
    typed_.clear();
    emit dragInfo(QString());
    if (Handle(AIS_Shape) s = guideShapes_.value(dragTop_); !s.IsNull()) ctx_->SetLocation(s, TopLoc_Location());
    if (std::fabs(shift) < 0.05) { view_->Invalidate(); update(); return; }
    const gp_Vec m = guidePerp_ * shift;
    emit guideMoved(dragTop_, m.X(), m.Y(), m.Z());  // линии перестроятся по guidesChanged
}

void OcctView::mousePressEvent(QMouseEvent* e) {
    if (view_.IsNull()) return;
    const Graphic3d_Vec2i pos = pixelPos(this, e->position());
    if (!calibId_.isEmpty() && e->button() == Qt::LeftButton) {   // калибровка подложки: две точки на картинке
        gp_Pnt p;
        const Underlay* u = nullptr;
        for (const auto& x : underlays_) if (QString::fromStdString(x.id) == calibId_) u = &x;
        if (!u) { calibId_.clear(); return; }
        int a = 0, b = 1, w = 2;
        if (u->plane == Underlay::Front) { b = 2; w = 1; }
        if (u->plane == Underlay::Side) { a = 1; b = 2; w = 0; }
        (void)a; (void)b;
        const gp_Dir n(w == 0 ? 1 : 0, w == 1 ? 1 : 0, w == 2 ? 1 : 0);
        if (!planePoint(pos, gp_Pnt(u->x, u->y, u->z), n, p)) return;
        if (calibStage_ == 0) {
            calibA_ = p;
            calibStage_ = 1;
            showDrawPreview(nullptr, &p);
            emit dragInfo("Калибровка подложки: щёлкните вторую точку, расстояние до которой известно · Esc — отмена");
        } else {
            const QString id = calibId_;
            calibId_.clear();
            calibStage_ = 0;
            showDrawPreview(nullptr, nullptr);
            setCursor(Qt::ArrowCursor);
            emit dragInfo(QString());
            emit underlayCalibrated(id, calibA_.X(), calibA_.Y(), calibA_.Z(), p.X(), p.Y(), p.Z());
        }
        view_->Invalidate();
        update();
        return;
    }
    if (drawTool_ != DrawTool::None && e->button() == Qt::LeftButton) {   // рисование: щелчок — угол / поставить
        setFocus();
        updateDraw(pos);
        if (drawTool_ == DrawTool::Opening) { if (drawHave_) finishDraw(); return; }
        if (drawStage_ == 0) {
            drawStage_ = 1;
            drawFixed_[0] = drawFixed_[1] = false;
            drawBuf_.clear();
            drawField_ = 0;
            updateDraw(pos);
        } else if (drawHave_) {
            finishDraw();
        }
        return;
    }
    // ручка растяжения свободной детали: захват ближайшей (в пределах 12 px)
    if (e->button() == Qt::LeftButton && !rHandles_.empty() && !zoneMode_ && guideTool_ == GuideTool::None && !ruler_) {
        int best = -1;
        double bd = 12 * devicePixelRatioF();
        for (size_t i = 0; i < rHandles_.size(); ++i) {
            Standard_Integer px, py;
            view_->Convert(rHandles_[i].p.X(), rHandles_[i].p.Y(), rHandles_[i].p.Z(), px, py);
            const double d = std::hypot(px - pos.x(), py - pos.y());
            if (d < bd) { bd = d; best = int(i); }
        }
        if (best >= 0) {
            rActive_ = best;
            rPress_ = pos;
            rLo_ = resizeBox_.lo[rHandles_[size_t(best)].axis];
            rHi_ = resizeBox_.hi[rHandles_[size_t(best)].axis];
            setFocus();
            return;
        }
    }
    // Режим «Ниши»: щелчок по нише — выбор, правый — меню действий (средняя кнопка — вращение, как обычно)
    if (zoneMode_ && (e->button() == Qt::LeftButton || e->button() == Qt::RightButton) && guideTool_ == GuideTool::None && !ruler_) {
        double l[3];
        const int i = zoneAt(pos, l);
        if (i >= 0) {
            const ZoneView& z = zones_[size_t(i)];
            setFocus();
            if (e->button() == Qt::LeftButton) {
                emit zonePicked(z.asmId, z.zoneId, e->modifiers() & Qt::ControlModifier);
            } else {
                emit zonePicked(z.asmId, z.zoneId, false);
                emit zoneMenuRequested(z.asmId, z.zoneId, e->globalPosition().toPoint(), l[0], l[2]);
            }
            return;
        }
    }
    // Инструмент вспомогательных линий: щелчок задаёт точку
    if (guideTool_ != GuideTool::None && e->button() == Qt::LeftButton) {
        const GuidePlane pl = currentPlane();
        gp_Dir h, v;
        planeAxes(pl, h, v);
        const gp_Dir n = gp_Dir(gp_Vec(h).Crossed(gp_Vec(v)));
        gp_Pnt pt;
        if (planePoint(pos, gp_Pnt(0, 0, 0), n, pt)) {
            // магнит к краям и центрам деталей (F3, без Alt): точка — проекция характерной точки на плоскость вида
            CharPt cp;
            if (snapOpt_.objects && !(e->modifiers() & Qt::AltModifier) && nearestCharPoint(pos, cp)) {
                const gp_Vec nv(n);
                const double t = gp_Vec(gp_Pnt(0, 0, 0), cp.p).Dot(nv);
                pt = cp.p.Translated(-nv * t);
            }
            ctx_->MoveTo(pos.x(), pos.y(), view_, false);
            QString picked;
            if (ctx_->HasDetected() && ctx_->DetectedInteractive() != ground_)
                if (Handle(TCollection_HAsciiString) o = Handle(TCollection_HAsciiString)::DownCast(ctx_->DetectedInteractive()->GetOwner()); !o.IsNull())
                    picked = topOf(QString::fromUtf8(o->ToCString()));
            emit guidePicked(int(guideTool_), int(pl), pt.X(), pt.Y(), pt.Z(), picked);
        }
        return;
    }
    // Позиционирование: 1-й щелчок — точка детали, которую ставим; 2-й — точка другой детали
    if (ruler_ && mate_ && e->button() == Qt::LeftButton) {
        QString how;
        const DimPick p = snapPoint(pos, &how);
        if (p.partId.isEmpty()) {
            emit dragInfo("Позиционирование: укажите угол, середину ребра или центр грани ДЕТАЛИ · Esc — выход");
            return;
        }
        if (rulerStage_ != 1) {
            rulerA_ = p;
            rulerStage_ = 1;
            emit dragInfo(QString("Позиционирование: %1 «%2» → укажите точку другой детали того же изделия · Esc — выход")
                              .arg(how, partNames_.value(p.partId, p.partId)));
            return;
        }
        if (p.partId == rulerA_.partId) { emit dragInfo("Позиционирование: вторая точка — на ДРУГОЙ детали"); return; }
        if (partAssembly_.value(p.partId) != partAssembly_.value(rulerA_.partId)) {
            emit dragInfo("Позиционирование: связь — только между деталями одного изделия; укажите деталь этого же изделия");
            return;
        }
        const DimPick a = rulerA_;
        setMateMode(false);
        emit mateEnded();
        emit matePicked(a, p);
        return;
    }
    // Линейка: щелчок — точка измерения
    if (ruler_ && e->button() == Qt::LeftButton) {
        QString how;
        const DimPick p = snapPoint(pos, &how);
        if (rulerStage_ == 0 || rulerStage_ == 2) {
            rulerA_ = p;
            rulerStage_ = 1;
            emit dragInfo("Линейка: укажите вторую точку · X/Y/Z — только по оси · Esc — выход");
        } else {
            rulerB_ = p;
            rulerStage_ = 2;
            showRulerDim(rulerA_, rulerB_);
            const double dx = rulerB_.x - rulerA_.x, dy = rulerB_.y - rulerA_.y, dz = rulerB_.z - rulerA_.z;
            const double d = rulerAxis_ == 0 ? std::fabs(dx) : rulerAxis_ == 1 ? std::fabs(dy) : rulerAxis_ == 2 ? std::fabs(dz)
                                                                                                    : std::sqrt(dx * dx + dy * dy + dz * dz);
            emit dragInfo(QString("Расстояние %1 мм  (ΔX %2, ΔY %3, ΔZ %4)  ·  Enter — закрепить размер в модели, "
                                  "X/Y/Z — по оси, щелчок — новое измерение, Esc — выход")
                              .arg(QString::number(d, 'f', 1), QString::number(dx, 'f', 1), QString::number(dy, 'f', 1),
                                   QString::number(dz, 'f', 1)));
        }
        return;
    }
    // Маркеры контура помещения: угол или середина стены
    if (e->button() == Qt::LeftButton && !handlesRoom_.isEmpty()) {
        int kind = 0, index = -1;
        if (pickRoomHandle(pos, kind, index)) {
            gp_Pnt p;
            if (planePoint(pos, gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), p)) {
                roomCand_ = true;
                roomDrag_ = false;
                roomDragKind_ = kind;
                roomDragIndex_ = index;
                roomDragStart_ = roomDragNow_ = roomData_.value(handlesRoom_);
                roomDragFrom_ = p;
                dragPressPx_ = pos;
                return;
            }
        }
    }
    // ЛКМ по изделию без Ctrl/Alt: кандидат на перетаскивание (или выбор, если мышь не сдвинется)
    if (e->button() == Qt::LeftButton && !(e->modifiers() & Qt::AltModifier)) {
        ctx_->MoveTo(pos.x(), pos.y(), view_, false);
        if (ctx_->HasDetected() && ctx_->DetectedInteractive() != ground_) {
            Handle(TCollection_HAsciiString) owner =
                Handle(TCollection_HAsciiString)::DownCast(ctx_->DetectedInteractive()->GetOwner());
            if (!owner.IsNull()) {
                dragTop_ = topOf(QString::fromUtf8(owner->ToCString()));
                dragCandidate_ = true;
                if (guideShapes_.contains(dragTop_)) {  // линия: тянем поперёк неё самой
                    pressShift_ = e->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier);
                    dragPressPx_ = pos;
                    dragging_ = false;
                    gp_Pnt picked(0, 0, 0);
                    if (ctx_->MainSelector()->NbPicked() > 0) picked = ctx_->MainSelector()->PickedPoint(1);
                    const GuideLine* g = nullptr;
                    for (const auto& x : guideData_) if (QString::fromStdString(x.id) == dragTop_) g = &x;
                    if (!g) { dragCandidate_ = false; return; }
                    // направление линии на экране — как она показана (в чужом виде это проекция)
                    gp_Vec d(g->dx, g->dy, g->dz);
                    if (Handle(AIS_Shape) s = guideShapes_.value(dragTop_); !s.IsNull()) {
                        BRepAdaptor_Curve c(TopoDS::Edge(s->Shape()));
                        d = gp_Vec(c.Value(c.FirstParameter()), c.Value(c.LastParameter()));
                    }
                    if (d.Magnitude() < 1e-9) { dragCandidate_ = false; return; }
                    d.Normalize();
                    // плоскость перетаскивания: плоскость линии, если на неё не смотрим «с ребра», иначе плоскость экрана
                    gp_Dir h, v;
                    planeAxes(g->plane, h, v);
                    gp_Dir n = gp_Dir(gp_Vec(h).Crossed(gp_Vec(v)));
                    const gp_Dir vd = view_->Camera()->Direction();
                    if (std::fabs(vd.Dot(n)) < 0.3 || std::fabs(gp_Vec(n).Crossed(d).Magnitude()) < 1e-6) n = vd;
                    guidePerp_ = d.Crossed(gp_Vec(n));
                    if (guidePerp_.Magnitude() < 1e-9) { dragCandidate_ = false; return; }
                    guidePerp_.Normalize();
                    // аккуратные знаки: ось, близкая к координатной, — в положительную сторону
                    {
                        const double ax[3] = {guidePerp_.X(), guidePerp_.Y(), guidePerp_.Z()};
                        int k = 0;
                        for (int i = 1; i < 3; ++i) if (std::fabs(ax[i]) > std::fabs(ax[k])) k = i;
                        if (ax[k] < 0) guidePerp_.Reverse();
                    }
                    dragOrigin_ = picked;
                    dragNormal_ = n;
                    if (!planePoint(pos, dragOrigin_, dragNormal_, dragStart_)) { dragCandidate_ = false; return; }
                    guideStartC_ = gp_Vec(gp_Pnt(0, 0, 0), dragStart_).Dot(guidePerp_);
                    // точка самой линии — для координаты, а не точка щелчка
                    {
                        BRepAdaptor_Curve c(TopoDS::Edge(guideShapes_.value(dragTop_)->Shape()));
                        guideStartC_ = gp_Vec(gp_Pnt(0, 0, 0), c.Value(c.FirstParameter())).Dot(guidePerp_);
                    }
                    guideShift_ = 0;
                    return;
                }
                dragging_ = false;
                pressShift_ = e->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier);
                dragPressPx_ = pos;
                // внутри «вошедшего» изделия тянем деталь, а не изделие
                const QString ownerId = QString::fromUtf8(owner->ToCString());
                if (partMode_ && partAssembly_.contains(ownerId) && partAssembly_.value(ownerId) != enteredAsm_)
                    setEnteredAssembly(partAssembly_.value(ownerId));  // режим «Деталь»: тянем деталь сразу
                if (!enteredAsm_.isEmpty() && partAssembly_.value(ownerId) == enteredAsm_ && !lockedIds_.contains(enteredAsm_)) {
                    gp_Pnt picked(0, 0, 0);
                    if (ctx_->MainSelector()->NbPicked() > 0) picked = ctx_->MainSelector()->PickedPoint(1);
                    const gp_Dir vd = view_->Camera()->Direction();
                    const double c[3] = {std::fabs(vd.X()), std::fabs(vd.Y()), std::fabs(vd.Z())};
                    partNormalAxis_ = c[0] >= c[1] && c[0] >= c[2] ? 0 : c[1] >= c[2] ? 1 : 2;
                    dragOrigin_ = picked;
                    dragNormal_ = partNormalAxis_ == 0 ? gp_Dir(1, 0, 0) : partNormalAxis_ == 1 ? gp_Dir(0, 1, 0) : gp_Dir(0, 0, 1);
                    if (planePoint(pos, dragOrigin_, dragNormal_, dragStart_)) {
                        partCand_ = true;
                        partDrag_ = false;
                        dragPart_ = ownerId;
                        // курсор «берёт» ближайшую характерную точку детали: угол, середину ребра, центр грани или центр
                        double bestD = 1e18;
                        for (const auto& c : charPoints(worldBox(ownerId), ownerId)) {
                            Standard_Integer px, py;
                            view_->Convert(c.p.X(), c.p.Y(), c.p.Z(), px, py);
                            const double dd = std::hypot(px - pos.x(), py - pos.y()) + (c.kind == 3 ? 6 : 0);  // центр — чуть реже
                            if (dd < bestD) { bestD = dd; grabPt_ = c.p; grabKind_ = c.kind; }
                        }
                        return;
                    }
                }
                dragZ_ = 0;
                gp_Pnt picked(0, 0, 0);
                if (ctx_->MainSelector()->NbPicked() > 0) { picked = ctx_->MainSelector()->PickedPoint(1); dragZ_ = picked.Z(); }
                // Плоскость перетаскивания: при взгляде сверху/сбоку-сверху — пол; при виде спереди/сбоку —
                // вертикальная плоскость через точку захвата (высота не меняется, двигаем только по полу)
                const gp_Dir vd = view_->Camera()->Direction();
                if (std::fabs(vd.Z()) > 0.3) { dragOrigin_ = gp_Pnt(0, 0, dragZ_); dragNormal_ = gp_Dir(0, 0, 1); }
                else { dragOrigin_ = picked; dragNormal_ = gp_Dir(vd.X(), vd.Y(), 0); }
                if (!planePoint(pos, dragOrigin_, dragNormal_, dragStart_)) dragCandidate_ = false;
                if (dragCandidate_) return;  // не передаём в навигацию: ЛКМ по изделию не вращает вид
            }
        }
    }
    if (UpdateMouseButtons(pos, qtButtons(e->buttons()), qtMods(e->modifiers()), false)) update();
    if (mode_ == WorkMode::Render && quality_ == 3) { progressiveSamples_ = 0; progressive_.start(); }
}

void OcctView::mouseReleaseEvent(QMouseEvent* e) {
    if (view_.IsNull()) return;
    if (rActive_ >= 0 && e->button() == Qt::LeftButton) {
        const int ax = rHandles_[size_t(rActive_)].axis;
        const bool moved = std::fabs(rLo_ - resizeBox_.lo[ax]) > 0.05 || std::fabs(rHi_ - resizeBox_.hi[ax]) > 0.05;
        rActive_ = -1;
        if (!rPreview_.IsNull()) { ctx_->Remove(rPreview_, false); rPreview_.Nullify(); }
        emit dragInfo(QString());
        if (moved) emit partResized(resizePart_, ax, rLo_, rHi_);
        view_->Invalidate();
        update();
        return;
    }
    if (dragCandidate_ && e->button() == Qt::LeftButton && guideShapes_.contains(dragTop_)) {
        dragCandidate_ = false;
        if (guideDrag_) finishGuideDrag(guideShift_);
        else {
            ctx_->SelectDetected(pressShift_ ? AIS_SelectionScheme_XOR : AIS_SelectionScheme_Replace);
            ctx_->UpdateCurrentViewer();
            OnSelectionChanged(ctx_, view_);
            update();
        }
        return;
    }
    if (roomCand_ && e->button() == Qt::LeftButton) {
        roomCand_ = false;
        if (roomDrag_) {
            roomDrag_ = false;
            for (auto& o : roomPreview_) ctx_->Remove(o, false);
            roomPreview_.clear();
            emit dragInfo(QString());
            emit roomContourEdited(handlesRoom_, roomDragNow_.points,
                                   roomDragKind_ == 0 ? QString("угол %1").arg(roomDragIndex_ + 1) : QString("стена %1").arg(roomDragIndex_ + 1));
        }
        view_->Invalidate();
        update();
        return;
    }
    if (partCand_ && e->button() == Qt::LeftButton) {
        partCand_ = false;
        if (partDrag_) {
            dragCandidate_ = false;
            finishPartDrag(partDelta_);
            return;
        }
    }
    if (dragCandidate_ && e->button() == Qt::LeftButton) {
        dragCandidate_ = false;
        if (dragging_) {
            finishDrag(dragDx_, dragDy_);
        } else {
            // обычный щелчок: изделие целиком, а внутри «вошедшего» изделия — деталь (Shift/Ctrl — добавить/убрать).
            // Повторный щелчок в ту же точку — следующая деталь под курсором (сквозь передние)
            const Graphic3d_Vec2i pp = pixelPos(this, e->position());
            const QPoint qp(pp.x(), pp.y());
            QString owner = detectedOwner(pp);
            if (!pressShift_ && (qp - lastClickPos_).manhattanLength() <= 4) {
                const QStringList under = detectedOwners(pp);
                const QStringList sel = selectedOwners();
                const bool partLevel = !enteredAsm_.isEmpty();
                auto key = [&](const QString& o) { return partLevel && partAssembly_.contains(o) ? o : topOf(o); };
                int cur = -1;
                for (int i = 0; i < under.size() && cur < 0; ++i) if (sel.contains(under[i])) cur = i;
                if (cur >= 0) {
                    for (int k = 1; k <= under.size(); ++k) {
                        const QString& c = under[(cur + k) % under.size()];
                        if (key(c) != key(under[cur])) { owner = c; break; }
                    }
                    const QString nm = partNames_.value(owner, names_.value(topOf(owner)));
                    if (!nm.isEmpty()) emit dragInfo(QString("Под курсором %1 · выбрано: %2 · ещё щелчок — следующая").arg(under.size()).arg(nm));
                }
            }
            lastClickPos_ = qp;
            clickSelect(owner, pressShift_);
        }
        return;
    }
    if (UpdateMouseButtons(pixelPos(this, e->position()), qtButtons(e->buttons()), qtMods(e->modifiers()), false)) update();
}

bool OcctView::focusNextPrevChild(bool next) {
    if (drawTool_ == DrawTool::Corners && drawStage_ == 1) return false;   // Tab — следующий размер панели
    if (!partDrag_ && !distPart_.isEmpty() && !autoInfo_.empty()) return false;   // Tab обрабатывается в keyPressEvent
    return QWidget::focusNextPrevChild(next);
}

void OcctView::announceActiveDim() {
    if (activeDim_ < 0 || activeDim_ >= int(autoInfo_.size())) { emit dragInfo(QString()); return; }
    const AutoDimInfo& d = autoInfo_[size_t(activeDim_)];
    static const char* side[3][2] = {{"слева", "справа"}, {"спереди", "сзади"}, {"снизу", "сверху"}};
    const QString cur = std::fabs(d.gap - std::round(d.gap)) > 0.05 ? QString::number(d.gap, 'f', 1) : QString::number(d.gap, 'f', 0);
    emit dragInfo(QString("«%1»: расстояние %2 — %3 мм%4  ·  число + Enter — поставить, Tab — другой размер, Esc — отмена")
                      .arg(partNames_.value(distPart_), side[d.axis][d.side > 0 ? 1 : 0], cur,
                           typed_.isEmpty() ? QString() : QString("  →  %1 мм").arg(typed_)));
}

void OcctView::keyPressEvent(QKeyEvent* e) {
    if (!calibId_.isEmpty() && e->key() == Qt::Key_Escape) {
        calibId_.clear();
        calibStage_ = 0;
        showDrawPreview(nullptr, nullptr);
        setCursor(Qt::ArrowCursor);
        emit dragInfo(QString());
        view_->Invalidate();
        update();
        return;
    }
    if (drawTool_ != DrawTool::None && drawKey(e)) return;
    if (rActive_ >= 0 && e->key() == Qt::Key_Escape) {   // отмена растяжения
        rActive_ = -1;
        if (!rPreview_.IsNull()) { ctx_->Remove(rPreview_, false); rPreview_.Nullify(); }
        emit dragInfo(QString());
        view_->Invalidate();
        update();
        return;
    }
    // Размер до соседа с клавиатуры (как в Базисе): Tab — выбрать размерную линию, ввести число, Enter
    if (!partDrag_ && !zoneMode_ && !distPart_.isEmpty() && !autoInfo_.empty() && selectedOwners().contains(distPart_)) {
        const int n = int(autoInfo_.size());
        if (e->key() == Qt::Key_Tab || e->key() == Qt::Key_Backtab) {
            activeDim_ = activeDim_ < 0 ? 0 : (activeDim_ + (e->key() == Qt::Key_Tab ? 1 : n - 1)) % n;
            typed_.clear();
            showPartDistances(distPart_, gp_Vec());
            announceActiveDim();
            return;
        }
        if (activeDim_ >= 0 && activeDim_ < n) {
            const QString t = e->text();
            if (e->key() == Qt::Key_Escape) {
                activeDim_ = -1;
                typed_.clear();
                showPartDistances(distPart_, gp_Vec());
                emit dragInfo(QString());
                return;
            }
            if (!t.isEmpty() && (t[0].isDigit() || t == "," || t == ".")) { typed_ += (t == "," ? QString(".") : t); announceActiveDim(); return; }
            if (e->key() == Qt::Key_Backspace) { typed_.chop(1); announceActiveDim(); return; }
            if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && !typed_.isEmpty()) {
                bool ok = false;
                const double v = typed_.toDouble(&ok);
                typed_.clear();
                if (!ok || v < 0) { announceActiveDim(); return; }
                const AutoDimInfo d = autoInfo_[size_t(activeDim_)];
                // сосед справа (side > 0): зазор = сосед.lo − деталь.hi → сдвиг на (зазор − v); слева — наоборот
                gp_Vec w(0, 0, 0);
                w.SetCoord(d.axis + 1, d.side > 0 ? d.gap - v : v - d.gap);
                emit dragInfo(QString());
                if (w.Magnitude() > 0.01) {
                    const gp_Vec a = toAssembly(partAssembly_.value(distPart_), w);
                    emit partMoveFinished(distPart_, a.X(), a.Y(), a.Z());
                }
                return;
            }
        }
    }
    // H — скрыть выбранное, Shift+H — изолировать (в режиме «Ниши» H — полка, см. ниже)
    if (!zoneMode_ && e->key() == Qt::Key_H && !(e->modifiers() & (Qt::ControlModifier | Qt::AltModifier)) && !partDrag_ && typed_.isEmpty()) {
        if (e->modifiers() & Qt::ShiftModifier) emit isolateRequested();
        else emit hideRequested();
        return;
    }
    // «Ниши»: V — стойка, H — полка в точке курсора (панель встаёт в нишу и упирается в её границы)
    if (zoneMode_ && (e->key() == Qt::Key_V || e->key() == Qt::Key_H) && hoverZone_ >= 0 && hoverZone_ < int(zones_.size())) {
        const ZoneView& z = zones_[size_t(hoverZone_)];
        emit zoneInsertRequested(z.asmId, z.zoneId, e->key() == Qt::Key_V, hoverLocal_[0], hoverLocal_[2]);
        return;
    }
    if (roomDrag_ || roomCand_) {
        if (e->key() == Qt::Key_Escape) {
            roomDrag_ = roomCand_ = false;
            for (auto& o : roomPreview_) ctx_->Remove(o, false);
            roomPreview_.clear();
            emit dragInfo(QString());
            view_->Invalidate();
            update();
            return;
        }
        const QString t = e->text();
        if (!t.isEmpty() && (t[0].isDigit() || t == "," || t == "." || t == "-")) typed_ += (t == "," ? QString(".") : t);
        else if (e->key() == Qt::Key_Backspace) typed_.chop(1);
        else if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && !typed_.isEmpty() && roomDragKind_ == 1) {
            // стена: точный сдвиг по нормали
            bool ok = false;
            const double v = typed_.toDouble(&ok);
            if (ok) {
                Room r = roomDragStart_;
                moveWall(r, roomDragIndex_, v);
                roomDrag_ = roomCand_ = false;
                for (auto& o : roomPreview_) ctx_->Remove(o, false);
                roomPreview_.clear();
                emit dragInfo(QString());
                emit roomContourEdited(handlesRoom_, r.points, QString("стена %1").arg(roomDragIndex_ + 1));
            }
            return;
        }
        if (roomDragKind_ == 1) emit dragInfo(QString("Сдвиг стены наружу: %1 мм (минус — внутрь) — Enter применить, Esc отмена").arg(typed_));
        return;
    }
    if (ruler_) {
        if (e->key() == Qt::Key_Escape) {
            const bool wasMate = mate_;
            setRulerMode(false);
            if (wasMate) emit mateEnded(); else emit rulerEnded();
            return;
        }
        if (mate_) return;
        if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && rulerStage_ == 2) {
            emit dimPicked(rulerA_, rulerB_, rulerAxis_);
            emit dragInfo("Размер закреплён в модели (выберите его и Delete — удалить). Щелчок — новое измерение");
            rulerStage_ = 0;
            if (!rulerDim_.IsNull()) { ctx_->Remove(rulerDim_, false); rulerDim_.Nullify(); }
            update();
            return;
        }
        const int ax = e->key() == Qt::Key_X ? 0 : e->key() == Qt::Key_Y ? 1 : e->key() == Qt::Key_Z ? 2 : -2;
        if (ax != -2) {
            rulerAxis_ = rulerAxis_ == ax ? -1 : ax;
            if (rulerStage_ == 2) showRulerDim(rulerA_, rulerB_);
            emit dragInfo(rulerAxis_ < 0 ? "Линейка: по прямой" : QString("Линейка: только по оси %1").arg("XYZ"[rulerAxis_]));
            return;
        }
    }
    if (partDrag_) {
        if (e->key() == Qt::Key_Escape) { cancelPartDrag(); return; }
        const QString t = e->text();
        if (!t.isEmpty() && (t[0].isDigit() || t == "," || t == "." || t == "-")) typed_ += (t == "," ? QString(".") : t);
        else if (e->key() == Qt::Key_Backspace) typed_.chop(1);
        else if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && !typed_.isEmpty()) {
            bool ok = false;
            const double v = typed_.toDouble(&ok);
            if (ok) {
                // вдоль оси, по которой уже двигали больше всего
                int k = 0;
                for (int i = 1; i < 3; ++i) if (std::fabs(partDelta_.Coord(i + 1)) > std::fabs(partDelta_.Coord(k + 1))) k = i;
                gp_Vec d(0, 0, 0);
                d.SetCoord(k + 1, (partDelta_.Coord(k + 1) < 0 ? -1 : 1) * v);
                partCand_ = false;
                finishPartDrag(d);
            }
            return;
        }
        emit dragInfo(QString("Точный сдвиг детали: %1 мм — Enter применить, Esc отмена").arg(typed_));
        return;
    }
    if (guideDrag_) {
        const QString t = e->text();
        if (e->key() == Qt::Key_Escape) {
            guideDrag_ = dragCandidate_ = false;
            typed_.clear();
            if (Handle(AIS_Shape) s = guideShapes_.value(dragTop_); !s.IsNull()) ctx_->SetLocation(s, TopLoc_Location());
            emit dragInfo(QString());
            view_->Invalidate();
            update();
            return;
        }
        if (!t.isEmpty() && (t[0].isDigit() || t == "," || t == "." || t == "-")) typed_ += (t == "," ? QString(".") : t);
        else if (e->key() == Qt::Key_Backspace) typed_.chop(1);
        else if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && !typed_.isEmpty()) {
            bool ok = false;
            const double v = typed_.toDouble(&ok);
            if (ok) { dragCandidate_ = false; finishGuideDrag((guideShift_ < 0 ? -1.0 : 1.0) * v); }
            return;
        }
        emit dragInfo(QString("Сдвиг линии: %1 мм — Enter применить, Esc отмена").arg(typed_));
        return;
    }
    if (e->key() == Qt::Key_Escape && (dragging_ || dragCandidate_)) { cancelDrag(); return; }
    if (guideTool_ != GuideTool::None) {
        const QString t = e->text();
        if (e->key() == Qt::Key_Escape) { setGuideTool(GuideTool::None); emit guideToolEnded(); return; }
        if ((guideTool_ == GuideTool::Horizontal || guideTool_ == GuideTool::Vertical) && !t.isEmpty() &&
            (t[0].isDigit() || t == "," || t == "." || t == "-")) {
            typed_ += (t == "," ? QString(".") : t);
            emit dragInfo(QString("Координата линии: %1 мм — Enter применить, Esc выход").arg(typed_));
            return;
        }
        if (e->key() == Qt::Key_Backspace) { typed_.chop(1); return; }
        if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && !typed_.isEmpty()) {
            bool ok = false;
            const double v = typed_.toDouble(&ok);
            typed_.clear();
            if (ok) emit guideTyped(int(guideTool_), int(currentPlane()), v);
            return;
        }
    }
    if (dragging_) {
        // точный ввод: набрать расстояние и Enter — сдвиг ровно на это значение вдоль направления движения
        const QString t = e->text();
        if (!t.isEmpty() && (t[0].isDigit() || t == "," || t == "." || t == "-")) {
            typed_ += (t == "," ? QString(".") : t);
        } else if (e->key() == Qt::Key_Backspace) {
            typed_.chop(1);
        } else if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && !typed_.isEmpty()) {
            bool ok = false;
            const double v = typed_.toDouble(&ok);
            if (ok) {
                const bool alongX = std::fabs(dragDx_) >= std::fabs(dragDy_);
                const double sign = (alongX ? dragDx_ : dragDy_) < 0 ? -1.0 : 1.0;
                finishDrag(alongX ? sign * v : 0, alongX ? 0 : sign * v);
            }
            return;
        } else {
            return;
        }
        emit dragInfo(QString("Точный сдвиг: %1 мм вдоль %2 — Enter применить, Esc отмена")
                          .arg(typed_, std::fabs(dragDx_) >= std::fabs(dragDy_) ? "X" : "Y"));
        return;
    }
    if (e->key() == Qt::Key_Escape && stepBackSelection()) return;
    const double step = (e->modifiers() & Qt::ShiftModifier) ? 100.0 : 10.0;
    if (!enteredAsm_.isEmpty() && (e->key() == Qt::Key_Left || e->key() == Qt::Key_Right || e->key() == Qt::Key_Up || e->key() == Qt::Key_Down)) {
        // стрелки двигают выбранную деталь: влево/вправо — X, вверх/вниз — Z (на плане — Y); Shift — по 100 мм
        const QStringList sel = selectedOwners();
        if (sel.size() == 1 && partAssembly_.value(sel.front()) == enteredAsm_) {
            const bool plan = stdViewActive_ && (stdView_ == V3d_Zpos || stdView_ == V3d_Zneg);
            gp_Vec w(0, 0, 0);
            if (e->key() == Qt::Key_Left) w.SetX(-step);
            if (e->key() == Qt::Key_Right) w.SetX(step);
            if (e->key() == Qt::Key_Up) (plan ? w.SetY(step) : w.SetZ(step));
            if (e->key() == Qt::Key_Down) (plan ? w.SetY(-step) : w.SetZ(-step));
            const gp_Vec a = toAssembly(enteredAsm_, w);
            emit partMoveFinished(sel.front(), a.X(), a.Y(), a.Z());
            return;
        }
    }
    switch (e->key()) {
        case Qt::Key_Left: emit nudgeRequested(-step, 0); return;
        case Qt::Key_Right: emit nudgeRequested(step, 0); return;
        case Qt::Key_Up: emit nudgeRequested(0, step); return;
        case Qt::Key_Down: emit nudgeRequested(0, -step); return;
        default: break;
    }
    QWidget::keyPressEvent(e);
}

void OcctView::mouseMoveEvent(QMouseEvent* e) {
    if (view_.IsNull()) return;
    const Graphic3d_Vec2i pos = pixelPos(this, e->position());
    if (drawTool_ != DrawTool::None && !(e->buttons() & (Qt::LeftButton | Qt::MiddleButton | Qt::RightButton))) {
        updateDraw(pos);
        return;
    }
    if (rActive_ >= 0 && (e->buttons() & Qt::LeftButton)) {
        const RHandle& h = rHandles_[size_t(rActive_)];
        const int ax = h.axis;
        // смещение мыши вдоль оси изделия: проекция оси на экран (100 мм)
        double q[3] = {h.a[0], h.a[1], h.a[2]};
        q[ax] += 100;
        const gp_Pnt a0 = h.p;
        const gp_Pnt a1 = asmToWorld(resizeAsm_, q[0], q[1], q[2]);
        Standard_Integer x0, y0, x1, y1;
        view_->Convert(a0.X(), a0.Y(), a0.Z(), x0, y0);
        view_->Convert(a1.X(), a1.Y(), a1.Z(), x1, y1);
        const double vx = x1 - x0, vy = y1 - y0, vv = vx * vx + vy * vy;
        if (vv < 4) return;   // ось смотрит в экран — тянуть нельзя
        const double t = ((pos.x() - rPress_.x()) * vx + (pos.y() - rPress_.y()) * vy) / vv * 100;
        double face = (h.side ? resizeBox_.hi[ax] : resizeBox_.lo[ax]) + t;
        QString how;
        const Qt::KeyboardModifiers mods = e->modifiers();
        if ((mods & Qt::ControlModifier) && !(mods & Qt::AltModifier)) {
            const double g = gridStep_ > 0 ? gridStep_ : 10.0;
            face = std::round(face / g) * g;
            how = "по сетке";
        } else if (!(mods & Qt::AltModifier)) {   // магнит: к граням соседних деталей, перекрывающих по двум другим осям
            const double tol = std::max(3.0, std::fabs(100.0 / std::sqrt(vv)) * 10 * devicePixelRatioF());
            double best = tol;
            for (const auto& b : resizeOthers_) {
                bool over = true;
                for (int j = 0; j < 3; ++j)
                    if (j != ax && !(resizeBox_.lo[j] < b.hi[j] + 1 && b.lo[j] - 1 < resizeBox_.hi[j])) over = false;
                if (!over) continue;
                for (double c : {b.lo[ax], b.hi[ax]})
                    if (std::fabs(c - face) < best) { best = std::fabs(c - face); face = c; how = "к «" + b.name + "»"; }
            }
        }
        double lo = resizeBox_.lo[ax], hi = resizeBox_.hi[ax];
        if (h.side) hi = std::max(lo + 10, face); else lo = std::min(hi - 10, face);
        rLo_ = lo;
        rHi_ = hi;
        // предпросмотр: каркас нового габарита
        double L[3] = {resizeBox_.lo[0], resizeBox_.lo[1], resizeBox_.lo[2]}, H[3] = {resizeBox_.hi[0], resizeBox_.hi[1], resizeBox_.hi[2]};
        L[ax] = lo; H[ax] = hi;
        if (!rPreview_.IsNull()) ctx_->Remove(rPreview_, false);
        TopoDS_Shape box = BRepPrimAPI_MakeBox(gp_Pnt(L[0], L[1], L[2]), gp_Pnt(H[0], H[1], H[2])).Shape();
        if (asmTrsf_.contains(resizeAsm_)) box = box.Moved(TopLoc_Location(asmTrsf_.value(resizeAsm_)));
        Handle(AIS_Shape) pv = new AIS_Shape(box);
        pv->SetDisplayMode(AIS_WireFrame);
        pv->SetColor(Quantity_Color(1.0, 0.75, 0.2, Quantity_TOC_sRGB));
        pv->SetWidth(2.0);
        pv->SetZLayer(Graphic3d_ZLayerId_Topmost);
        ctx_->Display(pv, AIS_WireFrame, -1, false);
        ctx_->Deactivate(pv);
        rPreview_ = pv;
        static const char* an[] = {"X", "Y", "Z"};
        emit dragInfo(QString("Растяжение по %1: %2 мм%3 · Ctrl — по сетке, Alt — без магнита, Esc — отмена")
                          .arg(an[ax]).arg(hi - lo, 0, 'f', 1).arg(how.isEmpty() ? QString() : " · " + how));
        view_->Invalidate();
        update();
        return;
    }
    if (zoneMode_ && !(e->buttons() & (Qt::LeftButton | Qt::MiddleButton | Qt::RightButton))) {
        const int i = zoneAt(pos, hoverLocal_);
        if (i != hoverZone_) {
            hoverZone_ = i;
            if (i >= 0) {
                showZoneBox(zoneHover_, i, Quantity_Color(0.25, 0.75, 1.0, Quantity_TOC_sRGB), 0.8);
                const ZoneView& z = zones_[size_t(i)];
                emit dragInfo(QString("%1 · %2 × %3 × %4 мм · щелчок — выбрать, правый — действия, V/H — стойка/полка в точке курсора")
                                  .arg(z.name)
                                  .arg(z.hi[0] - z.lo[0], 0, 'f', 0).arg(z.hi[2] - z.lo[2], 0, 'f', 0).arg(z.hi[1] - z.lo[1], 0, 'f', 0));
            } else {
                if (!zoneHover_.IsNull()) { ctx_->Remove(zoneHover_, false); zoneHover_.Nullify(); }
                emit dragInfo(QString());
            }
            view_->Invalidate();
            update();
        }
    }
    if (roomCand_ && (e->buttons() & Qt::LeftButton)) {
        if (!roomDrag_) {
            const Graphic3d_Vec2i d = pos - dragPressPx_;
            if (std::abs(d.x()) + std::abs(d.y()) < 4) return;
            roomDrag_ = true;
            typed_.clear();
        }
        updateRoomDrag(pos, e->modifiers());
        return;
    }
    if (partCand_ && (e->buttons() & Qt::LeftButton)) {
        if (!partDrag_) {
            const Graphic3d_Vec2i d = pos - dragPressPx_;
            if (std::abs(d.x()) + std::abs(d.y()) < 5) return;
            partDrag_ = true;
            typed_.clear();
            collectPartBoxes(dragPart_);
            // точки-цели: все видимые детали (и других изделий), стены, импортированные объекты
            snapTargets_.clear();
            for (auto it = shapes_.cbegin(); it != shapes_.cend(); ++it)
                if (it.key() != dragPart_ && !floorKeys_.contains(it.key()) && it.value() != ground_ && ctx_->IsDisplayed(it.value())) {
                    const auto pts = charPoints(worldBox(it.key()), it.key());
                    snapTargets_.insert(snapTargets_.end(), pts.begin(), pts.end());
                }
            showMarker(grabMarker_, grabPt_, Quantity_Color(1.0, 0.55, 0.1, Quantity_TOC_sRGB), Aspect_TOM_O_PLUS, 3.5);
        }
        updatePartDrag(pos, e->modifiers());
        return;
    }
    if (ruler_ && !(e->buttons() & (Qt::LeftButton | Qt::MiddleButton | Qt::RightButton))) updateRuler(pos);
    // построение линии: маркер точки, к которой притянет щелчок
    if (guideTool_ != GuideTool::None && !(e->buttons() & (Qt::LeftButton | Qt::MiddleButton | Qt::RightButton))) {
        CharPt cp;
        if (snapOpt_.objects && !(e->modifiers() & Qt::AltModifier) && nearestCharPoint(pos, cp)) {
            showMarker(targetMarker_, cp.p, Quantity_Color(0.3, 0.9, 0.4, Quantity_TOC_sRGB), Aspect_TOM_RING1, 4.5);
            static const char* kinds[] = {"угол", "середина ребра", "центр грани", "центр"};
            emit dragInfo(QString("Линия пройдёт через: %1 «%2» · Alt — без привязки")
                              .arg(kinds[cp.kind], partNames_.value(cp.owner, names_.value(cp.owner, "объекта"))));
        } else if (!targetMarker_.IsNull()) {
            ctx_->Remove(targetMarker_, false);
            targetMarker_.Nullify();
            emit dragInfo(QString());
        }
        view_->Invalidate();
        update();
    }
    if (dragCandidate_ && (e->buttons() & Qt::LeftButton) && guideShapes_.contains(dragTop_)) {
        if (!guideDrag_) {
            const Graphic3d_Vec2i d = pos - dragPressPx_;
            if (std::abs(d.x()) + std::abs(d.y()) < 5) return;
            guideDrag_ = true;
            typed_.clear();
            dragIds_.clear();
            collectDragBoxes();  // все изделия — кандидаты привязки
            guidePts_ = allCharPoints();
        }
        updateGuideDrag(pos, e->modifiers());
        return;
    }
    if (dragCandidate_ && (e->buttons() & Qt::LeftButton)) {
        if (!dragging_) {
            const Graphic3d_Vec2i d = pos - dragPressPx_;
            if (std::abs(d.x()) + std::abs(d.y()) < 5) return;
            // что тащим: всю выбранную группу, если схватили выбранное; иначе — только это изделие
            dragIds_.clear();
            bool inSelection = false;
            for (const auto& id : selectedObjects()) {
                const QString q = QString::fromStdString(id);
                if (q == dragTop_) inSelection = true;
                if (!lockedIds_.contains(q)) dragIds_ << q;
            }
            if (!inSelection) {
                dragIds_ = {dragTop_};
                selectObject(dragTop_.toStdString());
                emit objectSelected(dragTop_);
            }
            dragIds_.removeIf([this](const QString& q) { return lockedIds_.contains(q); });
            if (dragIds_.isEmpty()) {
                dragCandidate_ = false;
                emit dragInfo("Изделие заблокировано — перемещение невозможно");
                return;
            }
            dragging_ = true;
            typed_.clear();
            lastFreeDx_ = lastFreeDy_ = 0;
            collectDragBoxes();
        }
        gp_Pnt p;
        if (planePoint(pos, dragOrigin_, dragNormal_, p)) {
            dragDx_ = p.X() - dragStart_.X();
            dragDy_ = p.Y() - dragStart_.Y();
            int lockAxis = -1;  // Shift — только вдоль одной оси
            if (e->modifiers() & Qt::ShiftModifier) lockAxis = std::fabs(dragDx_) >= std::fabs(dragDy_) ? 0 : 1;
            if (lockAxis == 0) dragDy_ = 0;
            if (lockAxis == 1) dragDx_ = 0;
            // Alt — временно без привязок
            SnapOptions so = snapOpt_;
            if (e->modifiers() & Qt::AltModifier) { so.objects = false; so.grid = 0; so.guidesX.clear(); so.guidesY.clear(); }
            so.tolerance = std::max(5.0, view_->Convert(12));  // 12 пикселей экрана в мм модели
            SnapResult sr = snapMove(movingBox_, otherBoxes_, dragDx_, dragDy_, so);
            if (snapGrid(e->modifiers())) {
                // Ctrl: левый передний угол изделия — строго в узлах сетки
                const double g = gridForCtrl();
                sr = SnapResult{};
                sr.dx = std::round((movingBox_.lo[0] + dragDx_) / g) * g - movingBox_.lo[0];
                sr.dy = std::round((movingBox_.lo[1] + dragDy_) / g) * g - movingBox_.lo[1];
                sr.x = SnapAxis{SnapKind::Grid, -1, movingBox_.lo[0] + sr.dx};
                sr.y = SnapAxis{SnapKind::Grid, -1, movingBox_.lo[1] + sr.dy};
            }
            if (lockAxis == 0) { sr.dy = 0; sr.y = {}; }
            if (lockAxis == 1) { sr.dx = 0; sr.x = {}; }
            if (so.objects && so.noOverlap) {
                // упор: от последнего свободного положения к цели — до первого препятствия на пути
                int hx = -1, hy = -1;
                double tx = sr.dx, ty = sr.dy;
                sweepLimit(movingBox_, otherBoxes_, lastFreeDx_, lastFreeDy_, tx, ty, &hx, &hy);
                if (hx >= 0 && std::fabs(tx - sr.dx) > 1e-6) { sr.dx = tx; sr.x = SnapAxis{SnapKind::Touch, hx, 0}; }
                if (hy >= 0 && std::fabs(ty - sr.dy) > 1e-6) { sr.dy = ty; sr.y = SnapAxis{SnapKind::Touch, hy, 0}; }
                sr.overlapping = false;
                for (const auto& b : otherBoxes_)
                    if (movingBox_.lo[0] + sr.dx < b.hi[0] - 1e-6 && b.lo[0] < movingBox_.hi[0] + sr.dx - 1e-6 &&
                        movingBox_.lo[1] + sr.dy < b.hi[1] - 1e-6 && b.lo[1] < movingBox_.hi[1] + sr.dy - 1e-6 &&
                        movingBox_.lo[2] < b.hi[2] - 1e-6 && b.lo[2] < movingBox_.hi[2] - 1e-6)
                        sr.overlapping = true;
                // линии подсказки упора — по краю препятствия
                if (hx >= 0) sr.x.line = tx > lastFreeDx_ ? otherBoxes_[hx].lo[0] : otherBoxes_[hx].hi[0];
                if (hy >= 0) sr.y.line = ty > lastFreeDy_ ? otherBoxes_[hy].lo[1] : otherBoxes_[hy].hi[1];
            }
            if (sr.overlapping) {  // между соседями нет места — остаёмся в последнем свободном положении
                sr.dx = lastFreeDx_;
                sr.dy = lastFreeDy_;
            } else {
                lastFreeDx_ = sr.dx;
                lastFreeDy_ = sr.dy;
            }
            dragDx_ = sr.dx;
            dragDy_ = sr.dy;
            applyDragPreview(dragDx_, dragDy_);
            showGuides(sr);
            QStringList snaps;
            for (const QString& s : {snapText(sr.x, "X"), snapText(sr.y, "Y")}) if (!s.isEmpty()) snaps << s;
            emit dragInfo(QString("ΔX %1  ΔY %2 мм%3  ·  число+Enter — точно, Shift — по оси, Ctrl — по сетке, Alt — без привязок, Esc — отмена")
                              .arg(QString::number(dragDx_, 'f', 0), QString::number(dragDy_, 'f', 0),
                                   snaps.isEmpty() ? QString() : "  ·  " + snaps.join(", ")));
        }
        return;
    }
    if (UpdateMousePosition(pos, qtButtons(e->buttons()), qtMods(e->modifiers()), false)) update();
    // координата курсора на плоскости пола (Z = 0)
    double X, Y, Z, Vx, Vy, Vz;
    view_->ConvertWithProj(pos.x(), pos.y(), X, Y, Z, Vx, Vy, Vz);
    if (std::fabs(Vz) > 1e-9) {
        const double t = -Z / Vz;
        emit cursorWorld(X + t * Vx, Y + t * Vy, 0, true);
    } else {
        emit cursorWorld(X, Y, Z, mode_ == WorkMode::Plan2D);
    }
}

void OcctView::wheelEvent(QWheelEvent* e) {
    if (view_.IsNull()) return;
    if (UpdateZoom(Aspect_ScrollDelta(pixelPos(this, e->position()), e->angleDelta().y() / 8.0))) update();
    if (mode_ == WorkMode::Render && quality_ == 3) { progressiveSamples_ = 0; progressive_.start(); }
}

QString OcctView::detectedOwner(const Graphic3d_Vec2i& pos) {
    ctx_->MoveTo(pos.x(), pos.y(), view_, false);
    if (!ctx_->HasDetected() || ctx_->DetectedInteractive() == ground_) return {};
    Handle(TCollection_HAsciiString) o = Handle(TCollection_HAsciiString)::DownCast(ctx_->DetectedInteractive()->GetOwner());
    return o.IsNull() ? QString() : QString::fromUtf8(o->ToCString());
}

std::vector<Id> OcctView::pickedItems() const {
    std::vector<Id> out;
    std::set<QString> seen;
    for (const QString& o : selectedOwners()) {
        const QString id = enteredAsm_.isEmpty() ? topOf(o) : o;
        if (seen.insert(id).second) out.push_back(id.toStdString());
    }
    return out;
}

QStringList OcctView::selectedOwners() const {
    QStringList out;
    for (ctx_->InitSelected(); ctx_->MoreSelected(); ctx_->NextSelected())
        if (Handle(TCollection_HAsciiString) o = Handle(TCollection_HAsciiString)::DownCast(ctx_->SelectedInteractive()->GetOwner()); !o.IsNull())
            out << QString::fromUtf8(o->ToCString());
    return out;
}

// Рамка вокруг изделия, внутри которого выбираются детали
void OcctView::setEnteredAssembly(const QString& asmId) {
    if (!enteredFrame_.IsNull()) { ctx_->Remove(enteredFrame_, false); enteredFrame_.Nullify(); }
    if (asmId.isEmpty()) clearAutoDims();
    enteredAsm_ = asmId;
    if (asmId.isEmpty()) return;
    Bnd_Box b;
    for (auto pa = partAssembly_.cbegin(); pa != partAssembly_.cend(); ++pa)
        if (pa.value() == asmId)
            if (auto s = shapes_.find(pa.key()); s != shapes_.end() && ctx_->IsDisplayed(s.value()))
                BRepBndLib::Add(s.value()->Shape().Moved(s.value()->LocalTransformation()), b, false);
    if (b.IsVoid()) return;
    double x0, y0, z0, x1, y1, z1;
    b.Get(x0, y0, z0, x1, y1, z1);
    const double m = 15;  // рамка чуть больше изделия
    enteredFrame_ = new AIS_Shape(BRepPrimAPI_MakeBox(gp_Pnt(x0 - m, y0 - m, z0 - m), gp_Pnt(x1 + m, y1 + m, z1 + m)).Shape());
    enteredFrame_->SetColor(Quantity_Color(0.13, 0.76, 0.90, Quantity_TOC_sRGB));
    Handle(Prs3d_LineAspect) la = new Prs3d_LineAspect(Quantity_Color(0.13, 0.76, 0.90, Quantity_TOC_sRGB), Aspect_TOL_DASH, 1.2);
    enteredFrame_->Attributes()->SetWireAspect(la);
    enteredFrame_->Attributes()->SetFreeBoundaryAspect(la);
    enteredFrame_->Attributes()->SetUnFreeBoundaryAspect(la);
    enteredFrame_->Attributes()->SetLineAspect(la);
    enteredFrame_->Attributes()->SetFaceBoundaryAspect(la);
    enteredFrame_->SetInfiniteState(true);
    ctx_->Display(enteredFrame_, AIS_WireFrame, -1, false);  // -1: рамка не выбирается
}

void OcctView::clickSelect(const QString& owner, bool additive) {
    if (owner.isEmpty()) return;
    const QString top = topOf(owner);
    // режим «Деталь»: щелчок по детали сразу «входит» в её изделие
    if (partMode_ && partAssembly_.contains(owner) && top != enteredAsm_) setEnteredAssembly(top);
    const bool partLevel = !enteredAsm_.isEmpty() && top == enteredAsm_ && partAssembly_.contains(owner);
    if (partLevel) {
        if (!additive) ctx_->ClearSelected(false);
        if (auto s = shapes_.find(owner); s != shapes_.end()) ctx_->AddOrRemoveSelected(s.value(), false);
        showPartDistances(owner, gp_Vec());  // расстояния до соседних деталей
    } else {
        if (!enteredAsm_.isEmpty()) setEnteredAssembly(QString());
        if (!additive) ctx_->ClearSelected(false);
        if (roomData_.contains(top)) showRoomHandles(top);
        else clearRoomHandles();
        // всё изделие (или помещение, или линию) целиком
        QList<Handle(AIS_Shape)> parts;
        for (auto it = shapes_.cbegin(); it != shapes_.cend(); ++it)
            if (topOf(it.key()) == top && !floorKeys_.contains(it.key()) && ctx_->IsDisplayed(it.value())) parts << it.value();
        if (auto g = guideShapes_.find(top); g != guideShapes_.end()) parts << g.value();
        QList<Handle(AIS_InteractiveObject)> extra;
        if (auto d = modelDims_.find(top); d != modelDims_.end()) extra << d.value();
        for (const auto& x : extra) {
            if (!additive) ctx_->ClearSelected(false);
            ctx_->AddOrRemoveSelected(x, false);
        }
        bool anySelected = false;
        for (const auto& p : parts) anySelected |= ctx_->IsSelected(p);
        for (const auto& p : parts)
            if (!additive || anySelected == ctx_->IsSelected(p)) ctx_->AddOrRemoveSelected(p, false);
    }
    ctx_->UpdateCurrentViewer();
    update();
    const QStringList sel = selectedOwners();
    if (sel.isEmpty()) emit objectSelected(QString());
    else emit objectSelected(partLevel ? (sel.contains(owner) ? owner : sel.last()) : topOf(sel.last()));
}

void OcctView::mouseDoubleClickEvent(QMouseEvent* e) {
    if (view_.IsNull() || e->button() != Qt::LeftButton || guideTool_ != GuideTool::None) return;
    const QString owner = detectedOwner(pixelPos(this, e->position()));
    dragCandidate_ = dragging_ = false;
    if (owner.isEmpty() || !partAssembly_.contains(owner)) return;  // входить можно только в изделие
    setEnteredAssembly(topOf(owner));
    ctx_->ClearSelected(false);
    clickSelect(owner, false);
    emit dragInfo(QString("Выбор деталей «%1» · щелчок — другая деталь, Esc — снова всё изделие").arg(names_.value(enteredAsm_)));
}

bool OcctView::stepBackSelection() {
    if (ctx_.IsNull()) return false;
    const QStringList sel = selectedOwners();
    if (!enteredAsm_.isEmpty() && partMode_) {  // режим «Деталь»: Esc просто снимает выбор
        setEnteredAssembly(QString());
        ctx_->ClearSelected(false);
        ctx_->UpdateCurrentViewer();
        update();
        emit dragInfo(QString());
        emit objectSelected(QString());
        return true;
    }
    if (!enteredAsm_.isEmpty()) {  // из детали — обратно к изделию
        const QString a = enteredAsm_;
        setEnteredAssembly(QString());
        selectObject(a.toStdString());
        emit dragInfo(QString());
        emit objectSelected(a);
        return true;
    }
    if (sel.isEmpty()) return false;
    clearRoomHandles();
    ctx_->ClearSelected(false);
    ctx_->UpdateCurrentViewer();
    update();
    emit objectSelected(QString());
    return true;
}

// ================= деталь внутри изделия: перетаскивание и расстояния =================

std::vector<OcctView::CharPt> OcctView::charPoints(const Box3& b, const QString& owner) {
    std::vector<CharPt> out;
    if (b.hi[0] < b.lo[0]) return out;
    for (int ix = 0; ix < 3; ++ix)
        for (int iy = 0; iy < 3; ++iy)
            for (int iz = 0; iz < 3; ++iz) {
                const int mids = (ix == 1) + (iy == 1) + (iz == 1);
                out.push_back({gp_Pnt(b.lo[0] + (b.hi[0] - b.lo[0]) * ix / 2.0, b.lo[1] + (b.hi[1] - b.lo[1]) * iy / 2.0,
                                      b.lo[2] + (b.hi[2] - b.lo[2]) * iz / 2.0),
                               mids, owner});
            }
    return out;
}

// ================= ручки растяжения =================
gp_Pnt OcctView::asmToWorld(const QString& asmId, double x, double y, double z) const {
    gp_Pnt p(x, y, z);
    if (asmTrsf_.contains(asmId)) p.Transform(asmTrsf_.value(asmId));
    return p;
}

void OcctView::clearResizeHandles() {
    for (auto& h : rHandles_) if (!h.mark.IsNull()) ctx_->Remove(h.mark, false);
    rHandles_.clear();
    if (!rPreview_.IsNull()) { ctx_->Remove(rPreview_, false); rPreview_.Nullify(); }
    rActive_ = -1;
}

void OcctView::setResizeHandles(const QString& partId, const QString& asmId, const ResizeBox& part, int thicknessAxis,
                                const std::vector<ResizeBox>& others) {
    if (rActive_ >= 0) return;   // идёт растяжение — не мешать
    clearResizeHandles();
    resizePart_ = partId;
    resizeAsm_ = asmId;
    resizeBox_ = part;
    resizeThick_ = thicknessAxis;
    resizeOthers_ = others;
    if (!partId.isEmpty()) showResizeHandles();
    view_->Invalidate();
    update();
}

void OcctView::showResizeHandles() {
    double c[3];
    for (int k = 0; k < 3; ++k) c[k] = (resizeBox_.lo[k] + resizeBox_.hi[k]) / 2;
    for (int ax = 0; ax < 3; ++ax) {
        if (ax == resizeThick_) continue;
        for (int side = 0; side < 2; ++side) {
            double p[3] = {c[0], c[1], c[2]};
            p[ax] = side ? resizeBox_.hi[ax] : resizeBox_.lo[ax];
            RHandle h{ax, side, asmToWorld(resizeAsm_, p[0], p[1], p[2]), {}, {p[0], p[1], p[2]}};
            showMarker(h.mark, h.p, Quantity_Color(1.0, 0.75, 0.2, Quantity_TOC_sRGB), Aspect_TOM_BALL, 3.0);
            ctx_->Deactivate(h.mark);
            rHandles_.push_back(h);
        }
    }
}

void OcctView::showMarker(Handle(AIS_InteractiveObject)& m, const gp_Pnt& p, const Quantity_Color& c, Aspect_TypeOfMarker t, double scale) {
    if (!m.IsNull()) ctx_->Remove(m, false);
    Handle(AIS_Shape) s = new AIS_Shape(BRepBuilderAPI_MakeVertex(p).Vertex());
    s->Attributes()->SetPointAspect(new Prs3d_PointAspect(t, c, scale));
    s->SetZLayer(Graphic3d_ZLayerId_Topmost);
    ctx_->Display(s, 0, -1, false);
    m = s;
}

std::vector<OcctView::CharPt> OcctView::allCharPoints() const {
    std::vector<CharPt> out;
    for (auto it = shapes_.cbegin(); it != shapes_.cend(); ++it)
        if (!floorKeys_.contains(it.key()) && it.value() != ground_ && ctx_->IsDisplayed(it.value())) {
            const auto pts = charPoints(worldBox(it.key()), it.key());
            out.insert(out.end(), pts.begin(), pts.end());
        }
    return out;
}

bool OcctView::nearestCharPoint(const Graphic3d_Vec2i& pos, CharPt& out) const {
    double best = 14 * devicePixelRatioF();
    bool found = false;
    for (const auto& c : allCharPoints()) {
        Standard_Integer px, py;
        view_->Convert(c.p.X(), c.p.Y(), c.p.Z(), px, py);
        const double d = std::hypot(px - pos.x(), py - pos.y()) + (c.kind == 3 ? 4 : 0);
        if (d < best) { best = d; out = c; found = true; }
    }
    return found;
}

// ================= кромка в 3D =================
void OcctView::setEdgeStrips(const std::vector<std::pair<TopoDS_Shape, Quantity_Color>>& strips) {
    for (auto& h : edgeStrips_) ctx_->Remove(h, false);
    edgeStrips_.clear();
    for (const auto& [shape, color] : strips) {
        Handle(AIS_Shape) s = new AIS_Shape(shape);
        s->SetColor(color);
        s->SetDisplayMode(AIS_Shaded);
        ctx_->Display(s, AIS_Shaded, -1, false);
        ctx_->Deactivate(s);
        edgeStrips_.push_back(s);
    }
    view_->Invalidate();
    update();
}

// ================= режим «Ниши» =================

void OcctView::setZoneMode(bool on) {
    zoneMode_ = on;
    hoverZone_ = -1;
    if (!zoneHover_.IsNull()) { ctx_->Remove(zoneHover_, false); zoneHover_.Nullify(); }
    if (!zoneSel_.IsNull()) { ctx_->Remove(zoneSel_, false); zoneSel_.Nullify(); }
    applyGhost(on);
    if (on) setSelectedZone(selZoneAsm_, selZone_);
    emit dragInfo(on ? "Ниши: наведите на нишу — подсветится; щелчок — выбрать, правый — действия; N — выход" : QString());
    view_->Invalidate();
    update();
}

void OcctView::setZones(const std::vector<ZoneView>& z, const QSet<QString>& ghostIds) {
    if (zoneMode_) applyGhost(false);
    zones_ = z;
    ghost_ = ghostIds;
    hoverZone_ = -1;
    if (!zoneHover_.IsNull()) { ctx_->Remove(zoneHover_, false); zoneHover_.Nullify(); }
    if (zoneMode_) {
        applyGhost(true);
        setSelectedZone(selZoneAsm_, selZone_);
    }
}

void OcctView::applyGhost(bool on) {
    for (const auto& id : ghost_)
        if (auto it = shapes_.find(id); it != shapes_.end()) {
            if (on) ctx_->SetTransparency(it.value(), 0.85, false);
            else ctx_->UnsetTransparency(it.value(), false);
        }
}

void OcctView::setSelectedZone(const QString& asmId, const QString& zoneId) {
    selZoneAsm_ = asmId;
    selZone_ = zoneId;
    if (!zoneSel_.IsNull()) { ctx_->Remove(zoneSel_, false); zoneSel_.Nullify(); }
    if (zoneMode_)
        for (size_t i = 0; i < zones_.size(); ++i)
            if (zones_[i].asmId == asmId && zones_[i].zoneId == zoneId)
                showZoneBox(zoneSel_, int(i), Quantity_Color(1.0, 0.6, 0.15, Quantity_TOC_sRGB), 0.7);
    view_->Invalidate();
    update();
}

void OcctView::showZoneBox(Handle(AIS_InteractiveObject)& h, int idx, const Quantity_Color& c, double transp) {
    if (!h.IsNull()) ctx_->Remove(h, false);
    const ZoneView& z = zones_[size_t(idx)];
    const double e = 0.5;   // чуть меньше ниши — не мерцает на гранях деталей
    if (z.hi[0] - z.lo[0] < 2 * e || z.hi[1] - z.lo[1] < 2 * e || z.hi[2] - z.lo[2] < 2 * e) return;
    TopoDS_Shape box = BRepPrimAPI_MakeBox(gp_Pnt(z.lo[0] + e, z.lo[1] + e, z.lo[2] + e), gp_Pnt(z.hi[0] - e, z.hi[1] - e, z.hi[2] - e)).Shape();
    box = BRepBuilderAPI_Transform(box, z.toWorld, true).Shape();
    Handle(AIS_Shape) s = new AIS_Shape(box);
    s->SetColor(c);
    s->SetTransparency(transp);
    s->SetDisplayMode(AIS_Shaded);
    ctx_->Display(s, AIS_Shaded, -1, false);
    ctx_->Deactivate(s);
    h = s;
}

// Ниша-лист под курсором: луч из камеры в осях изделия, ближайшее пересечение с габаритом ниши
int OcctView::zoneAt(const Graphic3d_Vec2i& pos, double local[3]) const {
    Standard_Real X, Y, Z, Vx, Vy, Vz;
    view_->ConvertWithProj(pos.x(), pos.y(), X, Y, Z, Vx, Vy, Vz);
    int best = -1;
    double bestT = 1e300;
    for (size_t i = 0; i < zones_.size(); ++i) {
        const ZoneView& z = zones_[i];
        if (!z.leaf) continue;
        const gp_Trsf inv = z.toWorld.Inverted();
        gp_Pnt o(X, Y, Z);
        gp_Vec d(Vx, Vy, Vz);
        o.Transform(inv);
        d.Transform(inv);
        const double O[3] = {o.X(), o.Y(), o.Z()}, D[3] = {d.X(), d.Y(), d.Z()};
        double t0 = -1e300, t1 = 1e300;
        bool ok = true;
        for (int k = 0; k < 3 && ok; ++k) {
            if (std::fabs(D[k]) < 1e-12) { ok = O[k] >= z.lo[k] && O[k] <= z.hi[k]; continue; }
            double a = (z.lo[k] - O[k]) / D[k], b = (z.hi[k] - O[k]) / D[k];
            if (a > b) std::swap(a, b);
            t0 = std::max(t0, a);
            t1 = std::min(t1, b);
            ok = t0 <= t1;
        }
        if (!ok) continue;
        if (t0 < bestT) {
            bestT = t0;
            best = int(i);
            // точка входа луча в нишу — «точка курсора» в осях изделия
            for (int k = 0; k < 3; ++k) local[k] = std::clamp(O[k] + D[k] * t0, z.lo[k], z.hi[k]);
        }
    }
    return best;
}

// ================= анимация фасадов =================

void OcctView::setFrontAnims(const std::vector<FrontAnim>& a) {
    // старые положения сбросить (детали могли исчезнуть или перестроиться)
    for (const auto& f : fronts_)
        if (auto it = shapes_.find(f.partId); it != shapes_.end()) ctx_->SetLocation(it.value(), TopLoc_Location());
    fronts_ = a;
    applyFronts(frontsT_);
}

void OcctView::setFrontsOpen(bool open, bool animate) {
    frontsOpen_ = open;
    if (!frontsAnim_) {
        frontsAnim_ = new QVariantAnimation(this);
        frontsAnim_->setEasingCurve(QEasingCurve::InOutCubic);
        connect(frontsAnim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) { applyFronts(v.toDouble()); });
    }
    frontsAnim_->stop();
    const double target = open ? 1.0 : 0.0;
    if (!animate) { applyFronts(target); return; }
    frontsAnim_->setStartValue(frontsT_);
    frontsAnim_->setEndValue(target);
    frontsAnim_->setDuration(int(900 * std::fabs(target - frontsT_)) + 1);
    frontsAnim_->start();
}

void OcctView::applyFronts(double t) {
    frontsT_ = t;
    for (const auto& f : fronts_) {
        auto it = shapes_.find(f.partId);
        if (it == shapes_.end()) continue;
        gp_Trsf tr;
        if (f.rotate) tr.SetRotation(gp_Ax1(f.axisPt, f.axisDir), f.angleDeg * t * M_PI / 180.0);
        else tr.SetTranslation(f.slide * t);
        ctx_->SetLocation(it.value(), t == 0 ? TopLoc_Location() : TopLoc_Location(tr));
    }
    ctx_->ClearDetected(false);   // подсветка под курсором осталась бы на старом месте
    if (ctx_->NbSelected() > 0) ctx_->HilightSelected(false);
    view_->Invalidate();
    update();
}

void OcctView::clearDragMarkers() {
    if (!grabMarker_.IsNull()) { ctx_->Remove(grabMarker_, false); grabMarker_.Nullify(); }
    if (!targetMarker_.IsNull()) { ctx_->Remove(targetMarker_, false); targetMarker_.Nullify(); }
    snapTargets_.clear();
}

Box3 OcctView::worldBox(const QString& key) const {
    Box3 b;
    auto it = shapes_.find(key);
    if (it == shapes_.end()) return b;
    Bnd_Box bb;
    BRepBndLib::AddOptimal(it.value()->Shape(), bb, false, false);
    if (bb.IsVoid()) return b;
    double x0, y0, z0, x1, y1, z1;
    bb.Get(x0, y0, z0, x1, y1, z1);
    return Box3{{x0, y0, z0}, {x1, y1, z1}};
}

gp_Vec OcctView::toAssembly(const QString& asmId, const gp_Vec& w) const {
    auto it = asmTrsf_.find(asmId);
    if (it == asmTrsf_.end()) return w;
    gp_Trsf inv = it.value().Inverted();
    gp_Vec v = w;
    v.Transform(inv);  // вектор: только поворот (перенос на векторы не действует)
    return v;
}

// Какую координату задаёт линия по оси axis (линия параллельна оси своей плоскости): вертикаль на виде спереди
// (плоскость XZ, вдоль Z) — X = const, горизонталь там же — Z = const и т. д. Наклонные линии координату не задают.
bool OcctView::guideAxisValue(const GuideLine& g, int axis, double& val) {
    const double dir[3] = {g.dx, g.dy, g.dz}, pt[3] = {g.px, g.py, g.pz};
    int along = -1;
    for (int i = 0; i < 3; ++i) if (std::fabs(std::fabs(dir[i]) - 1) < 1e-9) along = i;
    if (along < 0 || along == axis) return false;
    // ось, перпендикулярная плоскости линии, линией не задаётся (линия «на любой глубине»)
    const int normal = g.plane == GuidePlane::XY ? 2 : g.plane == GuidePlane::XZ ? 1 : 0;
    if (axis == normal) return false;
    val = pt[axis];
    return true;
}

void OcctView::collectPartBoxes(const QString& partId) {
    partBox_ = worldBox(partId);
    partOthers_.clear();
    partOtherIds_.clear();
    const QString asmId = partAssembly_.value(partId);
    for (auto it = partAssembly_.cbegin(); it != partAssembly_.cend(); ++it)
        if (it.value() == asmId && it.key() != partId && shapes_.contains(it.key()) && ctx_->IsDisplayed(shapes_.value(it.key()))) {
            partOthers_.push_back(worldBox(it.key()));
            partOtherIds_ << it.key();
        }
}

void OcctView::updatePartDrag(const Graphic3d_Vec2i& pos, Qt::KeyboardModifiers mods) {
    gp_Pnt p;
    if (!planePoint(pos, dragOrigin_, dragNormal_, p)) return;
    double d[3] = {p.X() - dragStart_.X(), p.Y() - dragStart_.Y(), p.Z() - dragStart_.Z()};
    d[partNormalAxis_] = 0;
    const int a1 = (partNormalAxis_ + 1) % 3, a2 = (partNormalAxis_ + 2) % 3;
    if (mods & Qt::ShiftModifier) (std::fabs(d[a1]) >= std::fabs(d[a2]) ? d[a2] : d[a1]) = 0;
    QStringList how;
    static const char* an[] = {"X", "Y", "Z"};
    const double tol = std::max(4.0, view_->Convert(12));
    // 1) магнит точка к точке: захваченная точка детали — к углу/середине/центру другой детали
    bool pointSnapped = false;
    if (snapOpt_.objects && !(mods & (Qt::AltModifier | Qt::ControlModifier))) {
        const gp_Pnt P(grabPt_.X() + d[0], grabPt_.Y() + d[1], grabPt_.Z() + d[2]);
        Standard_Integer ppx, ppy;
        view_->Convert(P.X(), P.Y(), P.Z(), ppx, ppy);
        double best = 14 * devicePixelRatioF();
        const CharPt* hit = nullptr;
        for (const auto& c : snapTargets_) {
            Standard_Integer px, py;
            view_->Convert(c.p.X(), c.p.Y(), c.p.Z(), px, py);
            const double dd = std::hypot(px - ppx, py - ppy) + (c.kind == 3 ? 4 : 0);
            if (dd < best) { best = dd; hit = &c; }
        }
        if (hit) {
            d[0] = hit->p.X() - grabPt_.X();
            d[1] = hit->p.Y() - grabPt_.Y();
            d[2] = hit->p.Z() - grabPt_.Z();
            static const char* kinds[] = {"угол", "середина ребра", "центр грани", "центр"};
            static const char* mine[] = {"углом", "серединой ребра", "центром грани", "центром"};
            const QString nm = partNames_.value(hit->owner, names_.value(hit->owner, "объекта"));
            how << QString("%1 → %2 «%3»").arg(mine[grabKind_], kinds[hit->kind], nm);
            showMarker(targetMarker_, hit->p, Quantity_Color(0.3, 0.9, 0.4, Quantity_TOC_sRGB), Aspect_TOM_RING1, 4.5);
            pointSnapped = true;
        } else if (!targetMarker_.IsNull()) {
            ctx_->Remove(targetMarker_, false);
            targetMarker_.Nullify();
        }
    }
    for (int k : {a1, a2}) {
        if (pointSnapped) break;  // 2) иначе — грани: вплотную / заподлицо
        if (d[k] == 0 && (mods & Qt::ShiftModifier)) continue;
        if (std::fabs(d[k]) < tol * 0.6) { d[k] = 0; continue; }  // по этой оси не двигали — не притягивать
        if ((mods & Qt::ControlModifier) && !(mods & Qt::AltModifier)) {
            const double g = gridStep_ > 0 ? gridStep_ : 100.0;  // как у изделий: Ctrl — по сетке
            d[k] = std::round((partBox_.lo[k] + d[k]) / g) * g - partBox_.lo[k];
            how << QString("%1 по сетке").arg(an[k]);
            continue;
        }
        if (mods & Qt::AltModifier) continue;
        // привязка: вплотную к соседним деталям и заподлицо с их гранями
        double best = tol, bestD = d[k];
        QString bestName;
        for (size_t i = 0; i < partOthers_.size(); ++i) {
            const Box3& o = partOthers_[i];
            bool overlapOther = true;
            for (int j = 0; j < 3; ++j) {
                if (j == k) continue;
                const double lo = partBox_.lo[j] + d[j], hi = partBox_.hi[j] + d[j];
                if (!(lo < o.hi[j] + 1 && o.lo[j] - 1 < hi)) overlapOther = false;
            }
            if (!overlapOther) continue;
            for (double cand : {o.lo[k] - partBox_.hi[k], o.hi[k] - partBox_.lo[k], o.lo[k] - partBox_.lo[k], o.hi[k] - partBox_.hi[k]})
                if (std::fabs(cand - d[k]) < best) { best = std::fabs(cand - d[k]); bestD = cand; bestName = partNames_.value(partOtherIds_[int(i)]); }
        }
        // вспомогательные линии: грань или центр детали встаёт на линию (линия задаёт координату по этой оси)
        if (guidesVisible_) {
            for (const auto& g : guideData_) {
                double val = 0;
                if (!guideAxisValue(g, k, val)) continue;
                const double c = (partBox_.lo[k] + partBox_.hi[k]) / 2;
                for (double cand : {val - partBox_.lo[k], val - partBox_.hi[k], val - c})
                    if (std::fabs(cand - d[k]) < best) { best = std::fabs(cand - d[k]); bestD = cand; bestName = "\x01"; }
            }
        }
        if (bestD != d[k] || best < tol) {
            if (bestName == "\x01") how << QString("%1: к вспомогательной линии").arg(an[k]);
            else if (!bestName.isEmpty()) how << QString("%1: к «%2»").arg(an[k], bestName);
            d[k] = bestD;
        }
    }
    partDelta_ = gp_Vec(d[0], d[1], d[2]);
    showMarker(grabMarker_, grabPt_.Translated(partDelta_), Quantity_Color(1.0, 0.55, 0.1, Quantity_TOC_sRGB), Aspect_TOM_O_PLUS, 3.5);
    if (auto it = shapes_.find(dragPart_); it != shapes_.end()) {
        gp_Trsf tr;
        tr.SetTranslation(partDelta_);
        ctx_->SetLocation(it.value(), TopLoc_Location(tr));
    }
    showPartDistances(dragPart_, partDelta_);
    const gp_Vec a = toAssembly(partAssembly_.value(dragPart_), partDelta_);
    emit dragInfo(QString("Деталь «%1»: ΔX %2  ΔY %3  ΔZ %4 мм%5  ·  число+Enter — точно, Shift — по оси, Ctrl — по сетке, "
                          "Alt — без привязок, Esc — отмена")
                      .arg(partNames_.value(dragPart_), QString::number(a.X(), 'f', 0), QString::number(a.Y(), 'f', 0),
                           QString::number(a.Z(), 'f', 0), how.isEmpty() ? QString() : "  ·  " + how.join(", ")));
    view_->Invalidate();
    update();
}

void OcctView::finishPartDrag(const gp_Vec& w) {
    partDrag_ = partCand_ = false;
    clearDragMarkers();
    typed_.clear();
    emit dragInfo(QString());
    const QString part = dragPart_;
    if (w.Magnitude() < 0.05) { cancelPartDrag(); return; }
    // предпросмотр снимется, когда придут новые тела деталей
    const gp_Vec a = toAssembly(partAssembly_.value(part), w);
    emit partMoveFinished(part, a.X(), a.Y(), a.Z());
}

void OcctView::cancelPartDrag() {
    partDrag_ = partCand_ = false;
    clearDragMarkers();
    typed_.clear();
    if (auto it = shapes_.find(dragPart_); it != shapes_.end()) ctx_->SetLocation(it.value(), TopLoc_Location());
    showPartDistances(dragPart_, gp_Vec());
    emit dragInfo(QString());
    view_->Invalidate();
    update();
}

void OcctView::clearAutoDims() {
    for (auto& d : autoDims_) ctx_->Remove(d, false);
    autoDims_.clear();
    autoInfo_.clear();
}

Handle(AIS_InteractiveObject) OcctView::makeDim(const gp_Pnt& a, const gp_Pnt& b, const Quantity_Color& col, const QString& owner) {
    gp_Vec d(a, b);
    if (d.Magnitude() < 1e-6) return {};
    d.Normalize();
    // плоскость размера содержит отрезок и обращена к камере
    gp_Vec vd(view_->Camera()->Direction());
    gp_Vec n = d.Crossed(vd.Crossed(d));
    if (n.Magnitude() < 1e-6) n = d.Crossed(std::fabs(d.Z()) < 0.9 ? gp_Vec(0, 0, 1) : gp_Vec(1, 0, 0));
    n.Normalize();
    Handle(PrsDim_LengthDimension) dim = new PrsDim_LengthDimension(a, b, gp_Pln(a, gp_Dir(n)));
    Handle(Prs3d_DimensionAspect) asp = new Prs3d_DimensionAspect();
    asp->MakeArrows3d(false);
    asp->MakeText3d(false);
    asp->MakeTextShaded(false);
    asp->SetCommonColor(col);
    asp->TextAspect()->SetHeight(15);
    asp->ArrowAspect()->SetLength(std::max(2.0, view_->Convert(9)));
    // целые — без дробной части, иначе один знак (2,5 мм); короткий размер — текст и стрелки снаружи
    const double len = a.Distance(b);
    asp->SetValueStringFormat(std::fabs(len - std::round(len)) > 0.05 ? "%.1f" : "%.0f");
    asp->SetTextHorizontalPosition(Prs3d_DTHP_Fit);
    asp->SetArrowOrientation(Prs3d_DAO_Fit);
    asp->SetExtensionSize(0);
    dim->SetDimensionAspect(asp);
    dim->SetFlyout(0);
    dim->SetZLayer(Graphic3d_ZLayerId_Topmost);
    if (!owner.isEmpty()) dim->SetOwner(new TCollection_HAsciiString(owner.toUtf8().constData()));
    return dim;
}

// Расстояния от детали до ближайших соседей своего изделия — в плоскости текущего вида
void OcctView::showPartDistances(const QString& partId, const gp_Vec& off) {
    clearAutoDims();
    if (partId != distPart_) { activeDim_ = -1; typed_.clear(); }
    distPart_ = partId;
    if (partId.isEmpty() || !shapes_.contains(partId)) return;
    if (!partDrag_) collectPartBoxes(partId);
    Box3 mv = partBox_;
    for (int k = 0; k < 3; ++k) { mv.lo[k] += off.Coord(k + 1); mv.hi[k] += off.Coord(k + 1); }
    // оси в плоскости вида: две с наименьшей составляющей направления взгляда
    const gp_Dir vd = view_->Camera()->Direction();
    const double c[3] = {std::fabs(vd.X()), std::fabs(vd.Y()), std::fabs(vd.Z())};
    int nAx = c[0] >= c[1] && c[0] >= c[2] ? 0 : c[1] >= c[2] ? 1 : 2;
    const Quantity_Color col(0.13, 0.76, 0.90, Quantity_TOC_sRGB);
    for (int k = 0; k < 3; ++k) {
        if (k == nAx) continue;
        for (int s : {-1, 1}) {
            double bestGap = 1e18;
            int best = -1;
            for (size_t i = 0; i < partOthers_.size(); ++i) {
                const Box3& o = partOthers_[i];
                bool ov = true;
                for (int j = 0; j < 3; ++j)
                    if (j != k && !(mv.lo[j] < o.hi[j] - 0.5 && o.lo[j] < mv.hi[j] - 0.5)) ov = false;
                if (!ov) continue;
                const double gap = s > 0 ? o.lo[k] - mv.hi[k] : mv.lo[k] - o.hi[k];
                if (gap > -0.5 && gap < bestGap) { bestGap = gap; best = int(i); }
            }
            if (best < 0 || bestGap < 1.0) continue;   // меньше 1 мм — вплотную, размер не нужен
            const Box3& o = partOthers_[size_t(best)];
            double q[3];
            for (int j = 0; j < 3; ++j)
                q[j] = (std::max(mv.lo[j], o.lo[j]) + std::min(mv.hi[j], o.hi[j])) / 2;  // середина общей части
            gp_Pnt a(q[0], q[1], q[2]), b = a;
            a.SetCoord(k + 1, s > 0 ? mv.hi[k] : mv.lo[k]);
            b.SetCoord(k + 1, s > 0 ? o.lo[k] : o.hi[k]);
            const bool active = !partDrag_ && int(autoInfo_.size()) == activeDim_;
            Handle(AIS_InteractiveObject) d = makeDim(a, b, active ? Quantity_Color(1.0, 0.55, 0.1, Quantity_TOC_sRGB) : col, QString());
            if (d.IsNull()) continue;
            ctx_->Display(d, 0, -1, false);  // не выбирается
            autoDims_.push_back(d);
            autoInfo_.push_back({k, s, bestGap});
        }
    }
    view_->Invalidate();
    update();
}

// ================= линейка =================

void OcctView::setMateMode(bool on) {
    setRulerMode(on);
    mate_ = on;
    if (on) emit dragInfo("Позиционирование: укажите точку детали, которую ставим (угол, середина ребра, центр грани) · Esc — выход");
}

void OcctView::setRulerMode(bool on) {
    ruler_ = on;
    mate_ = false;
    rulerStage_ = 0;
    rulerAxis_ = -1;
    if (!rulerDim_.IsNull()) { ctx_->Remove(rulerDim_, false); rulerDim_.Nullify(); }
    if (!rulerMarker_.IsNull()) { ctx_->Remove(rulerMarker_, false); rulerMarker_.Nullify(); }
    rulerBoxes_.clear();
    if (on) {
        for (auto it = shapes_.cbegin(); it != shapes_.cend(); ++it)
            if (it.value() != ground_ && ctx_->IsDisplayed(it.value())) rulerBoxes_.insert(it.key(), worldBox(it.key()));
        emit dragInfo("Линейка: укажите первую точку (углы, середины рёбер и центры граней деталей притягивают) · Esc — выход");
    } else {
        emit dragInfo(QString());
    }
    setCursor(on ? Qt::CrossCursor : Qt::ArrowCursor);
    view_->Invalidate();
    update();
}

DimPick OcctView::snapPoint(const Graphic3d_Vec2i& pos, QString* how) {
    DimPick best;
    double bestD = 14 * devicePixelRatioF();
    bool found = false;
    for (auto it = rulerBoxes_.cbegin(); it != rulerBoxes_.cend(); ++it) {
        const Box3& b = it.value();
        for (int ix = 0; ix < 3; ++ix)
            for (int iy = 0; iy < 3; ++iy)
                for (int iz = 0; iz < 3; ++iz) {
                    const int mids = (ix == 1) + (iy == 1) + (iz == 1);
                    if (mids == 3) continue;  // центр бруска — не на поверхности
                    const double fx = ix / 2.0, fy = iy / 2.0, fz = iz / 2.0;
                    const double x = b.lo[0] + fx * (b.hi[0] - b.lo[0]), y = b.lo[1] + fy * (b.hi[1] - b.lo[1]), z = b.lo[2] + fz * (b.hi[2] - b.lo[2]);
                    Standard_Integer px, py;
                    view_->Convert(x, y, z, px, py);
                    const double dd = std::hypot(px - pos.x(), py - pos.y());
                    if (dd < bestD) {
                        bestD = dd;
                        found = true;
                        best = DimPick{};
                        if (partAssembly_.contains(it.key())) { best.partId = it.key(); best.fx = fx; best.fy = fy; best.fz = fz; }
                        best.x = x; best.y = y; best.z = z;
                        if (how) *how = mids == 0 ? "угол" : mids == 1 ? "середина ребра" : "центр грани";
                    }
                }
    }
    if (found) return best;
    // иначе — точка на поверхности под курсором или на полу
    ctx_->MoveTo(pos.x(), pos.y(), view_, false);
    gp_Pnt p;
    if (ctx_->MainSelector()->NbPicked() > 0) p = ctx_->MainSelector()->PickedPoint(1);
    else if (!planePoint(pos, gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), p)) p = gp_Pnt(0, 0, 0);
    best.x = p.X(); best.y = p.Y(); best.z = p.Z();
    if (how) *how = "точка";
    return best;
}

void OcctView::updateRuler(const Graphic3d_Vec2i& pos) {
    QString how;
    const DimPick p = snapPoint(pos, &how);
    if (!rulerMarker_.IsNull()) ctx_->Remove(rulerMarker_, false);
    Handle(AIS_Shape) m = new AIS_Shape(BRepBuilderAPI_MakeVertex(gp_Pnt(p.x, p.y, p.z)).Vertex());
    Handle(Prs3d_PointAspect) pa = new Prs3d_PointAspect(Aspect_TOM_O_POINT, Quantity_Color(1.0, 0.55, 0.1, Quantity_TOC_sRGB), 3.0);
    m->Attributes()->SetPointAspect(pa);
    m->SetZLayer(Graphic3d_ZLayerId_Topmost);
    ctx_->Display(m, 0, -1, false);
    rulerMarker_ = m;
    if (rulerStage_ == 1) showRulerDim(rulerA_, p);
    view_->Invalidate();
    update();
}

void OcctView::showRulerDim(const DimPick& a, const DimPick& b) {
    if (!rulerDim_.IsNull()) { ctx_->Remove(rulerDim_, false); rulerDim_.Nullify(); }
    gp_Pnt pa(a.x, a.y, a.z), pb(b.x, b.y, b.z);
    if (rulerAxis_ >= 0) {  // только по оси: вторая точка — проекция
        gp_Pnt q = pa;
        q.SetCoord(rulerAxis_ + 1, pb.Coord(rulerAxis_ + 1));
        pb = q;
    }
    rulerDim_ = makeDim(pa, pb, Quantity_Color(1.0, 0.55, 0.1, Quantity_TOC_sRGB), QString());
    if (!rulerDim_.IsNull()) ctx_->Display(rulerDim_, 0, -1, false);
    view_->Invalidate();
    update();
}

void OcctView::setModelDims(const std::vector<DimView>& dims) {
    modelDimData_ = dims;
    if (ctx_.IsNull()) return;
    for (auto it = modelDims_.cbegin(); it != modelDims_.cend(); ++it) ctx_->Remove(it.value(), false);
    modelDims_.clear();
    for (const auto& d : dims) {
        Handle(AIS_InteractiveObject) o = makeDim(d.a, d.b, Quantity_Color(0.95, 0.62, 0.2, Quantity_TOC_sRGB), d.id);
        if (o.IsNull()) continue;
        ctx_->Display(o, false);
        modelDims_.insert(d.id, o);
    }
    view_->Invalidate();
    update();
}

// ================= контур помещения мышью =================

void OcctView::clearRoomHandles() {
    for (auto& h : roomHandles_) ctx_->Remove(h, false);
    roomHandles_.clear();
    handlesRoom_.clear();
}

void OcctView::showRoomHandles(const QString& roomId) {
    clearRoomHandles();
    auto it = roomData_.find(roomId);
    if (it == roomData_.end()) return;
    handlesRoom_ = roomId;
    const Room& r = it.value();
    const int n = int(r.points.size());
    const Quantity_Color col(0.13, 0.76, 0.90, Quantity_TOC_sRGB);
    for (int i = 0; i < n; ++i) {
        const auto& a = r.points[size_t(i)];
        const auto& b = r.points[size_t((i + 1) % n)];
        for (int k = 0; k < 2; ++k) {
            const gp_Pnt p = k == 0 ? gp_Pnt(a[0], a[1], 5) : gp_Pnt((a[0] + b[0]) / 2, (a[1] + b[1]) / 2, 5);
            Handle(AIS_Shape) m = new AIS_Shape(BRepBuilderAPI_MakeVertex(p).Vertex());
            m->Attributes()->SetPointAspect(new Prs3d_PointAspect(k == 0 ? Aspect_TOM_O_PLUS : Aspect_TOM_O, col, k == 0 ? 3.5 : 2.5));
            m->SetZLayer(Graphic3d_ZLayerId_Topmost);
            ctx_->Display(m, 0, -1, false);
            roomHandles_.push_back(m);
        }
    }
    emit dragInfo("Помещение: тяните углы ⊕ и середины стен ○ мышью (лучше на плане сверху) · Ctrl — по сетке, Shift — по оси");
    view_->Invalidate();
    update();
}

bool OcctView::pickRoomHandle(const Graphic3d_Vec2i& pos, int& kind, int& index) const {
    auto it = roomData_.find(handlesRoom_);
    if (it == roomData_.end()) return false;
    const Room& r = it.value();
    const int n = int(r.points.size());
    double best = 11 * devicePixelRatioF();
    bool found = false;
    for (int i = 0; i < n; ++i) {
        const auto& a = r.points[size_t(i)];
        const auto& b = r.points[size_t((i + 1) % n)];
        for (int k = 0; k < 2; ++k) {
            const double x = k == 0 ? a[0] : (a[0] + b[0]) / 2, y = k == 0 ? a[1] : (a[1] + b[1]) / 2;
            Standard_Integer px, py;
            view_->Convert(x, y, 5.0, px, py);
            const double d = std::hypot(px - pos.x(), py - pos.y());
            if (d < best || (k == 0 && d < best + 2 && found && kind == 1)) {  // угол важнее середины рядом
                best = d;
                kind = k;
                index = i;
                found = true;
            }
        }
    }
    return found;
}

void OcctView::updateRoomDrag(const Graphic3d_Vec2i& pos, Qt::KeyboardModifiers mods) {
    gp_Pnt p;
    if (!planePoint(pos, gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1), p)) return;
    Room r = roomDragStart_;
    const int n = int(r.points.size());
    const double tol = std::max(5.0, view_->Convert(12));
    const bool grid = (mods & Qt::ControlModifier) && !(mods & Qt::AltModifier);
    const double g = gridStep_ > 0 ? gridStep_ : 100.0;
    QString how;
    if (roomDragKind_ == 0) {
        const auto start = r.points[size_t(roomDragIndex_)];
        double x = start[0] + (p.X() - roomDragFrom_.X()), y = start[1] + (p.Y() - roomDragFrom_.Y());
        if (mods & Qt::ShiftModifier) (std::fabs(x - start[0]) >= std::fabs(y - start[1]) ? y : x) = (std::fabs(x - start[0]) >= std::fabs(y - start[1]) ? start[1] : start[0]);
        if (grid) {
            x = std::round(x / g) * g;
            y = std::round(y / g) * g;
            how = "по сетке";
        } else if (!(mods & Qt::AltModifier)) {
            // выравнивание по соседним углам (прямые углы сохраняются)
            double bx = tol, by = tol;
            for (int j = 0; j < n; ++j) {
                if (j == roomDragIndex_) continue;
                const auto& q = r.points[size_t(j)];
                if (std::fabs(q[0] - x) < bx) { bx = std::fabs(q[0] - x); x = q[0]; how = "по углу"; }
                if (std::fabs(q[1] - y) < by) { by = std::fabs(q[1] - y); y = q[1]; how = "по углу"; }
            }
        }
        moveCorner(r, roomDragIndex_, x, y);
    } else {
        const int i = roomDragIndex_;
        const auto& a = r.points[size_t(i)];
        const auto& b = r.points[size_t((i + 1) % n)];
        const double L = std::hypot(b[0] - a[0], b[1] - a[1]);
        if (L < 1e-9) return;
        const double nx = (b[1] - a[1]) / L, ny = -(b[0] - a[0]) / L;  // наружу
        double dist = (p.X() - roomDragFrom_.X()) * nx + (p.Y() - roomDragFrom_.Y()) * ny;
        if (grid) { dist = std::round(dist / 10) * 10; how = "шаг 10 мм"; }
        else dist = std::round(dist);
        moveWall(r, i, dist);
    }
    std::string why;
    const bool ok = contourValid(r, &why);
    if (ok) roomDragNow_ = r;
    showRoomPreview(ok ? r : roomDragNow_);
    QStringList lens;
    const int i = roomDragIndex_;
    for (int k : {(i + n - 1) % n, i, (i + 1) % n})
        if (roomDragKind_ == 0 ? (k == (i + n - 1) % n || k == i) : true)
            lens << QString("стена %1: %2").arg(k + 1).arg(QString::number(wallLength(roomDragNow_, k), 'f', 0));
    lens.removeDuplicates();
    emit dragInfo((ok ? QString() : "⚠ " + QString::fromStdString(why) + "  ·  ") + lens.join(", ") + " мм" +
                  (how.isEmpty() ? QString() : "  ·  " + how) +
                  (roomDragKind_ == 1 ? "  ·  число+Enter — точный сдвиг" : "") + "  ·  Ctrl — сетка, Esc — отмена");
}

void OcctView::showRoomPreview(const Room& r) {
    for (auto& o : roomPreview_) ctx_->Remove(o, false);
    roomPreview_.clear();
    const int n = int(r.points.size());
    for (int i = 0; i < n; ++i) {
        const auto& a = r.points[size_t(i)];
        const auto& b = r.points[size_t((i + 1) % n)];
        if (std::hypot(b[0] - a[0], b[1] - a[1]) < 1) continue;
        Handle(AIS_Shape) s = new AIS_Shape(BRepBuilderAPI_MakeEdge(gp_Pnt(a[0], a[1], 6), gp_Pnt(b[0], b[1], 6)).Edge());
        s->SetColor(Quantity_Color(0.13, 0.76, 0.90, Quantity_TOC_sRGB));
        s->SetWidth(3);
        s->SetZLayer(Graphic3d_ZLayerId_Topmost);
        ctx_->Display(s, AIS_WireFrame, -1, false);
        roomPreview_.push_back(s);
        Handle(AIS_TextLabel) lbl = new AIS_TextLabel();
        lbl->SetText(TCollection_ExtendedString(QString::number(std::hypot(b[0] - a[0], b[1] - a[1]), 'f', 0).toUtf8().constData(), Standard_True));
        lbl->SetPosition(gp_Pnt((a[0] + b[0]) / 2, (a[1] + b[1]) / 2, 8));
        lbl->SetColor(Quantity_Color(1.0, 0.85, 0.3, Quantity_TOC_sRGB));
        lbl->SetHeight(15);
        lbl->SetZLayer(Graphic3d_ZLayerId_Topmost);
        ctx_->Display(lbl, 0, -1, false);
        roomPreview_.push_back(lbl);
    }
    view_->Invalidate();
    update();
}

void OcctView::OnSelectionChanged(const Handle(AIS_InteractiveContext)& ctx, const Handle(V3d_View)&) {
    ctx->InitSelected();
    if (!ctx->MoreSelected()) {
        clearRoomHandles();
        if (!enteredAsm_.isEmpty()) { setEnteredAssembly(QString()); emit dragInfo(QString()); }
        emit objectSelected(QString());
        return;
    }
    Handle(AIS_InteractiveObject) obj = ctx->SelectedInteractive();
    Handle(TCollection_HAsciiString) owner = Handle(TCollection_HAsciiString)::DownCast(obj->GetOwner());
    emit objectSelected(owner.IsNull() ? QString() : QString::fromUtf8(owner->ToCString()));
}

void OcctView::handleViewRedraw(const Handle(AIS_InteractiveContext)& ctx, const Handle(V3d_View)& view) {
    AIS_ViewController::handleViewRedraw(ctx, view);
    if (!wallNormal_.isEmpty()) {
        const gp_Dir d = view_->Camera()->Direction();
        static gp_Dir last(0, 0, 1);
        if (d.Angle(last) > 0.02) { last = d; QMetaObject::invokeMethod(this, [this] { updateNearWalls(); update(); }, Qt::QueuedConnection); }
    }
    if (stdViewActive_ && view_->Camera()->Direction().Angle(stdDir_) > 0.01) {  // повернули мышью — уже не стандартный вид
        stdViewActive_ = false;
        updateGrid();
        QMetaObject::invokeMethod(this, [this] { setGuides(guideData_); }, Qt::QueuedConnection);
        emit standardViewLeft();
    }
    if (myToAskNextFrame) QMetaObject::invokeMethod(this, [this] { update(); }, Qt::QueuedConnection);
}

}  // namespace f3d

// ===== перетаскивание из библиотеки =====
namespace f3d {
static const char* kLibMime = "application/x-furni3d-module";

void OcctView::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasFormat(kLibMime)) e->acceptProposedAction();
}

void OcctView::dragMoveEvent(QDragMoveEvent* e) {
    if (!e->mimeData()->hasFormat(kLibMime)) return;
    const Graphic3d_Vec2i pos = pixelPos(this, e->position());
    ctx_->MoveTo(pos.x(), pos.y(), view_, true);   // подсветка того, куда встанет
    e->acceptProposedAction();
}

void OcctView::dragLeaveEvent(QDragLeaveEvent*) {
    ctx_->ClearDetected(true);
}

void OcctView::dropEvent(QDropEvent* e) {
    if (!e->mimeData()->hasFormat(kLibMime)) return;
    const QString path = QString::fromUtf8(e->mimeData()->data(kLibMime));
    const Graphic3d_Vec2i pos = pixelPos(this, e->position());
    const QString owner = detectedOwner(pos);
    gp_Pnt p;
    bool hit = false;
    if (!owner.isEmpty() && ctx_->MainSelector()->NbPicked() > 0) {
        p = ctx_->MainSelector()->PickedPoint(1);
        hit = true;
    } else if (!floorPoint(pos, 0, p)) {
        p = gp_Pnt(0, 0, 0);
    }
    ctx_->ClearDetected(true);
    e->acceptProposedAction();
    emit libraryDropped(path, owner, p.X(), p.Y(), p.Z(), hit, (e->modifiers() & Qt::ShiftModifier) != 0);
}
}  // namespace f3d

// ===== рисование деталей мышью =====
namespace f3d {

static const char* drawOrientName(PanelOrient o) {
    return o == PanelOrient::Horizontal ? "горизонтальная" : o == PanelOrient::Vertical ? "вертикальная" : "фронтальная";
}

void OcctView::setDrawTool(DrawTool t, PanelOrient o, double T) {
    drawTool_ = t;
    drawOrient_ = o;
    if (T > 0) drawT_ = T;
    drawStage_ = 0;
    drawBuf_.clear();
    drawFixed_[0] = drawFixed_[1] = false;
    drawHave_ = false;
    drawBoxesDirty_ = true;
    showDrawPreview(nullptr, nullptr);
    setCursor(t == DrawTool::None ? Qt::ArrowCursor : Qt::CrossCursor);
    if (t == DrawTool::None) {
        emit dragInfo(QString());
        if (!ruler_) rulerBoxes_.clear();
    }
    else {
        setFocus();
        emit dragInfo(t == DrawTool::Corners
                          ? QString("Панель (%1): щёлкните первый угол — на полу или на детали · 1/2/3 — ориентация · Esc — выход").arg(drawOrientName(o))
                          : QString("Панель в проём (%1): наведите между деталями и щёлкните · 1/2/3 — ориентация · Esc — выход").arg(drawOrientName(o)));
    }
    emit drawToolChanged(int(t), int(o));
    view_->Invalidate();
    update();
}

void OcctView::refreshDrawBoxes() {
    if (!drawBoxesDirty_) return;
    drawBoxes_.clear();
    drawScoped_.clear();
    rulerBoxes_.clear();   // привязки первого угла (snapPoint) — к углам, рёбрам и граням всех деталей
    for (auto it = shapes_.cbegin(); it != shapes_.cend(); ++it) {
        if (it.value() == ground_ || !partAssembly_.contains(it.key()) || !ctx_->IsDisplayed(it.value())) continue;
        const Box3 b = worldBox(it.key());
        rulerBoxes_.insert(it.key(), b);
        DrawBox d;
        for (int k = 0; k < 3; ++k) { d.lo[k] = b.lo[k]; d.hi[k] = b.hi[k]; }
        drawBoxes_.push_back(d);
        if (!drawScope_.isEmpty() && partAssembly_.value(it.key()) == drawScope_) drawScoped_.push_back(d);
    }
    if (drawScope_.isEmpty() || drawScoped_.empty()) drawScoped_ = drawBoxes_;
    drawBoxesDirty_ = false;
}

double OcctView::snapDrawCoord(int axis, double v, double tolMm) const {
    double best = v, bd = tolMm;
    for (const auto& b : drawBoxes_)
        for (double c : {b.lo[axis], b.hi[axis]})
            if (std::fabs(c - v) < bd) { bd = std::fabs(c - v); best = c; }
    if (best == v) best = std::round(v);   // без привязки — до миллиметра
    return best;
}

void OcctView::showDrawPreview(const DrawBox* b, const gp_Pnt* marker) {
    if (!drawPreview_.IsNull()) { ctx_->Remove(drawPreview_, false); drawPreview_.Nullify(); }
    if (!drawMarker_.IsNull()) { ctx_->Remove(drawMarker_, false); drawMarker_.Nullify(); }
    if (b && b->hi[0] - b->lo[0] > 0.1 && b->hi[1] - b->lo[1] > 0.1 && b->hi[2] - b->lo[2] > 0.1) {
        Handle(AIS_Shape) s = new AIS_Shape(BRepPrimAPI_MakeBox(gp_Pnt(b->lo[0], b->lo[1], b->lo[2]), gp_Pnt(b->hi[0], b->hi[1], b->hi[2])).Shape());
        s->SetColor(Quantity_Color(0.25, 0.75, 0.95, Quantity_TOC_sRGB));
        s->SetTransparency(0.45);
        s->Attributes()->SetFaceBoundaryDraw(true);
        ctx_->Display(s, AIS_Shaded, -1, false);   // без выбора — не мешает пику
        drawPreview_ = s;
    }
    if (marker) {
        Handle(AIS_Shape) m = new AIS_Shape(BRepBuilderAPI_MakeVertex(*marker).Vertex());
        Handle(Prs3d_PointAspect) pa = new Prs3d_PointAspect(Aspect_TOM_O_POINT, Quantity_Color(1.0, 0.55, 0.1, Quantity_TOC_sRGB), 3.0);
        m->Attributes()->SetPointAspect(pa);
        m->SetZLayer(Graphic3d_ZLayerId_Topmost);
        ctx_->Display(m, 0, -1, false);
        drawMarker_ = m;
    }
}

void OcctView::updateDraw(const Graphic3d_Vec2i& pos) {
    refreshDrawBoxes();
    const int* ax = panelAxes(drawOrient_);
    const double tol = view_->Convert(Standard_Integer(12 * devicePixelRatioF()));
    drawHave_ = false;
    if (drawTool_ == DrawTool::Opening) {
        // точка под курсором: на детали — точка попадания; мимо — плоскость по середине габарита деталей
        ctx_->MoveTo(pos.x(), pos.y(), view_, false);
        gp_Pnt p;
        bool ok = false;
        if (ctx_->MainSelector()->NbPicked() > 0) { p = ctx_->MainSelector()->PickedPoint(1); ok = true; }
        else if (!drawBoxes_.empty()) {
            double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};
            for (const auto& b : drawBoxes_) for (int k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], b.lo[k]); hi[k] = std::max(hi[k], b.hi[k]); }
            const gp_Pnt c(drawOrient_ == PanelOrient::Frontal ? (lo[0] + hi[0]) / 2 : 0, drawOrient_ == PanelOrient::Frontal ? hi[1] - drawT_ : (lo[1] + hi[1]) / 2, 0);
            ok = planePoint(pos, c, drawOrient_ == PanelOrient::Frontal ? gp_Dir(0, 1, 0) : gp_Dir(0, 1, 0), p);
            if (ok && drawOrient_ == PanelOrient::Frontal) p.SetY(hi[1] - drawT_);
        }
        if (!ok) { showDrawPreview(nullptr, nullptr); view_->Invalidate(); update(); return; }
        double P[3] = {p.X(), p.Y(), p.Z()};
        P[ax[2]] = snapDrawCoord(ax[2], P[ax[2]], tol);
        if (drawOrient_ == PanelOrient::Frontal && !drawScoped_.empty()) {
            // фронтальная: в задней половине глубины — к заднему краю (задняя стенка), в передней — к переднему (царга, фасад)
            double ylo = 1e300, yhi = -1e300;
            for (const auto& b : drawScoped_) { ylo = std::min(ylo, b.lo[1]); yhi = std::max(yhi, b.hi[1]); }
            P[1] = P[1] > (ylo + yhi) / 2 ? yhi - drawT_ : ylo;
        }
        std::string why;
        DrawBox r;
        if (findOpening(drawScoped_, drawOrient_, P, drawT_, r, &why)) {
            drawCur_ = r;
            drawHave_ = true;
            showDrawPreview(&r, nullptr);
            emit dragInfo(QString("В проём (%1): %2 × %3 мм, толщина %4 · щелчок — поставить · 1/2/3 — ориентация · Esc — выход")
                              .arg(drawOrientName(drawOrient_)).arg(r.hi[ax[0]] - r.lo[ax[0]], 0, 'f', 0).arg(r.hi[ax[1]] - r.lo[ax[1]], 0, 'f', 0)
                              .arg(drawT_, 0, 'f', 0));
        } else {
            showDrawPreview(nullptr, nullptr);
            emit dragInfo(QString("В проём (%1): %2").arg(drawOrientName(drawOrient_), QString::fromStdString(why)));
        }
        view_->Invalidate();
        update();
        return;
    }
    // по двум углам
    if (drawStage_ == 0) {
        const DimPick sp = snapPoint(pos, nullptr);   // углы, середины рёбер, центры граней, поверхность, пол
        drawA_[0] = sp.partId.isEmpty() ? std::round(sp.x) : sp.x;
        drawA_[1] = sp.partId.isEmpty() ? std::round(sp.y) : sp.y;
        drawA_[2] = sp.partId.isEmpty() ? std::round(sp.z) : sp.z;
        gp_Pnt up;
        bool onUnderlay = false;
        if (sp.partId.isEmpty() && underlayPoint(pos, up)) {   // мимо деталей — на плоскость подложки (обводка эскиза)
            drawA_[0] = std::round(up.X()); drawA_[1] = std::round(up.Y()); drawA_[2] = std::round(up.Z());
            onUnderlay = true;
        }
        drawDir_ = thicknessDir(drawBoxes_, drawOrient_, drawA_);
        if (onUnderlay) {   // на подложке — толщина к камере: панель ложится поверх картинки, а не за неё
            double px, py, pz;   // направление от центра вида к камере
            view_->Proj(px, py, pz);
            const double pr[3] = {px, py, pz};
            if (std::fabs(pr[ax[2]]) > 1e-6) drawDir_ = pr[ax[2]] > 0 ? 1 : -1;
        }
        if (ax[2] == 2 && drawDir_ < 0 && drawA_[2] - drawT_ < -0.5) drawDir_ = 1;   // под пол не уходим
        const gp_Pnt m(drawA_[0], drawA_[1], drawA_[2]);
        showDrawPreview(nullptr, &m);
        emit dragInfo(QString("Панель (%1): первый угол %2; %3; %4 · щёлкните · 1/2/3 — ориентация · Esc — выход")
                          .arg(drawOrientName(drawOrient_)).arg(drawA_[0], 0, 'f', 0).arg(drawA_[1], 0, 'f', 0).arg(drawA_[2], 0, 'f', 0));
        view_->Invalidate();
        update();
        return;
    }
    // второй угол: точка на плоскости панели через первый угол
    gp_Dir n(ax[2] == 0 ? 1 : 0, ax[2] == 1 ? 1 : 0, ax[2] == 2 ? 1 : 0);
    gp_Pnt p;
    if (!planePoint(pos, gp_Pnt(drawA_[0], drawA_[1], drawA_[2]), n, p)) return;
    double B[3] = {p.X(), p.Y(), p.Z()};
    for (int i = 0; i < 2; ++i) {
        const int k = ax[i];
        if (drawFixed_[i]) {
            const double sign = B[k] >= drawA_[k] ? 1 : -1;
            B[k] = drawA_[k] + sign * drawFixedV_[i];
        } else {
            B[k] = snapDrawCoord(k, B[k], tol);
        }
    }
    B[ax[2]] = drawA_[ax[2]];
    drawCur_ = panelFromCorners(drawOrient_, drawA_, B, drawT_, drawDir_);
    drawHave_ = drawCur_.hi[ax[0]] - drawCur_.lo[ax[0]] >= 1 && drawCur_.hi[ax[1]] - drawCur_.lo[ax[1]] >= 1;
    const gp_Pnt m(B[0], B[1], B[2]);
    showDrawPreview(drawHave_ ? &drawCur_ : nullptr, &m);
    const double d0 = drawCur_.hi[ax[0]] - drawCur_.lo[ax[0]], d1 = drawCur_.hi[ax[1]] - drawCur_.lo[ax[1]];
    auto fld = [&](int i, double v) {
        QString t = drawField_ == i && !drawBuf_.isEmpty() ? "[" + drawBuf_ + "]" : QString::number(v, 'f', 0);
        if (drawField_ == i) t = "▸" + t;
        if (drawFixed_[i]) t += "✓";
        return t;
    };
    emit dragInfo(QString("Панель (%1): %2 × %3 мм, толщина %4 · введите размер, Tab — другой, Enter — принять · Пробел — толщину на другую "
                          "сторону · щелчок — поставить · Esc — отмена")
                      .arg(drawOrientName(drawOrient_), fld(0, d0), fld(1, d1)).arg(drawT_, 0, 'f', 0));
    view_->Invalidate();
    update();
}

void OcctView::finishDraw() {
    if (!drawHave_) return;
    const DrawBox b = drawCur_;
    drawStage_ = 0;
    drawBuf_.clear();
    drawFixed_[0] = drawFixed_[1] = false;
    drawHave_ = false;
    showDrawPreview(nullptr, nullptr);
    drawBoxesDirty_ = true;
    emit panelDrawn(int(drawOrient_), b.lo[0], b.lo[1], b.lo[2], b.hi[0], b.hi[1], b.hi[2]);
}

bool OcctView::drawKey(QKeyEvent* e) {
    const int k = e->key();
    const QPoint cur = mapFromGlobal(QCursor::pos());
    const Graphic3d_Vec2i pos = pixelPos(this, QPointF(cur));
    if (k == Qt::Key_Escape) {
        if (drawTool_ == DrawTool::Corners && drawStage_ == 1) {   // отмена текущей панели
            drawStage_ = 0;
            drawBuf_.clear();
            drawFixed_[0] = drawFixed_[1] = false;
            updateDraw(pos);
        } else {
            setDrawTool(DrawTool::None, drawOrient_, 0);
        }
        return true;
    }
    const bool typing = drawTool_ == DrawTool::Corners && drawStage_ == 1;
    if (!typing && (k == Qt::Key_1 || k == Qt::Key_2 || k == Qt::Key_3)) {
        drawOrient_ = k == Qt::Key_1 ? PanelOrient::Horizontal : k == Qt::Key_2 ? PanelOrient::Vertical : PanelOrient::Frontal;
        emit drawToolChanged(int(drawTool_), int(drawOrient_));
        updateDraw(pos);
        return true;
    }
    if (!typing) return false;
    if ((k >= Qt::Key_0 && k <= Qt::Key_9) || k == Qt::Key_Period || k == Qt::Key_Comma) {
        drawBuf_ += k == Qt::Key_Comma ? QChar('.') : QChar(e->text().isEmpty() ? '0' : e->text()[0]);
        updateDraw(pos);
        return true;
    }
    if (k == Qt::Key_Backspace) { drawBuf_.chop(1); updateDraw(pos); return true; }
    if (k == Qt::Key_Space) { drawDir_ = -drawDir_; updateDraw(pos); return true; }
    auto commitBuf = [&] {
        bool ok = false;
        const double v = drawBuf_.toDouble(&ok);
        if (ok && v > 0) { drawFixed_[drawField_] = true; drawFixedV_[drawField_] = v; }
        drawBuf_.clear();
    };
    if (k == Qt::Key_Tab || k == Qt::Key_Backtab) {
        commitBuf();
        drawField_ = 1 - drawField_;
        updateDraw(pos);
        return true;
    }
    if (k == Qt::Key_Return || k == Qt::Key_Enter) {
        const bool had = !drawBuf_.isEmpty();
        commitBuf();
        if (drawFixed_[0] && drawFixed_[1]) { updateDraw(pos); finishDraw(); return true; }
        if (had) drawField_ = drawFixed_[0] ? 1 : 0;   // следующий незаданный размер
        else { updateDraw(pos); finishDraw(); return true; }   // пустой Enter — поставить как есть
        updateDraw(pos);
        return true;
    }
    return false;
}

}  // namespace f3d

// ===== подложки-картинки =====
#include <AIS_TexturedShape.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <QImage>
namespace f3d {

void OcctView::setUnderlays(const std::vector<Underlay>& us) {
    underlays_ = us;
    QSet<QString> keep;
    for (const auto& u : us) {
        const QString id = QString::fromStdString(u.id);
        keep.insert(id);
        const QString sig = QString("%1|%2|%3|%4|%5|%6|%7|%8|%9|%10").arg(int(u.plane)).arg(u.x).arg(u.y).arg(u.z).arg(u.width).arg(u.rotDeg)
                                .arg(u.opacity).arg(u.visible).arg(qulonglong(u.image.size())).arg(qHash(QByteArray::fromRawData(u.image.data(), qsizetype(u.image.size()))));
        if (underlaySig_.value(id) == sig && underlayObj_.contains(id)) continue;
        if (underlayObj_.contains(id)) { ctx_->Remove(underlayObj_.take(id), false); }
        underlaySig_[id] = sig;
        if (!u.visible || u.image.empty()) continue;
        QImage img;
        if (!img.loadFromData(reinterpret_cast<const uchar*>(u.image.data()), int(u.image.size()))) continue;
        img = img.convertToFormat(QImage::Format_RGBA8888);
        Handle(Image_PixMap) pm = new Image_PixMap();
        if (!pm->InitTrash(Image_Format_RGBA, size_t(img.width()), size_t(img.height()))) continue;
        pm->SetTopDown(true);
        for (int r = 0; r < img.height(); ++r) std::memcpy(pm->ChangeRow(size_t(r)), img.constScanLine(r), size_t(img.width()) * 4);
        // плоскость с осями картинки: X — ширина (с поворотом), Y — высота; поверхность пола чуть выше пола
        int a = 0, b = 1;
        gp_Dir n(0, 0, 1);
        if (u.plane == Underlay::Front) { a = 0; b = 2; n = gp_Dir(0, -1, 0); }
        if (u.plane == Underlay::Side) { a = 1; b = 2; n = gp_Dir(1, 0, 0); }
        const double r = u.rotDeg * M_PI / 180;
        double xd[3] = {0, 0, 0};
        xd[a] = std::cos(r);
        xd[b] = std::sin(r);
        const gp_Pnt o(u.x, u.y, u.z + (u.plane == Underlay::Floor ? 0.3 : 0));
        const gp_Ax3 ax(o, n, gp_Dir(xd[0], xd[1], xd[2]));
        TopoDS_Face f = BRepBuilderAPI_MakeFace(gp_Pln(ax), 0, u.width, 0, u.height()).Face();
        Handle(AIS_TexturedShape) ts = new AIS_TexturedShape(f);
        ts->SetTexturePixMap(pm);
        ts->SetTextureMapOn();
        ts->SetTextureRepeat(false, 1, 1);
        ts->SetTextureScale(true, 1, 1);
        ts->SetTextureOrigin(true, 0, 0);
        ts->DisableTextureModulate();
        ts->SetDisplayMode(3);   // текстура
        ts->Attributes()->SetupOwnShadingAspect();
        ts->Attributes()->ShadingAspect()->Aspect()->SetShadingModel(Graphic3d_TypeOfShadingModel_Unlit);
        ts->Attributes()->ShadingAspect()->Aspect()->SetFaceCulling(Graphic3d_TypeOfBackfacingModel_DoubleSided);
        ts->SetTransparency(std::clamp(1.0 - u.opacity, 0.0, 0.95));
        ctx_->Display(ts, 3, -1, false);   // без выбора — щелчки проходят к деталям
        underlayObj_[id] = ts;
    }
    for (auto it = underlayObj_.begin(); it != underlayObj_.end();) {
        if (!keep.contains(it.key())) { ctx_->Remove(it.value(), false); underlaySig_.remove(it.key()); it = underlayObj_.erase(it); }
        else ++it;
    }
    view_->Invalidate();
    update();
}

bool OcctView::underlayPoint(const Graphic3d_Vec2i& pos, gp_Pnt& out, const Underlay** hit) const {
    double ex, ey, ez;
    view_->Eye(ex, ey, ez);
    double best = 1e300;
    bool ok = false;
    for (const auto& u : underlays_) {
        if (!u.visible || u.image.empty()) continue;
        gp_Dir n(0, 0, 1);
        if (u.plane == Underlay::Front) n = gp_Dir(0, 1, 0);
        if (u.plane == Underlay::Side) n = gp_Dir(1, 0, 0);
        gp_Pnt p;
        if (!planePoint(pos, gp_Pnt(u.x, u.y, u.z), n, p)) continue;
        const double q[3] = {p.X(), p.Y(), p.Z()};
        double s, t;
        u.toImage(q, s, t);
        if (s < 0 || s > 1 || t < 0 || t > 1) continue;
        const double d = p.Distance(gp_Pnt(ex, ey, ez));
        if (d < best) { best = d; out = p; ok = true; if (hit) *hit = &u; }
    }
    return ok;
}

void OcctView::startUnderlayCalibration(const QString& id) {
    calibId_ = id;
    calibStage_ = 0;
    setCursor(Qt::CrossCursor);
    setFocus();
    emit dragInfo("Калибровка подложки: щёлкните первую точку на картинке, расстояние от которой известно · Esc — отмена");
}

}  // namespace f3d
