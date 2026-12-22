#pragma once
// Окно «Подложки»: фото или эскиз заказчика на пол или стену — положение, ширина, поворот, прозрачность,
// калибровка по двум точкам с известным расстоянием. Окно не модальное: рисовать можно, не закрывая его.
#include <QDialog>

#include "furniture/Model.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSlider;

namespace f3d {

class SceneController;
class OcctView;

class UnderlayDialog : public QDialog {
    Q_OBJECT
public:
    UnderlayDialog(SceneController* ctl, OcctView* view, QWidget* parent = nullptr);
    void refresh();   // после изменения проекта

private:
    void addImage();
    void loadCurrent();
    void apply(const QString& label = {});
    const Underlay* current() const;

    SceneController* ctl_;
    OcctView* view_;
    QListWidget* list_ = nullptr;
    QLineEdit* name_ = nullptr;
    QComboBox* plane_ = nullptr;
    QDoubleSpinBox *x_ = nullptr, *y_ = nullptr, *z_ = nullptr, *w_ = nullptr, *rot_ = nullptr;
    QSlider* op_ = nullptr;
    QCheckBox* vis_ = nullptr;
    QLabel* info_ = nullptr;
    QPushButton *calib_ = nullptr, *del_ = nullptr;
    QWidget* editor_ = nullptr;
    bool loading_ = false;
    QString curId_;
};

}  // namespace f3d
