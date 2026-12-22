#include "UnderlayDialog.h"

#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QImageReader>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>

#include "OcctView.h"
#include "SceneController.h"

namespace f3d {

UnderlayDialog::UnderlayDialog(SceneController* ctl, OcctView* view, QWidget* parent) : QDialog(parent), ctl_(ctl), view_(view) {
    setWindowTitle("Подложки — фото и эскизы");
    setModal(false);
    auto* root = new QHBoxLayout(this);
    auto* left = new QVBoxLayout;
    list_ = new QListWidget;
    list_->setMinimumWidth(180);
    left->addWidget(list_, 1);
    auto* add = new QPushButton("Добавить картинку…");
    add->setToolTip("Фото помещения, эскиз или чертёж заказчика (PNG, JPG)");
    left->addWidget(add);
    root->addLayout(left);

    editor_ = new QWidget;
    auto* f = new QFormLayout(editor_);
    name_ = new QLineEdit;
    f->addRow("Название:", name_);
    plane_ = new QComboBox;
    plane_->addItems({"Пол (сверху)", "Передняя стена (спереди)", "Боковая стена (сбоку)"});
    f->addRow("Плоскость:", plane_);
    auto spin = [&](double lo, double hi, const QString& suf) {
        auto* sb = new QDoubleSpinBox;
        sb->setRange(lo, hi);
        sb->setDecimals(1);
        sb->setSuffix(suf);
        sb->setKeyboardTracking(false);
        return sb;
    };
    x_ = spin(-100000, 100000, " мм");
    y_ = spin(-100000, 100000, " мм");
    z_ = spin(-100000, 100000, " мм");
    auto* pos = new QHBoxLayout;
    for (auto* sb : {x_, y_, z_}) pos->addWidget(sb);
    f->addRow("Левый нижний угол X, Y, Z:", pos);
    w_ = spin(10, 100000, " мм");
    f->addRow("Ширина:", w_);
    rot_ = spin(-360, 360, "°");
    f->addRow("Поворот:", rot_);
    op_ = new QSlider(Qt::Horizontal);
    op_->setRange(5, 100);
    f->addRow("Непрозрачность:", op_);
    vis_ = new QCheckBox("Показывать");
    f->addRow(vis_);
    calib_ = new QPushButton("Калибровать по двум точкам…");
    calib_->setToolTip("Щёлкните на картинке две точки, расстояние между которыми знаете (например, ширина окна), и введите его — "
                       "масштаб подгонится");
    f->addRow(calib_);
    info_ = new QLabel;
    info_->setWordWrap(true);
    info_->setStyleSheet("color: #9aa3ad;");
    f->addRow(info_);
    del_ = new QPushButton("Удалить подложку");
    f->addRow(del_);
    root->addWidget(editor_, 1);
    resize(640, 400);

    connect(add, &QPushButton::clicked, this, &UnderlayDialog::addImage);
    connect(list_, &QListWidget::currentRowChanged, this, [this](int r) {
        curId_ = r >= 0 ? list_->item(r)->data(Qt::UserRole).toString() : QString();
        loadCurrent();
    });
    connect(name_, &QLineEdit::editingFinished, this, [this] { apply(); });
    connect(plane_, &QComboBox::activated, this, [this] { apply(); });
    for (auto* sb : {x_, y_, z_, w_, rot_}) connect(sb, &QDoubleSpinBox::valueChanged, this, [this] { apply(); });
    connect(op_, &QSlider::sliderReleased, this, [this] { apply(); });
    connect(op_, &QSlider::valueChanged, this, [this] { if (!op_->isSliderDown()) apply(); });
    connect(vis_, &QCheckBox::toggled, this, [this] { apply(); });
    connect(del_, &QPushButton::clicked, this, [this] {
        if (!curId_.isEmpty()) ctl_->removeUnderlayCmd(curId_.toStdString());
        curId_.clear();
        refresh();
    });
    connect(calib_, &QPushButton::clicked, this, [this] {
        if (curId_.isEmpty()) return;
        view_->startUnderlayCalibration(curId_);
        info_->setText("Щёлкните в 3D первую, затем вторую точку на картинке.");
    });
    connect(view_, &OcctView::underlayCalibrated, this, [this](const QString& id, double ax, double ay, double az, double bx, double by, double bz) {
        const Underlay* u0 = nullptr;
        for (const auto& u : ctl_->project().underlays) if (QString::fromStdString(u.id) == id) u0 = &u;
        if (!u0) return;
        const double a[3] = {ax, ay, az}, b[3] = {bx, by, bz};
        double sa, ta, sb, tb;
        u0->toImage(a, sa, ta);
        u0->toImage(b, sb, tb);
        const double now = std::hypot((sb - sa) * u0->width, (tb - ta) * u0->height());
        bool ok = false;
        const double real = QInputDialog::getDouble(this, "Калибровка подложки",
                                                    QString("Сейчас между точками %1 мм.\nСколько на самом деле, мм:").arg(now, 0, 'f', 0), now, 1, 1e6, 0, &ok);
        if (!ok) return;
        Underlay u = *u0;
        if (calibrateUnderlay(u, a, b, real)) ctl_->setUnderlayCmd(u, "Подложка «" + u.name + "» откалибрована");
        refresh();
    });
    refresh();
}

const Underlay* UnderlayDialog::current() const {
    for (const auto& u : ctl_->project().underlays) if (QString::fromStdString(u.id) == curId_) return &u;
    return nullptr;
}

void UnderlayDialog::refresh() {
    loading_ = true;
    list_->clear();
    int row = -1;
    for (const auto& u : ctl_->project().underlays) {
        auto* it = new QListWidgetItem(QString::fromStdString(u.name) + (u.visible ? "" : "  (скрыта)"));
        it->setData(Qt::UserRole, QString::fromStdString(u.id));
        QPixmap pm;
        if (pm.loadFromData(reinterpret_cast<const uchar*>(u.image.data()), uint(u.image.size()))) it->setIcon(QIcon(pm.scaled(48, 48, Qt::KeepAspectRatio)));
        list_->addItem(it);
        if (QString::fromStdString(u.id) == curId_) row = list_->count() - 1;
    }
    if (row < 0 && list_->count() > 0) row = 0;
    loading_ = false;
    list_->setCurrentRow(row);
    if (row < 0) { curId_.clear(); loadCurrent(); }
}

void UnderlayDialog::loadCurrent() {
    const Underlay* u = current();
    editor_->setEnabled(u != nullptr);
    if (!u) { info_->setText("Добавьте картинку: фото помещения, эскиз или чертёж заказчика."); return; }
    loading_ = true;
    name_->setText(QString::fromStdString(u->name));
    plane_->setCurrentIndex(int(u->plane));
    x_->setValue(u->x); y_->setValue(u->y); z_->setValue(u->z);
    w_->setValue(u->width);
    rot_->setValue(u->rotDeg);
    op_->setValue(int(std::round(u->opacity * 100)));
    vis_->setChecked(u->visible);
    info_->setText(QString("Картинка %1×%2 px, на модели %3 × %4 мм. Панели рисуются прямо по ней: «Панель» (D) — щелчки на картинке.")
                       .arg(u->pxW).arg(u->pxH).arg(u->width, 0, 'f', 0).arg(u->height(), 0, 'f', 0));
    loading_ = false;
}

void UnderlayDialog::apply(const QString& label) {
    if (loading_) return;
    const Underlay* cur = current();
    if (!cur) return;
    Underlay u = *cur;
    u.name = name_->text().toStdString();
    u.plane = Underlay::Plane(plane_->currentIndex());
    u.x = x_->value(); u.y = y_->value(); u.z = z_->value();
    u.width = w_->value();
    u.rotDeg = rot_->value();
    u.opacity = op_->value() / 100.0;
    u.visible = vis_->isChecked();
    ctl_->setUnderlayCmd(u, label.toStdString());
    loadCurrent();
}

void UnderlayDialog::addImage() {
    const QString fn = QFileDialog::getOpenFileName(this, "Картинка-подложка", {}, "Картинки (*.png *.jpg *.jpeg *.bmp *.webp)");
    if (fn.isEmpty()) return;
    QImageReader rd(fn);
    rd.setAutoTransform(true);   // фото с телефона — с учётом поворота
    QImage img = rd.read();
    if (img.isNull()) { info_->setText("Не удалось прочитать: " + fn); return; }
    if (std::max(img.width(), img.height()) > 2048) img = img.scaled(2048, 2048, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QByteArray bytes;
    QBuffer buf(&bytes);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, img.hasAlphaChannel() ? "PNG" : "JPG", 88);
    Underlay u;
    u.name = QFileInfo(fn).completeBaseName().toStdString();
    u.plane = Underlay::Front;
    u.width = 2000;   // примерно; затем — калибровка по двум точкам
    u.opacity = 0.6;
    u.pxW = img.width();
    u.pxH = img.height();
    u.image.assign(bytes.constData(), size_t(bytes.size()));
    curId_ = QString::fromStdString(ctl_->addUnderlayCmd(u));
    refresh();
    info_->setText("Картинка поставлена на переднюю стену шириной 2000 мм. Уточните масштаб: «Калибровать по двум точкам…».");
}

}  // namespace f3d
