// Геометрическое ядро OCCT: тела с присадкой, импорт/экспорт (ТЗ, разд. 11–12)
#include <BRepBndLib.hxx>
#include <BRepGProp.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <QFileInfo>
#include <QTemporaryDir>

#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "geom/Exchange.h"
#include "geom/ShapeBuilder.h"
#include "furniture/Contour.h"

using namespace f3d;

static double volume(const TopoDS_Shape& s) {
    GProp_GProps g;
    BRepGProp::VolumeProperties(s, g);
    return g.Mass();
}

int main() {
    Project prj = makeDefaultProject();
    prj.assemblies.push_back(makeDefaultCabinet(prj));
    auto gen = regenerateAll(prj);
    CHECK(!gen[0].diag.hasErrors());

    auto shapes = buildShapes(prj, gen, {true, true});
    CHECK(shapes.size() == gen[0].parts.size());
    int failed = 0;
    for (const auto& s : shapes) failed += s.opsFailed;
    CHECK(failed == 0);

    // объём боковины меньше бруска на объём отверстий
    for (size_t i = 0; i < shapes.size(); ++i) {
        const Part& p = gen[0].parts[i];
        if (p.roleKey != "side.L" && p.roleKey != "door.s2") continue;
        const double full = p.length * p.width * p.thickness;
        const double v = volume(shapes[i].shape);
        CHECK(v < full - 1);
        CHECK(v > full * 0.98);
        Bnd_Box bb;
        BRepBndLib::Add(shapes[i].shape, bb);
        double x0, y0, z0, x1, y1, z1;
        bb.Get(x0, y0, z0, x1, y1, z1);
        Box3 ref = partBox(p);
        CHECK_NEAR(x0, ref.lo[0], 0.01); CHECK_NEAR(x1, ref.hi[0], 0.01);
        CHECK_NEAR(y0, ref.lo[1], 0.01); CHECK_NEAR(y1, ref.hi[1], 0.01);
        CHECK_NEAR(z0, ref.lo[2], 0.01); CHECK_NEAR(z1, ref.hi[2], 0.01);
    }
    // соседние детали касаются, но не пересекаются (точная проверка OCCT)
    {
        TopoDS_Shape sideL, bottom;
        for (size_t i = 0; i < shapes.size(); ++i) {
            if (gen[0].parts[i].roleKey == "side.L") sideL = shapes[i].shape;
            if (gen[0].parts[i].roleKey == "bottom") bottom = shapes[i].shape;
        }
        CHECK(exactOverlapVolume(sideL, bottom) < 1e-3);
    }
    // поворот изделия на 90°: габарит переходит на другие оси
    {
        Project p2 = prj;
        p2.assemblies[0].placement = {1000, 0, 0, 90};
        auto g2 = regenerateAll(p2);
        auto s2 = buildShapes(p2, g2, {false, true});
        Bnd_Box bb;
        for (const auto& s : s2) BRepBndLib::Add(s.shape, bb);
        double x0, y0, z0, x1, y1, z1;
        bb.Get(x0, y0, z0, x1, y1, z1);
        CHECK_NEAR(y1 - y0, 1800, 0.5);
        CHECK_NEAR(x1 - x0, 619, 0.5);  // 600 + фасад 19
    }

    // экспорт во все форматы прототипа
    QTemporaryDir tmp;
    for (ExportFormat f : {ExportFormat::STEP, ExportFormat::IGES, ExportFormat::STL, ExportFormat::OBJ, ExportFormat::GLTF,
                           ExportFormat::GLB, ExportFormat::BREP}) {
        const std::string path = tmp.filePath(QString("шкаф.") + exportFormatSuffix(f)).toStdString();
        ExportResult r = exportScene(prj, shapes, path, f);
        if (!r.ok) std::printf("  экспорт %s: %s\n", exportFormatName(f), r.error.c_str());
        CHECK(r.ok);
        CHECK(QFileInfo(QString::fromStdString(path)).size() > 1000);
    }
    // обратный импорт: габарит совпадает (масштаб и единицы сохраняются)
    for (const char* ext : {"step", "igs", "stl", "obj", "glb", "brep"}) {
        ImportedObject io;
        Diagnostics d;
        const std::string path = tmp.filePath(QString("шкаф.") + ext).toStdString();
        const bool ok = importFile(path, io, d);
        for (const auto& x : d.items) std::printf("  импорт %s: %s\n", ext, x.message.c_str());
        CHECK(ok);
        if (!ok) continue;
        auto ext2 = externalObjects([&] { Project p; p.imported.push_back(io); return p; }());
        CHECK(ext2.size() == 1);
        if (ext2.empty()) continue;
        auto sz = ext2[0].worldBox.size();
        std::printf("  импорт %s: %.1f × %.1f × %.1f мм\n", ext, sz[0], sz[1], sz[2]);
        CHECK_NEAR(sz[0], 1800, 1.0);
        CHECK_NEAR(sz[1], 619, 1.0);
        CHECK_NEAR(sz[2], 2400, 1.0);
    }
    // фигурная деталь: тело по контуру (скругление, вырез, дуга), объём = площадь фигуры × толщина
    {
        Part p;
        p.length = 800; p.width = 400; p.thickness = 16;
        p.contour.corners[2] = {CornerShape::Radius, 60, 0};
        p.contour.corners[1] = {CornerShape::Notch, 100, 80};
        p.contour.corners[0] = {CornerShape::Chamfer, 30, 0};
        p.contour.bulge[3] = 25;
        const double area = contourArea(contourSegments(p.contour, p.length, p.width));
        const TopoDS_Shape sh = buildPartLocal(p, false, nullptr);
        CHECK_NEAR(volume(sh), area * p.thickness, area * p.thickness * 1e-6);
        Bnd_Box bb;
        BRepBndLib::Add(sh, bb);
        double x0, y0, z0, x1, y1, z1;
        bb.Get(x0, y0, z0, x1, y1, z1);
        CHECK(y1 > 400 + 20);   // дуга выходит за ширину на стрелу
        // ошибочная форма — остаётся прямоугольник, а не пустое тело
        Part q = p;
        q.contour = {};
        q.contour.corners[0] = {CornerShape::Radius, 500, 0};
        q.contour.corners[1] = {CornerShape::Radius, 500, 0};
        CHECK_NEAR(volume(buildPartLocal(q, false, nullptr)), 800 * 400 * 16.0, 1);
    }
    return testResult("test_geometry");
}
