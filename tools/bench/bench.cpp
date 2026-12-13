// Замеры производительности технического прототипа (ТЗ, разд. 15, этап 1:
// «подтверждённая архитектура и измерения производительности»).
// Запуск: furni3d_bench [файл_отчёта.md]
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Builder.hxx>
#include <OSD_Parallel.hxx>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QThread>
#include <Standard_Version.hxx>
#include <TopoDS_Compound.hxx>
#include <chrono>
#include <cstdio>
#include <functional>
#include <string>

#include "furniture/CabinetGenerator.h"
#include "furniture/Checks.h"
#include "geom/Exchange.h"
#include "geom/ShapeBuilder.h"
#include "io/ProjectFile.h"
#include "io/Specification.h"

using namespace f3d;

static double ms(const std::function<void()>& f) {
    auto t0 = std::chrono::steady_clock::now();
    f();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

static Project makeScene(int n) {
    Project prj = makeDefaultProject();
    for (int i = 0; i < n; ++i) {
        Assembly a = makeDefaultCabinet(prj, "Шкаф " + std::to_string(i + 1));
        a.placement.x = (i % 10) * 1900.0;
        a.placement.y = (i / 10) * 1500.0;
        prj.assemblies.push_back(std::move(a));
    }
    return prj;
}

int main(int argc, char** argv) {
    std::string out;
    auto line = [&](const std::string& s) { out += s + "\n"; std::printf("%s\n", s.c_str()); std::fflush(stdout); };
    char buf[512];

    line("# Furni3D — замеры технического прототипа");
    line("");
    std::snprintf(buf, sizeof buf, "- ОС: %s, ядер: %d", QSysInfo::prettyProductName().toStdString().c_str(),
                  QThread::idealThreadCount());
    line(buf);
    line(std::string("- OCCT: ") + OCC_VERSION_COMPLETE + ", Qt: " + qVersion());
    line("- Изделие: контрольный шкаф ТЗ 1800×2400×600, 3 секции, 2 ящика, полки, петли, присадка");
    line("");
    line("| Шкафов | Деталей | Операций | Пересчёт правил, мс | Тела без присадки, мс | Тела с присадкой, мс | "
         "Сетка, мс | Проверки, мс | Спецификация, мс | Сохранение, мс | Открытие, мс | Файл, КБ |");
    line("|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|");

    QTemporaryDir tmp;
    for (int n : {1, 10, 50, 200}) {
        Project prj = makeScene(n);
        std::vector<GeneratedAssembly> gen;
        const double tGen = ms([&] { gen = regenerateAll(prj); });
        size_t parts = 0, ops = 0;
        for (const auto& g : gen) {
            parts += g.parts.size();
            for (const auto& p : g.parts) ops += p.ops.size();
        }
        std::vector<PartShape> plain, full;
        const double tPlain = ms([&] { plain = buildShapes(prj, gen, {false, true}); });
        const double tFull = ms([&] { full = buildShapes(prj, gen, {true, true}); });
        const double tMesh = ms([&] {
            OSD_Parallel::For(0, int(full.size()), [&](int i) { meshShape(full[i].shape, 0.5, 0.5); });
        });
        const double tChk = ms([&] { runChecks(prj, gen); });
        const double tSpec = ms([&] { specificationCsv(prj, gen); });
        const QString path = tmp.filePath(QString("scene%1.furni3d").arg(n));
        const double tSave = ms([&] { saveProject(prj, path); });
        Project back;
        Diagnostics d;
        const double tLoad = ms([&] { loadProject(path, back, d); });
        std::snprintf(buf, sizeof buf, "| %d | %zu | %zu | %.1f | %.1f | %.1f | %.1f | %.1f | %.1f | %.1f | %.1f | %.1f |", n, parts,
                      ops, tGen, tPlain, tFull, tMesh, tChk, tSpec, tSave, tLoad, QFileInfo(path).size() / 1024.0);
        line(buf);
    }

    line("");
    line("## Интерактивный пересчёт одного изделия (изменение ширины)");
    {
        Project prj = makeScene(50);
        auto gen = regenerateAll(prj);
        Assembly& a = prj.assemblies[0];
        double total = 0;
        const int reps = 20;
        for (int i = 0; i < reps; ++i) {
            a.params.find("W")->formula = std::to_string(1600 + 40 * i);
            total += ms([&] {
                GeneratedAssembly g = generateCabinet(prj, a);
                std::vector<GeneratedAssembly> one{g};
                auto s = buildShapes(prj, one, {true, true});
                for (auto& x : s) meshShape(x.shape, 0.5, 0.5);
            });
        }
        std::snprintf(buf, sizeof buf, "Сцена 50 шкафов, пересчёт + тела с присадкой + сетка одного шкафа: %.1f мс в среднем (%d замеров)",
                      total / reps, reps);
        line(buf);
    }

    line("");
    line("## Экспорт (10 шкафов, с присадкой)");
    line("| Формат | Время, мс | Размер, КБ |");
    line("|---|---:|---:|");
    {
        Project prj = makeScene(10);
        auto gen = regenerateAll(prj);
        auto shapes = buildShapes(prj, gen, {true, true});
        for (ExportFormat f : {ExportFormat::STEP, ExportFormat::IGES, ExportFormat::STL, ExportFormat::OBJ, ExportFormat::GLB,
                               ExportFormat::BREP}) {
            const QString p = tmp.filePath(QString("scene.") + exportFormatSuffix(f));
            ExportResult r;
            const double t = ms([&] { r = exportScene(prj, shapes, p.toStdString(), f); });
            std::snprintf(buf, sizeof buf, "| %s | %.0f | %.0f |", exportFormatName(f), t, r.ok ? QFileInfo(p).size() / 1024.0 : -1.0);
            line(buf);
        }
    }

    if (argc > 1) {
        QFile f(QString::fromLocal8Bit(argv[1]));
        if (f.open(QIODevice::WriteOnly)) f.write(QByteArray::fromStdString(out));
    }
    return 0;
}
