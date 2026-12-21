#include "ShapeBuilder.h"

#include "furniture/Contour.h"

#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepGProp.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <OSD_Parallel.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopLoc_Location.hxx>
#include <Standard_Failure.hxx>
#include <gp_Ax2.hxx>
#include <cmath>
#include <sstream>

namespace f3d {

gp_Trsf assemblyTrsf(const Placement& pl) {
    gp_Trsf r;
    r.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), pl.rotZ * M_PI / 180.0);
    gp_Trsf t;
    t.SetTranslation(gp_Vec(pl.x, pl.y, pl.z));
    return t.Multiplied(r);
}

gp_Trsf partLocalTrsf(const Part& p) {
    gp_Trsf t;
    switch (p.orient) {
        case PanelOrient::Horizontal:
            t.SetValues(1, 0, 0, p.x0, 0, 1, 0, p.y0, 0, 0, 1, p.z0);
            break;
        case PanelOrient::Frontal:  // u→X, v→Z, w→−Y
            t.SetValues(1, 0, 0, p.x0, 0, 0, -1, p.y0 + p.thickness, 0, 1, 0, p.z0);
            break;
        case PanelOrient::Vertical:  // u→Y, v→Z, w→X
            t.SetValues(0, 0, 1, p.x0, 1, 0, 0, p.y0, 0, 1, 0, p.z0);
            break;
    }
    return t;
}

static TopoDS_Shape holeTool(const Part& p, const Operation& op) {
    const double L = p.length, W = p.width, T = p.thickness, r = op.diameter / 2;
    const double ext = 0.5;  // выход инструмента за поверхность, чтобы булева операция была устойчивой
    if (op.type == OpType::Groove) {
        double w0 = op.face == PartFace::A ? (op.through ? -ext : T - op.depth) : -ext;
        double w1 = op.face == PartFace::A ? T + ext : (op.through ? T + ext : op.depth);
        double u0, u1, v0, v1;
        // выход за край — только у концов на краю детали (сквозной паз); закрытый конец гнезда — точно по размеру
        const double len = op.alongU ? L : W, cross = op.alongU ? W : L;
        const double s0 = op.start <= 1e-6 ? op.start - ext : op.start, s1 = op.end >= len - 1e-6 ? op.end + ext : op.end;
        double c0 = op.offset - op.width / 2, c1 = op.offset + op.width / 2;
        if (c0 <= 1e-6) c0 -= ext;
        if (c1 >= cross - 1e-6) c1 += ext;
        if (op.alongU) { u0 = s0; u1 = s1; v0 = c0; v1 = c1; }
        else { v0 = s0; v1 = s1; u0 = c0; u1 = c1; }
        return BRepPrimAPI_MakeBox(gp_Pnt(u0, v0, w0), gp_Pnt(u1, v1, w1)).Shape();
    }
    const double dep = op.through ? 1e6 : op.depth;
    gp_Pnt base;
    gp_Dir dir;
    double h;
    switch (op.face) {
        case PartFace::A: base = gp_Pnt(op.p1, op.p2, T + ext); dir = gp_Dir(0, 0, -1); h = std::min(dep, T + ext) + ext; break;
        case PartFace::B: base = gp_Pnt(op.p1, op.p2, -ext); dir = gp_Dir(0, 0, 1); h = std::min(dep, T + ext) + ext; break;
        case PartFace::UMin: base = gp_Pnt(-ext, op.p1, op.p2); dir = gp_Dir(1, 0, 0); h = std::min(dep, L) + ext; break;
        case PartFace::UMax: base = gp_Pnt(L + ext, op.p1, op.p2); dir = gp_Dir(-1, 0, 0); h = std::min(dep, L) + ext; break;
        case PartFace::VMin: base = gp_Pnt(op.p1, -ext, op.p2); dir = gp_Dir(0, 1, 0); h = std::min(dep, W) + ext; break;
        case PartFace::VMax: base = gp_Pnt(op.p1, W + ext, op.p2); dir = gp_Dir(0, -1, 0); h = std::min(dep, W) + ext; break;
        default: return {};
    }
    return BRepPrimAPI_MakeCylinder(gp_Ax2(base, dir), r, h).Shape();
}

