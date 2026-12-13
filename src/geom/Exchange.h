// Импорт/экспорт геометрии через OCCT (ТЗ, разд. 11):
// STEP, IGES, STL, OBJ, glTF/GLB, BREP — с проверкой масштаба и единиц.
// PDF/DXF/DWG — этап «Чертежи» (модуль 16), здесь не реализуются.
#pragma once
#include <string>

#include "ShapeBuilder.h"

namespace f3d {

enum class ExportFormat { STEP, IGES, STL, OBJ, GLTF, GLB, BREP };
const char* exportFormatName(ExportFormat f);
const char* exportFormatSuffix(ExportFormat f);

struct ExportResult {
    bool ok = false;
    std::string error;
    int parts = 0;
};

ExportResult exportScene(const Project& prj, const std::vector<PartShape>& shapes, const std::string& path, ExportFormat fmt);

struct ImportOptions {
    double scale = 0;  // 0 — определить автоматически по габариту (м/см/мм)
};

// Читает STEP/IGES/STL/OBJ/glTF/GLB/BREP. Возвращает объект для проекта (геометрия в BREP).
bool importFile(const std::string& path, ImportedObject& out, Diagnostics& diag, const ImportOptions& opt = {});

}  // namespace f3d
