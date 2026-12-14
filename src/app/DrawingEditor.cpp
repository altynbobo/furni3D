#include "app/DrawingEditor.h"

#include "app/DrawingDialog.h"
#include "app/SceneController.h"

#include <QAction>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDate>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPdfWriter>
#include <QPrintDialog>
#include <QPrinter>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolBar>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <cmath>

namespace f3d {

static QString Q(const std::string& s) { return QString::fromStdString(s); }

QByteArray drawingsPdf(const Project& prj, const std::vector<GeneratedAssembly>& gen, const std::vector<DrawingSheetDef>& defs, int* pages) {
    QByteArray bytes;
    if (pages) *pages = 0;
    if (defs.empty()) return bytes;
    const std::string date = QDate::currentDate().toString("dd.MM.yyyy").toStdString();
    std::vector<BuiltSheet> sheets;
    for (int i = 0; i < int(defs.size()); ++i) {
        SheetContext c;
        c.date = date;
        int n = 0;
        for (int j = 0; j < int(defs.size()); ++j)
            if (defs[size_t(j)].assemblyId == defs[size_t(i)].assemblyId) { ++n; if (j == i) c.sheetNo = n; }
        c.sheetCount = n;
        sheets.push_back(buildDrawingSheet(prj, gen, defs[size_t(i)], c));
    }
    QBuffer buf(&bytes);
    buf.open(QIODevice::WriteOnly);
    QPdfWriter w(&buf);
    w.setResolution(600);
    w.setCreator("Furni3D");
    auto layout = [](const Sheet& s) {
        const QPageSize ps(QSizeF(std::min(s.width, s.height), std::max(s.width, s.height)), QPageSize::Millimeter);
        return QPageLayout(ps, s.width > s.height ? QPageLayout::Landscape : QPageLayout::Portrait, QMarginsF(0, 0, 0, 0));
    };
    w.setPageLayout(layout(sheets[0].sheet));
    {
        QPainter p(&w);
        for (size_t i = 0; i < sheets.size(); ++i) {
            if (i > 0) { w.setPageLayout(layout(sheets[i].sheet)); w.newPage(); }
            paintSheet(p, sheets[i].sheet, QRectF(0, 0, w.width(), w.height()));
        }
    }
    buf.close();
    if (pages) *pages = int(sheets.size());
    return bytes;
}

// ================= холст =================

SheetCanvas::SheetCanvas(QWidget* parent) : QWidget(parent) {
    setMinimumSize(500, 400);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
}

void SheetCanvas::setSheet(const Sheet* s) {
    sheet_ = s;
    update();
}

void SheetCanvas::resetView() {
    zoom_ = 1;
    pan_ = {};
    update();
}

void SheetCanvas::clearSelection() {
    selected_.clear();
    emit selectionChanged(selected_);
    update();
}

QTransform SheetCanvas::paperToWidget() const {
    if (!sheet_) return {};
    const QRectF r = QRectF(rect()).adjusted(16, 16, -16, -16);
    const double k = std::min(r.width() / sheet_->width, r.height() / sheet_->height) * zoom_;
    const QPointF c = r.center() + pan_;
    QTransform t;
    t.translate(c.x() - sheet_->width * k / 2, c.y() + sheet_->height * k / 2);
    t.scale(k, -k);
    return t;
}

QPointF SheetCanvas::toPaper(const QPointF& w) const { return paperToWidget().inverted().map(w); }

static double segDist(const QPointF& p, double x1, double y1, double x2, double y2) {
    const double dx = x2 - x1, dy = y2 - y1, L = dx * dx + dy * dy;
    double t = L > 0 ? ((p.x() - x1) * dx + (p.y() - y1) * dy) / L : 0;
    t = std::clamp(t, 0.0, 1.0);
    return std::hypot(p.x() - (x1 + t * dx), p.y() - (y1 + t * dy));
}

// примерная рамка текста на бумаге
static bool textContains(const DText& t, const QPointF& p, double tol) {
    const double w = std::max(1.0, double(QString::fromStdString(t.text).size())) * t.h * 0.72;
    const double x0 = t.halign == 0 ? 0 : t.halign == 1 ? -w / 2 : -w;
    const double y0 = t.valign == 0 ? 0 : t.valign == 1 ? -t.h / 2 : -t.h;
    // в систему текста
    const double a = -t.angle * M_PI / 180;
    const double lx = (p.x() - t.x) * std::cos(a) - (p.y() - t.y) * std::sin(a);
    const double ly = (p.x() - t.x) * std::sin(a) + (p.y() - t.y) * std::cos(a);
    return lx >= x0 - tol && lx <= x0 + w + tol && ly >= y0 - tol && ly <= y0 + t.h + tol;
}

QString SheetCanvas::hit(const QPointF& p, QString* fullKey) const {
    if (!sheet_) return {};
    const double tol = std::max(0.8, 5.0 / paperToWidget().m11());
    double best = tol;
    std::string key;
    for (const auto& t : sheet_->texts)
        if (!t.key.empty() && textContains(t, p, 0.3)) { best = 0; key = t.key; }
    if (key.empty()) {
        for (const auto& l : sheet_->lines) {
            if (l.key.empty()) continue;
            const double d = segDist(p, l.x1, l.y1, l.x2, l.y2);
            if (d < best) { best = d; key = l.key; }
        }
        for (const auto& c : sheet_->circles) {
            if (c.key.empty()) continue;
            const double d = std::fabs(std::hypot(p.x() - c.cx, p.y() - c.cy) - c.r);
            if (d < best || std::hypot(p.x() - c.cx, p.y() - c.cy) < c.r) { best = std::min(d, best); key = c.key; }
        }
    }
    if (fullKey) *fullKey = Q(key);
    return key.empty() ? QString() : Q(selectUnit(key));
}

const DText* SheetCanvas::textAt(const QPointF& p) const {
    if (!sheet_) return nullptr;
    for (const auto& t : sheet_->texts)
        if (!t.key.empty() && textContains(t, p, 1.0)) return &t;
    return nullptr;
}

void SheetCanvas::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), QColor(58, 62, 70));
    if (!sheet_) return;
    const QTransform t = paperToWidget();
    const QRectF target = t.mapRect(QRectF(0, 0, sheet_->width, sheet_->height));
    paintSheet(p, *sheet_, target);
    // подсветка: выделенное — бирюзовым, под мышью — светлее
    auto highlight = [&](const QString& unit, const QColor& col, const QPointF& d) {
        if (unit.isEmpty()) return;
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        p.setTransform(t);
        p.translate(d);
        QPen pen(col, 2.2 / t.m11());
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        const std::string u = unit.toStdString();
        auto match = [&](const std::string& k) { return !k.empty() && (k == u || selectUnit(k) == u || groupOf(k) == u); };
        for (const auto& l : sheet_->lines) if (match(l.key)) p.drawLine(QPointF(l.x1, l.y1), QPointF(l.x2, l.y2));
        for (const auto& c : sheet_->circles) if (match(c.key)) p.drawEllipse(QPointF(c.cx, c.cy), c.r, c.r);
        QColor fill = col;
        fill.setAlpha(60);
        for (const auto& x : sheet_->texts)
            if (match(x.key)) {
                const double w = std::max(1.0, double(Q(x.text).size())) * x.h * 0.72;
                const double x0 = x.halign == 0 ? 0 : x.halign == 1 ? -w / 2 : -w;
                const double y0 = x.valign == 0 ? 0 : x.valign == 1 ? -x.h / 2 : -x.h;
                p.save();
                p.translate(x.x, x.y);
                p.rotate(x.angle);
                p.fillRect(QRectF(x0 - 0.3, y0 - 0.3, w + 0.6, x.h + 0.6), fill);
                p.restore();
            }
        p.restore();
    };
    if (hover_ != selected_) highlight(hover_, QColor(120, 200, 230), {});
    highlight(selected_, QColor(34, 195, 230), dragging_ ? dragDelta_ : QPointF());
}