// плоская заготовка по контуру (углы, дуги) толщиной T; при ошибке — прямоугольник
static TopoDS_Shape contourPrism(const Part& p) {
    std::string err;
    const auto segs = contourSegments(p.contour, p.length, p.width, &err);
    if (!err.empty() || segs.size() < 3) return {};
    try {
        BRepBuilderAPI_MakeWire mw;
        for (const auto& sg : segs) {
            const gp_Pnt a(sg.u0, sg.v0, 0), b(sg.u1, sg.v1, 0);
            if (std::fabs(sg.bulge) < 1e-12) { mw.Add(BRepBuilderAPI_MakeEdge(a, b).Edge()); continue; }
            const auto m = arcMidpoint(sg);
            Handle(Geom_TrimmedCurve) arc = GC_MakeArcOfCircle(a, gp_Pnt(m.first, m.second, 0), b).Value();
            mw.Add(BRepBuilderAPI_MakeEdge(arc).Edge());
        }
        if (!mw.IsDone()) return {};
        BRepBuilderAPI_MakeFace mf(mw.Wire(), Standard_True);
        if (!mf.IsDone()) return {};
        return BRepPrimAPI_MakePrism(mf.Face(), gp_Vec(0, 0, p.thickness)).Shape();
    } catch (const Standard_Failure&) {
        return {};
    }
}

// клин скоса торца (ус): треугольник в плоскости (ось стороны, w), вытянутый вдоль стороны с запасом
static TopoDS_Shape bevelTool(const Part& p, int side) {
    const double d = p.bevel[size_t(side)], T = p.thickness, L = p.length, W = p.width, m = 1 + std::max(L, W);
    const bool shortA = p.bevelShortA[size_t(side)];
    const double wS = shortA ? T : 0, wL = shortA ? 0 : T;   // короткая и длинная пласти
    // по оси торца: e — край детали, i — внутрь на d
    const bool alongU = side < 2;
    const double e = side == 0 ? 0 : side == 1 ? L : side == 2 ? 0 : W;
    const double i = side == 0 || side == 2 ? e + d : e - d;
    const double o = side == 0 || side == 2 ? e - 1 : e + 1;   // чуть за краем
    auto P = [&](double a, double w, double t) { return alongU ? gp_Pnt(a, t, w) : gp_Pnt(t, a, w); };
    BRepBuilderAPI_MakePolygon poly;
    // треугольник (e, wL) — (i, wS) — (e, wS), расширенный за край
    poly.Add(P(e, wL, -m));
    poly.Add(P(i, wS, -m));
    poly.Add(P(i, wS + (shortA ? 1 : -1), -m));
    poly.Add(P(o, wS + (shortA ? 1 : -1), -m));
    poly.Add(P(o, wL, -m));
    poly.Close();
    BRepBuilderAPI_MakeFace f(poly.Wire(), Standard_True);
    const gp_Vec ext = alongU ? gp_Vec(0, 2 * m + std::max(L, W), 0) : gp_Vec(2 * m + std::max(L, W), 0, 0);
    return BRepPrimAPI_MakePrism(f.Face(), ext).Shape();
}

