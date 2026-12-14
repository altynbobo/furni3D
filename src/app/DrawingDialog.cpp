#include "app/DrawingDialog.h"

#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>
#include <QPrintDialog>
#include <QPrinter>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <QWheelEvent>

namespace f3d {

namespace {

QPen penFor(LineStyle st) {
    // толщины по ЕСКД (мм бумаги); пунктиры задаются в долях толщины пера
    auto mk = [](double w, const QColor& c) {
        QPen p(c, w);
        p.setCapStyle(Qt::FlatCap);
        p.setJoinStyle(Qt::MiterJoin);
        return p;
    };
    const QColor ink(20, 20, 20);
    switch (st) {
        case LineStyle::Contour: return mk(0.5, ink);
        case LineStyle::Frame: return mk(0.5, ink);
        case LineStyle::Thin: return mk(0.18, ink);
        case LineStyle::Hidden: {
            QPen p = mk(0.25, ink);
            p.setDashPattern({3.0 / 0.25, 1.2 / 0.25});
            return p;
        }
        case LineStyle::Axis: {
            QPen p = mk(0.15, QColor(170, 40, 40));
            p.setDashPattern({5.0 / 0.15, 0.8 / 0.15, 0.6 / 0.15, 0.8 / 0.15});
            return p;
        }
        case LineStyle::Edge: return mk(0.8, QColor(20, 140, 180));
    }
    return mk(0.2, ink);
}

}  // namespace

void paintSheet(QPainter& p, const Sheet& s, const QRectF& target) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    // мм бумаги → устройство, ось Y вверх
    const double k = std::min(target.width() / s.width, target.height() / s.height);
    const QPointF off(target.x() + (target.width() - s.width * k) / 2, target.y() + (target.height() - s.height * k) / 2);
    p.fillRect(QRectF(off, QSizeF(s.width * k, s.height * k)), Qt::white);
    QTransform tr;
    tr.translate(off.x(), off.y() + s.height * k);
    tr.scale(k, -k);
    p.setTransform(tr, true);
    p.setBrush(Qt::NoBrush);
    for (const auto& l : s.lines) {
        p.setPen(penFor(l.style));
        p.drawLine(QPointF(l.x1, l.y1), QPointF(l.x2, l.y2));
    }
    for (const auto& c : s.circles) {
        p.setPen(penFor(c.style));
        p.drawEllipse(QPointF(c.cx, c.cy), c.r, c.r);
    }
    // текст: шрифт 100 px, затем масштаб до высоты прописной буквы h
    QFont f("Arial");
    f.setPixelSize(100);
    p.setFont(f);
    p.setPen(QColor(20, 20, 20));
    const QFontMetricsF fm(f);
    const double cap = fm.capHeight() > 1 ? fm.capHeight() : 72;
    for (const auto& t : s.texts) {
        const QString txt = QString::fromStdString(t.text);
        p.save();
        p.translate(t.x, t.y);
        p.rotate(t.angle);
        p.scale(t.h / cap, -t.h / cap);  // обратно ось Y вниз для текста
        const double w = fm.horizontalAdvance(txt);
        const double dx = t.halign == 0 ? 0 : t.halign == 1 ? -w / 2 : -w;
        const double dy = t.valign == 0 ? 0 : t.valign == 1 ? cap / 2 : cap;
        p.drawText(QPointF(dx, dy), txt);
        p.restore();
    }
    p.restore();
}

// ---------- просмотр ----------

SheetView::SheetView(QWidget* parent) : QWidget(parent) {
    setMinimumSize(500, 360);
    setCursor(Qt::OpenHandCursor);
}

void SheetView::setSheet(const Sheet* s) {
    sheet_ = s;
    update();
}

void SheetView::resetView() {
    zoom_ = 1;
    pan_ = {};
    update();
}

void SheetView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), QColor(58, 62, 70));
    if (!sheet_) return;
    QRectF r = QRectF(rect()).adjusted(16, 16, -16, -16);
    const QPointF c = r.center();
    r = QRectF(c - QPointF(r.width() / 2 * zoom_, r.height() / 2 * zoom_), QSizeF(r.width() * zoom_, r.height() * zoom_));
    r.translate(pan_);
    paintSheet(p, *sheet_, r);
}

void SheetView::wheelEvent(QWheelEvent* e) {
    const double f = e->angleDelta().y() > 0 ? 1.2 : 1 / 1.2;
    const double nz = std::clamp(zoom_ * f, 0.5, 20.0);
    // масштаб относительно курсора
    const QPointF c = QRectF(rect()).center() + pan_;
    const QPointF m = e->position();
    pan_ += (m - c) * (1 - nz / zoom_);
    zoom_ = nz;
    update();
}

void SheetView::mousePressEvent(QMouseEvent* e) { lastMouse_ = e->position(); }

void SheetView::mouseMoveEvent(QMouseEvent* e) {
    if (!(e->buttons() & (Qt::LeftButton | Qt::MiddleButton))) return;
    pan_ += e->position() - lastMouse_;
    lastMouse_ = e->position();
    update();
}

void SheetView::mouseDoubleClickEvent(QMouseEvent*) { resetView(); }

// ---------- окно ----------

