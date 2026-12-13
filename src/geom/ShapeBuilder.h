// Геометрия деталей на Open CASCADE (ТЗ, разд. 12): твёрдые тела с
// присадкой и пазами, построенные из единой производной модели.
#pragma once
#include <TopoDS_Shape.hxx>
#include <gp_Trsf.hxx>

#include "furniture/Checks.h"
#include "furniture/Model.h"

namespace f3d {

struct PartShape {
    Id partId;
    Id assemblyId;
    PartRole role = PartRole::Side;
    std::string name;
    Id materialId;
    TopoDS_Shape shape;    // в мировых координатах
    bool opsFailed = false;
};

struct BuildOptions {
    bool operations = true;   // вырезать отверстия и пазы (булевы операции)
    bool parallel = true;     // строить детали параллельно
};

gp_Trsf assemblyTrsf(const Placement& pl);
gp_Trsf partLocalTrsf(const Part& p);  // (u, v, w) → координаты сборки

// Тело детали в её локальной системе (u, v, w)
TopoDS_Shape buildPartLocal(const Part& p, bool withOps, bool* opsFailed = nullptr);

std::vector<PartShape> buildShapes(const Project& prj, const std::vector<GeneratedAssembly>& gen,
                                   const BuildOptions& opt = {});

// Импортированный объект: геометрия из BREP + размещение
TopoDS_Shape importedWorldShape(const ImportedObject& o);
std::vector<ExternalObject> externalObjects(const Project& prj);

// Точная проверка пересечения двух тел (объём общей части, мм³)
double exactOverlapVolume(const TopoDS_Shape& a, const TopoDS_Shape& b);

// Треугольная сетка для отображения/экспорта
void meshShape(const TopoDS_Shape& s, double linDeflection = 0.3, double angDeflection = 0.35);

}  // namespace f3d

namespace f3d {
// Тела помещения: стены (призмы по контуру со скосом в углах) и пол (плита 20 мм под z = 0)
struct RoomShape {
    Id id;          // ID стены или пола (производный от ID помещения)
    Id roomId;
    std::string name;
    bool floor = false;
    bool glass = false;
    bool column = false;
    TopoDS_Shape shape;
};
std::vector<RoomShape> buildRoomShapes(const Room& r);
}  // namespace f3d
