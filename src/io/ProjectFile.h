// Формат проекта Furni3D (*.furni3d) — ТЗ, разд. 13.
// JSON: версия схемы, миграция старых версий, проверка целостности при
// открытии, уникальные ID и явные ссылки. Производные детали не хранятся —
// они однозначно восстанавливаются генератором из исходных данных.
#pragma once
#include <QByteArray>
#include <QJsonObject>
#include <QString>

#include "furniture/Model.h"

namespace f3d {

constexpr int kSchemaVersion = 2;  // 2 — дерево ниш, методы конструирования
constexpr const char* kFormatName = "Furni3D project";
constexpr const char* kFileSuffix = "furni3d";

QJsonObject projectToJson(const Project& p);
// Изделие отдельно (для шаблонов): тот же формат, что внутри проекта
QJsonObject assemblyToJson(const Assembly& a);
Assembly assemblyFromJson(const QJsonObject& o, Diagnostics& diag);
// Чтение с миграцией; diag получает предупреждения о миграции и целостности.
bool projectFromJson(QJsonObject root, Project& out, Diagnostics& diag);

QByteArray serializeProject(const Project& p, bool compact = false);
bool deserializeProject(const QByteArray& data, Project& out, Diagnostics& diag);

bool saveProject(const Project& p, const QString& path, QString* error = nullptr);
bool loadProject(const QString& path, Project& out, Diagnostics& diag, QString* error = nullptr);

// Миграция документа до текущей схемы. Возвращает false, если версия новее программы.
bool migrateProjectJson(QJsonObject& root, Diagnostics& diag);

// Проверка целостности: уникальность ID, ссылки на материалы и кромки.
void validateProject(const Project& p, Diagnostics& diag);

// Сравнение версий проекта (исходные данные): список изменений для пользователя.
std::vector<std::string> compareProjects(const Project& before, const Project& after);

// История изменений с отменой/повтором — снимки исходных данных.
class History {
public:
    explicit History(int limit = 200) : limit_(limit) {}
    void reset(const Project& p);
    void commit(const Project& p, const std::string& label);  // после изменения
    bool canUndo() const { return pos_ > 0; }
    bool canRedo() const { return pos_ + 1 < int(states_.size()); }
    bool undo(Project& p);
    bool redo(Project& p);
    std::string undoLabel() const;
    std::string redoLabel() const;
    int size() const { return int(states_.size()); }
    bool isModified() const { return pos_ != savedPos_; }
    void markSaved() { savedPos_ = pos_; }

private:
    struct State { QByteArray data; std::string label; };
    std::vector<State> states_;
    int pos_ = -1, savedPos_ = -1, limit_;
};

}  // namespace f3d
