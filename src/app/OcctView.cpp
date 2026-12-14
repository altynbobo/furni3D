#include "OcctView.h"

#include <AIS_InteractiveObject.hxx>
#include <AIS_TextLabel.hxx>
#include <TopoDS.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <Aspect_DisplayConnection.hxx>
#include <Aspect_Grid.hxx>
#include <Aspect_ScrollDelta.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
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
    if (!initialized_) initViewer();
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
        applyStyle(s);
        ctx_->Display(s, s->DisplayMode(), 0, false);
    }
    updateGround();
    updateGrid();
    if (fit) fitAll();
    view_->Invalidate();
    update();
}

void OcctView::updatePartShapes(const Project& prj, const std::vector<PartShape>& changed, const std::vector<Id>& removed) {
    if (!initialized_) return;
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
            applyStyle(s);
            ctx_->Display(s, s->DisplayMode(), 0, false);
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
    if (roomOf_.contains(id)) {
        // стены помещения: в работе полупрозрачные (видно мебель), в рендере сплошные; пол без рёбер
        const bool fl = floorKeys_.contains(id);
        if (fl) s->Attributes()->SetFaceBoundaryDraw(false);
        if (!fl && !render && wallsXray_ && st != DisplayStyle::Wireframe) s->SetTransparency(0.6);
        if (!render && st != DisplayStyle::HiddenLines) s->SetColor(hexColor(m.color));
    }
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
    const QString wantAsm = partAssembly_.value(q);  // деталь — значит, «внутри» её изделия
    setEnteredAssembly(wantAsm);  // рамка пересчитывается — изделие могло сдвинуться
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
    // Инструмент вспомогательных линий: щелчок задаёт точку
    if (guideTool_ != GuideTool::None && e->button() == Qt::LeftButton) {
        const GuidePlane pl = currentPlane();
        gp_Dir h, v;
        planeAxes(pl, h, v);
        const gp_Dir n = gp_Dir(gp_Vec(h).Crossed(gp_Vec(v)));
        gp_Pnt pt;
        if (planePoint(pos, gp_Pnt(0, 0, 0), n, pt)) {
            ctx_->MoveTo(pos.x(), pos.y(), view_, false);
            QString picked;
            if (ctx_->HasDetected() && ctx_->DetectedInteractive() != ground_)
                if (Handle(TCollection_HAsciiString) o = Handle(TCollection_HAsciiString)::DownCast(ctx_->DetectedInteractive()->GetOwner()); !o.IsNull())
                    picked = topOf(QString::fromUtf8(o->ToCString()));
            emit guidePicked(int(guideTool_), int(pl), pt.X(), pt.Y(), pt.Z(), picked);
        }
        return;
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
    if (dragCandidate_ && e->button() == Qt::LeftButton) {
        dragCandidate_ = false;
        if (dragging_) {
            finishDrag(dragDx_, dragDy_);
        } else {
            // обычный щелчок: изделие целиком, а внутри «вошедшего» изделия — деталь (Shift/Ctrl — добавить/убрать)
            clickSelect(detectedOwner(pixelPos(this, e->position())), pressShift_);
        }
        return;
    }
    if (UpdateMouseButtons(pixelPos(this, e->position()), qtButtons(e->buttons()), qtMods(e->modifiers()), false)) update();
}

void OcctView::keyPressEvent(QKeyEvent* e) {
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
    if (dragCandidate_ && (e->buttons() & Qt::LeftButton) && guideShapes_.contains(dragTop_)) {
        if (!guideDrag_) {
            const Graphic3d_Vec2i d = pos - dragPressPx_;
            if (std::abs(d.x()) + std::abs(d.y()) < 5) return;
            guideDrag_ = true;
            typed_.clear();
            dragIds_.clear();
            collectDragBoxes();  // все изделия — кандидаты привязки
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
    const bool partLevel = !enteredAsm_.isEmpty() && top == enteredAsm_ && partAssembly_.contains(owner);
    if (partLevel) {
        if (!additive) ctx_->ClearSelected(false);
        if (auto s = shapes_.find(owner); s != shapes_.end()) ctx_->AddOrRemoveSelected(s.value(), false);
    } else {
        if (!enteredAsm_.isEmpty()) setEnteredAssembly(QString());
        if (!additive) ctx_->ClearSelected(false);
        // всё изделие (или помещение, или линию) целиком
        QList<Handle(AIS_Shape)> parts;
        for (auto it = shapes_.cbegin(); it != shapes_.cend(); ++it)
            if (topOf(it.key()) == top && !floorKeys_.contains(it.key()) && ctx_->IsDisplayed(it.value())) parts << it.value();
        if (auto g = guideShapes_.find(top); g != guideShapes_.end()) parts << g.value();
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
    if (!enteredAsm_.isEmpty()) {  // из детали — обратно к изделию
        const QString a = enteredAsm_;
        setEnteredAssembly(QString());
        selectObject(a.toStdString());
        emit dragInfo(QString());
        emit objectSelected(a);
        return true;
    }
    if (sel.isEmpty()) return false;
    ctx_->ClearSelected(false);
    ctx_->UpdateCurrentViewer();
    update();
    emit objectSelected(QString());
    return true;
}

void OcctView::OnSelectionChanged(const Handle(AIS_InteractiveContext)& ctx, const Handle(V3d_View)&) {
    ctx->InitSelected();
    if (!ctx->MoreSelected()) {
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