void SheetCanvas::wheelEvent(QWheelEvent* e) {
    const double f = e->angleDelta().y() > 0 ? 1.2 : 1 / 1.2;
    const double nz = std::clamp(zoom_ * f, 0.3, 40.0);
    const QPointF c = QRectF(rect()).center() + pan_;
    pan_ += (e->position() - c) * (1 - nz / zoom_);
    zoom_ = nz;
    update();
}

void SheetCanvas::mousePressEvent(QMouseEvent* e) {
    setFocus();
    lastMouse_ = e->position();
    pressPaper_ = toPaper(e->position());
    if (e->button() == Qt::MiddleButton) { panning_ = true; return; }
    if (e->button() != Qt::LeftButton) return;
    const QString h = hit(pressPaper_);
    pressOnItem_ = !h.isEmpty();
    if (h != selected_) {
        selected_ = h;
        emit selectionChanged(selected_);
    }
    panning_ = !pressOnItem_;  // по пустому месту — сдвиг листа
    dragDelta_ = {};
    update();
}

void SheetCanvas::mouseMoveEvent(QMouseEvent* e) {
    if (panning_) {
        pan_ += e->position() - lastMouse_;
        lastMouse_ = e->position();
        update();
        return;
    }
    if (pressOnItem_ && (e->buttons() & Qt::LeftButton) && !selected_.isEmpty()) {
        const QPointF d = toPaper(e->position()) - pressPaper_;
        if (!dragging_ && QLineF(lastMouse_, e->position()).length() < 4) return;
        dragging_ = true;
        // Shift — только по горизонтали или вертикали; шаг 1 мм
        QPointF dd(std::round(d.x()), std::round(d.y()));
        if (e->modifiers() & Qt::ShiftModifier) (std::fabs(dd.x()) > std::fabs(dd.y()) ? dd.ry() : dd.rx()) = 0;
        dragDelta_ = dd;
        update();
        return;
    }
    const QString h = hit(toPaper(e->position()));
    if (h != hover_) {
        hover_ = h;
        setCursor(h.isEmpty() ? Qt::ArrowCursor : Qt::SizeAllCursor);
        update();
    }
}

void SheetCanvas::mouseReleaseEvent(QMouseEvent*) {
    if (dragging_ && !selected_.isEmpty() && (std::fabs(dragDelta_.x()) > 0 || std::fabs(dragDelta_.y()) > 0))
        emit moved(selected_, dragDelta_.x(), dragDelta_.y());
    dragging_ = panning_ = pressOnItem_ = false;
    dragDelta_ = {};
    update();
}

void SheetCanvas::mouseDoubleClickEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    if (const DText* t = textAt(toPaper(e->position()))) emit editTextRequested(Q(t->key), Q(t->text));
    else if (hit(toPaper(e->position())).isEmpty()) resetView();
}

