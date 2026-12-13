// Furni3D — стабильные идентификаторы объектов (ТЗ, разд. 6 и 13).
// ID не зависит от названия объекта. Для деталей, порождаемых правилами,
// ID выводится детерминированно из ID сборки и роли детали, поэтому после
// пересчёта (например, смены ширины шкафа) та же деталь сохраняет свой ID.
#pragma once
#include <string>

namespace f3d {

using Id = std::string;  // формат UUID: xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx

// Новый случайный ID (UUID v4).
Id newId();

// Детерминированный ID из пространства имён и ключа (UUID-подобный, версия 5-го вида).
Id derivedId(const Id& ns, const std::string& key);

bool isValidId(const std::string& s);

}  // namespace f3d