TopoDS_Shape buildPartLocal(const Part& p, bool withOps, bool* opsFailed) {
    if (opsFailed) *opsFailed = false;
    TopoDS_Shape box;
    if (!p.contour.empty()) box = contourPrism(p);
    if (box.IsNull()) box = BRepPrimAPI_MakeBox(gp_Pnt(0, 0, 0), gp_Pnt(p.length, p.width, p.thickness)).Shape();
    for (int s = 0; s < 4; ++s)   // скосы торцов (ус) — часть формы детали, видны всегда
        if (p.bevel[size_t(s)] > 1e-6) {
            try {
                BRepAlgoAPI_Cut cut(box, bevelTool(p, s));
                if (cut.IsDone()) box = cut.Shape();
            } catch (const Standard_Failure&) {
            }
        }
    // внешний вид фасада (окно под стекло, фрезеровка) виден всегда; присадка — только при показе отверстий
    auto look = [](const Operation& op) {
        return op.purpose == "окно под стекло" || op.purpose == "фрезеровка" || op.purpose == "четверть под стекло";
    };
    bool anyLook = false;
    for (const auto& op : p.ops) anyLook |= look(op);
    if (p.ops.empty() || (!withOps && !anyLook)) return box;
    try {
        TopTools_ListOfShape args, tools;
        args.Append(box);
        for (const auto& op : p.ops) {
            if (!withOps && !look(op)) continue;
            TopoDS_Shape t = holeTool(p, op);
            if (!t.IsNull()) tools.Append(t);
        }
        BRepAlgoAPI_Cut cut;
        cut.SetArguments(args);
        cut.SetTools(tools);
        cut.SetRunParallel(false);  // параллелим на уровне деталей
        cut.SetUseOBB(Standard_True);  // ориентированные габариты — быстрее отсечение лишних пар
        cut.SetNonDestructive(Standard_True);
        cut.Build();
        if (cut.IsDone() && !cut.HasErrors()) return cut.Shape();
    } catch (const Standard_Failure&) {
    }
    if (opsFailed) *opsFailed = true;
    return box;  // без присадки, но с флагом — пользователь увидит предупреждение
}

std::vector<PartShape> buildShapes(const Project& prj, const std::vector<GeneratedAssembly>& gen, const BuildOptions& opt) {
    std::vector<PartShape> out;
    std::vector<const Part*> parts;
    std::vector<gp_Trsf> asmTr;
    for (const auto& g : gen) {
        const Assembly* a = prj.assembly(g.assemblyId);
        if (!a || !a->visible) continue;
        const gp_Trsf at = assemblyTrsf(a->placement);
        for (const auto& p : g.parts) {
            PartShape ps;
            ps.partId = p.id; ps.assemblyId = a->id; ps.role = p.role; ps.name = p.name; ps.materialId = p.materialId;
            out.push_back(ps);
            parts.push_back(&p);
            asmTr.push_back(at);
        }
    }
    auto work = [&](int i) {
        bool failed = false;
        TopoDS_Shape local = buildPartLocal(*parts[i], opt.operations, &failed);
        gp_Trsf tr = asmTr[i].Multiplied(partLocalTrsf(*parts[i]));
        out[i].shape = local.Moved(TopLoc_Location(tr));
        out[i].opsFailed = failed;
    };
    if (opt.parallel) OSD_Parallel::For(0, int(out.size()), work);
    else for (int i = 0; i < int(out.size()); ++i) work(i);
    return out;
}

TopoDS_Shape importedWorldShape(const ImportedObject& o) {
    if (o.brepData.empty()) return {};
    TopoDS_Shape s;
    std::istringstream in(o.brepData);
    BRep_Builder b;
    try {
        BRepTools::Read(s, in, b);
    } catch (const Standard_Failure&) {
        return {};
    }
    if (s.IsNull()) return s;
    return s.Moved(TopLoc_Location(assemblyTrsf(o.placement)));
}

std::vector<ExternalObject> externalObjects(const Project& prj) {
    std::vector<ExternalObject> out;
    for (const auto& o : prj.imported) {
        if (!o.visible) continue;
        TopoDS_Shape s = importedWorldShape(o);
        if (s.IsNull()) continue;
        Bnd_Box bb;
        BRepBndLib::Add(s, bb, true);
        if (bb.IsVoid()) continue;
        double x0, y0, z0, x1, y1, z1;
        bb.Get(x0, y0, z0, x1, y1, z1);
        out.push_back({o.id, o.name, Box3{{x0, y0, z0}, {x1, y1, z1}}});
    }
    return out;
}

double exactOverlapVolume(const TopoDS_Shape& a, const TopoDS_Shape& b) {
    try {
        BRepAlgoAPI_Common c(a, b);
        if (!c.IsDone()) return 0;
        GProp_GProps g;
        BRepGProp::VolumeProperties(c.Shape(), g);
        return std::fabs(g.Mass());
    } catch (const Standard_Failure&) {
        return 0;
    }
}

void meshShape(const TopoDS_Shape& s, double lin, double ang) {
    BRepMesh_IncrementalMesh m(s, lin, Standard_False, ang, Standard_True);
    (void)m;
}

}  // namespace f3d