DrawingDialog::DrawingDialog(PartDrawing d, const QString& baseName, QWidget* parent)
    : QDialog(parent), d_(std::move(d)), baseName_(baseName) {
    setWindowTitle("Чертёж: " + QString::fromStdString(d_.title));
    setAttribute(Qt::WA_DeleteOnClose);
    resize(1180, 860);
    auto* lay = new QVBoxLayout(this);
    auto* bar = new QHBoxLayout;
    auto* bPrint = new QPushButton("Печать…");
    auto* bPdf = new QPushButton("Сохранить PDF…");
    auto* bDxf = new QPushButton("Сохранить DXF…");
    bPrint->setShortcut(QKeySequence::Print);
    prev_ = new QPushButton("◀");
    next_ = new QPushButton("▶");
    prev_->setFixedWidth(32);
    next_->setFixedWidth(32);
    sheetLabel_ = new QLabel;
    auto* hint = new QLabel(QString("Масштаб 1:%1 · колесо — увеличить, перетаскивание — сдвиг, двойной щелчок — весь лист").arg(d_.scaleDen));
    hint->setStyleSheet("color: gray");
    bar->addWidget(bPrint);
    bar->addWidget(bPdf);
    bar->addWidget(bDxf);
    bar->addSpacing(16);
    bar->addWidget(prev_);
    bar->addWidget(sheetLabel_);
    bar->addWidget(next_);
    bar->addSpacing(16);
    bar->addWidget(hint, 1);
    auto* bClose = new QPushButton("Закрыть");
    bar->addWidget(bClose);
    lay->addLayout(bar);
    view_ = new SheetView;
    lay->addWidget(view_, 1);
    connect(bPrint, &QPushButton::clicked, this, &DrawingDialog::print);
    connect(bPdf, &QPushButton::clicked, this, &DrawingDialog::savePdf);
    connect(bDxf, &QPushButton::clicked, this, &DrawingDialog::saveDxf);
    connect(bClose, &QPushButton::clicked, this, &QDialog::close);
    connect(prev_, &QPushButton::clicked, this, [this] { showSheet(cur_ - 1); });
    connect(next_, &QPushButton::clicked, this, [this] { showSheet(cur_ + 1); });
    showSheet(0);
}

void DrawingDialog::showSheet(int i) {
    cur_ = std::clamp(i, 0, int(d_.sheets.size()) - 1);
    view_->setSheet(&d_.sheets[size_t(cur_)]);
    sheetLabel_->setText(QString(" Лист %1 из %2 ").arg(cur_ + 1).arg(d_.sheets.size()));
    const bool many = d_.sheets.size() > 1;
    prev_->setVisible(many);
    next_->setVisible(many);
    prev_->setEnabled(cur_ > 0);
    next_->setEnabled(cur_ + 1 < int(d_.sheets.size()));
}

static QString lastDir() {
    const QString d = QSettings().value("drawing/lastDir").toString();
    return d.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) : d;
}

static QString safeName(QString s) {
    for (QChar& c : s)
        if (!(c.isLetterOrNumber() || c == ' ' || c == '-' || c == '_' || c == '.')) c = ' ';
    return s.simplified();
}

void DrawingDialog::print() {
    QPrinter printer(QPrinter::HighResolution);
    printer.setPageOrientation(QPageLayout::Landscape);
    printer.setPageSize(QPageSize(QPageSize::A4));
    printer.setFullPage(true);
    printer.setDocName(QString::fromStdString(d_.title));
    QPrintDialog dlg(&printer, this);
    if (dlg.exec() != QDialog::Accepted) return;
    QPainter p(&printer);
    for (size_t i = 0; i < d_.sheets.size(); ++i) {
        if (i > 0) printer.newPage();
        paintSheet(p, d_.sheets[i], QRectF(printer.pageRect(QPrinter::DevicePixel)));
    }
}

void DrawingDialog::savePdf() {
    const QString fn = QFileDialog::getSaveFileName(this, "Сохранить чертёж в PDF", lastDir() + "/" + safeName(baseName_) + ".pdf",
                                                    "PDF (*.pdf)");
    if (fn.isEmpty()) return;
    QSettings().setValue("drawing/lastDir", QFileInfo(fn).absolutePath());
    QPdfWriter w(fn);
    w.setPageSize(QPageSize(QPageSize::A4));
    w.setPageOrientation(QPageLayout::Landscape);
    w.setPageMargins(QMarginsF(0, 0, 0, 0));
    w.setResolution(600);
    w.setTitle(QString::fromStdString(d_.title));
    w.setCreator("Furni3D");
    QPainter p(&w);
    if (!p.isActive()) {
        QMessageBox::warning(this, "PDF", "Не удалось записать файл:\n" + fn);
        return;
    }
    for (size_t i = 0; i < d_.sheets.size(); ++i) {
        if (i > 0) w.newPage();
        paintSheet(p, d_.sheets[i], QRectF(0, 0, w.width(), w.height()));
    }
    p.end();
}

void DrawingDialog::saveDxf() {
    const QString fn = QFileDialog::getSaveFileName(this, "Сохранить чертёж в DXF", lastDir() + "/" + safeName(baseName_) + ".dxf",
                                                    "DXF (*.dxf)");
    if (fn.isEmpty()) return;
    QSettings().setValue("drawing/lastDir", QFileInfo(fn).absolutePath());
    // все листы — рядом друг с другом; детали в натуральную величину (1:1)
    Sheet all;
    for (size_t i = 0; i < d_.sheets.size(); ++i) {
        const double dx = double(i) * 310;
        const Sheet& s = d_.sheets[i];
        for (auto l : s.lines) { l.x1 += dx; l.x2 += dx; all.lines.push_back(l); }
        for (auto c : s.circles) { c.cx += dx; all.circles.push_back(c); }
        for (auto t : s.texts) { t.x += dx; all.texts.push_back(t); }
    }
    QFile f(fn);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QMessageBox::warning(this, "DXF", "Не удалось записать файл:\n" + fn);
        return;
    }
    f.write(QByteArray::fromStdString(sheetToDxf(all, d_.scaleDen)));
}

}  // namespace f3d
