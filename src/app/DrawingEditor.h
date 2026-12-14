#pragma once
// Чертёжный модуль: окно с листами чертежей проекта.
// Листы строятся из модели автоматически (виды, размеры, позиции, таблицы, штамп);
// поверх — ручные правки: сдвиг и скрытие элементов, свой текст. Всё хранится в проекте.
#include "drawing/AssemblyDrawing.h"

#include <QMainWindow>
#include <QWidget>

#include <functional>
#include <optional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QTableWidget;

namespace f3d {

class SceneController;

// Все листы в один PDF (каждая страница своего формата); pages — сколько листов вышло
QByteArray drawingsPdf(const Project& prj, const std::vector<GeneratedAssembly>& gen, const std::vector<DrawingSheetDef>& defs,
                       int* pages = nullptr);

// Холст листа: просмотр, выделение элементов, перетаскивание, скрытие, правка текста
class SheetCanvas : public QWidget {
    Q_OBJECT
public:
    explicit SheetCanvas(QWidget* parent = nullptr);
    void setSheet(const Sheet* s);
    void resetView();
    QString selected() const { return selected_; }
    void clearSelection();

signals:
    void moved(const QString& unit, double dx, double dy);     // мм бумаги
    void hideRequested(const QString& unit);
    void editTextRequested(const QString& key, const QString& current);
    void resetRequested(const QString& unit);
    void showHiddenRequested();
    void previewMove(const QString& unit, double dx, double dy);  // во время перетаскивания
    void selectionChanged(const QString& unit);

protected:
    void paintEvent(QPaintEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;

private:
    QTransform paperToWidget() const;
    QPointF toPaper(const QPointF& w) const;
    QString hit(const QPointF& paper, QString* fullKey = nullptr) const;
    const DText* textAt(const QPointF& paper) const;

    const Sheet* sheet_ = nullptr;
    double zoom_ = 1;
    QPointF pan_;
    QPointF lastMouse_, pressPaper_;
    QString selected_, hover_;
    bool dragging_ = false, panning_ = false, pressOnItem_ = false;
    QPointF dragDelta_;
};

class DrawingEditor : public QMainWindow {
    Q_OBJECT
public:
    DrawingEditor(SceneController* ctl, QWidget* parent = nullptr);
    void openSheetsFor(const QString& assemblyId);  // показать (или создать) сборочный чертёж изделия

private:
    void rebuildList();
    void rebuildSheet();
    void fillProps();
    int current() const;
    std::optional<DrawingSheetDef> currentDef() const;
    void commit(const DrawingSheetDef& d, const std::string& label);
    void addAssemblyDrawing();
    void addBlankSheet();
    void removeSheet();
    void styleDialog();
    void exportPdf();
    void printAll();
    void exportDxf();
    SheetContext contextFor(int index) const;
    BuiltSheet buildAt(int index, const DrawingSheetDef* overrideDef = nullptr) const;

    SceneController* ctl_;
    QListWidget* list_;
    SheetCanvas* canvas_;
    BuiltSheet built_;
    QString curId_;
    bool filling_ = false;
    // свойства листа
    QLineEdit* name_;
    QComboBox* paper_;
    QComboBox* orient_;
    QDoubleSpinBox* customW_;
    QDoubleSpinBox* customH_;
    QComboBox* scale_;
    QCheckBox* vFront_;
    QCheckBox* vFrontDoors_;
    QCheckBox* vSide_;
    QCheckBox* vTop_;
    QCheckBox* cSpec_;
    QCheckBox* cHw_;
    QTableWidget* title_;
    QLabel* warn_;
};

}  // namespace f3d
