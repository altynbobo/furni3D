#include "app/HardwareCatalog.h"

#include "app/SceneController.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>
#include <QSettings>
#include <QTableWidget>
#include <QVBoxLayout>

#include <set>

namespace f3d {

static QString Q(const std::string& s) { return QString::fromStdString(s); }

HardwareCatalogDialog::HardwareCatalogDialog(SceneController* ctl, QWidget* parent) : QDialog(parent), ctl_(ctl) {
    setWindowTitle("Фурнитура и крепёж — каталог проекта");
    resize(1100, 640);
    auto* lay = new QVBoxLayout(this);
    auto* top = new QHBoxLayout;
    cat_ = new QComboBox;
    cat_->addItem("Все категории", -1);
    for (auto c : allHwCategories()) cat_->addItem(hwCategoryName(c), int(c));
    brand_ = new QComboBox;
    search_ = new QLineEdit;
    search_->setPlaceholderText("Поиск по названию, артикулу, серии…");
    top->addWidget(new QLabel("Категория:"));
    top->addWidget(cat_);
    top->addWidget(new QLabel("Бренд:"));
    top->addWidget(brand_);
    top->addWidget(search_, 1);
    lay->addLayout(top);

    table_ = new QTableWidget(0, 7);
    table_->setHorizontalHeaderLabels({"Категория", "Бренд", "Серия", "Артикул", "Название", "Цена", "Данные"});
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    lay->addWidget(table_, 1);

    status_ = new QLabel;
    status_->setWordWrap(true);
    status_->setStyleSheet("color: gray");
    lay->addWidget(status_);

    auto* row = new QHBoxLayout;
    auto* bAdd = new QPushButton("+ Добавить");
    auto* bDup = new QPushButton("Дублировать");
    auto* bEdit = new QPushButton("Изменить…");
    auto* bDel = new QPushButton("Удалить");
    auto* bImp = new QPushButton("Импорт CSV…");
    auto* bExp = new QPushButton("Экспорт CSV…");
    auto* bReset = new QPushButton("Вернуть стартовые позиции");
    auto* bClose = new QPushButton("Закрыть");
    for (auto* b : {bAdd, bDup, bEdit, bDel}) row->addWidget(b);
    row->addSpacing(16);
    row->addWidget(bImp);
    row->addWidget(bExp);
    row->addWidget(bReset);
    row->addStretch(1);
    row->addWidget(bClose);
    lay->addLayout(row);

    connect(cat_, &QComboBox::currentIndexChanged, this, &HardwareCatalogDialog::fill);
    connect(brand_, &QComboBox::currentIndexChanged, this, &HardwareCatalogDialog::fill);
    connect(search_, &QLineEdit::textChanged, this, &HardwareCatalogDialog::fill);
    connect(table_, &QTableWidget::cellDoubleClicked, this, [bEdit] { bEdit->click(); });
    connect(bClose, &QPushButton::clicked, this, &QDialog::accept);

    connect(bAdd, &QPushButton::clicked, this, [this] {
        HardwareDef d;
        d.id = newId();
        const int c = cat_->currentData().toInt();
        d.category = c >= 0 ? HwCategory(c) : HwCategory::Hinge;
        d.brand = "Свой";
        d.name = "Новая позиция";
        d.verified = true;
        if (!editDef(d, true)) return;
        auto lib = ctl_->project().hardware;
        lib.push_back(d);
        commit(lib, "Каталог: добавлено «" + d.name + "»");
    });
    connect(bDup, &QPushButton::clicked, this, [this] {
        const int i = currentIndex();
        if (i < 0) return;
        HardwareDef d = ctl_->project().hardware[size_t(i)];
        d.id = newId();
        d.name += " (копия)";
        if (!editDef(d, true)) return;
        auto lib = ctl_->project().hardware;
        lib.push_back(d);
        commit(lib, "Каталог: добавлено «" + d.name + "»");
    });
    connect(bEdit, &QPushButton::clicked, this, [this] {
        const int i = currentIndex();
        if (i < 0) return;
        HardwareDef d = ctl_->project().hardware[size_t(i)];
        if (!editDef(d, false)) return;
        auto lib = ctl_->project().hardware;
        lib[size_t(i)] = d;
        commit(lib, "Каталог: изменено «" + d.name + "»");
    });
    connect(bDel, &QPushButton::clicked, this, [this] {
        const int i = currentIndex();
        if (i < 0) return;
        const HardwareDef& d = ctl_->project().hardware[size_t(i)];
        QStringList users;
        for (const auto& a : ctl_->project().assemblies)
            for (const char* slot : kHwSlots)
                if (ctl_->project().hardwareSlot(a, slot) == d.id) { users << Q(a.name); break; }
        QString msg = "Удалить «" + Q(d.name) + "» из каталога проекта?";
        if (!users.isEmpty())
            msg += "\n\nИспользуется в изделиях: " + users.join(", ") + ".\nВ них размеры будут браться из правил проекта (предупреждение в журнале).";
        if (QMessageBox::question(this, "Удалить позицию", msg) != QMessageBox::Yes) return;
        auto lib = ctl_->project().hardware;
        const std::string name = d.name;
        lib.erase(lib.begin() + i);
        commit(lib, "Каталог: удалено «" + name + "»");
    });
    connect(bImp, &QPushButton::clicked, this, [this] {
        const QString fn = QFileDialog::getOpenFileName(this, "Импорт каталога фурнитуры", QSettings().value("lastDir").toString(),
                                                        "CSV (*.csv *.txt)");
        if (fn.isEmpty()) return;
        QFile f(fn);
        if (!f.open(QIODevice::ReadOnly)) {
            QMessageBox::critical(this, "Импорт", f.errorString());
            return;
        }
        QByteArray raw = f.readAll();
        // CSV из Excel бывает в Windows-1251: если это не UTF-8 — переводим
        QString text = QString::fromUtf8(raw);
        if (text.contains(QChar::ReplacementCharacter)) {
            QString t;
            for (unsigned char c : raw) {
                if (c < 0x80) t += QChar(c);
                else if (c >= 0xC0) t += QChar(0x410 + (c - 0xC0));
                else if (c == 0xA8) t += QChar(0x401);
                else if (c == 0xB8) t += QChar(0x451);
                else t += QChar('?');
            }
            text = t;
        }
        auto lib = ctl_->project().hardware;
        const HwImportResult r = importHardwareCsv(text.toStdString(), lib);
        QString msg = QString("Добавлено: %1, обновлено: %2, пропущено: %3").arg(r.added).arg(r.updated).arg(r.skipped);
        if (!r.errors.empty()) {
            msg += "\n\nЗамечания:";
            for (size_t k = 0; k < std::min<size_t>(r.errors.size(), 12); ++k) msg += "\n• " + Q(r.errors[k]);
            if (r.errors.size() > 12) msg += QString("\n… и ещё %1").arg(r.errors.size() - 12);
        }
        if (r.added + r.updated > 0) commit(lib, "Каталог: импорт " + QFileInfo(fn).fileName().toStdString());
        QMessageBox::information(this, "Импорт каталога", msg);
    });
    connect(bExp, &QPushButton::clicked, this, [this] {
        const QString fn = QFileDialog::getSaveFileName(this, "Экспорт каталога фурнитуры",
                                                        QSettings().value("lastDir").toString() + "/Каталог фурнитуры.csv", "CSV (*.csv)");
        if (fn.isEmpty()) return;
        QFile f(fn);
        if (!f.open(QIODevice::WriteOnly)) {
            QMessageBox::critical(this, "Экспорт", f.errorString());
            return;
        }
        f.write("\xEF\xBB\xBF");  // BOM — Excel откроет кириллицу
        f.write(QByteArray::fromStdString(hardwareCatalogCsv(ctl_->project().hardware)));
        status_->setText("Сохранено: " + fn + ". Формат подходит для обратного импорта — так удобно заполнять артикулы и цены в Excel.");
    });
    connect(bReset, &QPushButton::clicked, this, [this] {
        auto lib = ctl_->project().hardware;
        std::set<Id> have;
        for (const auto& h : lib) have.insert(h.id);
        int n = 0;
        for (const auto& d : defaultHardwareCatalog())
            if (!have.count(d.id)) { lib.push_back(d); ++n; }
        if (n == 0) { status_->setText("Все стартовые позиции уже в каталоге."); return; }
        commit(lib, "Каталог: возвращены стартовые позиции (" + std::to_string(n) + ")");
    });
    fill();
}

void HardwareCatalogDialog::commit(const std::vector<HardwareDef>& lib, const std::string& label) {
    ctl_->setHardwareCatalog(lib, label);
    fill();
}

int HardwareCatalogDialog::currentIndex() const {
    const int r = table_->currentRow();
    if (r < 0) return -1;
    const QString id = table_->item(r, 0)->data(Qt::UserRole).toString();
    const auto& lib = ctl_->project().hardware;
    for (size_t i = 0; i < lib.size(); ++i) if (Q(lib[i].id) == id) return int(i);
    return -1;
}

void HardwareCatalogDialog::fill() {
    const auto& lib = ctl_->project().hardware;
    // бренды
    {
        const QString cur = brand_->currentData().toString();
        QSignalBlocker b(brand_);
        brand_->clear();
        brand_->addItem("Все", QString());
        QSet<QString> seen;
        for (const auto& h : lib)
            if (!seen.contains(Q(h.brand))) { seen.insert(Q(h.brand)); brand_->addItem(Q(h.brand), Q(h.brand)); }
        brand_->setCurrentIndex(std::max(0, brand_->findData(cur)));
    }
    const int cat = cat_->currentData().toInt();
    const QString brand = brand_->currentData().toString(), q = search_->text().trimmed();
    const QString curId = table_->currentRow() >= 0 && table_->item(table_->currentRow(), 0)
                              ? table_->item(table_->currentRow(), 0)->data(Qt::UserRole).toString() : QString();
    table_->setRowCount(0);
    int unverified = 0;
    for (const auto& h : lib) {
        if (cat >= 0 && int(h.category) != cat) continue;
        if (!brand.isEmpty() && Q(h.brand) != brand) continue;
        if (!q.isEmpty() && !(Q(h.name) + " " + Q(h.article) + " " + Q(h.series)).contains(q, Qt::CaseInsensitive)) continue;
        const int r = table_->rowCount();
        table_->insertRow(r);
        auto* c0 = new QTableWidgetItem(hwCategoryName(h.category));
        c0->setData(Qt::UserRole, Q(h.id));
        table_->setItem(r, 0, c0);
        table_->setItem(r, 1, new QTableWidgetItem(Q(h.brand)));
        table_->setItem(r, 2, new QTableWidgetItem(Q(h.series)));
        table_->setItem(r, 3, new QTableWidgetItem(h.article.empty() ? "—" : Q(h.article)));
        table_->setItem(r, 4, new QTableWidgetItem(Q(h.name)));
        table_->setItem(r, 5, new QTableWidgetItem(h.price > 0 ? QString::number(h.price, 'f', 2) : "—"));
        auto* v = new QTableWidgetItem(h.verified ? "сверено" : "⚠ типовые");
        v->setToolTip(Q(h.note));
        if (!h.verified) { v->setForeground(QColor(224, 160, 64)); ++unverified; }
        table_->setItem(r, 6, v);
        if (Q(h.id) == curId) table_->selectRow(r);
    }
    status_->setText(QString("Позиций: %1 из %2. %3 Двойной щелчок — изменить параметры и шаблон присадки.")
                         .arg(table_->rowCount()).arg(lib.size())
                         .arg(unverified ? QString("⚠ %1 — с типовыми размерами: перед производством сверьте с каталогом производителя.").arg(unverified)
                                         : QString()));
}

bool HardwareCatalogDialog::editDef(HardwareDef& d, bool isNew) {
    QDialog dlg(this);
    dlg.setWindowTitle(isNew ? "Новая позиция каталога" : "Позиция каталога: " + Q(d.name));
    auto* lay = new QVBoxLayout(&dlg);
    auto* f = new QFormLayout;
    auto* cat = new QComboBox;
    for (auto c : allHwCategories()) cat->addItem(hwCategoryName(c), int(c));
    cat->setCurrentIndex(cat->findData(int(d.category)));
    auto* brand = new QLineEdit(Q(d.brand));
    auto* series = new QLineEdit(Q(d.series));
    auto* article = new QLineEdit(Q(d.article));
    auto* name = new QLineEdit(Q(d.name));
    auto* price = new QDoubleSpinBox;
    price->setRange(0, 1e7);
    price->setDecimals(2);
    price->setValue(d.price);
    auto* unit = new QLineEdit(Q(d.unit));
    auto* lengths = new QLineEdit(Q(d.lengths));
    lengths->setPlaceholderText("через запятую: 250,300,350…");
    auto* note = new QLineEdit(Q(d.note));
    auto* verified = new QCheckBox("Данные сверены с каталогом производителя");
    verified->setChecked(d.verified);
    f->addRow("Категория:", cat);
    f->addRow("Бренд:", brand);
    f->addRow("Серия:", series);
    f->addRow("Артикул:", article);
    f->addRow("Название (в спецификации):", name);
    f->addRow("Цена за единицу:", price);
    f->addRow("Единица:", unit);
    f->addRow("Длины (направляющие):", lengths);
    f->addRow("Примечание:", note);
    f->addRow(verified);
    lay->addLayout(f);
    auto* ph = new QLabel("Параметры и шаблон присадки");
    ph->setStyleSheet("font-weight: bold; margin-top: 6px");
    lay->addWidget(ph);
    auto* params = new QTableWidget(0, 3);
    params->setHorizontalHeaderLabels({"Параметр", "Значение", "Ед."});
    params->verticalHeader()->hide();
    params->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    lay->addWidget(params, 1);
    auto fillParams = [params, &d](HwCategory c) {
        params->setRowCount(0);
        for (const auto& i : hwParamSchema(c)) {
            const int r = params->rowCount();
            params->insertRow(r);
            auto* k = new QTableWidgetItem(Q(i.label));
            k->setData(Qt::UserRole, Q(i.key));
            k->setFlags(k->flags() & ~Qt::ItemIsEditable);
            params->setItem(r, 0, k);
            auto* v = new QTableWidgetItem;
            auto it = d.params.find(i.key);
            v->setData(Qt::EditRole, it != d.params.end() && c == d.category ? it->second : i.def);
            params->setItem(r, 1, v);
            auto* u = new QTableWidgetItem(Q(i.unit));
            u->setFlags(u->flags() & ~Qt::ItemIsEditable);
            params->setItem(r, 2, u);
        }
    };
    fillParams(d.category);
    connect(cat, &QComboBox::currentIndexChanged, &dlg, [cat, fillParams, lengths] {
        fillParams(HwCategory(cat->currentData().toInt()));
        lengths->setEnabled(HwCategory(cat->currentData().toInt()) == HwCategory::Runner);
    });
    lengths->setEnabled(d.category == HwCategory::Runner);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    lay->addWidget(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    dlg.resize(560, 640);
    if (dlg.exec() != QDialog::Accepted) return false;
    if (name->text().trimmed().isEmpty()) {
        QMessageBox::warning(this, "Позиция каталога", "Укажите название.");
        return false;
    }
    d.category = HwCategory(cat->currentData().toInt());
    d.brand = brand->text().trimmed().toStdString();
    d.series = series->text().trimmed().toStdString();
    d.article = article->text().trimmed().toStdString();
    d.name = name->text().trimmed().toStdString();
    d.price = price->value();
    d.unit = unit->text().trimmed().isEmpty() ? std::string("шт") : unit->text().trimmed().toStdString();
    d.lengths = lengths->text().trimmed().toStdString();
    d.note = note->text().trimmed().toStdString();
    d.verified = verified->isChecked();
    d.params.clear();
    for (int r = 0; r < params->rowCount(); ++r)
        d.params[params->item(r, 0)->data(Qt::UserRole).toString().toStdString()] = params->item(r, 1)->data(Qt::EditRole).toDouble();
    return true;
}

}  // namespace f3d
