// Помещение (этап 2, часть 3): стены, углы, проверки шкафов относительно комнаты
#include <QTemporaryDir>
#include <cmath>

#include "TestUtil.h"
#include "furniture/CabinetGenerator.h"
#include "furniture/Checks.h"
#include "furniture/Room.h"
#include "io/ProjectFile.h"

using namespace f3d;

int main() {
    // прямоугольная комната 4000 × 3000, стены 120 наружу
    {
        Room r = makeRectRoom(4000, 3000, 2700, 120);
        double w = 0, l = 0;
        CHECK(isRectRoom(r, &w, &l) && w == 4000 && l == 3000);
        CHECK_NEAR(signedArea(r), 12e6, 1e-6);
        auto walls = roomWalls(r);
        CHECK(walls.size() == 4);
        // передняя стена (вдоль X по y = 0) уходит наружу, в минус Y, и захватывает углы
        CHECK(walls[0].axisAligned);
        CHECK_NEAR(walls[0].box.lo[1], -120, 1e-9);
        CHECK_NEAR(walls[0].box.hi[1], 0, 1e-9);
        CHECK_NEAR(walls[0].box.lo[0], -120, 1e-9);
        CHECK_NEAR(walls[0].box.hi[0], 4120, 1e-9);
        CHECK_NEAR(walls[0].length, 4000, 1e-9);
        CHECK_NEAR(walls[1].box.lo[0], 4000, 1e-9);  // правая стена — снаружи от x = 4000
        CHECK_NEAR(walls[1].box.hi[0], 4120, 1e-9);
        // обход по часовой стрелке нормализуется — стены всё равно снаружи
        Room cw = r;
        std::reverse(cw.points.begin(), cw.points.end());
        auto w2 = roomWalls(cw);
        double minY = 1e300;
        for (const auto& x : w2) minY = std::min(minY, x.box.lo[1]);
        CHECK_NEAR(minY, -120, 1e-9);
    }
    // Г-образная комната: 6 стен, внутренний угол
    {
        Room r = makeLRoom(5000, 4000, 2000, 1500);
        CHECK(!isRectRoom(r));
        auto walls = roomWalls(r);
        CHECK(walls.size() == 6);
        CHECK_NEAR(signedArea(r), 5000.0 * 4000 - 2000.0 * 1500, 1e-6);
        for (const auto& w : walls) CHECK(w.axisAligned);
        // стена выреза (x = 3000, от y = 2500 до 4000) — снаружи комнаты, т. е. правее x = 3000
        bool found = false;
        for (const auto& w : walls)
            if (std::fabs(w.box.lo[0] - 3000) < 1e-9 && std::fabs(w.box.hi[0] - 3120) < 1e-9) found = true;
        CHECK(found);
    }
    // шкаф в комнате: у стены — без ошибок, в стене — ошибка, выше потолка — ошибка
    {
        Project prj = makeDefaultProject();
        prj.rooms.push_back(makeRectRoom(4000, 3000, 2700, 120));
        Assembly a = makeDefaultCabinet(prj);
        a.placement = {0, 3000 - 600, 0, 0};  // спиной к задней стене, в левом углу; фасады в комнату
        prj.assemblies.push_back(a);
        auto gen = regenerateAll(prj);
        Diagnostics d = runChecks(prj, gen);
        for (const auto& x : d.items) if (x.severity == Severity::Error) std::printf("  ОШИБКА: %s\n", x.message.c_str());
        CHECK(!d.hasErrors());
        CHECK(!d.hasCode("geom.external"));

        prj.assemblies[0].placement.y = 3000 - 500;  // заехал в стену на 100 мм
        gen = regenerateAll(prj);
        CHECK(runChecks(prj, gen).hasCode("geom.external"));

        prj.assemblies[0].placement.y = 3000 - 600;
        prj.rooms[0].height = 2300;  // потолок ниже шкафа
        gen = regenerateAll(prj);
        CHECK(runChecks(prj, gen).hasCode("room.ceiling"));
        prj.rooms[0].height = 2700;

    }
    // окна, двери, колонны
    {
        Project prj = makeDefaultProject();
        Room r = makeRectRoom(4000, 3000, 2700, 120);
        RoomOpening win;  // окно на задней стене (стена 3: от (4000,3000) к (0,3000)), 1000 мм от правого угла
        win.id = newId(); win.kind = OpeningKind::Window; win.wall = 2; win.offset = 1000; win.width = 1200; win.height = 1400; win.sill = 900;
        r.openings.push_back(win);
        RoomOpening door;  // дверь на левой стене (стена 4: от (0,3000) к (0,0)), 2000 от заднего угла
        door.id = newId(); door.kind = OpeningKind::Door; door.wall = 3; door.offset = 2000; door.width = 800; door.height = 2100; door.sill = 0;
        r.openings.push_back(door);
        RoomColumn col;
        col.id = newId(); col.x = 3600; col.y = 0; col.w = 400; col.d = 400;
        r.columns.push_back(col);
        prj.rooms.push_back(r);

        OpeningFrame f = openingFrame(r, win);
        CHECK(f.valid);
        CHECK_NEAR(f.hole.lo[0], 1800, 1e-6);  // окно: x от 3000−1200 = 1800 до 3000
        CHECK_NEAR(f.hole.hi[0], 3000, 1e-6);
        CHECK_NEAR(f.hole.lo[1], 3000, 1e-6);
        CHECK_NEAR(f.hole.hi[1], 3120, 1e-6);
        CHECK_NEAR(f.hole.lo[2], 900, 1e-6);
        CHECK_NEAR(f.clearance.lo[1], 2900, 1e-6);  // зона 100 мм перед окном

        // шкаф 1800 у задней стены справа (x 2200..4000) перекрывает окно; тумба 800 — нет
        Assembly a = makeDefaultCabinet(prj);
        a.placement = {2200, 3000 - 600, 0, 0};
        prj.assemblies.push_back(a);
        auto gen = regenerateAll(prj);
        Diagnostics d = runChecks(prj, gen);
        CHECK(d.hasCode("room.windowBlocked"));
        prj.assemblies[0].params.find("H")->formula = "800";
        prj.assemblies[0].params.find("W")->formula = "1700";
        gen = regenerateAll(prj);
        d = runChecks(prj, gen);
        CHECK(!d.hasCode("room.windowBlocked"));  // ниже подоконника

        // шкаф у левой стены напротив двери — загораживает
        prj.assemblies[0].params.find("H")->formula = "2000";
        prj.assemblies[0].placement = {0 + 619, 400, 0, 90};
        gen = regenerateAll(prj);
        d = runChecks(prj, gen);
        CHECK(d.hasCode("room.doorBlocked"));

        // колонна — препятствие
        prj.assemblies[0].placement = {3000, 100, 0, 0};
        prj.assemblies[0].params.find("W")->formula = "800";
        gen = regenerateAll(prj);
        d = runChecks(prj, gen);
        bool colHit = false;
        for (const auto& x : d.items) if (x.code == "geom.external" && x.message.find("Колонна") != std::string::npos) colHit = true;
        CHECK(colHit);

        // проём за пределами стены — ошибка данных
        Room bad = r;
        bad.openings[0].offset = 3500;
        Diagnostics vd;
        validateRoom(bad, vd);
        CHECK(vd.hasCode("room.opening"));
    }
    // сохранение и открытие
    {
        Project prj = makeDefaultProject();
        prj.rooms.push_back(makeLRoom(5000, 4000, 2000, 1500, 2600, 100));
        RoomOpening w; w.id = newId(); w.kind = OpeningKind::Door; w.wall = 1; w.offset = 300; w.width = 900; w.height = 2000; w.sill = 0;
        prj.rooms[0].openings.push_back(w);
        RoomColumn c; c.id = newId(); c.name = "Стояк"; c.x = 100; c.y = 100; c.w = 200; c.d = 200;
        prj.rooms[0].columns.push_back(c);
        QTemporaryDir tmp;
        const QString path = tmp.filePath("room.furni3d");
        CHECK(saveProject(prj, path));
        Project back;
        Diagnostics d;
        CHECK(loadProject(path, back, d));
        CHECK(back.rooms.size() == 1);
        CHECK(back.rooms[0].points == prj.rooms[0].points);
        CHECK(back.rooms[0].height == 2600 && back.rooms[0].thickness == 100);
        CHECK(back.rooms[0].id == prj.rooms[0].id);
        CHECK(back.rooms[0].locked);
        CHECK(back.rooms[0].openings.size() == 1 && back.rooms[0].openings[0].kind == OpeningKind::Door &&
              back.rooms[0].openings[0].width == 900);
        CHECK(back.rooms[0].columns.size() == 1 && back.rooms[0].columns[0].name == "Стояк");
    }
    // правка контура
    {
        Room r = makeRectRoom(4000, 3000, 2700, 120);
        CHECK_NEAR(wallLength(r, 0), 4000, 1e-9);
        for (int i = 0; i < 4; ++i) CHECK_NEAR(cornerAngle(r, i), 90, 1e-9);
        // длина передней стены 4500: правый передний угол уходит вправо, правая стена наклоняется
        CHECK(setWallLength(r, 0, 4500));
        CHECK_NEAR(r.points[1][0], 4500, 1e-9);
        CHECK(!isRectRoom(r));
        CHECK(contourValid(r));
        // угол 90° в точке 1 возвращает прямоугольную стену 1 (длина сохраняется)
        const double L1 = wallLength(r, 1);
        CHECK(setCornerAngle(r, 1, 90));
        CHECK_NEAR(r.points[2][0], 4500, 1e-6);
        CHECK_NEAR(wallLength(r, 1), L1, 1e-6);
        // сдвиг стены наружу на 200 — комната больше
        Room q = makeRectRoom(4000, 3000, 2700, 120);
        moveWall(q, 1, 200);  // правая стена
        double w = 0, l = 0;
        CHECK(isRectRoom(q, &w, &l) && std::fabs(w - 4200) < 1e-9 && std::fabs(l - 3000) < 1e-9);
        // угол посередине задней стены, затем вдавить его — получится «ниша»
        RoomOpening win;
        win.id = newId(); win.wall = 2; win.offset = 3000; win.width = 600;  // ближе к концу задней стены
        q.openings.push_back(win);
        CHECK(insertCorner(q, 2, 0.5));
        CHECK(q.points.size() == 5);
        CHECK(q.openings[0].wall == 3 && std::fabs(q.openings[0].offset - 900) < 1e-6);  // 3000 − 2100
        CHECK(removeCorner(q, 3));
        CHECK(q.points.size() == 4);
        CHECK(q.openings[0].wall == 2 && std::fabs(q.openings[0].offset - 3000) < 1e-6);
        // самопересечение отклоняется
        Room bad = makeRectRoom(4000, 3000);
        moveCorner(bad, 2, 2000, -1000);  // задний правый угол — за переднюю стену: стены пересекаются
        std::string why;
        CHECK(!contourValid(bad, &why));
        CHECK(!why.empty());
        CHECK(!setWallLength(bad, 0, 5));  // слишком короткая
    }
    return testResult("test_room");
}
