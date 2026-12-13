#include "Exchange.h"

#include <BRepBndLib.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <Bnd_Box.hxx>
#include <IFSelect_ReturnStatus.hxx>
#include <IGESCAFControl_Writer.hxx>
#include <IGESControl_Reader.hxx>
#include <Interface_Static.hxx>
#include <Message_ProgressRange.hxx>
#include <Poly_Triangulation.hxx>
#include <Quantity_Color.hxx>
#include <RWGltf_CafReader.hxx>
#include <RWGltf_CafWriter.hxx>
#include <RWObj_CafReader.hxx>
#include <RWObj_CafWriter.hxx>
#include <RWStl.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <STEPControl_Reader.hxx>
#include <Standard_Failure.hxx>
#include <StlAPI_Writer.hxx>
#include <TColStd_IndexedDataMapOfStringString.hxx>
#include <TDataStd_Name.hxx>
#include <TDocStd_Document.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Face.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <sstream>

namespace f3d {

const char* exportFormatName(ExportFormat f) {
    switch (f) {
        case ExportFormat::STEP: return "STEP";
        case ExportFormat::IGES: return "IGES";
        case ExportFormat::STL: return "STL";
        case ExportFormat::OBJ: return "OBJ";
        case ExportFormat::GLTF: return "glTF";
        case ExportFormat::GLB: return "GLB";
        case ExportFormat::BREP: return "BREP (OCCT)";
    }
    return "";
}
const char* exportFormatSuffix(ExportFormat f) {
    switch (f) {
        case ExportFormat::STEP: return "step";
        case ExportFormat::IGES: return "igs";
        case ExportFormat::STL: return "stl";
        case ExportFormat::OBJ: return "obj";
        case ExportFormat::GLTF: return "gltf";
        case ExportFormat::GLB: return "glb";
        case ExportFormat::BREP: return "brep";
    }
    return "";
}

static Quantity_Color hexColor(const std::string& hex) {
    unsigned r = 200, g = 200, b = 200;
    if (hex.size() == 7 && hex[0] == '#') std::sscanf(hex.c_str() + 1, "%02x%02x%02x", &r, &g, &b);
    return Quantity_Color(r / 255.0, g / 255.0, b / 255.0, Quantity_TOC_sRGB);
}

static Handle(TDocStd_Document) makeDoc(const Project& prj, const std::vector<PartShape>& shapes) {
    Handle(TDocStd_Document) doc;
    XCAFApp_Application::GetApplication()->NewDocument("MDTV-XCAF", doc);
    Handle(XCAFDoc_ShapeTool) st = XCAFDoc_DocumentTool::ShapeTool(doc->Main());
    Handle(XCAFDoc_ColorTool) ct = XCAFDoc_DocumentTool::ColorTool(doc->Main());
    for (const auto& s : shapes) {
        if (s.shape.IsNull()) continue;
        TDF_Label l = st->AddShape(s.shape, Standard_False);
        const Assembly* a = prj.assembly(s.assemblyId);
        const std::string nm = (a ? a->name + " / " : std::string()) + s.name;
        TDataStd_Name::Set(l, TCollection_ExtendedString(nm.c_str(), Standard_True));
        if (const Material* m = prj.material(s.materialId)) ct->SetColor(l, hexColor(m->color), XCAFDoc_ColorSurf);
    }
    return doc;
}

ExportResult exportScene(const Project& prj, const std::vector<PartShape>& shapes, const std::string& path, ExportFormat fmt) {
    ExportResult res;
    try {
        TopoDS_Compound comp;
        BRep_Builder bb;
        bb.MakeCompound(comp);
        for (const auto& s : shapes)
            if (!s.shape.IsNull()) { bb.Add(comp, s.shape); ++res.parts; }
        if (res.parts == 0) { res.error = "Нет деталей для экспорта"; return res; }

        const bool needMesh = fmt == ExportFormat::STL || fmt == ExportFormat::OBJ || fmt == ExportFormat::GLTF || fmt == ExportFormat::GLB;
        if (needMesh) meshShape(comp, 0.2, 0.3);

        switch (fmt) {
            case ExportFormat::STEP: {
                Interface_Static::SetCVal("write.step.unit", "MM");
                Interface_Static::SetCVal("write.step.product.name", prj.info.name.c_str());
                STEPCAFControl_Writer w;
                w.SetNameMode(Standard_True);
                w.SetColorMode(Standard_True);
                if (!w.Transfer(makeDoc(prj, shapes), STEPControl_AsIs)) { res.error = "Ошибка преобразования в STEP"; return res; }
                res.ok = w.Write(path.c_str()) == IFSelect_RetDone;
                break;
            }
            case ExportFormat::IGES: {
                Interface_Static::SetCVal("write.iges.unit", "MM");
                IGESCAFControl_Writer w;
                w.SetNameMode(Standard_True);
                w.SetColorMode(Standard_True);
                if (!w.Transfer(makeDoc(prj, shapes))) { res.error = "Ошибка преобразования в IGES"; return res; }
                res.ok = w.Write(path.c_str());
                break;
            }
            case ExportFormat::STL: {
                StlAPI_Writer w;
                w.ASCIIMode() = Standard_False;
                res.ok = w.Write(comp, path.c_str());
                break;
            }
            case ExportFormat::OBJ: {
                RWObj_CafWriter w(path.c_str());
                w.ChangeCoordinateSystemConverter().SetInputLengthUnit(0.001);
                w.ChangeCoordinateSystemConverter().SetOutputLengthUnit(0.001);  // OBJ в миллиметрах
                w.ChangeCoordinateSystemConverter().SetInputCoordinateSystem(RWMesh_CoordinateSystem_Zup);
                w.ChangeCoordinateSystemConverter().SetOutputCoordinateSystem(RWMesh_CoordinateSystem_Yup);  // принято в OBJ
                TColStd_IndexedDataMapOfStringString meta;
                res.ok = w.Perform(makeDoc(prj, shapes), meta, Message_ProgressRange());
                break;
            }
            case ExportFormat::GLTF:
            case ExportFormat::GLB: {
                RWGltf_CafWriter w(path.c_str(), fmt == ExportFormat::GLB);
                w.ChangeCoordinateSystemConverter().SetInputLengthUnit(0.001);  // мм → м (стандарт glTF)
                w.ChangeCoordinateSystemConverter().SetInputCoordinateSystem(RWMesh_CoordinateSystem_Zup);
                TColStd_IndexedDataMapOfStringString meta;
                meta.Add("generator", "Furni3D");
                res.ok = w.Perform(makeDoc(prj, shapes), meta, Message_ProgressRange());
                break;
            }
            case ExportFormat::BREP:
                res.ok = BRepTools::Write(comp, path.c_str());
                break;
        }
        if (!res.ok && res.error.empty()) res.error = std::string("Не удалось записать файл ") + exportFormatName(fmt);
    } catch (const Standard_Failure& e) {
        res.ok = false;
        res.error = std::string("Ошибка OCCT: ") + (e.GetMessageString() ? e.GetMessageString() : "");
    }
    return res;
}

static std::string lowerSuffix(const std::string& path) {
    auto dot = path.find_last_of('.');
    std::string s = dot == std::string::npos ? "" : path.substr(dot + 1);
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

static double maxDim(const TopoDS_Shape& s, bool useTri) {
    Bnd_Box bb;
    BRepBndLib::Add(s, bb, useTri);
    if (bb.IsVoid()) return 0;
    double x0, y0, z0, x1, y1, z1;
    bb.Get(x0, y0, z0, x1, y1, z1);
    return std::max({x1 - x0, y1 - y0, z1 - z0});
}

static TopoDS_Shape readMeshDoc(RWMesh_CafReader& r, const std::string& path, double fileUnit) {
    Handle(TDocStd_Document) doc;
    XCAFApp_Application::GetApplication()->NewDocument("MDTV-XCAF", doc);
    r.SetDocument(doc);
    r.SetSystemLengthUnit(0.001);
    r.SetSystemCoordinateSystem(RWMesh_CoordinateSystem_Zup);
    if (fileUnit > 0) r.SetFileLengthUnit(fileUnit);
    if (!r.Perform(path.c_str(), Message_ProgressRange())) return {};
    return r.SingleShape();
}

bool importFile(const std::string& path, ImportedObject& out, Diagnostics& diag, const ImportOptions& opt) {
    const std::string ext = lowerSuffix(path);
    TopoDS_Shape shape;
    bool unitless = false;
    try {
        if (ext == "step" || ext == "stp") {
            STEPControl_Reader r;
            if (r.ReadFile(path.c_str()) != IFSelect_RetDone) { diag.add(Severity::Error, "import.read", "Не удалось прочитать STEP"); return false; }
            r.TransferRoots();
            shape = r.OneShape();
        } else if (ext == "iges" || ext == "igs") {
            IGESControl_Reader r;
            if (r.ReadFile(path.c_str()) != IFSelect_RetDone) { diag.add(Severity::Error, "import.read", "Не удалось прочитать IGES"); return false; }
            r.TransferRoots();
            shape = r.OneShape();
        } else if (ext == "stl") {
            Handle(Poly_Triangulation) tri = RWStl::ReadFile(path.c_str());
            if (tri.IsNull()) { diag.add(Severity::Error, "import.read", "Не удалось прочитать STL"); return false; }
            double s = opt.scale;
            if (s <= 0) {
                Bnd_Box bb;
                for (int i = 1; i <= tri->NbNodes(); ++i) bb.Add(tri->Node(i));
                double x0, y0, z0, x1, y1, z1;
                bb.Get(x0, y0, z0, x1, y1, z1);
                const double md = std::max({x1 - x0, y1 - y0, z1 - z0});
                s = md > 0 && md < 10 ? 1000.0 : 1.0;
                if (s != 1.0)
                    diag.add(Severity::Info, "import.units", "STL без единиц: габарит " + std::to_string(md) + " — принято за метры, масштаб ×1000");
            }
            if (s != 1.0)
                for (int i = 1; i <= tri->NbNodes(); ++i) tri->SetNode(i, gp_Pnt(tri->Node(i).XYZ() * s));
            TopoDS_Face f;
            BRep_Builder b;
            b.MakeFace(f, tri);
            shape = f;
        } else if (ext == "obj") {
            unitless = true;
            RWObj_CafReader r;
            shape = readMeshDoc(r, path, opt.scale > 0 ? 0.001 * opt.scale : 0.001);
            if (opt.scale <= 0 && !shape.IsNull() && maxDim(shape, true) < 10) {
                RWObj_CafReader r2;
                shape = readMeshDoc(r2, path, 1.0);
                diag.add(Severity::Info, "import.units", "OBJ: габарит мал для миллиметров — принято за метры");
            }
        } else if (ext == "gltf" || ext == "glb") {
            RWGltf_CafReader r;
            shape = readMeshDoc(r, path, 0);  // glTF всегда в метрах
        } else if (ext == "brep" || ext == "brp") {
            BRep_Builder b;
            if (!BRepTools::Read(shape, path.c_str(), b)) { diag.add(Severity::Error, "import.read", "Не удалось прочитать BREP"); return false; }
        } else {
            diag.add(Severity::Error, "import.format", "Формат «" + ext + "» не поддерживается для импорта");
            return false;
        }
    } catch (const Standard_Failure& e) {
        diag.add(Severity::Error, "import.occt", std::string("Ошибка OCCT при импорте: ") + (e.GetMessageString() ? e.GetMessageString() : ""));
        return false;
    }
    if (shape.IsNull()) {
        diag.add(Severity::Error, "import.empty", "Файл не содержит геометрии");
        return false;
    }
    const double md = maxDim(shape, true);
    if (md > 20000) diag.add(Severity::Warning, "import.scale", "Габарит объекта " + std::to_string(int(md)) + " мм — проверьте единицы файла");
    if (md < 5) diag.add(Severity::Warning, "import.scale", "Объект меньше 5 мм — проверьте единицы файла");
    (void)unitless;

    std::ostringstream os;
    BRepTools::Write(shape, os, Standard_True, Standard_False, TopTools_FormatVersion_CURRENT);
    out.id = newId();
    auto slash = path.find_last_of("/\\");
    out.name = slash == std::string::npos ? path : path.substr(slash + 1);
    out.sourceFile = path;
    out.brepData = os.str();
    return true;
}

}  // namespace f3d
