#pragma once
// Столярные соединения пересечением: «закрывает» (обрезка), ус 45°, вполдерева, шип-паз.
// Работают по фактической геометрии деталей после связей, до крепежа; меняют размеры, скосы торцов и пазы.
#include "furniture/Model.h"

namespace f3d {

void applyCarpentry(const Assembly& a, GeneratedAssembly& g);

}  // namespace f3d
