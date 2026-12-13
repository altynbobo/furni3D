// Помещение (этап 2, часть 3): стены, углы, проверки шкафов относительно комнаты
#include <QTemporaryDir>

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
    // сохранение и открытие
    {
        Project prj = makeDefaultProject();
        prj.rooms.push_back(makeLRoom(5000, 4000, 2000, 1500, 2600, 100));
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
    }
    return testResult("test_room");
}
