// Главное окно (ТЗ, разд. 8): верхнее меню, дерево проекта слева, 3D в
// центре, контекстные свойства справа, журнал и строка состояния снизу.
// Панели перетаскиваются и скрываются; раскладка сохраняется.
#pragma once
#include <functional>
#include <QMainWindow>
#include <QTimer>

#include "OcctView.h"
#include "SceneController.h"
#include "geom/Exchange.h"

class QTreeWidget;
class QTreeWidgetItem;
class QTableWidget;
class QLineEdit;
class QLabel;
class QComboBox;
class QDoubleSpinBox;
class QActionGroup;
class QToolBar;
class QToolButton;

namespace f3d {

class PropertyPanel;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    bool openFile(const QString& path);
    // Служебная проверка рендера: изображения всех уровней качества в папку, затем выход
    void runRenderTest(const QString& dir);

protected:
    void closeEvent(QCloseEvent* e) override;

private:
    void mateDialog(const DimPick& a, const DimPick& b);   // смещение для связи «точка к точке»
    void updateFrontAnims();
    void updateZoneViews();
    void updateEdgeStrips();
    void hideSelection();
    // библиотека модулей
    QString modulesDir();
    class LibraryPanel* libPanel_ = nullptr;
    QString zoneSelAsm_, zoneSelId_;   // ниша, выбранная в панели/режиме «Ниши» — место для компонента
    void currentRow(Id& rowId, Id& after) const;
    void insertModuleFile(const QString& path, double width);
    void insertFromLibrary(const QString& path);   // двойной щелчок в панели библиотеки
    void libraryDrop(const QString& path, const QString& owner, double x, double y, double z, bool hit, bool shift);
    // библиотека компонентов: mountFilter < 0 — все; asmId/target — куда ставить (ниша, фасад); пусто — по выбору
    void moduleLibraryDialog(int mountFilter = -1, const QString& asmId = {}, const QString& target = {});
    void newComponentDialog();
    void copyPartDialog(const QString& partId);
    void updateResizeHandles();
    // компонент проекта → на место: ниша (target — ниша), короб ящика / фасад (target — фасад, ниша ящика или деталь)
    bool placeComponent(const Id& defId, ComponentMount mount, const QString& asmId, const QString& target);
    void saveToModuleLibrary(const QString& asmId);
    void emptyModuleDialog();
    void isolateSelection();                                // кромка в 3D (если включена)
    bool showEdges_ = false;
    void kitchenRowDialog();                                // ряд кухни у стены помещения
    void kitchenStandardsDialog();                          // стандарты кухни (свои размеры)
    void addKitchenModuleUI(KitchenModule kind);            // модуль в выбранный ряд (после выбранного модуля)                                 // ниши всех изделий для режима «Ниши»
    void zoneMenu(const QString& asmId, const QString& zoneId, const QPoint& at, double ax, double az);
    void insertPanelAt(const QString& asmId, const QString& zoneId, bool vertical, double ax, double az);                                // оси петель и выдвижение ящиков — по текущей модели
    void buildActions();
    void buildDocks();
    void buildStatusBar();
    void rebuildTree();
    void rebuildJournal();
    void rebuildLibrary();
    void selectId(const QString& id, bool fromView);
    void applyFilter(const QString& text);
    void updateTitle();
    void updateUndoActions();
    void setMode(WorkMode m);
    std::vector<Id> targets() const;   // выбранные изделия/объекты для команд правки

    bool maybeSave();
    void newProject();
    void openDialog();
    bool saveProjectAs();
    bool saveProjectFile();
    void importGeometry();
    void exportGeometry(ExportFormat f);
    void exportSpecification();
    void showPartDrawing(const QString& id);
    void showAssemblyDrawing(const QString& id);
    void updateModelDims();
    void saveAsTemplate(const QString& asmId);
    void templateLibrary();
    void exportArchive();
    void openArchive();
    class DrawingEditor* drawingEditor_ = nullptr;
    void exportHardware();
    void exportImage();
    void saveCamera();
    void runChecks();
    void showPerformance();
    void showAbout();
    void autosave();
    QString autosavePath() const;
    void addRecent(const QString& path);

    SceneController* ctl_;
    OcctView* view_;
    PropertyPanel* props_;
    QTreeWidget* tree_;
    QLineEdit* search_;
    QTreeWidget* journal_;
    QTreeWidget* changes_;
    QTableWidget* matTable_;
    QTableWidget* edgeTable_;
    QTableWidget* ruleTable_;
    QLabel* coordLabel_;
    QLabel* stateLabel_;
    QLabel* diagLabel_;
    QLabel* docsLabel_;
    QToolButton* snapBtn_ = nullptr;
    QToolButton* gridBtn_ = nullptr;
    QAction* actSnap_ = nullptr;
    QAction* actGrid_ = nullptr;
    QList<QAction*> viewActions_;
    QActionGroup* viewGroup_ = nullptr;
    QActionGroup* guideGroup_ = nullptr;
    void onGuidePicked(int tool, int plane, double x, double y, double z, const QString& picked);
    void onGuideTyped(int tool, int plane, double value);
    void addRoomDialog(bool lShape);
    double gridStep_ = 10;
    void updateSnapButtons();
    QToolBar* renderBar_;
    QComboBox* qualityBox_;
    QDoubleSpinBox* exposureBox_;
    QActionGroup* modeGroup_;
    QAction *actUndo_, *actRedo_, *actShowOps_, *actDark_, *act2D_, *act3D_, *actRender_;
    QMenu* camerasMenu_;
    QMenu* recentMenu_;
    QString selected_;
    QString drawTarget_;   // изделие, в которое рисуются панели (пусто — первое нарисованное создаст новое)
    QAction *actDrawPanel_ = nullptr, *actDrawOpening_ = nullptr;
    QAction* actOrient_[3] = {nullptr, nullptr, nullptr};
    void startDraw(int tool);
    void showRadialMenu();          // меню у курсора (S)
    void shapeOfSelection();        // «Форма…» выбранной детали
    std::function<void()> lastRadial_;
    QString lastRadialText_;
    class UnderlayDialog* underlayDlg_ = nullptr;   // 0 — выход, 1 — по углам, 2 — в проём
    QString selectedAssembly() const;
    bool updating_ = false;
    bool firstShapes_ = true;
    QTimer autosaveTimer_;
    std::vector<Assembly> clipAsms_;          // буфер копирования
    std::vector<ImportedObject> clipObjs_;
};

}  // namespace f3d