void SheetCanvas::keyPressEvent(QKeyEvent* e) {
    if (!selected_.isEmpty()) {
        if (e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) { emit hideRequested(selected_); return; }
        if (e->key() == Qt::Key_Escape) { clearSelection(); return; }
        const double st = (e->modifiers() & Qt::ShiftModifier) ? 5 : 1;
        switch (e->key()) {
            case Qt::Key_Left: emit moved(selected_, -st, 0); return;
            case Qt::Key_Right: emit moved(selected_, st, 0); return;
            case Qt::Key_Up: emit moved(selected_, 0, st); return;
            case Qt::Key_Down: emit moved(selected_, 0, -st); return;
            default: break;
        }
    }
    QWidget::keyPressEvent(e);
}

void SheetCanvas::contextMenuEvent(QContextMenuEvent* e) {
    const QPointF pp = toPaper(e->pos());
    QString full;
    const QString h = hit(pp, &full);
    if (!h.isEmpty() && h != selected_) { selected_ = h; emit selectionChanged(h); update(); }
    QMenu m(this);
    if (!h.isEmpty()) {
        if (const DText* t = textAt(pp)) {
            const QString k = Q(t->key), cur = Q(t->text);
            m.addAction("Изменить текст…", this, [this, k, cur] { emit editTextRequested(k, cur); });
        }
        m.addAction("Вернуть на место", this, [this, h] { emit resetRequested(h); });
        QAction* hd = m.addAction("Скрыть", this, [this, h] { emit hideRequested(h); });
        hd->setShortcut(QKeySequence::Delete);
        m.addSeparator();
    }
    m.addAction("Показать скрытые элементы листа", this, [this] { emit showHiddenRequested(); });
    m.addAction("Весь лист", this, &SheetCanvas::resetView);
    m.exec(e->globalPos());
}

// ================= окно =================

