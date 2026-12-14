#pragma once
// Окно «Фурнитура и крепёж»: каталог проекта — фильтр, правка параметров и шаблонов присадки,
// импорт/экспорт CSV, возврат стартовых позиций.
#include <QDialog>

#include "furniture/Model.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QTableWidget;

namespace f3d {

class SceneController;

class HardwareCatalogDialog : public QDialog {
    Q_OBJECT
public:
    HardwareCatalogDialog(SceneController* ctl, QWidget* parent = nullptr);

private:
    void fill();
    int currentIndex() const;
    bool editDef(HardwareDef& d, bool isNew);
    void commit(const std::vector<HardwareDef>& lib, const std::string& label);

    SceneController* ctl_;
    QComboBox* cat_;
    QComboBox* brand_;
    QLineEdit* search_;
    QTableWidget* table_;
    QLabel* status_;
};

}  // namespace f3d
