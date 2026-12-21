#pragma once
// Диалог «Форма детали»: углы (прямой, радиус, фаска, вырез) и дуги сторон с живым предпросмотром,
// готовые формы одним щелчком (скруглить всё, полукруглая полка, вырез под цоколь).
#include <QDialog>

#include "furniture/Model.h"

class QComboBox;
class QDoubleSpinBox;
class QLabel;

namespace f3d {

class ContourPreview;

class ContourDialog : public QDialog {
    Q_OBJECT
public:
    ContourDialog(const QString& partName, double length, double width, const PartContour& cur, const std::array<bool, 4>& edged,
                  QWidget* parent = nullptr);
    PartContour contour() const;

private:
    void set(const PartContour& c);
    void refresh();

    double L_, W_;
    std::array<bool, 4> edged_{};
    std::array<QComboBox*, 4> kind_{};
    std::array<QDoubleSpinBox*, 4> a_{}, b_{}, bulge_{};
    ContourPreview* preview_ = nullptr;
    QLabel* info_ = nullptr;
    bool loading_ = false;
};

}  // namespace f3d
