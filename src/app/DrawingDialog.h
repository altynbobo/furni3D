#pragma once
// Окно чертежа детали: просмотр листа (колесо — масштаб, перетаскивание — сдвиг),
// печать, сохранение в PDF и DXF.
#include "drawing/PartDrawing.h"

#include <QDialog>
#include <QWidget>

class QLabel;
class QPainter;
class QPushButton;

namespace f3d {

// Рисует лист (мм бумаги, ось Y вверх) в прямоугольник устройства
void paintSheet(QPainter& p, const Sheet& s, const QRectF& target);

class SheetView : public QWidget {
    Q_OBJECT
public:
    explicit SheetView(QWidget* parent = nullptr);
    void setSheet(const Sheet* s);
    void resetView();

protected:
    void paintEvent(QPaintEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;

private:
    const Sheet* sheet_ = nullptr;
    double zoom_ = 1;
    QPointF pan_;
    QPointF lastMouse_;
};

class DrawingDialog : public QDialog {
    Q_OBJECT
public:
    DrawingDialog(PartDrawing d, const QString& baseName, QWidget* parent = nullptr);

private:
    void showSheet(int i);
    void print();
    void savePdf();
    void saveDxf();

    PartDrawing d_;
    QString baseName_;
    int cur_ = 0;
    SheetView* view_;
    QLabel* sheetLabel_;
    QPushButton* prev_;
    QPushButton* next_;
};

}  // namespace f3d