DrawingEditor::DrawingEditor(SceneController* ctl, QWidget* parent) : QMainWindow(parent), ctl_(ctl) {
    setWindowTitle("Чертежи — Furni3D");
    setAttribute(Qt::WA_DeleteOnClose, false);
    resize(1400, 900);
    canvas_ = new SheetCanvas;
    setCentralWidget(canvas_);

    // ---- панель инструментов ----
    QToolBar* tb = addToolBar("Чертежи");
    tb->setMovable(false);
    tb->setToolButtonStyle(Qt::ToolButtonTextOnly);
    tb->addAction("+ Сборочный чертёж…", this, &DrawingEditor::addAssemblyDrawing);
    tb->addAction("+ Пустой лист", this, &DrawingEditor::addBlankSheet);
    tb->addAction("Удалить лист", this, &DrawingEditor::removeSheet);
    tb->addSeparator();
    QAction* undo = tb->addAction("Отменить", this, [this] { ctl_->undo(); });
    undo->setShortcut(QKeySequence::Undo);
    QAction* redo = tb->addAction("Повторить", this, [this] { ctl_->redo(); });
    redo->setShortcut(QKeySequence::Redo);
    tb->addSeparator();
    tb->addAction("Оформление…", this, &DrawingEditor::styleDialog);
    tb->addSeparator();
    QAction* pr = tb->addAction("Печать…", this, &DrawingEditor::printAll);
    pr->setShortcut(QKeySequence::Print);
    tb->addAction("PDF (все листы)…", this, &DrawingEditor::exportPdf);
    tb->addAction("DXF (этот лист)…", this, &DrawingEditor::exportDxf);

    // ---- листы и свойства ----
    auto* dock = new QDockWidget("Листы", this);
    dock->setFeatures(QDockWidget::NoDockWidgetFeatures);
    auto* side = new QWidget;
    auto* sl = new QVBoxLayout(side);
    list_ = new QListWidget;
    list_->setMaximumHeight(170);
    sl->addWidget(list_);

    auto* props = new QGroupBox("Лист");
    auto* f = new QFormLayout(props);
    name_ = new QLineEdit;
    f->addRow("Название:", name_);
    paper_ = new QComboBox;
    for (auto p : {PaperSize::A4, PaperSize::A3, PaperSize::A2, PaperSize::A1, PaperSize::A0, PaperSize::Custom})
        paper_->addItem(paperName(p), int(p));
    f->addRow("Формат:", paper_);
    orient_ = new QComboBox;
    orient_->addItems({"Альбомная", "Книжная"});
    f->addRow("Ориентация:", orient_);
    auto* cw = new QWidget;
    auto* ch = new QHBoxLayout(cw);
    ch->setContentsMargins(0, 0, 0, 0);
    customW_ = new QDoubleSpinBox;
    customH_ = new QDoubleSpinBox;
    for (auto* s : {customW_, customH_}) { s->setRange(50, 5000); s->setDecimals(0); s->setSuffix(" мм"); ch->addWidget(s); }
    f->addRow("Свой размер:", cw);
    scale_ = new QComboBox;
    scale_->addItem("Авто", 0);
    for (int k : {1, 2, 4, 5, 10, 15, 20, 25, 40, 50, 75, 100}) scale_->addItem(QString("1:%1").arg(k), k);
    f->addRow("Масштаб:", scale_);
    vFront_ = new QCheckBox("спереди без дверей");
    vFrontDoors_ = new QCheckBox("спереди с дверями");
    vSide_ = new QCheckBox("слева");
    vTop_ = new QCheckBox("сверху");
    auto* vw = new QWidget;
    auto* vl = new QGridLayout(vw);
    vl->setContentsMargins(0, 0, 0, 0);
    vl->addWidget(vFront_, 0, 0); vl->addWidget(vFrontDoors_, 0, 1); vl->addWidget(vSide_, 1, 0); vl->addWidget(vTop_, 1, 1);
    f->addRow("Виды:", vw);
    cSpec_ = new QCheckBox("спецификация");
    cHw_ = new QCheckBox("фурнитура");
    auto* tw = new QWidget;
    auto* tl = new QHBoxLayout(tw);
    tl->setContentsMargins(0, 0, 0, 0);
    tl->addWidget(cSpec_);
    tl->addWidget(cHw_);
    f->addRow("Таблицы:", tw);
    sl->addWidget(props);

    auto* tbox = new QGroupBox("Штамп (пусто — автоматически)");
    auto* tbl = new QVBoxLayout(tbox);
    title_ = new QTableWidget(0, 2);
    title_->setHorizontalHeaderLabels({"Поле", "Значение"});
    title_->horizontalHeader()->setStretchLastSection(true);
    title_->verticalHeader()->hide();
    title_->setMinimumHeight(190);
    tbl->addWidget(title_);
    sl->addWidget(tbox);

    auto* reset = new QPushButton("Сбросить все ручные правки листа");
    sl->addWidget(reset);
    warn_ = new QLabel;
    warn_->setWordWrap(true);
    warn_->setStyleSheet("color: #e0a040");
    sl->addWidget(warn_);
    auto* hint = new QLabel("Щелчок — выбрать элемент, перетаскивание — сдвинуть (Shift — по оси), стрелки — по 1 мм, "
                            "Delete — скрыть, двойной щелчок по тексту — изменить. Колесо — масштаб, перетаскивание "
                            "по пустому месту — сдвиг листа. Чертёж обновляется сам при изменении изделия.");
    hint->setWordWrap(true);
    hint->setStyleSheet("color: gray");
    sl->addWidget(hint);
    sl->addStretch(1);
    auto* scroll = new QScrollArea;
    scroll->setWidget(side);
    scroll->setWidgetResizable(true);
    scroll->setMinimumWidth(330);
    dock->setWidget(scroll);
    addDockWidget(Qt::LeftDockWidgetArea, dock);

    // ---- связи ----
    connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
        const auto& d = ctl_->project().drawings;
        curId_ = row >= 0 && row < int(d.size()) ? Q(d[size_t(row)].id) : QString();
        canvas_->clearSelection();
        fillProps();
        rebuildSheet();
        canvas_->resetView();
    });
    auto edit = [this](const std::function<void(DrawingSheetDef&)>& fn, const std::string& label) {
        if (filling_) return;
        auto d = currentDef();
        if (!d) return;
        fn(*d);
        commit(*d, label);
    };
    connect(name_, &QLineEdit::editingFinished, this, [this, edit] {
        edit([this](DrawingSheetDef& d) { d.name = name_->text().toStdString(); }, "Чертёж: название листа");
    });
    connect(paper_, &QComboBox::currentIndexChanged, this, [this, edit] {
        edit([this](DrawingSheetDef& d) { d.paper = PaperSize(paper_->currentData().toInt()); }, "Чертёж: формат листа");
    });
    connect(orient_, &QComboBox::currentIndexChanged, this, [this, edit] {
        edit([this](DrawingSheetDef& d) { d.landscape = orient_->currentIndex() == 0; }, "Чертёж: ориентация листа");
    });
    for (auto* s : {customW_, customH_})
        connect(s, &QDoubleSpinBox::editingFinished, this, [this, edit] {
            edit([this](DrawingSheetDef& d) { d.customW = customW_->value(); d.customH = customH_->value(); }, "Чертёж: размер листа");
        });
    connect(scale_, &QComboBox::currentIndexChanged, this, [this, edit] {
        edit([this](DrawingSheetDef& d) { d.scaleDen = scale_->currentData().toInt(); }, "Чертёж: масштаб");
    });
    auto viewFlag = [this, edit](QCheckBox* c, unsigned flag) {
        connect(c, &QCheckBox::toggled, this, [edit, flag](bool on) {
            edit([flag, on](DrawingSheetDef& d) { d.views = on ? (d.views | flag) : (d.views & ~flag); }, "Чертёж: виды");
        });
    };
    viewFlag(vFront_, ViewFrontNoDoors);
    viewFlag(vFrontDoors_, ViewFrontDoors);
    viewFlag(vSide_, ViewSide);
    viewFlag(vTop_, ViewTop);
    connect(cSpec_, &QCheckBox::toggled, this, [edit](bool on) { edit([on](DrawingSheetDef& d) { d.showSpec = on; }, "Чертёж: таблицы"); });
    connect(cHw_, &QCheckBox::toggled, this, [edit](bool on) { edit([on](DrawingSheetDef& d) { d.showHardware = on; }, "Чертёж: таблицы"); });
    connect(title_, &QTableWidget::cellChanged, this, [this, edit](int row, int col) {
        if (col != 1) return;
        const std::string label = title_->item(row, 0)->text().toStdString();
        const std::string val = title_->item(row, 1)->text().trimmed().toStdString();
        edit([&](DrawingSheetDef& d) {
            if (val.empty()) d.titleValues.erase(label);
            else d.titleValues[label] = val;
        }, "Чертёж: штамп");
    });
    connect(reset, &QPushButton::clicked, this, [edit] {
        edit([](DrawingSheetDef& d) { d.overrides.clear(); d.titleValues.clear(); }, "Чертёж: сброшены ручные правки");
    });

    // холст → правки
    connect(canvas_, &SheetCanvas::moved, this, [edit](const QString& unit, double dx, double dy) {
        edit([&](DrawingSheetDef& d) {
            auto& o = d.overrides[unit.toStdString()];
            o.dx += dx;
            o.dy += dy;
        }, "Чертёж: сдвиг элемента");
    });
    connect(canvas_, &SheetCanvas::hideRequested, this, [this, edit](const QString& unit) {
        edit([&](DrawingSheetDef& d) { d.overrides[unit.toStdString()].hidden = true; }, "Чертёж: скрыт элемент");
        canvas_->clearSelection();
        statusBar()->showMessage("Элемент скрыт. Вернуть: правая кнопка → «Показать скрытые элементы листа» или Ctrl+Z", 6000);
    });
    connect(canvas_, &SheetCanvas::resetRequested, this, [edit](const QString& unit) {
        edit([&](DrawingSheetDef& d) {
            auto it = d.overrides.find(unit.toStdString());
            if (it != d.overrides.end()) { it->second.dx = it->second.dy = 0; }
        }, "Чертёж: элемент на место");
    });
    connect(canvas_, &SheetCanvas::showHiddenRequested, this, [edit] {
        edit([](DrawingSheetDef& d) { for (auto& [k, o] : d.overrides) o.hidden = false; }, "Чертёж: показаны скрытые элементы");
    });
    connect(canvas_, &SheetCanvas::editTextRequested, this, [this, edit](const QString& key, const QString& cur) {
        bool ok = false;
        const QString t = QInputDialog::getText(this, "Текст", "Текст (пусто — вернуть автоматический):", QLineEdit::Normal, cur, &ok);
        if (!ok) return;
        edit([&](DrawingSheetDef& d) {
            auto& o = d.overrides[key.toStdString()];
            o.hasText = !t.isEmpty();
            o.text = t.toStdString();
        }, "Чертёж: изменён текст");
    });
    connect(canvas_, &SheetCanvas::selectionChanged, this, [this](const QString& u) {
        if (!u.isEmpty()) statusBar()->showMessage("Выбрано: " + u, 4000);
    });

    // модель изменилась — чертёж перестраивается сам
    connect(ctl_, &SceneController::drawingsChanged, this, [this] { rebuildList(); });
    connect(ctl_, &SceneController::shapesReady, this, [this] { rebuildSheet(); });
    connect(ctl_, &SceneController::structureChanged, this, [this] { rebuildList(); });
    rebuildList();
}

