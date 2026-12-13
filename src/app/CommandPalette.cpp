#include "CommandPalette.h"

#include <QAction>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QVBoxLayout>

namespace f3d {

CommandPalette::CommandPalette(const QList<QAction*>& actions, QWidget* parent) : QDialog(parent), actions_(actions) {
    setWindowTitle("Поиск команд");
    setWindowFlag(Qt::FramelessWindowHint);
    resize(520, 380);
    auto* l = new QVBoxLayout(this);
    edit_ = new QLineEdit;
    edit_->setPlaceholderText("Введите команду: экспорт, шкаф, рендер, тема…");
    edit_->setClearButtonEnabled(true);
    list_ = new QListWidget;
    l->addWidget(edit_);
    l->addWidget(list_);
    edit_->installEventFilter(this);
    connect(edit_, &QLineEdit::textChanged, this, &CommandPalette::refilter);
    connect(list_, &QListWidget::itemActivated, this, &CommandPalette::runCurrent);
    refilter({});
}

void CommandPalette::refilter(const QString& text) {
    list_->clear();
    const QStringList words = text.toLower().split(' ', Qt::SkipEmptyParts);
    for (QAction* a : actions_) {
        if (!a->isEnabled() || a->text().isEmpty() || a->isSeparator()) continue;
        QString name = a->text();
        name.remove('&');
        const QString hay = (name + " " + a->toolTip() + " " + a->statusTip()).toLower();
        bool ok = true;
        for (const auto& w : words) ok = ok && hay.contains(w);
        if (!ok) continue;
        auto* it = new QListWidgetItem(a->icon(), name + (a->shortcut().isEmpty() ? QString() : "    " + a->shortcut().toString(QKeySequence::NativeText)));
        it->setData(Qt::UserRole, QVariant::fromValue<void*>(a));
        list_->addItem(it);
    }
    if (list_->count()) list_->setCurrentRow(0);
}

void CommandPalette::runCurrent() {
    auto* it = list_->currentItem();
    if (!it) return;
    auto* a = static_cast<QAction*>(it->data(Qt::UserRole).value<void*>());
    accept();
    if (a) a->trigger();
}

bool CommandPalette::eventFilter(QObject* o, QEvent* e) {
    if (o == edit_ && e->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(e);
        if (k->key() == Qt::Key_Down || k->key() == Qt::Key_Up) {
            const int d = k->key() == Qt::Key_Down ? 1 : -1;
            list_->setCurrentRow(std::clamp(list_->currentRow() + d, 0, std::max(0, list_->count() - 1)));
            return true;
        }
        if (k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) { runCurrent(); return true; }
    }
    return QDialog::eventFilter(o, e);
}

}  // namespace f3d
