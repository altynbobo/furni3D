#pragma once
// Библиотека компонентов (как библиотека Базиса): любая модель — изделие, модуль кухни, короб ящика, наполнение ниши,
// фасад — хранится в общей папке «Документы/Furni3D/Библиотека» файлом *.f3dmod (подпапки — группы) и вставляется
// по месту установки: в помещение, в ряд кухни, в нишу, в ящик (короб), на фасад. Стандартные модули и примеры —
// такие же файлы: их можно менять и удалять. Формат — шаблон изделия (Templates.h) с разделом "module":
// группа, место установки, описание, превью. Старая папка «Модули» переносится сюда при первом запуске.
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
    ComponentMount mount = ComponentMount::Room;   // куда встаёт
    double W = 0, H = 0, D = 0;                 // размеры при сохранении
    double wMin = 0, wMax = 0;                  // допустимая ширина
    int panels = 0;                             // своих панелей
    bool standard = false;                      // из набора стандартных модулей
    QByteArray preview;                         // PNG, вид спереди
};

QString defaultModulesDir();
QString moduleLineGroup(KitchenModule k);       // «Нижние», «Навесные», «Пеналы», «Изделия»
QString mountGroup(ComponentMount m, KitchenModule k);   // группа по умолчанию: «Ящики», «Фасады», «Наполнение ниш», линия модуля
ComponentMount mountOf(const Assembly& a);       // свободная модель — своё место; модуль кухни — ряд; иначе — помещение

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

// Компонент для ниши, ящика или фасада: определение добавляется в проект (материалы — как у шаблона).
// Тот же файл библиотеки, уже взятый в проект, не дублируется. Возвращает id определения.
Id importComponent(Project& prj, const AssemblyTemplate& t, const std::string& libFile, std::vector<std::string>* notes = nullptr);
// Обновить определения проекта из файлов библиотеки (исправили в библиотеке — обновились все вставки)
// Связанные вставки изделий (перетаскивание из библиотеки с Shift): копии одного определения.
std::string linkSignature(const Assembly& a);   // тело без своего у копии (имя, место, W×H×D…)
// сделать изделие связанной вставкой: определение по файлу библиотеки (одно на файл) или новое из самого изделия
Id linkAssembly(Project& prj, const Id& asmId, const std::string& libFile, const std::string& description = {});
// правка копии → в определение и во все копии; правка определения (редактор компонента) → во все копии
int syncLinked(Project& prj, std::vector<std::string>* notes = nullptr);
void unlinkAssembly(Project& prj, const Id& asmId);
int linkedCount(const Project& prj, const Id& defId);
int updateComponentsFromLibrary(Project& prj, std::vector<std::string>* notes = nullptr);

// Примеры компонентов для библиотеки (группа, тело): ящики, наполнение ниш, рамочный фасад, стеллаж
std::vector<std::pair<std::string, Assembly>> exampleComponents(const Project& prj);

// Пустой модуль: корпус без наполнения и фасадов — дальше ниши и свои панели. line: 0 — нижний, 1 — навесной, 2 — пенал
Assembly makeEmptyModule(const Project& prj, int line, double width, const std::string& name = {});

// Высота и глубина модуля по стандарту кухни (или свои moduleH/moduleD) — для превью и сохранения вне ряда
void applyStandardSize(const Project& prj, Assembly& a);

// Записать стандартные модули в папку, если их там ещё нет (один раз). preview — картинка модуля (может быть пустым).
int seedStandardModules(const QString& dir, const Project& prj,
                        const std::function<QByteArray(const Project&, const Assembly&)>& preview);
int seedExampleComponents(const QString& dir, const Project& prj,
                          const std::function<QByteArray(const Project&, const Assembly&)>& preview);

}  // namespace f3d