int DrawingEditor::current() const {
    const auto& d = ctl_->project().drawings;
    for (size_t i = 0; i < d.size(); ++i) if (Q(d[i].id) == curId_) return int(i);
    return -1;
}

std::optional<DrawingSheetDef> DrawingEditor::currentDef() const {
    const int i = current();
    if (i < 0) return std::nullopt;
    return ctl_->project().drawings[size_t(i)];
}

void DrawingEditor::commit(const DrawingSheetDef& d, const std::string& label) {
    auto all = ctl_->project().drawings;
    for (auto& x : all) if (x.id == d.id) x = d;
    ctl_->setDrawings(all, label);
}

SheetContext DrawingEditor::contextFor(int index) const {
    // нумерация листов — в пределах одного изделия
    const auto& d = ctl_->project().drawings;
    SheetContext c;
    c.date = QDate::currentDate().toString("dd.MM.yyyy").toStdString();
    int n = 0, no = 1;
    for (int i = 0; i < int(d.size()); ++i)
        if (d[size_t(i)].assemblyId == d[size_t(index)].assemblyId) {
            ++n;
            if (i == index) no = n;
        }
    c.sheetNo = no;
    c.sheetCount = n;
    return c;
}

BuiltSheet DrawingEditor::buildAt(int index, const DrawingSheetDef* def) const {
    const auto& d = ctl_->project().drawings;
    return buildDrawingSheet(ctl_->project(), ctl_->generated(), def ? *def : d[size_t(index)], contextFor(index));
}

void DrawingEditor::rebuildList() {
    const auto& d = ctl_->project().drawings;
    QSignalBlocker b(list_);
    list_->clear();
    int sel = -1;
    for (size_t i = 0; i < d.size(); ++i) {
        list_->addItem(QString("%1  ·  %2").arg(Q(d[i].name), paperName(d[i].paper)));
        if (Q(d[i].id) == curId_) sel = int(i);
    }
    if (sel < 0 && !d.empty()) { sel = 0; curId_ = Q(d[0].id); }
    if (d.empty()) curId_.clear();
    list_->setCurrentRow(sel);
    fillProps();
    rebuildSheet();
}

void DrawingEditor::rebuildSheet() {
    const int i = current();
    if (i < 0) {
        built_ = {};
        canvas_->setSheet(nullptr);
        warn_->clear();
        return;
    }
    built_ = buildAt(i);
    canvas_->setSheet(&built_.sheet);
    QStringList w;
    for (const auto& x : built_.warnings) w << "⚠ " + Q(x);
    warn_->setText(w.join("\n"));
    if (scale_->currentData().toInt() == 0) scale_->setItemText(0, QString("Авто (1:%1)").arg(built_.scaleDen));
}