#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepPrimAPI_MakePrism.hxx>

#include "furniture/Room.h"

namespace f3d {

static TopoDS_Shape prism(const std::vector<std::array<double, 2>>& pts, double z0, double h) {
    BRepBuilderAPI_MakePolygon poly;
    for (const auto& p : pts) poly.Add(gp_Pnt(p[0], p[1], z0));
    poly.Close();
    if (!poly.IsDone()) return {};
    BRepBuilderAPI_MakeFace face(poly.Wire(), Standard_True);
    if (!face.IsDone()) return {};
    return BRepPrimAPI_MakePrism(face.Face(), gp_Vec(0, 0, h)).Shape();
}

std::vector<RoomShape> buildRoomShapes(const Room& r) {
    std::vector<RoomShape> out;
    try {
        // инструменты-проёмы: коробки, ориентированные вдоль стены, насквозь через толщину
        TopTools_ListOfShape holes;
        std::vector<std::pair<const RoomOpening*, OpeningFrame>> frames;
        for (const auto& o : r.openings) {
            const OpeningFrame f = openingFrame(r, o);
            if (!f.valid || o.width <= 0 || o.height <= 0) continue;
            frames.push_back({&o, f});
            const double z0 = o.kind == OpeningKind::Window ? o.sill : -1.0;
            const double h = o.kind == OpeningKind::Window ? o.height : o.height + 1.0;
            const gp_Pnt org(f.ox + f.nx * (r.thickness + 10), f.oy + f.ny * (r.thickness + 10), z0);
            // локальная X — вдоль стены, Y = Z × X — внутрь комнаты (контур против часовой)
            holes.Append(BRepPrimAPI_MakeBox(gp_Ax2(org, gp_Dir(0, 0, 1), gp_Dir(f.ux, f.uy, 0)), o.width, r.thickness + 20, h).Shape());
        }
        for (const auto& w : roomWalls(r)) {
            RoomShape s;
            s.id = derivedId(r.id, "wall." + std::to_string(w.index));
            s.roomId = r.id;
            s.name = "Стена " + std::to_string(w.index + 1);
            s.shape = prism({w.quad.begin(), w.quad.end()}, 0, r.height);
            if (!s.shape.IsNull() && !holes.IsEmpty()) {
                TopTools_ListOfShape args;
                args.Append(s.shape);
                BRepAlgoAPI_Cut cut;
                cut.SetArguments(args);
                cut.SetTools(holes);
                cut.Build();
                if (cut.IsDone() && !cut.HasErrors()) s.shape = cut.Shape();
            }
            if (!s.shape.IsNull()) out.push_back(s);
        }
        // стекло в окнах (6 мм посередине толщины стены)
        for (const auto& [o, f] : frames) {
            if (o->kind != OpeningKind::Window) continue;
            RoomShape g;
            g.id = derivedId(r.id, "glass." + o->id);
            g.roomId = r.id;
            g.name = "Окно";
            g.glass = true;
            const gp_Pnt org(f.ox + f.nx * (r.thickness / 2 + 3), f.oy + f.ny * (r.thickness / 2 + 3), o->sill);
            g.shape = BRepPrimAPI_MakeBox(gp_Ax2(org, gp_Dir(0, 0, 1), gp_Dir(f.ux, f.uy, 0)), o->width, 6, o->height).Shape();
            out.push_back(g);
        }
        for (const auto& c : r.columns) {
            RoomShape s;
            s.id = c.id;
            s.roomId = r.id;
            s.name = c.name;
            s.column = true;
            s.shape = BRepPrimAPI_MakeBox(gp_Pnt(c.x, c.y, 0), gp_Pnt(c.x + c.w, c.y + c.d, r.height)).Shape();
            out.push_back(s);
        }
        Room nr = r;
        normalizeRoom(nr);
        RoomShape f;
        f.id = derivedId(r.id, "floor");
        f.roomId = r.id;
        f.name = "Пол";
        f.floor = true;
        f.shape = prism(nr.points, -20, 20);
        if (!f.shape.IsNull()) out.push_back(f);
    } catch (const Standard_Failure&) {
    }
    return out;
}

}  // namespace f3d
