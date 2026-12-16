#include "io/Examples.h"

#include "furniture/CabinetGenerator.h"
#include "furniture/Kitchen.h"
#include "furniture/Room.h"

namespace f3d {

static RoomOpening opening(OpeningKind k, int wall, double offset, double width, double height, double sill) {
    RoomOpening o;
    o.id = newId();
    o.kind = k;
    o.wall = wall;
    o.offset = offset;
    o.width = width;
    o.height = height;
    o.sill = sill;
    return o;
}

Project controlProjectA() {
    Project prj = makeDefaultProject();
    prj.info.name = "Контрольный проект A — шкаф";
    Room r = makeRectRoom(3000, 2600);
    r.name = "Спальня";
    r.openings.push_back(opening(OpeningKind::Door, 0, 300, 900, 2100, 0));
    r.openings.push_back(opening(OpeningKind::Window, 1, 700, 1200, 1400, 900));
    prj.rooms.push_back(r);
    Assembly a = makeDefaultCabinet(prj, "Шкаф 1800");
    a.placement.x = 600;
    a.placement.y = 2600 - 600;   // глубина 600 — спиной к дальней стене
    prj.assemblies.push_back(a);
    regenerateAll(prj);
    return prj;
}

Project controlProjectB() {
    Project prj = makeDefaultProject();
    prj.info.name = "Контрольный проект B — кухня";
    // Г-образное помещение 3600×3000 с вырезом 1200×1000 в дальнем правом углу
    Room r = makeLRoom(3600, 3000, 1200, 1000);
    r.name = "Кухня";
    r.openings.push_back(opening(OpeningKind::Window, 1, 900, 1000, 1400, 900));   // правая стена, над столешницей не мешает
    r.openings.push_back(opening(OpeningKind::Door, 4, 300, 900, 2100, 0));        // дальняя стена
    prj.rooms.push_back(r);
    const Room& room = prj.rooms[0];
    const KitchenStandard& s = prj.kitchenStandards[0];

    auto row = [&](const char* name, int wall) {
        Assembly a = makeKitchenRow(prj, name);
        double len = 0;
        kitchenRowAtWall(room, wall, s, a.placement, len);
        a.row.length = len;
        prj.assemblies.push_back(a);
        return a.id;
    };
    auto add = [&](const Id& rowId, KitchenModule k, double w) {
        Assembly m = makeKitchenModule(prj, k, w);
        addToRow(*prj.assembly(rowId), m);
        prj.assemblies.push_back(m);
        return prj.assemblies.back().id;
    };

    // ряд 1 — нижняя стена (3600): пенал, ящики, посудомойка, мойка, тумба, угловой (глухая часть в углу)
    const Id r1 = row("Ряд у окна", 0);
    const Id fridge = add(r1, KitchenModule::Fridge, 600);
    add(r1, KitchenModule::BaseDrawers, 400);
    add(r1, KitchenModule::Dishwasher, 600);
    add(r1, KitchenModule::Sink, 600);
    add(r1, KitchenModule::Base, 300);
    add(r1, KitchenModule::Corner, 1000);
    prj.assembly(r1)->row.baseStart = 100;   // зазор у стены: дверь пенала с ручкой открывается на 90°
    prj.assembly(r1)->row.wallStart = 700;   // навесные — правее пенала
    const Id w1 = add(r1, KitchenModule::Wall, 400);
    add(r1, KitchenModule::Wall, 600);
    add(r1, KitchenModule::WallDryer, 600);
    add(r1, KitchenModule::Wall, 300);
    add(r1, KitchenModule::WallCorner, 1000);

    // навесной рядом с пеналом — петли с другой стороны (иначе дверь упрётся в пенал)
    (void)fridge;
    for (const Id& id : {w1})
        for (auto& f : prj.assembly(id)->fronts) f.hinge = HingeSide::Right;

    // ряд 2 — левая стена (3000): начинается после углового модуля ряда 1 (глубина + свес столешницы)
    const Id r2 = row("Ряд у двери", 5);
    prj.assembly(r2)->row.baseStart = s.baseDepth + s.counterOverhang;
    prj.assembly(r2)->row.wallStart = s.baseDepth + s.counterOverhang;
    add(r2, KitchenModule::Oven, 600);
    add(r2, KitchenModule::Base, 600);
    add(r2, KitchenModule::BaseDrawers, 600);
    add(r2, KitchenModule::Filler, 0);
    add(r2, KitchenModule::WallHood, 600);
    add(r2, KitchenModule::Wall, 600);
    add(r2, KitchenModule::Wall, 600);
    regenerateAll(prj);
    return prj;
}

}  // namespace f3d
