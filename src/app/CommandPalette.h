// Командный поиск инструментов и действий (ТЗ, разд. 8) — Ctrl+K.
#pragma once
#include <QDialog>
#include <QList>

class QLineEdit;
class QListWidget;
class QAction;

namespace f3d {

class CommandPalette : public QDialog {
    Q_OBJECT
public:
    CommandPalette(const QList<QAction*>& actions, QWidget* parent);

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    void refilter(const QString& text);
    void runCurrent();
    QList<QAction*> actions_;
    QLineEdit* edit_;
    QListWidget* list_;
};

}  // namespace f3d
