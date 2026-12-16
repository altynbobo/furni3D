// Операции над деревом ниш изделия — единые для панели свойств, 3D-вида и шаблонов.
// Все функции меняют только данные (Assembly::root / fronts); пересчёт деталей делает генератор.
#pragma once
#include "Model.h"

namespace f3d {

// Разделить лист-нишу на parts частей по оси (стойками X или полками Z). Новые ниши — «остаток».
// at > 0: две части, первая — at мм в свету (для «панели в точке щелчка»).
bool splitZone(Zone& root, const Id& zid, SplitAxis axis, int parts, double at = -1, bool adjustable = false);
// Полки: лист делится по Z на count+1 ниш съёмными полками (count = 0 — по шагу метода, нужен availZ)
bool makeShelves(Zone& root, const Id& zid, int count, bool adjustable = true);
// Ящики: лист делится по Z на count ниш без панелей, в каждой — ящик (count = 1 — сама ниша становится ящиком)
bool makeDrawers(Zone& root, const Id& zid, int count);
// Наполнение листа
bool setFill(Zone& root, const Id& zid, ZoneFill fill);
// Очистить нишу: убрать всё внутри (станет пустым листом)
bool clearZone(Zone& root, const Id& zid);
// Убрать разделитель k ниши zid. Соседние ниши сливаются, если хотя бы одна из них пустая.
// Иначе — false и причина в why.
bool removeDivider(Zone& root, const Id& zid, int k, std::string* why = nullptr);
// Размер дочерней ниши (по её ID)
bool setZoneSize(Zone& root, const Id& childId, ZoneSize sz);
bool setDivider(Zone& root, const Id& zid, int k, const Divider& d);

// Все ID ниш поддерева (включая саму)
std::vector<Id> zoneIds(const Zone& z);
// Убрать из фасадов ссылки на несуществующие ниши; пустые фасады удалить
void pruneFronts(Assembly& a);
// Дверь/откидной фасад на нише (фасады ящиков не считаются) или nullptr
const Front* frontOf(const Assembly& a, const Id& zid);
// Фасад ящика ниши (запись со свойствами) или nullptr — тогда фасад ящика по умолчанию
const Front* drawerFrontOf(const Assembly& a, const Id& zid);
// Двери/откидные, закрывающие нишу (сама ниша или её предок в фасаде) — для внутренних ящиков
bool coveredByDoor(const Assembly& a, const Id& zid);

// Размеры участков: доступная длина в свету → длины участков (мм). Ошибка — в why.
std::vector<double> resolveSizes(const std::vector<ZoneSize>& sizes, double avail, std::string* why = nullptr);

}  // namespace f3d