void DrawingEditor::fillProps() {
    filling_ = true;
    const auto d = currentDef();
    for (QWidget* w : std::initializer_list<QWidget*>{name_, paper_, orient_, customW_, customH_, scale_, vFront_, vFrontDoors_, vSide_, vTop_,
                                                      cSpec_, cHw_, title_})
        w->setEnabled(d.has_value());
    if (d) {
        name_->setText(Q(d->name));
        paper_->setCurrentIndex(paper_->findData(int(d->paper)));
        orient_->setCurrentIndex(d->landscape ? 0 : 1);
        customW_->setValue(d->customW);
        customH_->setValue(d->customH);
        customW_->setEnabled(d->paper == PaperSize::Custom);
        customH_->setEnabled(d->paper == PaperSize::Custom);
        const int si = scale_->findData(d->scaleDen);
        scale_->setCurrentIndex(si < 0 ? 0 : si);
        scale_->setItemText(0, "Авто");
        const bool views = d->content == SheetContent::AssemblyViews;
        for (auto* c : {vFront_, vFrontDoors_, vSide_, vTop_}) c->setEnabled(views);
        scale_->setEnabled(views);
        vFront_->setChecked(d->views & ViewFrontNoDoors);
        vFrontDoors_->setChecked(d->views & ViewFrontDoors);
        vSide_->setChecked(d->views & ViewSide);
        vTop_->setChecked(d->views & ViewTop);
        cSpec_->setEnabled(d->content == SheetContent::Specification);
        cHw_->setEnabled(d->content == SheetContent::Specification);
        cSpec_->setChecked(d->showSpec);
        cHw_->setChecked(d->showHardware);
        const auto& fields = ctl_->project().drawingStyle.titleFields;
        title_->setRowCount(int(fields.size()));
        for (int r = 0; r < int(fields.size()); ++r) {
            auto* k = new QTableWidgetItem(Q(fields[size_t(r)].label));
            k->setFlags(k->flags() & ~Qt::ItemIsEditable);
            title_->setItem(r, 0, k);
            auto it = d->titleValues.find(fields[size_t(r)].label);
            auto* v = new QTableWidgetItem(it == d->titleValues.end() ? QString() : Q(it->second));
            v->setToolTip("Автоматически: " + Q(fields[size_t(r)].value));
            title_->setItem(r, 1, v);
        }
    } else {
        title_->setRowCount(0);
        name_->clear();
    }
    filling_ = false;
}

void DrawingEditor::openSheetsFor(const QString& assemblyId) {
    const auto& d = ctl_->project().drawings;
    for (const auto& x : d)
        if (Q(x.assemblyId) == assemblyId) {
            curId_ = Q(x.id);
            rebuildList();
            show();
            raise();
            activateWindow();
            return;
        }
    const Assembly* a = ctl_->project().assembly(assemblyId.toStdString());
    if (a) {
        auto all = d;
        auto sheets = makeAssemblySheets(a->id, a->name);
        curId_ = Q(sheets[0].id);
        all.insert(all.end(), sheets.begin(), sheets.end());
        ctl_->setDrawings(all, "Сборочный чертёж: " + a->name);
    }
    rebuildList();
    show();
    raise();
    activateWindow();
}

void DrawingEditor::addAssemblyDrawing() {
    const auto& as = ctl_->project().assemblies;
    if (as.empty()) {
        QMessageBox::information(this, "Сборочный чертёж", "В проекте нет изделий.");
        return;
    }
    QStringList names;
    for (const auto& a : as) names << Q(a.name);
    bool ok = false;
    const QString n = QInputDialog::getItem(this, "Сборочный чертёж", "Изделие:", names, 0, false, &ok);
    if (!ok) return;
    const auto& a = as[size_t(names.indexOf(n))];
    auto all = ctl_->project().drawings;
    auto sheets = makeAssemblySheets(a.id, a.name);
    curId_ = Q(sheets[0].id);
    all.insert(all.end(), sheets.begin(), sheets.end());
    ctl_->setDrawings(all, "Сборочный чертёж: " + a.name);
}

void DrawingEditor::addBlankSheet() {
    DrawingSheetDef d;
    d.id = newId();
    d.name = "Лист " + std::to_string(ctl_->project().drawings.size() + 1);
    d.content = SheetContent::Blank;
    if (auto c = currentDef()) d.assemblyId = c->assemblyId;
    auto all = ctl_->project().drawings;
    all.push_back(d);
    curId_ = Q(d.id);
    ctl_->setDrawings(all, "Чертёж: новый лист");
}

void DrawingEditor::removeSheet() {
    const int i = current();
    if (i < 0) return;
    auto all = ctl_->project().drawings;
    const std::string name = all[size_t(i)].name;
    if (QMessageBox::question(this, "Удалить лист", "Удалить лист «" + Q(name) + "»? (Ctrl+Z — вернуть)") != QMessageBox::Yes) return;
    all.erase(all.begin() + i);
    curId_.clear();
    ctl_->setDrawings(all, "Чертёж: удалён лист «" + name + "»");
}

// ---------- оформление ----------

static void fillColumns(QTableWidget* t, const std::vector<TableColumn>& cols) {
    t->setRowCount(int(cols.size()));
    for (int r = 0; r < int(cols.size()); ++r) {
        const auto& c = cols[size_t(r)];
        auto* show = new QTableWidgetItem;
        show->setCheckState(c.visible ? Qt::Checked : Qt::Unchecked);
        show->setData(Qt::UserRole, Q(c.key));
        t->setItem(r, 0, show);
        t->setItem(r, 1, new QTableWidgetItem(Q(c.title)));
        auto* w = new QTableWidgetItem;
        w->setData(Qt::EditRole, c.width);
        t->setItem(r, 2, w);
        auto* al = new QComboBox;
        al->addItems({"влево", "по центру", "вправо"});
        al->setCurrentIndex(c.align);
        t->setCellWidget(r, 3, al);
    }
}

