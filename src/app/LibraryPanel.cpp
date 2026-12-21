#include "LibraryPanel.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

namespace f3d {

namespace {
const char* kLibMime = "application/x-furni3d-module";

// список плиток: при перетаскивании отдаёт путь файла модуля
class TileList : public QListWidget {
public:
    using QListWidget::QListWidget;

protected:
    QStringList mimeTypes() const override { return {kLibMime}; }
    QMimeData* mimeData(const QList<QListWidgetItem*>& items) const override {
        if (items.isEmpty()) return nullptr;
        auto* m = new QMimeData;
        m->setData(kLibMime, items.first()->data(Qt::UserRole).toString().toUtf8());
        return m;
    }
    Qt::DropActions supportedDropActions() const override { return Qt::CopyAction; }
};

QString mountHint(ComponentMount m) {
    switch (m) {
        case ComponentMount::Niche: return "бросьте в нишу";
        case ComponentMount::DrawerBox: return "бросьте на ящик";
        case ComponentMount::Front: return "бросьте на фасад";
        case ComponentMount::Row: return "в ряд кухни или на пол";
        default: return "на пол или в ряд";
    }
}
}  // namespace

LibraryPanel::LibraryPanel(QWidget* parent) : QWidget(parent) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(6, 6, 6, 6);
    v->setSpacing(6);
    search_ = new QLineEdit;
    search_->setPlaceholderText("Поиск в библиотеке…");
    search_->setClearButtonEnabled(true);
    v->addWidget(search_);
    auto* row = new QHBoxLayout;
    group_ = new QComboBox;
    row->addWidget(group_, 1);
    auto* upd = new QToolButton;
    upd->setText("⟳");
    upd->setToolTip("Перечитать папку библиотеки");
    row->addWidget(upd);
    v->addLayout(row);
    list_ = new TileList;
    list_->setViewMode(QListView::IconMode);
    list_->setIconSize(QSize(88, 88));
    list_->setGridSize(QSize(118, 132));
    list_->setResizeMode(QListView::Adjust);
    list_->setMovement(QListView::Static);
    list_->setWordWrap(true);
    list_->setUniformItemSizes(true);
    list_->setSpacing(4);
    list_->setDragEnabled(true);
    list_->setDragDropMode(QAbstractItemView::DragOnly);
    list_->setSelectionMode(QAbstractItemView::SingleSelection);
    v->addWidget(list_, 1);
    info_ = new QLabel;
    info_->setWordWrap(true);
    info_->setTextFormat(Qt::RichText);
    info_->setMinimumHeight(54);
    v->addWidget(info_);
    auto* hint = new QLabel("Перетащите в 3D. <b>Shift</b> — связанная копия: правка одной меняет все.");
    hint->setWordWrap(true);
    hint->setStyleSheet("color: #9aa3ad; font-size: 11px;");
    v->addWidget(hint);
    auto* manage = new QPushButton("Управление библиотекой…");
    v->addWidget(manage);

    connect(search_, &QLineEdit::textChanged, this, [this] { refill(); });
    connect(group_, &QComboBox::currentIndexChanged, this, [this] { refill(); });
    connect(upd, &QToolButton::clicked, this, [this] { reload(); });
    connect(manage, &QPushButton::clicked, this, &LibraryPanel::manageRequested);
    connect(list_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* it) { emit insertRequested(it->data(Qt::UserRole).toString()); });
    connect(list_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* it) {
        if (!it) { info_->clear(); return; }
        const int i = it->data(Qt::UserRole + 1).toInt();
        if (i < 0 || i >= int(mods_.size())) return;
        const ModuleInfo& m = mods_[size_t(i)];
        info_->setText(QString("<b>%1</b> · %2×%3×%4<br><span style='color:gray'>%5 · %6</span>")
                           .arg(QString::fromStdString(m.name).toHtmlEscaped())
                           .arg(m.W, 0, 'f', 0).arg(m.H, 0, 'f', 0).arg(m.D, 0, 'f', 0)
                           .arg(QString::fromStdString(m.group).toHtmlEscaped(), mountHint(m.mount)));
    });
}

void LibraryPanel::setDir(const QString& dir) {
    dir_ = dir;
    reload();
}

void LibraryPanel::reload() {
    mods_ = dir_.isEmpty() ? std::vector<ModuleInfo>{} : listModules(dir_);
    const QString cur = group_->currentText();
    group_->blockSignals(true);
    group_->clear();
    group_->addItem("Все группы");
    QStringList gs;
    for (const auto& m : mods_) if (!gs.contains(QString::fromStdString(m.group))) gs << QString::fromStdString(m.group);
    group_->addItems(gs);
    const int k = group_->findText(cur);
    group_->setCurrentIndex(k >= 0 ? k : 0);
    group_->blockSignals(false);
    refill();
}

void LibraryPanel::refill() {
    list_->clear();
    const QString q = search_->text().trimmed();
    const QString g = group_->currentIndex() > 0 ? group_->currentText() : QString();
    for (size_t i = 0; i < mods_.size(); ++i) {
        const ModuleInfo& m = mods_[i];
        const QString name = QString::fromStdString(m.name), grp = QString::fromStdString(m.group);
        if (!g.isEmpty() && grp != g) continue;
        if (!q.isEmpty() && !(name + " " + grp + " " + QString::fromStdString(m.description)).contains(q, Qt::CaseInsensitive)) continue;
        auto* it = new QListWidgetItem(name);
        QPixmap pm;
        if (!pm.loadFromData(m.preview)) {   // нет превью — нейтральная плитка с размером
            pm = QPixmap(88, 88);
            pm.fill(QColor(60, 66, 76));
            QPainter p(&pm);
            p.setPen(QColor(200, 205, 212));
            p.drawRect(10, 10, 67, 67);
            p.drawText(pm.rect(), Qt::AlignCenter, QString("%1×%2").arg(m.W, 0, 'f', 0).arg(m.H, 0, 'f', 0));
        }
        it->setIcon(QIcon(pm));
        it->setData(Qt::UserRole, m.path);
        it->setData(Qt::UserRole + 1, int(i));
        it->setToolTip(QString("%1\n%2×%3×%4 мм · %5\n%6").arg(name).arg(m.W, 0, 'f', 0).arg(m.H, 0, 'f', 0).arg(m.D, 0, 'f', 0)
                           .arg(mountHint(m.mount), QString::fromStdString(m.description)));
        it->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
        list_->addItem(it);
    }
}

}  // namespace f3d
