#pragma once
// Библиотека модулей (как в Базисе): модуль, собранный из корпуса, ниш и своих панелей с формулами,
// сохраняется в общую папку «Документы/Furni3D/Модули» файлом *.f3dmod и вставляется в ряд кухни
// или в помещение. Стандартные модули — такие же файлы группы «Стандартные»: их можно менять и удалять.
// Формат — шаблон изделия (Templates.h) с разделом "module": группа, описание, превью.
#include <QByteArray>
#include <QString>

#include <functional>
#include <string>
#include <vector>

#include "furniture/Model.h"
#include "io/Templates.h"

namespace f3d {

constexpr const char* kModuleSuffix = "f3dmod";

struct ModuleInfo {
    QString path;
    std::string name, group, description;
    KitchenModule kind = KitchenModule::None;   // тип (линия: нижний, навесной, пенал); None — обычное изделие
    double W = 0, H = 0, D = 0;                 // размеры при сохранении
    double wMin = 0, wMax = 0;                  // допустимая ширина
    int panels = 0;                             // своих панелей
    bool standard = false;                      // из набора стандартных модулей
    QByteArray preview;                         // PNG, вид спереди
};

QString defaultModulesDir();
QString moduleLineGroup(KitchenModule k);       // «Нижние», «Навесные», «Пеналы», «Изделия»

QByteArray moduleToJson(const Project& prj, const Assembly& a, const std::string& name, const std::string& group,
                        const std::string& description, const QByteArray& previewPng, bool standard = false);
bool moduleFromJson(const QByteArray& bytes, AssemblyTemplate& out, ModuleInfo* info, Diagnostics& diag);
bool loadModule(const QString& path, AssemblyTemplate& out, ModuleInfo* info, Diagnostics& diag);
std::vector<ModuleInfo> listModules(const QString& dir);   // по группам, внутри — по имени
QString moduleFileName(const QString& dir, const std::string& group, const std::string& name);

// Вставить модуль: width > 0 — своя ширина (в пределах модуля). rowId — в ряд кухни после after
// (пусто — в конец своей линии); без ряда — в помещение в точку (x, y). Возвращает id нового изделия.
Id insertModule(Project& prj, const AssemblyTemplate& t, double width, const Id& rowId, const Id& after, double x, double y,
                std::vector<std::string>* notes = nullptr);

// Пустой модуль: корпус без наполнения и фасадов — дальше ниши и свои панели. line: 0 — нижний, 1 — навесной, 2 — пенал
Assembly makeEmptyModule(const Project& prj, int line, double width, const std::string& name = {});

// Высота и глубина модуля по стандарту кухни (или свои moduleH/moduleD) — для превью и сохранения вне ряда
void applyStandardSize(const Project& prj, Assembly& a);

// Записать стандартные модули в папку, если их там ещё нет (один раз). preview — картинка модуля (может быть пустым).
int seedStandardModules(const QString& dir, const Project& prj,
                        const std::function<QByteArray(const Project&, const Assembly&)>& preview);

}  // namespace f3d
