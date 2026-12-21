#pragma once
// Боковая панель библиотеки: плитки модулей и компонентов с превью, поиск, группы.
// Перетащите плитку в 3D: изделие встаёт на пол (или в ряд кухни под курсором), компонент — в нишу, ящик или фасад
// под курсором. С Shift — связанная копия: правка одной меняет все. Двойной щелчок — вставка как из окна библиотеки.
#include <QWidget>

#include "io/ModuleLibrary.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;

namespace f3d {

class LibraryPanel : public QWidget {
    Q_OBJECT
public:
    explicit LibraryPanel(QWidget* parent = nullptr);
    void setDir(const QString& dir);
    void reload();

signals:
    void insertRequested(const QString& path);   // двойной щелчок
    void manageRequested();                       // «Управление…» — окно библиотеки

private:
    void refill();

    QString dir_;
    std::vector<ModuleInfo> mods_;
    QLineEdit* search_ = nullptr;
    QComboBox* group_ = nullptr;
    QListWidget* list_ = nullptr;
    QLabel* info_ = nullptr;
};

}  // namespace f3d