static std::vector<TableColumn> readColumns(QTableWidget* t) {
    std::vector<TableColumn> out;
    for (int r = 0; r < t->rowCount(); ++r) {
        TableColumn c;
        c.key = t->item(r, 0)->data(Qt::UserRole).toString().toStdString();
        c.visible = t->item(r, 0)->checkState() == Qt::Checked;
        c.title = t->item(r, 1)->text().toStdString();
        c.width = std::max(3.0, t->item(r, 2)->data(Qt::EditRole).toDouble());
        c.align = qobject_cast<QComboBox*>(t->cellWidget(r, 3))->currentIndex();
        out.push_back(c);
    }
    return out;
}

static QWidget* columnsEditor(QTableWidget*& t, const std::vector<TableColumn>& cols) {
    auto* w = new QWidget;
    auto* l = new QVBoxLayout(w);
    t = new QTableWidget(0, 4);
    t->setHorizontalHeaderLabels({"Показ.", "Заголовок", "Ширина, мм", "Выравнивание"});
    t->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    t->verticalHeader()->hide();
    fillColumns(t, cols);
    l->addWidget(t);
    auto* row = new QHBoxLayout;
    auto* up = new QPushButton("▲ Выше");
    auto* dn = new QPushButton("▼ Ниже");
    row->addWidget(up);
    row->addWidget(dn);
    row->addStretch(1);
    l->addLayout(row);
    auto move = [t](int dir) {
        const int r = t->currentRow(), n = r + dir;
        if (r < 0 || n < 0 || n >= t->rowCount()) return;
        auto cols2 = readColumns(t);
        std::swap(cols2[size_t(r)], cols2[size_t(n)]);
        fillColumns(t, cols2);
        t->setCurrentCell(n, 1);
    };
    QObject::connect(up, &QPushButton::clicked, t, [move] { move(-1); });
    QObject::connect(dn, &QPushButton::clicked, t, [move] { move(1); });
    return w;
}

void DrawingEditor::styleDialog() {
    DrawingStyle st = ctl_->project().drawingStyle;
    QDialog dlg(this);
    dlg.setWindowTitle("Оформление чертежей");
    dlg.resize(640, 560);
    auto* lay = new QVBoxLayout(&dlg);
    auto* tabs = new QTabWidget;
    lay->addWidget(tabs);

    auto* gen = new QWidget;
    auto* f = new QFormLayout(gen);
    auto spin = [&](double v, double lo, double hi, const char* label, double step = 0.5) {
        auto* s = new QDoubleSpinBox;
        s->setRange(lo, hi); s->setDecimals(1); s->setSingleStep(step); s->setSuffix(" мм"); s->setValue(v);
        f->addRow(label, s);
        return s;
    };
    auto* fText = spin(st.fontText, 1.5, 14, "Шрифт текста и размеров:");
    auto* fTable = spin(st.fontTable, 1.5, 10, "Шрифт таблиц:");
    auto* fTitle = spin(st.fontTitle, 2.5, 20, "Шрифт заголовков:");
    auto* rowH = spin(st.rowHeight, 4, 20, "Высота строки таблиц:");
    auto* mL = spin(st.marginLeft, 0, 50, "Поле слева (подшивка):", 1);
    auto* m = spin(st.margin, 0, 30, "Остальные поля:", 1);
    auto* tW = spin(st.titleWidth, 80, 400, "Ширина штампа:", 5);
    auto* tR = spin(st.titleRowHeight, 4, 15, "Высота строки штампа:");
    auto* des = new QLineEdit(Q(st.designer));
    f->addRow("Разработал:", des);
    tabs->addTab(gen, "Общие");

    // штамп
    auto* tw = new QWidget;
    auto* tl = new QVBoxLayout(tw);
    auto* tt = new QTableWidget(int(st.titleFields.size()), 2);
    tt->setHorizontalHeaderLabels({"Подпись", "Значение (шаблон)"});
    tt->horizontalHeader()->setStretchLastSection(true);
    tt->verticalHeader()->hide();
    for (int r = 0; r < int(st.titleFields.size()); ++r) {
        tt->setItem(r, 0, new QTableWidgetItem(Q(st.titleFields[size_t(r)].label)));
        tt->setItem(r, 1, new QTableWidgetItem(Q(st.titleFields[size_t(r)].value)));
    }
    tl->addWidget(tt);
    auto* tr = new QHBoxLayout;
    auto* add = new QPushButton("+ Строка");
    auto* del = new QPushButton("− Удалить строку");
    tr->addWidget(add);
    tr->addWidget(del);
    tr->addStretch(1);
    tl->addLayout(tr);
    auto* th = new QLabel("Подстановки: {assembly} — изделие, {project} — проект, {designer} — разработал, {date} — дата, "
                          "{scale} — масштаб, {sheet}/{sheets} — лист/листов, {format} — формат.");
    th->setWordWrap(true);
    th->setStyleSheet("color: gray");
    tl->addWidget(th);
    QObject::connect(add, &QPushButton::clicked, tt, [tt] {
        tt->insertRow(tt->rowCount());
        tt->setItem(tt->rowCount() - 1, 0, new QTableWidgetItem("Поле"));
        tt->setItem(tt->rowCount() - 1, 1, new QTableWidgetItem(""));
    });
    QObject::connect(del, &QPushButton::clicked, tt, [tt] { if (tt->currentRow() >= 0) tt->removeRow(tt->currentRow()); });
    tabs->addTab(tw, "Штамп");

    QTableWidget* specT = nullptr;
    QTableWidget* hwT = nullptr;
    tabs->addTab(columnsEditor(specT, st.specColumns), "Колонки спецификации");
    tabs->addTab(columnsEditor(hwT, st.hardwareColumns), "Колонки фурнитуры");

    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults);
    lay->addWidget(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    bb->button(QDialogButtonBox::RestoreDefaults)->setText("По умолчанию");
    bb->button(QDialogButtonBox::Cancel)->setText("Отмена");
    bool restore = false;
    connect(bb->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, &dlg, [&] { restore = true; dlg.accept(); });
    if (dlg.exec() != QDialog::Accepted) return;
    if (restore) {
        const std::string designer = st.designer;
        st = defaultDrawingStyle();
        st.designer = designer;
        ctl_->setDrawingStyle(st, "Оформление чертежей: по умолчанию");
        return;
    }
    st.fontText = fText->value(); st.fontTable = fTable->value(); st.fontTitle = fTitle->value(); st.rowHeight = rowH->value();
    st.marginLeft = mL->value(); st.margin = m->value(); st.titleWidth = tW->value(); st.titleRowHeight = tR->value();
    st.designer = des->text().trimmed().toStdString();
    st.titleFields.clear();
    for (int r = 0; r < tt->rowCount(); ++r)
        if (tt->item(r, 0) && !tt->item(r, 0)->text().trimmed().isEmpty())
            st.titleFields.push_back({tt->item(r, 0)->text().trimmed().toStdString(), tt->item(r, 1) ? tt->item(r, 1)->text().toStdString() : ""});
    st.specColumns = readColumns(specT);
    st.hardwareColumns = readColumns(hwT);
    ctl_->setDrawingStyle(st, "Оформление чертежей");
}

