// Правая панель: контекстные свойства выбранного объекта (ТЗ, разд. 8).
// Шкаф — параметры и формулы, материалы, кромки, размещение; деталь —
// размеры, заготовка, кромка, операции; импорт — размещение.
#pragma once
#include <algorithm>
#include <QWidget>
#include <functional>

#include "SceneController.h"

class QFormLayout;
class QComboBox;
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
    // выбранная ниша изделия (из 3D или дерева ниш)
    void setZone(const QString& asmId, const QString& zoneId, bool add = false);   // add — добавить к выбору (общий фасад)
    int zoneCount() const { return std::max<int>(1, int(zoneMulti_.size())); }
    const QString& zone() const { return zone_; }

signals:
    void selectRequested(const QString& id);
    void focusRequested(const QString& id);
    void toggleOperationsRequested();
    void drawingRequested(const QString& partId);
    void zoneSelected(const QString& asmId, const QString& zoneId);
    // выбрать компонент из библиотеки для места: в нишу (target — ниша), короб ящика / фасад (target — фасад или ниша ящика)
    void libraryPickRequested(int mount, const QString& asmId, const QString& targetId);
    void saveToLibraryRequested(const QString& asmId);

private:
    void clear();
    void buildProject();
    void buildAssembly(const Assembly& a);
    void buildPart(const Part& p, const GeneratedAssembly& g);
    void buildImported(const ImportedObject& o);
    void buildZones(const Assembly& a);
    void buildMethod(const Assembly& a);
    void buildCarpentry(const Assembly& a);
    void buildKitchenRow(const Assembly& a);
    void buildKitchenModule(const Assembly& a);
    void buildComponentSection(const Assembly& a);
    void componentInfo(const ComponentDef& d, QFormLayout* f);
    void useRows(const ComponentDef& d, const std::map<std::string, std::string>& cur, const std::array<double, 3>* offset, QFormLayout* f,
                 bool locked, std::function<void(std::map<std::string, std::string>, std::array<double, 3>)> apply);
    // фурнитура компонента «по схеме»: позиция каталога для каждого слота (выбор при вставке)
    void hwChoiceRows(const Assembly& body, const std::map<std::string, Id>& choice, QFormLayout* f, bool locked,
                      std::function<void(std::map<std::string, Id>)> apply);
    // выбор своей конструкции (короб ящика, фасад, наполнение ниши) из компонентов проекта
    QComboBox* componentCombo(ComponentMount mount, const Id& current, const QString& builtinText, bool locked);
    void buildFrontEditor(const Assembly& a, const Front& f, ::QFormLayout* ff);
    QWidget* placementEditor(const Id& id, const Placement& pl, bool locked);

    SceneController* ctl_;
    QString id_;
    QScrollArea* scroll_;
    int pendingScroll_ = -1;
    QWidget* body_ = nullptr;
    QVBoxLayout* lay_ = nullptr;
    QString zoneAsm_, zone_;
    QStringList zoneMulti_;
};
bool editMethodDialog(QWidget* parent, ConstructionMethod& m, const Project& prj);

}  // namespace f3d
