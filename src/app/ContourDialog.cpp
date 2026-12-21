#include "ContourDialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>
#include <cmath>

#include "furniture/Contour.h"

namespace f3d {

// предпросмотр: деталь в масштабе, номера углов, имена сторон, кромка — цветной линией
class ContourPreview : public QWidget {
public:
    ContourPreview(double L, double W, std::array<bool, 4> edged) : L_(L), W_(W), edged_(edged) { setMinimumSize(360, 240); }
    void setContour(const PartContour& c) { c_ = c; update(); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter g(this);
        g.setRenderHint(QPainter::Antialiasing);
        g.fillRect(rect(), palette().base());
        double maxB = 0;
        for (double b : c_.bulge) maxB = std::max(maxB, b);
        const double m = 34, s = std::min((width() - 2 * m) / L_, (height() - 2 * m) / (W_ + 2 * maxB));
        const double ox = (width() - L_ * s) / 2, oy = (height() + W_ * s) / 2;
        auto P = [&](double u, double v) { return QPointF(ox + u * s, oy - v * s); };
        // заготовка
        g.setPen(QPen(palette().mid().color(), 1, Qt::DashLine));
        g.drawRect(QRectF(P(0, W_), P(L_, 0)));
        std::string err;
        const auto segs = contourSegments(c_, L_, W_, &err);
        if (err.empty() && !segs.empty()) {
            QPainterPath path;
            const auto pts = contourPolyline(segs);
            path.moveTo(P(pts[0].first, pts[0].second));
            for (size_t i = 1; i < pts.size(); ++i) path.lineTo(P(pts[i].first, pts[i].second));
            path.closeSubpath();
            QColor fill = palette().highlight().color();
            fill.setAlpha(45);
            g.fillPath(path, fill);
            g.setPen(QPen(palette().text().color(), 1.6));
            g.drawPath(path);
            // кромка по сторонам
            g.setPen(QPen(QColor(224, 128, 40), 3.2, Qt::SolidLine, Qt::RoundCap));
            for (size_t si = 0; si < segs.size(); ++si) {
                if (segmentEdgeSide(segs, si, edged_) < 0) continue;
                const ContourSeg& sg = segs[si];
                std::vector<ContourSeg> one{sg};
                auto q = contourPolyline(one);
                q.push_back({sg.u1, sg.v1});
                for (size_t i = 0; i + 1 < q.size(); ++i) g.drawLine(P(q[i].first, q[i].second), P(q[i + 1].first, q[i + 1].second));
            }
        } else {
            g.setPen(QColor(200, 40, 40));
            g.drawText(rect().adjusted(8, 8, -8, -8), Qt::AlignTop | Qt::AlignLeft, QString::fromStdString(err));
        }
        // номера углов и стороны
        g.setPen(palette().text().color());
        QFont f = font();
        f.setBold(true);
        g.setFont(f);
        const double cu[4] = {0, L_, L_, 0}, cv[4] = {0, 0, W_, W_};
        for (int k = 0; k < 4; ++k) {
            const QPointF p = P(cu[k], cv[k]) + QPointF(cu[k] > 0 ? 8 : -18, cv[k] > 0 ? -6 : 16);
            g.drawText(p, QString::number(k + 1));
        }
        f.setBold(false);
        g.setFont(f);
        g.setPen(palette().mid().color());
        g.drawText(P(L_ / 2, 0) + QPointF(-8, 26), "Д1");
        g.drawText(P(L_ / 2, W_) + QPointF(-8, -16 - maxB * s), "Д2");
        g.drawText(P(0, W_ / 2) + QPointF(-30, 4), "Ш1");
        g.drawText(P(L_, W_ / 2) + QPointF(10, 4), "Ш2");
    }

private:
    double L_, W_;
    std::array<bool, 4> edged_;
    PartContour c_;
};

ContourDialog::ContourDialog(const QString& partName, double length, double width, const PartContour& cur, const std::array<bool, 4>& edged,
                             QWidget* parent)
    : QDialog(parent), L_(length), W_(width), edged_(edged) {
    setWindowTitle("Форма детали — " + partName);
    auto* root = new QHBoxLayout(this);
    auto* left = new QVBoxLayout;
    root->addLayout(left, 0);

    auto* cg = new QGroupBox("Углы (1 — у начала координат, против часовой)");
    auto* cl = new QGridLayout(cg);
    cl->addWidget(new QLabel("Угол"), 0, 0);
    cl->addWidget(new QLabel("Вид"), 0, 1);
    cl->addWidget(new QLabel("R / по длине"), 0, 2);
    cl->addWidget(new QLabel("по ширине"), 0, 3);
    for (int k = 0; k < 4; ++k) {
        cl->addWidget(new QLabel(QString::number(k + 1)), k + 1, 0);
        kind_[size_t(k)] = new QComboBox;
        kind_[size_t(k)]->addItems({"прямой", "радиус", "фаска", "вырез"});
        cl->addWidget(kind_[size_t(k)], k + 1, 1);
        a_[size_t(k)] = new QDoubleSpinBox;
        b_[size_t(k)] = new QDoubleSpinBox;
        for (auto* sp : {a_[size_t(k)], b_[size_t(k)]}) { sp->setRange(0, 5000); sp->setDecimals(1); sp->setSuffix(" мм"); }
        cl->addWidget(a_[size_t(k)], k + 1, 2);
        cl->addWidget(b_[size_t(k)], k + 1, 3);
        connect(kind_[size_t(k)], &QComboBox::currentIndexChanged, this, [this] { refresh(); });
        connect(a_[size_t(k)], &QDoubleSpinBox::valueChanged, this, [this] { refresh(); });
        connect(b_[size_t(k)], &QDoubleSpinBox::valueChanged, this, [this] { refresh(); });
    }
    left->addWidget(cg);

    auto* bg = new QGroupBox("Дуги сторон — стрела, мм (+ наружу, − внутрь)");
    auto* bl = new QGridLayout(bg);
    static const char* sn[4] = {"Ш1 (u = 0)", "Ш2 (u = L)", "Д1 (v = 0)", "Д2 (v = W)"};
    for (int k = 0; k < 4; ++k) {
        bulge_[size_t(k)] = new QDoubleSpinBox;
        bulge_[size_t(k)]->setRange(-5000, 5000);
        bulge_[size_t(k)]->setDecimals(1);
        bulge_[size_t(k)]->setSuffix(" мм");
        bl->addWidget(new QLabel(sn[k]), k / 2, (k % 2) * 2);
        bl->addWidget(bulge_[size_t(k)], k / 2, (k % 2) * 2 + 1);
        connect(bulge_[size_t(k)], &QDoubleSpinBox::valueChanged, this, [this] { refresh(); });
    }
    left->addWidget(bg);

    // готовые формы
    auto* pg = new QGroupBox("Быстро");
    auto* pl = new QGridLayout(pg);
    auto preset = [&](const QString& name, const QString& tip, int r, int c, std::function<PartContour()> make) {
        auto* b = new QPushButton(name);
        b->setToolTip(tip);
        pl->addWidget(b, r, c);
        connect(b, &QPushButton::clicked, this, [this, make] { set(make()); });
    };
    preset("Прямоугольник", "Убрать форму", 0, 0, [] { return PartContour{}; });
    preset("Скруглить все R30", "Все четыре угла радиусом 30 мм", 0, 1, [] {
        PartContour c;
        for (auto& k : c.corners) k = {CornerShape::Radius, 30, 0};
        return c;
    });
    preset("Передние углы R50", "Углы 1 и 2 (у кромки Д1) — радиус 50", 1, 0, [] {
        PartContour c;
        c.corners[0] = c.corners[1] = {CornerShape::Radius, 50, 0};
        return c;
    });
    preset("Радиусная полка", "Сторона Д1 — дуга со стрелой в четверть ширины", 1, 1, [this] {
        PartContour c;
        c.bulge[2] = std::round(W_ / 4);
        return c;
    });
    preset("Вырез под цоколь", "Угол 1 — вырез 100 × 80 (боковина у пола, плинтус)", 2, 0, [] {
        PartContour c;
        c.corners[0] = {CornerShape::Notch, 80, 100};
        return c;
    });
    preset("Угловая полка 45°", "Срез угла 3 под 45°: фаска на половину ширины", 2, 1, [this] {
        PartContour c;
        const double a = std::round(std::min(L_, W_) / 2);
        c.corners[2] = {CornerShape::Chamfer, a, a};
        return c;
    });
    left->addWidget(pg);
    left->addStretch();

    auto* right = new QVBoxLayout;
    root->addLayout(right, 1);
    preview_ = new ContourPreview(L_, W_, edged);
    right->addWidget(preview_, 1);
    info_ = new QLabel;
    info_->setWordWrap(true);
    right->addWidget(info_);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    right->addWidget(bb);
    resize(900, 480);
    set(cur);
}

void ContourDialog::set(const PartContour& c) {
    loading_ = true;
    for (int k = 0; k < 4; ++k) {
        kind_[size_t(k)]->setCurrentIndex(int(c.corners[size_t(k)].kind));
        a_[size_t(k)]->setValue(c.corners[size_t(k)].a);
        b_[size_t(k)]->setValue(c.corners[size_t(k)].b);
        bulge_[size_t(k)]->setValue(c.bulge[size_t(k)]);
    }
    loading_ = false;
    refresh();
}

PartContour ContourDialog::contour() const {
    PartContour c;
    for (int k = 0; k < 4; ++k) {
        auto& d = c.corners[size_t(k)];
        d.kind = CornerShape::Kind(kind_[size_t(k)]->currentIndex());
        d.a = a_[size_t(k)]->value();
        d.b = d.kind == CornerShape::Radius ? 0 : b_[size_t(k)]->value();
        if (d.kind != CornerShape::Square && d.a <= 0) d.kind = CornerShape::Square;
        if (d.kind == CornerShape::Square) d.a = d.b = 0;
        c.bulge[size_t(k)] = bulge_[size_t(k)]->value();
    }
    return c;
}

void ContourDialog::refresh() {
    if (loading_) return;
    for (int k = 0; k < 4; ++k) {
        const int kd = kind_[size_t(k)]->currentIndex();
        a_[size_t(k)]->setEnabled(kd != 0);
        b_[size_t(k)]->setEnabled(kd >= 2);
    }
    const PartContour c = contour();
    preview_->setContour(c);
    std::string err;
    const auto segs = contourSegments(c, L_, W_, &err);
    if (!err.empty()) { info_->setText("<span style='color:#c33'>" + QString::fromStdString(err) + "</span>"); return; }
    const auto sl = sideLengths(segs);
    const double per = sl[0] + sl[1] + sl[2] + sl[3];
    const auto el = edgeLengths(segs, edged_);
    const double edge = el[0] + el[1] + el[2] + el[3];
    info_->setText(QString("Заготовка %1 × %2 мм · площадь фигуры %3 м² · периметр %4 м · кромка %5 м (Д1 %6, Д2 %7, Ш1 %8, Ш2 %9 мм)")
                       .arg(L_, 0, 'f', 0).arg(W_, 0, 'f', 0).arg(contourArea(segs) / 1e6, 0, 'f', 3).arg(per / 1000, 0, 'f', 3)
                       .arg(edge / 1000, 0, 'f', 3).arg(el[2], 0, 'f', 0).arg(el[3], 0, 'f', 0).arg(el[0], 0, 'f', 0).arg(el[1], 0, 'f', 0));
}

}  // namespace f3d
