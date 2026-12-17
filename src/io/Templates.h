#pragma once
// Шаблоны изделий (этап 2, часть 5): изделие со всеми параметрами, ручными правками и своими
// деталями сохраняется в файл *.f3dtpl — это мини-проект того же формата (материалы, кромки,
// правила, одно изделие) с описанием шаблона. Библиотека — папка с такими файлами.
#include <QByteArray>
#include <QDateTime>
#include <QString>

#include <set>
#include <string>
#include <vector>

#include "furniture/Model.h"

namespace f3d {

constexpr const char* kTemplateSuffix = "f3dtpl";

struct AssemblyTemplate {
    std::string name;
    std::string description;
    std::string created;
    Project data;  // одно изделие + используемые материалы, кромки; правила проекта на момент сохранения
};

QByteArray templateToJson(const Project& prj, const Assembly& a, const std::string& name, const std::string& description = {});
bool templateFromJson(const QByteArray& bytes, AssemblyTemplate& out, Diagnostics& diag);

// Вставить шаблон в проект: новые ID изделия и своих деталей; материалы и кромки — по ID,
// иначе по названию, иначе добавляются в проект. Положение — (x, y). notes — что сделано.
Id insertTemplate(Project& prj, const AssemblyTemplate& t, double x, double y, std::vector<std::string>* notes = nullptr);
// Компоненты проекта, на которые ссылается изделие (ниши, короба ящиков, свои фасады)
std::set<Id> usedComponents(const Assembly& a);

QString defaultTemplatesDir();  // «Документы/Furni3D/Шаблоны»

struct TemplateInfo {
    QString path;
    std::string name, description;
    double W = 0, H = 0, D = 0;
    int parts = 0;
    QDateTime modified;
};
std::vector<TemplateInfo> listTemplates(const QString& dir);
bool saveTemplateFile(const QString& path, const QByteArray& data, QString* error = nullptr);

}  // namespace f3d
