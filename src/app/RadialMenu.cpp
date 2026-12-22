#include "RadialMenu.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <cmath>

namespace f3d {

namespace {
constexpr double kPi = 3.14159265358979323846;
const QColor kBg(28, 33, 41, 235), kRing(60, 68, 80), kAccent(34, 195, 230), kText(220, 228, 236), kDim(110, 118, 128);
}  // namespace

RadialMenu::RadialMenu(std::vector<Item> items, Item center, QWidget* parent)
    : QWidget(parent, Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint), items_(std::move(items)), center_(std::move(center)) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_DeleteOnClose);
    setMouseTracking(true);
    const int d = 2 * kR + 70;
    resize(d, d);
}

void RadialMenu::popupAt(const QPoint& g, int triggerKey) {
    key_ = triggerKey;
    move(g - QPoint(width() / 2, height() / 2));
    start_ = QPointF(width() / 2.0, height() / 2.0);
    show();
    activateWindow();
    setFocus();
}

int RadialMenu::sectorAt(const QPointF& p) const {
    const QPointF c(width() / 2.0, height() / 2.0);
    const double dx = p.x() - c.x(), dy = p.y() - c.y(), r = std::hypot(dx, dy);
    if (r < kR0) return -2;
    if (r > kR + 30 || items_.empty()) return -1;
    // 0 — верх, по часовой
    double a = std::atan2(dx, -dy);
    if (a < 0) a += 2 * kPi;
    const int n = int(items_.size());
    return int(std::floor((a + kPi / n) / (2 * kPi / n))) % n;
}

void RadialMenu::paintEvent(QPaintEvent*) {
    QPainter g(this);
    g.setRenderHint(QPainter::Antialiasing);
    const QPointF c(width() / 2.0, height() / 2.0);
    const int n = int(items_.size());
    // кольцо
    g.setPen(QPen(kRing, 1.2));
    g.setBrush(kBg);
    g.drawEllipse(c, double(kR), double(kR));
    for (int i = 0; i < n; ++i) {
        const double a0 = -90 + (i - 0.5) * 360.0 / n;   // градусы Qt: 0 — вправо, против часовой; переводим
        QPainterPath sec;
        sec.moveTo(c);
        sec.arcTo(QRectF(c.x() - kR, c.y() - kR, 2 * kR, 2 * kR), -a0, -360.0 / n);
        sec.closeSubpath();
        if (i == hover_ && items_[size_t(i)].enabled) {
            QColor h = kAccent;
            h.setAlpha(70);
            g.fillPath(sec, h);
        }
        // разделитель
        const double ar = a0 * kPi / 180;
        g.setPen(QPen(kRing, 1));
        g.drawLine(c + QPointF(std::cos(ar) * kR0, std::sin(ar) * kR0), c + QPointF(std::cos(ar) * kR, std::sin(ar) * kR));
    }
    // центр
    g.setPen(QPen(hover_ == -2 ? kAccent : kRing, 1.5));
    g.setBrush(QColor(20, 24, 30, 245));
    g.drawEllipse(c, double(kR0), double(kR0));
    QFont f = font();
    f.setPointSizeF(f.pointSizeF() * 0.85);
    g.setFont(f);
    g.setPen(center_.run ? kText : kDim);
    g.drawText(QRectF(c.x() - kR0, c.y() - kR0, 2 * kR0, 2 * kR0), Qt::AlignCenter | Qt::TextWordWrap,
               center_.run ? QString("↻\n") + center_.text : QString("S"));
    // пункты: значок и подпись
    for (int i = 0; i < n; ++i) {
        const Item& it = items_[size_t(i)];
        const double a = (-90 + i * 360.0 / n) * kPi / 180, rm = (kR0 + kR) / 2.0 + 4;
        const QPointF p = c + QPointF(std::cos(a) * rm, std::sin(a) * rm);
        const QIcon::Mode mode = it.enabled ? QIcon::Normal : QIcon::Disabled;
        g.drawPixmap(QRectF(p.x() - 14, p.y() - 22, 28, 28), it.icon.pixmap(28, 28, mode), QRectF(0, 0, 28 * devicePixelRatioF(), 28 * devicePixelRatioF()));
        g.setPen(!it.enabled ? kDim : i == hover_ ? kAccent : kText);
        g.drawText(QRectF(p.x() - 50, p.y() + 7, 100, 18), Qt::AlignHCenter | Qt::AlignTop, it.text);
    }
    // подсказка наведённого
    if (hover_ >= 0 && !items_[size_t(hover_)].hint.isEmpty()) {
        g.setPen(kDim);
        g.drawText(QRectF(0, height() - 26, width(), 22), Qt::AlignCenter, items_[size_t(hover_)].hint);
    }
}

void RadialMenu::mouseMoveEvent(QMouseEvent* e) {
    const int s = sectorAt(e->position());
    if (QLineF(start_, e->position()).length() > 12) moved_ = true;
    if (s != hover_) { hover_ = s; update(); }
}

void RadialMenu::mousePressEvent(QMouseEvent* e) {
    const int s = sectorAt(e->position());
    if (s == -1) { close(); return; }
    fire(s);
}

void RadialMenu::mouseReleaseEvent(QMouseEvent*) {}

void RadialMenu::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape) { close(); return; }
    QWidget::keyPressEvent(e);
}

void RadialMenu::keyReleaseEvent(QKeyEvent* e) {
    // отпустили S после мазка к сектору — выполнить; без мазка — меню остаётся для щелчка
    if (e->key() == key_ && !e->isAutoRepeat() && moved_ && hover_ != -1) { fire(hover_); return; }
    QWidget::keyReleaseEvent(e);
}

void RadialMenu::fire(int s) {
    std::function<void()> run;
    if (s == -2) run = center_.run;
    else if (s >= 0 && s < int(items_.size()) && items_[size_t(s)].enabled) run = items_[size_t(s)].run;
    if (s >= 0 && !items_[size_t(s)].enabled) return;
    close();
    if (run) QTimer::singleShot(0, run);   // после закрытия — команда может открыть свой диалог
}

}  // namespace f3d
