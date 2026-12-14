// Правая панель: контекстные свойства выбранного объекта (ТЗ, разд. 8).
// Шкаф — параметры и формулы, материалы, кромки, размещение; деталь —
// размеры, заготовка, кромка, операции; импорт — размещение.
#pragma once
#include <QWidget>

#include "SceneController.h"

class QVBoxLayout;
class QScrollArea;

namespace f3d {

class PropertyPanel : public QWidget {
    Q_OBJECT
public:
    PropertyPanel(SceneController* ctl, QWidget* parent = nullptr);
    void showObject(const QString& id);
    const QString& currentId() const { return id_; }
    void guardWheel();  // колесо мыши не меняет значения полей без фокуса

signals:
    void selectRequested(const QString& id);
    void focusRequested(const QString& id);
    void toggleOperationsRequested();
    void drawingRequested(const QString& partId);

private:
    void clear();
    void buildProject();
    void buildAssembly(const Assembly& a);
    void buildPart(const Part& p, const GeneratedAssembly& g);
    void buildImported(const ImportedObject& o);
    QWidget* placementEditor(const Id& id, const Placement& pl, bool locked);

    SceneController* ctl_;
    QString id_;
    QScrollArea* scroll_;
    QWidget* body_ = nullptr;
    QVBoxLayout* lay_ = nullptr;
};

}  // namespace f3d