// ---------- вывод ----------

static QString lastDir() {
    const QString d = QSettings().value("drawing/lastDir").toString();
    return d.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) : d;
}

static QPageLayout pageFor(const Sheet& s) {
    const QPageSize ps(QSizeF(std::min(s.width, s.height), std::max(s.width, s.height)), QPageSize::Millimeter);
    return QPageLayout(ps, s.width > s.height ? QPageLayout::Landscape : QPageLayout::Portrait, QMarginsF(0, 0, 0, 0));
}

void DrawingEditor::exportPdf() {
    const auto& d = ctl_->project().drawings;
    if (d.empty()) return;
    QString base = QString::fromStdString(ctl_->project().info.name);
    for (QChar& c : base) if (!(c.isLetterOrNumber() || c == ' ' || c == '-' || c == '_')) c = ' ';
    const QString fn = QFileDialog::getSaveFileName(this, "Чертежи в PDF", lastDir() + "/" + base.simplified() + " - чертежи.pdf", "PDF (*.pdf)");
    if (fn.isEmpty()) return;
    QSettings().setValue("drawing/lastDir", QFileInfo(fn).absolutePath());
    std::vector<BuiltSheet> sheets;
    for (int i = 0; i < int(d.size()); ++i) sheets.push_back(buildAt(i));
    QPdfWriter w(fn);
    w.setResolution(600);
    w.setCreator("Furni3D");
    w.setTitle(QString::fromStdString(ctl_->project().info.name) + " — чертежи");
    w.setPageLayout(pageFor(sheets[0].sheet));
    QPainter p(&w);
    if (!p.isActive()) {
        QMessageBox::warning(this, "PDF", "Не удалось записать файл:\n" + fn);
        return;
    }
    for (size_t i = 0; i < sheets.size(); ++i) {
        if (i > 0) {
            w.setPageLayout(pageFor(sheets[i].sheet));
            w.newPage();
        }
        paintSheet(p, sheets[i].sheet, QRectF(0, 0, w.width(), w.height()));
    }
    p.end();
    statusBar()->showMessage(QString("Сохранено листов: %1 — %2").arg(sheets.size()).arg(fn), 8000);
}

void DrawingEditor::printAll() {
    const auto& d = ctl_->project().drawings;
    if (d.empty()) return;
    QPrinter printer(QPrinter::HighResolution);
    printer.setFullPage(true);
    std::vector<BuiltSheet> sheets;
    for (int i = 0; i < int(d.size()); ++i) sheets.push_back(buildAt(i));
    printer.setPageLayout(pageFor(sheets[0].sheet));
    QPrintDialog dlg(&printer, this);
    dlg.setOption(QAbstractPrintDialog::PrintPageRange, true);
    if (dlg.exec() != QDialog::Accepted) return;
    QPainter p(&printer);
    for (size_t i = 0; i < sheets.size(); ++i) {
        if (i > 0) {
            printer.setPageLayout(pageFor(sheets[i].sheet));
            printer.newPage();
        }
        paintSheet(p, sheets[i].sheet, QRectF(printer.pageRect(QPrinter::DevicePixel)));
    }
}

void DrawingEditor::exportDxf() {
    const int i = current();
    if (i < 0) return;
    QString base = Q(ctl_->project().drawings[size_t(i)].name);
    for (QChar& c : base) if (!(c.isLetterOrNumber() || c == ' ' || c == '-' || c == '_')) c = ' ';
    const QString fn = QFileDialog::getSaveFileName(this, "Лист в DXF", lastDir() + "/" + base.simplified() + ".dxf", "DXF (*.dxf)");
    if (fn.isEmpty()) return;
    QSettings().setValue("drawing/lastDir", QFileInfo(fn).absolutePath());
    QFile f(fn);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QMessageBox::warning(this, "DXF", "Не удалось записать файл:\n" + fn);
        return;
    }
    // виды — в натуральную величину изделия (лист увеличен в масштаб)
    f.write(QByteArray::fromStdString(sheetToDxf(built_.sheet, std::max(1, built_.scaleDen))));
}

}  // namespace f3d
