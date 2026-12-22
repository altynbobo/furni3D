#include "PropertyPanel.h"
#include "ContourDialog.h"
#include "furniture/Contour.h"
#include <QFrame>
#include "io/Templates.h"

#include <QDialog>
#include <QMenu>
#include <map>
#include <QInputDialog>
#include <QTreeWidget>
#include <QDialogButtonBox>
#include <QSpinBox>
#include <functional>
#include <algorithm>
#include <QGridLayout>
#include <array>
#include <cmath>
#include <QCheckBox>
#include <set>
#include <QApplication>
#include <QEvent>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHash>
#include <QHBoxLayout>
#include <QPushButton>
#include <QRegularExpression>
#include <QToolButton>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include "furniture/CabinetGenerator.h"
#include "furniture/Room.h"
#include "furniture/Layout.h"

namespace f3d {

static QString Q(const std::string& s) { return QString::fromStdString(s); }

// Сворачиваемый раздел панели свойств (как в макете: «Параметры», «Размеры», «Видимость» …).
// Состояние «развёрнут/свёрнут» запоминается по заголовку на время работы программы.
class Section : public QWidget {
public:
    explicit Section(const QString& title, bool open = true) : QWidget() {
        const QString key = QString(title).remove(QRegularExpression(" \\(.*\\)"));
        const bool isOpen = state.value(key, open);
        auto* l = new QVBoxLayout(this);
        l->setContentsMargins(0, 0, 0, 0);
        l->setSpacing(4);
        auto* h = new QToolButton;
        h->setObjectName("sectionHeader");
        h->setText(title);
        h->setCheckable(true);
        h->setChecked(isOpen);
        h->setArrowType(isOpen ? Qt::DownArrow : Qt::RightArrow);
        h->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        h->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        body_ = new QWidget(this);  // сразу с родителем: иначе setVisible покажет его отдельным окном
        l->addWidget(h);
        l->addWidget(body_);
        if (!isOpen) body_->hide();
        QObject::connect(h, &QToolButton::toggled, body_, [this, h, key](bool on) {
            body_->setVisible(on);
            h->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
            state[key] = on;
        });
    }
    QWidget* body() const { return body_; }

private:
    QWidget* body_;
    static inline QHash<QString, bool> state;
};
static QString mm(double v) { return QString::number(v, 'f', v == std::floor(v) ? 0 : 1).replace('.', ','); }

static QLabel* title(const QString& t, const QString& sub = {}) {
    auto* l = new QLabel("<b style='font-size:13pt'>" + t.toHtmlEscaped() + "</b>" +
                         (sub.isEmpty() ? QString() : "<br><span style='color:gray'>" + sub.toHtmlEscaped() + "</span>"));
    l->setTextFormat(Qt::RichText);
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return l;
}

PropertyPanel::PropertyPanel(SceneController* ctl, QWidget* parent) : QWidget(parent), ctl_(ctl) {
    auto* l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    scroll_ = new QScrollArea(this);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->setFrameShape(QFrame::NoFrame);
    connect(scroll_->verticalScrollBar(), &QScrollBar::rangeChanged, this, [this](int, int mx) {
        if (pendingScroll_ > 0 && mx >= pendingScroll_) {
            scroll_->verticalScrollBar()->setValue(pendingScroll_);
            pendingScroll_ = -1;
        }
    });
    l->addWidget(scroll_);
    showObject({});
}

void PropertyPanel::clear() {
    body_ = new QWidget;
    lay_ = new QVBoxLayout(body_);
    lay_->setContentsMargins(8, 8, 14, 8);
    lay_->setSpacing(8);
    scroll_->setWidget(body_);  // старый виджет удаляется областью прокрутки
}

void PropertyPanel::showObject(const QString& id) {
    // тот же объект после правки — прокрутка остаётся на месте (длинные списки: соединения, ниши)
    const bool same = id == id_;
    const int keepScroll = same ? scroll_->verticalScrollBar()->value() : -1;
    // ставится, когда панель дорастёт до прежней высоты (rangeChanged); повторная пересборка подряд её не затирает
    if (!same) pendingScroll_ = -1;
    else if (keepScroll > 0) pendingScroll_ = keepScroll;
    id_ = id;
    clear();
    if (keepScroll > 0)
        QTimer::singleShot(400, this, [this] { pendingScroll_ = -1; });   // не прыгать позже, если панель стала короче
    const std::string sid = id.toStdString();
    const Project& prj = ctl_->project();
    if (const Assembly* a = prj.assembly(sid)) buildAssembly(*a);
    else {
        const GeneratedAssembly* g = nullptr;
        if (const Part* p = ctl_->findPart(sid, &g)) buildPart(*p, *g);
        else {
            bool found = false;
            for (const auto& o : prj.imported)
                if (o.id == sid) { buildImported(o); found = true; }
            if (const Room* rm = prj.room(sid)) {
                found = true;
                const Room r = *rm;
                lay_->addWidget(title(Q(r.name), QString("Помещение · %1 стен · ID %2%3").arg(r.points.size()).arg(Q(r.id).left(8))
                                                   .arg(r.locked ? " · заблокировано" : "")));
                auto* sec = new Section("Размеры", true);
                auto* f = new QFormLayout(sec->body());
                f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
                auto spin = [&](double v, const QString& label) {
                    auto* s = new QDoubleSpinBox;
                    s->setRange(10, 100000);
                    s->setDecimals(0);
                    s->setSingleStep(50);
                    s->setSuffix(" мм");
                    s->setValue(v);
                    s->setKeyboardTracking(false);
                    s->setButtonSymbols(QAbstractSpinBox::NoButtons);
                    f->addRow(label, s);
                    return s;
                };
                double rw = 0, rl = 0;
                const bool rect = isRectRoom(r, &rw, &rl);
                QDoubleSpinBox* sw = rect ? spin(rw, "Ширина (X):") : nullptr;
                QDoubleSpinBox* sl = rect ? spin(rl, "Длина (Y):") : nullptr;
                auto* sh = spin(r.height, "Высота:");
                auto* st = spin(r.thickness, "Толщина стен:");
                auto apply = [this, r, sw, sl, sh, st] {
                    Room n = r;
                    if (sw && sl) {
                        double x0 = 1e300, y0 = 1e300;
                        for (const auto& p : r.points) { x0 = std::min(x0, p[0]); y0 = std::min(y0, p[1]); }
                        n.points = {{x0, y0}, {x0 + sw->value(), y0}, {x0 + sw->value(), y0 + sl->value()}, {x0, y0 + sl->value()}};
                    }
                    n.height = sh->value();
                    n.thickness = st->value();
                    QTimer::singleShot(0, this, [this, n] { ctl_->setRoom(n, "Помещение «" + n.name + "»: размеры"); });
                };
                for (auto* s : {sw, sl, sh, st}) if (s) connect(s, &QDoubleSpinBox::valueChanged, this, apply);
                lay_->addWidget(sec);

                // Контур: длины стен и углы — числами
                {
                    auto* csec = new Section(QString("Контур: стены и углы (%1)").arg(r.points.size()), !rect);
                    auto* cl = new QVBoxLayout(csec->body());
                    cl->setContentsMargins(4, 0, 4, 0);
                    const int n = int(r.points.size());
                    auto* t = new QTableWidget(n, 3);
                    t->setHorizontalHeaderLabels({"Стена", "Длина, мм", "Угол в начале, °"});
                    t->verticalHeader()->hide();
                    t->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
                    for (int i = 0; i < n; ++i) {
                        auto* k = new QTableWidgetItem(QString::number(i + 1));
                        k->setFlags(k->flags() & ~Qt::ItemIsEditable);
                        t->setItem(i, 0, k);
                        auto* L = new QTableWidgetItem;
                        L->setData(Qt::EditRole, std::round(wallLength(r, i) * 10) / 10);
                        t->setItem(i, 1, L);
                        auto* A = new QTableWidgetItem;
                        A->setData(Qt::EditRole, std::round(cornerAngle(r, i) * 10) / 10);
                        t->setItem(i, 2, A);
                    }
                    t->setMinimumHeight(std::min(260, 30 + 26 * n));
                    cl->addWidget(t);
                    auto* err = new QLabel;
                    err->setWordWrap(true);
                    err->setStyleSheet("color: #e06060");
                    err->hide();
                    auto commitRoom = [this, err](Room n2, const std::string& label) {
                        std::string why;
                        if (!contourValid(n2, &why)) {
                            err->setText("Нельзя: " + Q(why));
                            err->show();
                            return;
                        }
                        QTimer::singleShot(0, this, [this, n2, label] { ctl_->setRoom(n2, label); });
                    };
                    connect(t, &QTableWidget::cellChanged, this, [this, t, r, commitRoom](int row, int col) {
                        Room n2 = r;
                        const double v = t->item(row, col)->data(Qt::EditRole).toDouble();
                        bool ok = col == 1 ? setWallLength(n2, row, v) : col == 2 ? setCornerAngle(n2, row, v) : false;
                        if (!ok) return;
                        commitRoom(n2, "Помещение «" + r.name + "»: " + (col == 1 ? "длина стены " : "угол ") + std::to_string(row + 1));
                    });
                    auto* btns = new QHBoxLayout;
                    auto* addC = new QPushButton("+ Угол на стене");
                    addC->setToolTip("Разделить выбранную в таблице стену пополам — получится новый угол, его можно сдвинуть");
                    auto* delC = new QPushButton("− Убрать угол");
                    delC->setToolTip("Убрать угол в начале выбранной стены (две стены сольются)");
                    btns->addWidget(addC);
                    btns->addWidget(delC);
                    cl->addLayout(btns);
                    connect(addC, &QPushButton::clicked, this, [t, r, commitRoom] {
                        Room n2 = r;
                        if (insertCorner(n2, std::max(0, t->currentRow()), 0.5))
                            commitRoom(n2, "Помещение «" + r.name + "»: добавлен угол");
                    });
                    connect(delC, &QPushButton::clicked, this, [t, r, commitRoom] {
                        Room n2 = r;
                        if (removeCorner(n2, std::max(0, t->currentRow())))
                            commitRoom(n2, "Помещение «" + r.name + "»: убран угол");
                    });
                    cl->addWidget(err);
                    auto* hint = new QLabel("Длина — конец стены сдвигается вдоль неё. Угол — стена поворачивается вокруг своего начала. "
                                            "На плане (вид сверху) у выбранного помещения можно тянуть углы ■ и середины стен ● мышью.");
                    hint->setWordWrap(true);
                    hint->setStyleSheet("color: gray");
                    cl->addWidget(hint);
                    lay_->addWidget(csec);
                }

                // Проёмы и колонны
                auto* osec = new Section(QString("Окна, двери, колонны (%1)").arg(r.openings.size() + r.columns.size()), true);
                auto* ol = new QVBoxLayout(osec->body());
                ol->setContentsMargins(4, 0, 4, 0);
                const int nWalls = int(r.points.size());
                auto editOpening = [this, nWalls](RoomOpening o, bool isNew) -> bool {
                    QDialog dlg(this);
                    dlg.setWindowTitle(QString(isNew ? "Добавить: " : "Изменить: ") + openingKindName(o.kind));
                    auto* f = new QFormLayout(&dlg);
                    auto* wall = new QSpinBox;
                    wall->setRange(1, nWalls);
                    wall->setValue(o.wall + 1);
                    f->addRow("Стена №:", wall);
                    auto sp = [&](double v, const char* label) {
                        auto* s = new QDoubleSpinBox;
                        s->setRange(0, 100000); s->setDecimals(0); s->setSingleStep(50); s->setSuffix(" мм"); s->setValue(v);
                        f->addRow(label, s);
                        return s;
                    };
                    auto* off = sp(o.offset, "От начала стены:");
                    auto* w = sp(o.width, "Ширина:");
                    auto* h = sp(o.height, "Высота:");
                    QDoubleSpinBox* sill = o.kind == OpeningKind::Window ? sp(o.sill, "Высота подоконника:") : nullptr;
                    auto* hint = new QLabel("Номер стены и её начало видны на плане сверху: стены нумеруются против часовой стрелки "
                                            "от переднего левого угла.");
                    hint->setWordWrap(true);
                    hint->setStyleSheet("color: gray");
                    f->addRow(hint);
                    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
                    f->addRow(bb);
                    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
                    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
                    if (dlg.exec() != QDialog::Accepted) return false;
                    o.wall = wall->value() - 1; o.offset = off->value(); o.width = w->value(); o.height = h->value();
                    if (sill) o.sill = sill->value();
                    QTimer::singleShot(0, this, [this, o, isNew] {
                        const Room* cur = ctl_->project().room(id_.toStdString());
                        if (!cur) return;
                        Room n = *cur;
                        if (isNew) n.openings.push_back(o);
                        else for (auto& x : n.openings) if (x.id == o.id) x = o;
                        ctl_->setRoom(n, std::string(isNew ? "Добавлено: " : "Изменено: ") + openingKindName(o.kind) + " на стене " +
                                             std::to_string(o.wall + 1));
                    });
                    return true;
                };
                auto editColumn = [this](RoomColumn c, bool isNew) {
                    QDialog dlg(this);
                    dlg.setWindowTitle(isNew ? "Добавить колонну/короб" : "Изменить колонну/короб");
                    auto* f = new QFormLayout(&dlg);
                    auto* name = new QLineEdit(Q(c.name));
                    f->addRow("Название:", name);
                    auto sp = [&](double v, const char* label, double lo) {
                        auto* s = new QDoubleSpinBox;
                        s->setRange(lo, 100000); s->setDecimals(0); s->setSingleStep(50); s->setSuffix(" мм"); s->setValue(v);
                        f->addRow(label, s);
                        return s;
                    };
                    auto* x = sp(c.x, "X (левый край):", -100000);
                    auto* y = sp(c.y, "Y (передний край):", -100000);
                    auto* w = sp(c.w, "Ширина:", 10);
                    auto* d = sp(c.d, "Глубина:", 10);
                    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
                    f->addRow(bb);
                    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
                    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
                    if (dlg.exec() != QDialog::Accepted) return;
                    c.name = name->text().trimmed().toStdString(); c.x = x->value(); c.y = y->value(); c.w = w->value(); c.d = d->value();
                    QTimer::singleShot(0, this, [this, c, isNew] {
                        const Room* cur = ctl_->project().room(id_.toStdString());
                        if (!cur) return;
                        Room n = *cur;
                        if (isNew) n.columns.push_back(c);
                        else for (auto& k : n.columns) if (k.id == c.id) k = c;
                        ctl_->setRoom(n, std::string(isNew ? "Добавлена " : "Изменена ") + "«" + c.name + "»");
                    });
                };
                auto removeItem = [this](const Id& itemId, const std::string& label) {
                    QTimer::singleShot(0, this, [this, itemId, label] {
                        const Room* cur = ctl_->project().room(id_.toStdString());
                        if (!cur) return;
                        Room n = *cur;
                        n.openings.erase(std::remove_if(n.openings.begin(), n.openings.end(), [&](const RoomOpening& o) { return o.id == itemId; }), n.openings.end());
                        n.columns.erase(std::remove_if(n.columns.begin(), n.columns.end(), [&](const RoomColumn& c) { return c.id == itemId; }), n.columns.end());
                        ctl_->setRoom(n, "Удалено: " + label);
                    });
                };
                auto row = [&](const QString& text, std::function<void()> onEdit, std::function<void()> onDel) {
                    auto* w = new QWidget;
                    auto* h = new QHBoxLayout(w);
                    h->setContentsMargins(0, 0, 0, 0);
                    auto* l = new QLabel(text);
                    l->setWordWrap(true);
                    h->addWidget(l, 1);
                    auto* e = new QPushButton("Изменить");
                    auto* d = new QPushButton("✕");
                    d->setFixedWidth(28);
                    d->setToolTip("Удалить");
                    connect(e, &QPushButton::clicked, this, onEdit);
                    connect(d, &QPushButton::clicked, this, onDel);
                    h->addWidget(e);
                    h->addWidget(d);
                    ol->addWidget(w);
                };
                for (const auto& o : r.openings)
                    row(QString("%1 · стена %2 · %3×%4%5").arg(openingKindName(o.kind)).arg(o.wall + 1).arg(mm(o.width), mm(o.height))
                            .arg(o.kind == OpeningKind::Window ? " · подоконник " + mm(o.sill) : QString()),
                        [editOpening, o] { editOpening(o, false); },
                        [removeItem, o] { removeItem(o.id, openingKindName(o.kind)); });
                for (const auto& c : r.columns)
                    row(QString("%1 · %2×%3 в (%4; %5)").arg(Q(c.name), mm(c.w), mm(c.d), mm(c.x), mm(c.y)),
                        [editColumn, c] { editColumn(c, false); }, [removeItem, c] { removeItem(c.id, c.name); });
                auto* addRow = new QWidget;
                auto* ah = new QHBoxLayout(addRow);
                ah->setContentsMargins(0, 4, 0, 0);
                for (auto [kind, label] : {std::pair<OpeningKind, const char*>{OpeningKind::Window, "+ Окно"},
                                           {OpeningKind::Door, "+ Дверь"}, {OpeningKind::Passage, "+ Проём"}}) {
                    auto* b = new QPushButton(label);
                    connect(b, &QPushButton::clicked, this, [editOpening, kind] {
                        RoomOpening o;
                        o.id = newId();
                        o.kind = kind;
                        if (kind != OpeningKind::Window) { o.width = kind == OpeningKind::Door ? 800 : 900; o.height = 2100; o.sill = 0; }
                        editOpening(o, true);
                    });
                    ah->addWidget(b);
                }
                auto* bc = new QPushButton("+ Колонна");
                const double cx = r.points.empty() ? 0 : r.points[0][0], cy = r.points.empty() ? 0 : r.points[0][1];
                connect(bc, &QPushButton::clicked, this, [editColumn, cx, cy] {
                    RoomColumn c;
                    c.id = newId();
                    c.x = cx; c.y = cy;
                    editColumn(c, true);
                });
                ah->addWidget(bc);
                ol->addWidget(addRow);
                lay_->addWidget(osec);
                if (!rect) {
                    auto* note = new QLabel("Контур не прямоугольный: ширина и длина правятся по точкам (следующий шаг этапа).");
                    note->setWordWrap(true);
                    note->setStyleSheet("color: gray");
                    lay_->addWidget(note);
                }
                auto* hint = new QLabel("Размеры внутренние. Стены уходят наружу от контура. Помещение заблокировано от "
                                        "перетаскивания — разблокировать можно в дереве (правый щелчок).");
                hint->setWordWrap(true);
                hint->setStyleSheet("color: gray");
                lay_->addWidget(hint);
            }
            for (const auto& g : prj.guides)
                if (g.id == sid) {
                    found = true;
                    lay_->addWidget(title("Вспомогательная линия", QString("Плоскость: ") + guidePlaneName(g.plane)));
                    auto* f = new QFormLayout;
                    int axis = 0;
                    double val = 0;
                    const bool floor = guideFloorConstraint(g, axis, val);
                    f->addRow("Через точку:", new QLabel(QString("X %1, Y %2, Z %3 мм").arg(mm(g.px), mm(g.py), mm(g.pz))));
                    f->addRow("Направление:", new QLabel(QString("%1; %2; %3").arg(g.dx, 0, 'f', 3).arg(g.dy, 0, 'f', 3).arg(g.dz, 0, 'f', 3)));
                    f->addRow("Привязка изделий:", new QLabel(floor ? QString("%1 = %2 мм").arg(axis == 0 ? "X" : "Y", mm(val)) : "нет (не задаёт положение на полу)"));
                    auto* w = new QWidget;
                    w->setLayout(f);
                    lay_->addWidget(w);
                    auto* hint = new QLabel("Delete — удалить линию, Ctrl+Z — вернуть.");
                    hint->setStyleSheet("color: gray");
                    lay_->addWidget(hint);
                }
            if (!found) { id_.clear(); buildProject(); }
        }
    }
    lay_->addStretch(1);
    guardWheel();
}

// Колесо мыши над списком или числовым полем без фокуса не должно менять значение (иначе при
// прокрутке панели незаметно меняются петли, размеры и т. п.) — прокручивается панель.
namespace {
class WheelGuard : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* o, QEvent* e) override {
        if (e->type() == QEvent::Wheel)
            if (auto* w = qobject_cast<QWidget*>(o); w && !w->hasFocus()) {
                e->ignore();
                return true;  // не даём виджету, событие уходит прокрутке панели
            }
        return false;
    }
};
}  // namespace

void PropertyPanel::guardWheel() {
    static WheelGuard* guard = nullptr;
    if (!guard) guard = new WheelGuard(qApp);
    for (QWidget* w : findChildren<QWidget*>())
        if (qobject_cast<QComboBox*>(w) || qobject_cast<QAbstractSpinBox*>(w)) {
            w->setFocusPolicy(Qt::StrongFocus);
            w->installEventFilter(guard);
        }
}


void PropertyPanel::buildProject() {
    const Project& prj = ctl_->project();
    lay_->addWidget(title(Q(prj.info.name), "Проект"));
    auto* box = new Section("Сводка", true);
    auto* f = new QFormLayout(box->body());
    size_t parts = 0, ops = 0;
    for (const auto& g : ctl_->generated()) {
        parts += g.parts.size();
        for (const auto& p : g.parts) ops += p.ops.size();
    }
    f->addRow("Изделий:", new QLabel(QString::number(prj.assemblies.size())));
    f->addRow("Деталей:", new QLabel(QString::number(parts)));
    f->addRow("Операций присадки:", new QLabel(QString::number(ops)));
    f->addRow("Импортировано:", new QLabel(QString::number(prj.imported.size())));
    f->addRow("Материалов:", new QLabel(QString::number(prj.materials.size())));
    f->addRow("Ошибок / предупр.:", new QLabel(QString("%1 / %2")
                                                     .arg(ctl_->diagnostics().count(Severity::Error))
                                                     .arg(ctl_->diagnostics().count(Severity::Warning))));
    lay_->addWidget(box);
    auto* hint = new QLabel("Выберите объект в дереве проекта или в 3D, чтобы увидеть его свойства.");
    hint->setWordWrap(true);
    hint->setStyleSheet("color: gray");
    lay_->addWidget(hint);
}

QWidget* PropertyPanel::placementEditor(const Id& id, const Placement& pl, bool locked) {
    auto* box = new Section("Размещение", false);
    auto* f = new QFormLayout(box->body());
    auto spin = [&](double v, double lo, double hi, const char* suffix) {
        auto* s = new QDoubleSpinBox;
        s->setRange(lo, hi);
        s->setDecimals(1);
        s->setSingleStep(10);
        s->setSuffix(suffix);
        s->setValue(v);
        s->setKeyboardTracking(false);
        s->setEnabled(!locked);
        return s;
    };
    auto* x = spin(pl.x, -1e6, 1e6, " мм");
    auto* y = spin(pl.y, -1e6, 1e6, " мм");
    auto* z = spin(pl.z, -1e6, 1e6, " мм");
    auto* r = spin(pl.rotZ, -360, 360, "°");
    r->setSingleStep(90);
    f->addRow("X:", x);
    f->addRow("Y:", y);
    f->addRow("Z:", z);
    f->addRow("Поворот:", r);
    auto apply = [this, id, x, y, z, r] {
        Placement p{x->value(), y->value(), z->value(), r->value()};
        QTimer::singleShot(0, this, [this, id, p] { ctl_->setPlacement(id, p); });
    };
    for (auto* s : {x, y, z, r}) connect(s, &QDoubleSpinBox::valueChanged, this, apply);
    return box;
}

void PropertyPanel::buildAssembly(const Assembly& a) {
    const Project& prj = ctl_->project();
    const QString kind = a.freeform ? QString("Компонент · ") + componentMountName(a.mount) : a.module != KitchenModule::None ? QString("Модуль кухни")
                                                                                                                             : QString("Шкаф");
    lay_->addWidget(title(Q(a.name), kind + " · ID " + Q(a.id).left(8) + (a.locked ? " · заблокирован" : "")));

    // Выбор
    auto* selSec = new Section("Выбор", true);
    auto* selL = new QVBoxLayout(selSec->body());
    selL->setContentsMargins(4, 0, 4, 0);
    auto* nameEdit = new QLineEdit(Q(a.name));
    nameEdit->setEnabled(!a.locked);
    const Id id = a.id;
    connect(nameEdit, &QLineEdit::editingFinished, this, [this, id, nameEdit] {
        const std::string n = nameEdit->text().trimmed().toStdString();
        const Assembly* cur = ctl_->project().assembly(id);
        if (!n.empty() && cur && cur->name != n) QTimer::singleShot(0, this, [this, id, n] { ctl_->rename(id, n); });
    });
    selL->addWidget(nameEdit);
    if (!a.linkDef.empty()) {   // связанная копия
        int n = 0;
        for (const auto& x : prj.assemblies) n += int(x.linkDef == a.linkDef);
        auto* box = new QFrame;
        box->setObjectName("linkBanner");
        box->setStyleSheet("#linkBanner { border: 1px solid palette(highlight); border-radius: 4px; }");
        auto* bl = new QVBoxLayout(box);
        bl->setContentsMargins(6, 4, 6, 4);
        auto* l = new QLabel(QString("🔗 Связанная копия (всего %1). Правка меняет все копии; своё у каждой — имя, место, "
                                     "размеры, зеркальность.").arg(n));
        l->setWordWrap(true);
        auto* un = new QPushButton("Отвязать");
        un->setToolTip("Сделать эту копию самостоятельной — дальше она правится отдельно");
        un->setEnabled(!a.locked);
        connect(un, &QPushButton::clicked, this, [this, id] { QTimer::singleShot(0, this, [this, id] { ctl_->unlinkCmd(id); }); });
        bl->addWidget(l);
        bl->addWidget(un, 0, Qt::AlignLeft);
        selL->addWidget(box);
    }
    lay_->addWidget(selSec);
    if (a.freeform) buildComponentSection(a);

    // Параметры: габариты числом и основной материал (формулы — в разделе ниже)
    auto* quick = new Section("Параметры", true);
    auto* qf = new QFormLayout(quick->body());
    qf->setContentsMargins(4, 0, 4, 0);
    qf->setLabelAlignment(Qt::AlignLeft);
    qf->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    for (const char* nm : {"H", "W", "D"}) {
        const Parameter* p = a.params.find(nm);
        if (!p) continue;
        auto* sb = new QDoubleSpinBox;
        sb->setRange(p->minValue, p->maxValue);
        sb->setDecimals(1);
        sb->setSingleStep(10);
        sb->setSuffix(" мм");
        sb->setKeyboardTracking(false);
        sb->setValue(p->value);
        sb->setEnabled(!a.locked);
        sb->setButtonSymbols(QAbstractSpinBox::NoButtons);
        bool numeric = false;
        QString(Q(p->formula)).replace(',', '.').toDouble(&numeric);
        if (!numeric) sb->setToolTip("Сейчас задано формулой: " + Q(p->formula) + "\nВвод числа заменит формулу.");
        const std::string name = nm;
        connect(sb, &QDoubleSpinBox::valueChanged, this, [this, id, name](double v) {
            const std::string f = QString::number(v, 'g', 10).toStdString();
            QTimer::singleShot(0, this, [this, id, name, f] { ctl_->setParameterFormula(id, name, f); });
        });
        static const QHash<QString, QString> shortNames{{"H", "Высота"}, {"W", "Ширина"}, {"D", "Глубина"}};
        sb->setToolTip((sb->toolTip().isEmpty() ? QString() : sb->toolTip() + "\n") + Q(p->label) + " [" + Q(p->name) + "]");
        qf->addRow(shortNames.value(Q(p->name), Q(p->name)) + ":", sb);
    }
    for (const auto& [slot, label] : {std::pair<const char*, const char*>{"body", "Материал"}, {"facade", "Фасады"}}) {
        auto* cb = new QComboBox;
        cb->setEnabled(!a.locked);
        for (const auto& m : prj.materials) cb->addItem(Q(m.name), Q(m.id));
        auto it = a.materialSlots.find(slot);
        if (it != a.materialSlots.end()) cb->setCurrentIndex(cb->findData(Q(it->second)));
        const std::string s = slot;
        connect(cb, &QComboBox::activated, this, [this, cb, id, s](int) {
            const Id mid = cb->currentData().toString().toStdString();
            QTimer::singleShot(0, this, [this, id, s, mid] { ctl_->setMaterialSlot(id, s, mid); });
        });
        qf->addRow(QString(label) + ":", cb);
    }
    lay_->addWidget(quick);
    if (a.type == AssemblyType::KitchenRow) {
        buildKitchenRow(a);
    } else {
        if (a.module != KitchenModule::None) buildKitchenModule(a);
        if (!a.freeform && a.module != KitchenModule::Dishwasher && a.module != KitchenModule::Filler) {   // у свободной модели нет ниш и метода
            buildZones(a);
            buildMethod(a);
        }
    }

    if (!a.carpentry.empty()) buildCarpentry(a);

    // Действия (как «Features → Modify» в макете)
    auto* actSec = new Section("Действия", true);
    auto* al = new QHBoxLayout(actSec->body());
    al->setContentsMargins(4, 0, 4, 0);
    auto button = [&](const char* ic, const QString& tip) {
        auto* b = new QPushButton(QIcon(QString(":/icons/%1.png").arg(ic)), QString());
        b->setObjectName("actionButton");
        b->setIconSize(QSize(22, 22));
        b->setToolTip(tip);
        al->addWidget(b);
        return b;
    };
    const QString qid = Q(a.id);
    connect(button("focus", "Фокус на изделии (Shift+F)"), &QPushButton::clicked, this, [this, qid] { emit focusRequested(qid); });
    connect(button("eye", a.visible ? "Скрыть изделие" : "Показать изделие"), &QPushButton::clicked, this,
            [this, id, vis = a.visible] { QTimer::singleShot(0, this, [this, id, vis] { ctl_->setVisible(id, !vis); }); });
    connect(button("lock", a.locked ? "Разблокировать" : "Заблокировать от изменений"), &QPushButton::clicked, this,
            [this, id, lk = a.locked] { QTimer::singleShot(0, this, [this, id, lk] { ctl_->setLocked(id, !lk); }); });
    connect(button("holes", "Показать присадку (Ctrl+H)"), &QPushButton::clicked, this, [this] { emit toggleOperationsRequested(); });
    al->addStretch(1);
    lay_->addWidget(actSec);

    // Свободные детали и свойства деталей поверх метода
    {
        int edited = 0;
        for (const auto& [k, e] : a.overrides) edited += !e.empty();
        auto* es = new Section(QString("Свободные детали и свойства (%1)").arg(edited + int(a.customParts.size())),
                               edited + a.customParts.size() > 0);
        auto* el = new QVBoxLayout(es->body());
        el->setContentsMargins(4, 0, 4, 0);
        auto* info = new QLabel(QString("Деталей со своим материалом/кромкой/отверстиями: %1 · свободных деталей: %2\n"
                                        "Стойки и полки двигаются мышью или числом — меняются размеры ниш.")
                                    .arg(edited).arg(a.customParts.size()));
        info->setWordWrap(true);
        info->setStyleSheet("color: gray");
        el->addWidget(info);
        auto* add = new QPushButton("+ Своя деталь…");
        add->setEnabled(!a.locked);
        connect(add, &QPushButton::clicked, this, [this, id] {
            const Assembly* as = ctl_->project().assembly(id);
            if (!as) return;
            QDialog dlg(this);
            dlg.setWindowTitle("Своя деталь");
            auto* f = new QFormLayout(&dlg);
            auto* name = new QLineEdit("Деталь");
            f->addRow("Название:", name);
            auto* orient = new QComboBox;
            orient->addItems({"Горизонтальная (полка)", "Фронтальная (как задняя стенка)", "Вертикальная (как боковина)"});
            f->addRow("Ориентация:", orient);
            auto sp = [&](double v, const char* label) {
                auto* sb = new QDoubleSpinBox;
                sb->setRange(-100000, 100000); sb->setDecimals(1); sb->setSuffix(" мм"); sb->setValue(v);
                f->addRow(label, sb);
                return sb;
            };
            const double W = as->params.get("W"), H = as->params.get("H"), D = as->params.get("D");
            auto* L = sp(std::max(100.0, W / 3), "Длина (u):");
            auto* Wd = sp(std::max(100.0, D - 20), "Ширина (v):");
            auto* X = sp(as->freeform ? 0 : 16, "X (от левого края изделия):");
            auto* Y = sp(0, "Y (от переда):");
            auto* Z = sp(as->freeform ? 0 : H / 2, "Z (от пола):");
            if (as->freeform) { L->setValue(W); Wd->setValue(D); }   // своя модель: панель во весь габарит — дальше двигайте и режьте
            L->setMinimum(1);
            Wd->setMinimum(1);
            auto* mat = new QComboBox;
            mat->addItem("Как корпус", QString());
            for (const auto& m : ctl_->project().materials) mat->addItem(Q(m.name), Q(m.id));
            f->addRow("Материал:", mat);
            auto* hint = new QLabel("Горизонтальная: длина — по ширине шкафа, ширина — в глубину. Вертикальная: длина — в глубину, "
                                    "ширина — по высоте. Фронтальная: длина — по ширине, ширина — по высоте.");
            hint->setWordWrap(true);
            hint->setStyleSheet("color: gray");
            f->addRow(hint);
            auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
            f->addRow(bb);
            connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
            connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
            if (dlg.exec() != QDialog::Accepted) return;
            CustomPart c;
            c.name = name->text().trimmed().isEmpty() ? std::string("Деталь") : name->text().trimmed().toStdString();
            c.orient = PanelOrient(orient->currentIndex());
            c.length = L->value(); c.width = Wd->value(); c.x0 = X->value(); c.y0 = Y->value(); c.z0 = Z->value();
            c.materialId = mat->currentData().toString().toStdString();
            QTimer::singleShot(0, this, [this, id, c] {
                const Id pid = ctl_->addCustomPart(id, c);
                if (!pid.empty()) emit selectRequested(Q(pid));
            });
        });
        el->addWidget(add);
        lay_->addWidget(es);
    }

    // Параметры с формулами
    auto* pbox = new Section("Формулы и правила", false);
    auto* pl = new QVBoxLayout(pbox->body());
    auto* phint = new QLabel("Значение или формула: W/2 − rule.door.gap, max(1; round(W/600)). Enter — пересчёт.");
    phint->setWordWrap(true);
    phint->setStyleSheet("color: gray; font-weight: normal");
    pl->addWidget(phint);
    // поиск, свои параметры, «открытый» (меняется у каждой вставки компонента)
    auto* ptools = new QHBoxLayout;
    auto* psearch = new QLineEdit;
    psearch->setPlaceholderText("Поиск: имя, подпись, категория");
    psearch->setClearButtonEnabled(true);
    ptools->addWidget(psearch, 1);
    auto* padd = new QPushButton("+ Параметр");
    auto* pmeta = new QPushButton("Свойства…");
    auto* pdel = new QPushButton("✕");
    pdel->setToolTip("Удалить свой параметр (W, H, D и используемые в формулах — нельзя)");
    for (auto* b : {padd, pmeta, pdel}) { b->setEnabled(!a.locked); ptools->addWidget(b); }
    pl->addLayout(ptools);
    std::vector<const Parameter*> ordered;
    for (const auto& p : a.params.all()) ordered.push_back(&p);
    std::stable_sort(ordered.begin(), ordered.end(), [](const Parameter* x, const Parameter* y) { return x->category < y->category; });
    auto* table = new QTableWidget(int(a.params.all().size()), 3);
    table->setHorizontalHeaderLabels({"Параметр", "Формула", "Значение"});
    table->verticalHeader()->hide();
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table->setColumnWidth(0, 130);
    table->setWordWrap(false);
    table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    int row = 0;
    for (const Parameter* pp : ordered) {
        const Parameter& p = *pp;
        auto* n = new QTableWidgetItem((p.exposed ? "◉ " : "") + (p.category.empty() ? QString() : "[" + Q(p.category) + "] ") +
                                       Q(p.label.empty() ? p.name : p.label));
        n->setToolTip("Имя в формулах: " + Q(p.name) + (p.exposed ? "\n◉ открытый — меняется у каждой вставки компонента" : ""));
        n->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        n->setData(Qt::UserRole, Q(p.name));
        auto* f = new QTableWidgetItem(Q(p.formula));
        if (a.locked) f->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        auto* v = new QTableWidgetItem(p.valid ? mm(p.value) + " " + Q(p.unit) : "ошибка");
        v->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        if (!p.valid) v->setForeground(QColor(200, 40, 40));
        table->setItem(row, 0, n);
        table->setItem(row, 1, f);
        table->setItem(row, 2, v);
        ++row;
    }
    table->setMinimumHeight(table->verticalHeader()->length() + table->horizontalHeader()->height() + 6);
    connect(table, &QTableWidget::cellChanged, this, [this, table, id](int r, int c) {
        if (c != 1) return;
        const std::string name = table->item(r, 0)->data(Qt::UserRole).toString().toStdString();
        const std::string formula = table->item(r, 1)->text().trimmed().toStdString();
        QTimer::singleShot(0, this, [this, id, name, formula] { ctl_->setParameterFormula(id, name, formula); });
    });
    pl->addWidget(table);
    connect(psearch, &QLineEdit::textChanged, this, [table](const QString& t) {
        for (int r = 0; r < table->rowCount(); ++r) {
            const QString hay = table->item(r, 0)->text() + " " + table->item(r, 0)->data(Qt::UserRole).toString() + " " + table->item(r, 1)->text();
            table->setRowHidden(r, !t.isEmpty() && !hay.contains(t, Qt::CaseInsensitive));
        }
    });
    auto paramDialog = [this, id](const Parameter* cur) {
        QDialog dlg(this);
        dlg.setWindowTitle(cur ? "Свойства параметра" : "Новый параметр");
        auto* f = new QFormLayout(&dlg);
        auto* name = new QLineEdit(cur ? Q(cur->name) : QString());
        name->setPlaceholderText("nShelves");
        name->setEnabled(!cur);
        auto* label = new QLineEdit(cur ? Q(cur->label) : QString());
        label->setPlaceholderText("Число полок");
        auto* formula = new QLineEdit(cur ? Q(cur->formula) : QString("0"));
        formula->setEnabled(!cur);
        auto* unit = new QLineEdit(cur ? Q(cur->unit) : QString("мм"));
        auto* cat = new QLineEdit(cur ? Q(cur->category) : QString());
        cat->setPlaceholderText("Полки");
        auto* ex = new QCheckBox("Открытый — менять у каждой вставки компонента");
        ex->setChecked(cur && cur->exposed);
        f->addRow("Имя в формулах:", name);
        f->addRow("Подпись:", label);
        f->addRow("Значение / формула:", formula);
        f->addRow("Единица:", unit);
        f->addRow("Категория:", cat);
        f->addRow(ex);
        auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        f->addRow(bb);
        connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        if (dlg.exec() != QDialog::Accepted) return;
        if (cur) {
            const std::string nm = cur->name;
            QTimer::singleShot(0, this, [=] {
                ctl_->setParameterMeta(id, nm, label->text().trimmed().toStdString(), unit->text().trimmed().toStdString(), ex->isChecked(),
                                       cat->text().trimmed().toStdString());
            });
        } else {
            Parameter p;
            p.name = name->text().trimmed().toStdString();
            p.label = label->text().trimmed().toStdString();
            p.formula = formula->text().trimmed().toStdString();
            p.unit = unit->text().trimmed().toStdString();
            p.category = cat->text().trimmed().toStdString();
            p.exposed = ex->isChecked();
            QTimer::singleShot(0, this, [=] { ctl_->addParameter(id, p); });
        }
    };
    connect(padd, &QPushButton::clicked, this, [paramDialog] { paramDialog(nullptr); });
    auto currentName = [table]() -> std::string {
        const int r = table->currentRow();
        return r < 0 || !table->item(r, 0) ? std::string() : table->item(r, 0)->data(Qt::UserRole).toString().toStdString();
    };
    connect(pmeta, &QPushButton::clicked, this, [this, id, paramDialog, currentName] {
        const Assembly* cur = ctl_->project().assembly(id);
        const std::string nm = currentName();
        if (cur && !nm.empty()) paramDialog(cur->params.find(nm));
    });
    connect(pdel, &QPushButton::clicked, this, [this, id, currentName] {
        const std::string nm = currentName();
        if (!nm.empty()) QTimer::singleShot(0, this, [=] { ctl_->removeParameter(id, nm); });
    });
    auto* deps = new QLabel;
    deps->setWordWrap(true);
    deps->setStyleSheet("color: gray");
    connect(table, &QTableWidget::currentCellChanged, this, [this, table, deps, id](int r, int, int, int) {
        const Assembly* cur = ctl_->project().assembly(id);
        if (!cur || r < 0 || !table->item(r, 0)) return;
        const std::string name = table->item(r, 0)->data(Qt::UserRole).toString().toStdString();
        QStringList up, down;
        for (const auto& s : cur->params.dependenciesOf(name)) up << Q(s);
        for (const auto& s : cur->params.dependentsOf(name)) down << Q(s);
        deps->setText("Зависит от: " + (up.isEmpty() ? "—" : up.join(", ")) + "\nВлияет на: " + (down.isEmpty() ? "—" : down.join(", ")));
    });
    pl->addWidget(deps);
    lay_->addWidget(pbox);

    // Фурнитура и крепёж — позиции каталога
    {
        const Project& prj = ctl_->project();
        auto* hbox = new Section("Фурнитура и крепёж", true);
        auto* hf = new QFormLayout(hbox->body());
        for (const char* slot : kHwSlots) {
            auto* cb = new QComboBox;
            cb->addItem("— по правилам проекта —", QString());
            for (const auto& h : prj.hardware) {
                if (!hwSlotAccepts(slot, h.category)) continue;
                cb->addItem((h.verified ? "" : "⚠ ") + Q(h.name) + (h.article.empty() ? QString() : " · " + Q(h.article)), Q(h.id));
                cb->setItemData(cb->count() - 1, Q(h.note.empty() ? h.name : h.note), Qt::ToolTipRole);
            }
            cb->setCurrentIndex(std::max(0, cb->findData(Q(prj.hardwareSlot(a, slot)))));
            cb->setEnabled(!a.locked);
            const std::string sl = slot;
            const QString cur = cb->currentData().toString();
            connect(cb, &QComboBox::currentIndexChanged, this, [this, cb, id, sl, cur] {
                const QString v = cb->currentData().toString();
                if (v == cur) return;
                QTimer::singleShot(0, this, [this, id, sl, v] { ctl_->setHardwareSlot(id, sl, v.toStdString()); });
            });
            hf->addRow(QString(hwSlotName(slot)) + ":", cb);
        }
        auto* hint = new QLabel("⚠ — размеры типовые, не сверены с каталогом производителя. Каталог: меню «Фурнитура → Каталог…».");
        hint->setWordWrap(true);
        hint->setStyleSheet("color: gray");
        hf->addRow(hint);
        lay_->addWidget(hbox);
    }

    // Материалы и кромки
    auto* mbox = new Section("Материалы и кромка", false);
    auto* mf = new QFormLayout(mbox->body());
    static const std::pair<const char*, const char*> mslots[] = {
        {"body", "Корпус"}, {"back", "Задняя стенка"}, {"facade", "Фасады"}, {"drawerBox", "Короб ящика"}, {"drawerBottom", "Дно ящика"}};
    for (const auto& [slot, label] : mslots) {
        auto* cb = new QComboBox;
        cb->setEnabled(!a.locked);
        for (const auto& m : prj.materials) cb->addItem(Q(m.name) + QString(" (%1 мм)").arg(mm(m.thickness)), Q(m.id));
        auto it = a.materialSlots.find(slot);
        if (it != a.materialSlots.end()) cb->setCurrentIndex(cb->findData(Q(it->second)));
        const std::string s = slot;
        connect(cb, &QComboBox::activated, this, [this, cb, id, s](int) {
            const Id mid = cb->currentData().toString().toStdString();
            QTimer::singleShot(0, this, [this, id, s, mid] { ctl_->setMaterialSlot(id, s, mid); });
        });
        mf->addRow(QString(label) + ":", cb);
    }
    // кромка: правила метода по видимости торцов; в изделии — только замена
    for (const char* cls : kEdgeClasses) {
        const std::string slot = cls;
        const QString label = QString("Кромка: ") + edgeClassName(slot);
        auto* cb = new QComboBox;
        cb->setEnabled(!a.locked);
        const EdgeBand* me = prj.edge(prj.methodOf(a).edges.count(slot) ? prj.methodOf(a).edges.at(slot) : Id{});
        cb->addItem(QString("Как в методе (%1)").arg(me ? Q(me->name) : "без кромки"), QString("method"));
        cb->addItem("— без кромки —", QString());
        for (const auto& e : prj.edges) cb->addItem(Q(e.name), Q(e.id));
        auto it = a.edgeSlots.find(slot);
        cb->setCurrentIndex(it == a.edgeSlots.end() ? 0 : std::max(1, cb->findData(Q(it->second))));
        const std::string s = slot;
        connect(cb, &QComboBox::activated, this, [this, cb, id, s](int) {
            const Id eid = cb->currentData().toString().toStdString();
            QTimer::singleShot(0, this, [this, id, s, eid] { ctl_->setEdgeSlot(id, s, eid); });
        });
        mf->addRow(QString(label) + ":", cb);
    }
    lay_->addWidget(mbox);
    lay_->addWidget(placementEditor(a.id, a.placement, a.locked));

    // Что сделал пересчёт
    if (const GeneratedAssembly* g = ctl_->generatedFor(a.id)) {
        auto* nbox = new Section("Результат пересчёта", true);
        auto* nl = new QVBoxLayout(nbox->body());
        QStringList notes;
        for (const auto& n : g->notes) notes << "• " + Q(n);
        int hinges = 0, runners = 0;
        for (const auto& h : g->hardware) {
            if (h.kind == HardwareKind::Hinge) hinges += h.quantity;
            if (h.kind == HardwareKind::Runner) runners += h.quantity;
        }
        notes << QString("• Деталей: %1, петель: %2, комплектов направляющих: %3").arg(g->parts.size()).arg(hinges).arg(runners);
        auto* lbl = new QLabel(notes.join("\n"));
        lbl->setWordWrap(true);
        nl->addWidget(lbl);
        lay_->addWidget(nbox);
    }
}

// ===================== Ниши и фасады: дерево ниш изделия и действия над выбранной нишей =====================
// Те же команды, что в меню ниши в 3D: одна модель — разные входы.
void PropertyPanel::setZone(const QString& asmId, const QString& zoneId, bool add) {
    if (add && zoneAsm_ == asmId && !zone_.isEmpty()) {
        if (zoneMulti_.isEmpty()) zoneMulti_ << zone_;
        if (!zoneMulti_.contains(zoneId)) zoneMulti_ << zoneId;
    } else {
        zoneMulti_.clear();
    }
    zoneAsm_ = asmId;
    zone_ = zoneId;
}

void PropertyPanel::buildZones(const Assembly& a) {
    const GeneratedAssembly* g = ctl_->generatedFor(a.id);
    const Id aid = a.id;
    const bool locked = a.locked;
    std::map<Id, const ZoneBox*> boxes;
    if (g) for (const auto& z : g->zones) boxes[z.id] = &z;
    if (zoneAsm_ != Q(aid) || !a.root.find(zone_.toStdString())) { zoneAsm_ = Q(aid); zone_ = Q(a.root.id); }
    const Id zid = zone_.toStdString();

    auto* sec = new Section("Ниши и фасады", true);
    auto* sl = new QVBoxLayout(sec->body());
    sl->setContentsMargins(4, 0, 4, 0);
    auto* tree = new QTreeWidget;
    tree->setHeaderHidden(true);
    tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree->setMinimumHeight(170);
    tree->setToolTip("Щелчок — выбрать нишу (подсветится в 3D). Ctrl+щелчок — несколько ниш для общего фасада");
    static const char* fillNames[] = {"", "ящик", "штанга"};
    std::function<void(const Zone&, QTreeWidgetItem*, const ZoneSize*)> add = [&](const Zone& z, QTreeWidgetItem* parent, const ZoneSize* sz) {
        const ZoneBox* b = boxes.count(z.id) ? boxes[z.id] : nullptr;
        QString t = b ? Q(b->name) : QString("Ниша");
        if (b) t += QString(" · %1×%2").arg(mm(b->x1 - b->x0), mm(b->z1 - b->z0));
        if (sz) t += sz->kind == ZoneSize::Kind::Mm ? QString(" [%1 мм]").arg(mm(sz->value))
                   : sz->kind == ZoneSize::Kind::Percent ? QString(" [%1 %]").arg(mm(sz->value)) : QString(" [ост.]");
        if (!z.leaf()) {
            int shelves = 0, posts = 0, virt = 0;
            for (const auto& d : z.dividers) (d.panel ? (z.split == SplitAxis::X ? posts : shelves) : virt)++;
            t += z.split == SplitAxis::X ? QString(" — стоек %1").arg(posts) : QString(" — полок %1").arg(shelves);
            if (virt) t += QString(", делений без панели %1").arg(virt);
        } else if (z.fill != ZoneFill::Empty) t += QString(" — ") + fillNames[int(z.fill)];
        if (const Front* f = frontOf(a, z.id))
            t += f->kind == FrontKind::Flap ? " ▭ откидной" : f->kind == FrontKind::DoorPair ? " ▭ 2 двери" : " ▭ дверь";
        auto* it = parent ? new QTreeWidgetItem(parent, {t}) : new QTreeWidgetItem(tree, {t});
        it->setData(0, Qt::UserRole, Q(z.id));
        for (size_t i = 0; i < z.kids.size(); ++i) add(z.kids[i], it, &z.sizes[i]);
        if (z.id == zid) tree->setCurrentItem(it);
        if (zoneMulti_.contains(Q(z.id))) it->setSelected(true);
    };
    add(a.root, nullptr, nullptr);
    tree->expandAll();
    connect(tree, &QTreeWidget::itemSelectionChanged, this, [this, tree, aid] {
        QTreeWidgetItem* it = tree->currentItem();
        if (!it) return;
        const QString z = it->data(0, Qt::UserRole).toString();
        QStringList multi;
        for (auto* s : tree->selectedItems()) multi << s->data(0, Qt::UserRole).toString();
        zoneMulti_ = multi;
        if (z == zone_) return;
        zone_ = z;
        emit zoneSelected(Q(aid), z);
        QTimer::singleShot(0, this, [this] { showObject(id_); });
    });
    sl->addWidget(tree);

    const Zone* z = a.root.find(zid);
    if (!z) { lay_->addWidget(sec); return; }
    const ZoneBox* zb = boxes.count(zid) ? boxes[zid] : nullptr;
    auto* grid = new QGridLayout;
    grid->setContentsMargins(0, 2, 0, 0);
    int r = 0, c = 0;
    auto btn = [&](const QString& text, const QString& tip, std::function<void()> fn) {
        auto* b = new QPushButton(text);
        b->setToolTip(tip);
        b->setEnabled(!locked);
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);   // узкая панель — кнопки сжимаются, а не обрезаются
        b->setMinimumWidth(40);
        connect(b, &QPushButton::clicked, this, [this, fn] { QTimer::singleShot(0, this, fn); });
        grid->addWidget(b, r, c);
        if (++c == 2) { c = 0; ++r; }
    };
    auto askInt = [this](const QString& title, const QString& label, int def, int lo, int hi, int& out) {
        bool ok = false;
        out = QInputDialog::getInt(this, title, label, def, lo, hi, 1, &ok);
        return ok;
    };
    if (z->leaf()) {
        btn("⫴ Стойки…", "Разделить нишу вертикальными стойками на равные части", [this, aid, zid, askInt] {
            int n = 2;
            if (askInt("Стойки", "На сколько частей разделить нишу по ширине:", 2, 2, 12, n)) ctl_->splitZoneCmd(aid, zid, SplitAxis::X, n);
        });
        btn("☰ Полки…", "Съёмные полки с равными промежутками (на полкодержателях)", [this, aid, zid, askInt] {
            int n = 3;
            if (askInt("Полки", "Сколько полок поставить:", 3, 1, 30, n)) ctl_->shelvesCmd(aid, zid, n, true);
        });
        btn("☰ Полки по шагу", "Число полок — по шагу полок метода конструирования", [this, aid, zid] { ctl_->shelvesCmd(aid, zid, 0, true); });
        btn("▤ Жёсткая полка", "Разделить нишу жёсткой полкой на крепеже на две ниши", [this, aid, zid] {
            if (ctl_->splitZoneCmd(aid, zid, SplitAxis::Z, 2)) {}
        });
        btn("▥ Ящики…", "Стопка ящиков: ниша делится по высоте без панелей", [this, aid, zid, askInt] {
            int n = 2;
            if (askInt("Ящики", "Сколько ящиков в нише:", 2, 1, 10, n)) ctl_->drawersCmd(aid, zid, n);
        });
        btn("⎯ Штанга", "Штанга для одежды в нише", [this, aid, zid] { ctl_->fillCmd(aid, zid, ZoneFill::Rod); });
        btn("◫ Компонент…", "Своё наполнение ниши из библиотеки: полки, стойки, корзины — модель растянется по нише",
            [this, aid, zid] { emit libraryPickRequested(int(ComponentMount::Niche), Q(aid), Q(zid)); });
        if (z->fill != ZoneFill::Empty)
            btn("○ Пусто", "Убрать наполнение ниши", [this, aid, zid] { ctl_->fillCmd(aid, zid, ZoneFill::Empty); });
    } else {
        btn("✕ Очистить нишу", "Убрать все стойки, полки и ящики внутри — ниша станет пустой", [this, aid, zid] { ctl_->clearZoneCmd(aid, zid); });
    }
    sl->addLayout(grid);
    if (z->leaf() && z->fill == ZoneFill::Component) {
        auto* cf = new QFormLayout;
        auto* cc = componentCombo(ComponentMount::Niche, z->componentId, "— пусто —", locked);
        connect(cc, &QComboBox::activated, this, [this, aid, zid, cc](int) {
            const QString v = cc->currentData().toString();
            if (v == "@lib") { emit libraryPickRequested(int(ComponentMount::Niche), Q(aid), Q(zid)); return; }
            QTimer::singleShot(0, this, [=] { ctl_->setZoneComponent(aid, zid, v.toStdString()); });
        });
        cf->addRow("Компонент:", cc);
        if (const ComponentDef* d = ctl_->project().component(z->componentId)) {
            componentInfo(*d, cf);
            useRows(*d, z->cmpParams, &z->cmpOffset, cf, locked, [this, aid, zid](std::map<std::string, std::string> pv, std::array<double, 3> off) {
                QTimer::singleShot(0, this, [=] { ctl_->setZoneUse(aid, zid, pv, off); });
            });
            hwChoiceRows(d->body, z->hwChoice, cf, locked, [this, aid, zid](std::map<std::string, Id> ch) {
                QTimer::singleShot(0, this, [=] { ctl_->setZoneHwChoice(aid, zid, ch); });
            });
            auto* eb = new QPushButton("✎ Редактировать компонент");
            const Id did = d->id;
            connect(eb, &QPushButton::clicked, this, [this, did] {
                QTimer::singleShot(0, this, [this, did] { const Id ed = ctl_->editComponent(did); if (!ed.empty()) emit selectRequested(Q(ed)); });
            });
            cf->addRow(eb);
        }
        sl->addLayout(cf);
    }

    // фасад ниши
    {
        auto* ff = new QFormLayout;
        ff->setContentsMargins(0, 4, 0, 0);
        if (const Front* f = frontOf(a, zid)) {
            buildFrontEditor(a, *f, ff);
            auto* rm = new QPushButton("✕ Убрать фасад");
            rm->setEnabled(!locked);
            connect(rm, &QPushButton::clicked, this, [this, aid, fid = f->id] { QTimer::singleShot(0, this, [=] { ctl_->removeFrontCmd(aid, fid); }); });
            ff->addRow(rm);
        } else {
            auto* row = new QHBoxLayout;
            auto* d = new QPushButton("▭ Дверь");
            auto* fl = new QPushButton("▭ Откидной");
            d->setToolTip("Фасад на выбранную нишу (Ctrl+щелчок в дереве — на несколько соседних ниш сразу)");
            for (auto* b : {d, fl}) b->setEnabled(!locked && zid != a.root.id ? true : !locked);
            auto zonesFor = [this, zid] {
                std::vector<Id> v;
                for (const auto& s : zoneMulti_) v.push_back(s.toStdString());
                if (std::find(v.begin(), v.end(), zid) == v.end()) v = {zid};
                return v;
            };
            connect(d, &QPushButton::clicked, this, [=] { const auto v = zonesFor(); QTimer::singleShot(0, this, [=] { ctl_->addFrontCmd(aid, v, FrontKind::Door); }); });
            connect(fl, &QPushButton::clicked, this, [=] { const auto v = zonesFor(); QTimer::singleShot(0, this, [=] { ctl_->addFrontCmd(aid, v, FrontKind::Flap, HingeSide::Top); }); });
            row->addWidget(d);
            row->addWidget(fl);
            ff->addRow("Фасад:", row);
        }
        sl->addLayout(ff);
    }

    // размер ниши в родительском делении
    int idx = -1;
    Assembly tmp = a;
    if (const Zone* par = tmp.root.parentOf(zid, &idx); par && idx >= 0) {
        const ZoneSize sz = par->sizes[size_t(idx)];
        auto* row = new QHBoxLayout;
        auto* kind = new QComboBox;
        kind->addItems({"остаток", "мм", "%"});
        kind->setCurrentIndex(int(sz.kind));
        auto* val = new QDoubleSpinBox;
        val->setRange(0, 10000);
        val->setDecimals(1);
        val->setKeyboardTracking(false);
        const double cur = zb ? (par->split == SplitAxis::X ? zb->x1 - zb->x0 : zb->z1 - zb->z0) : 0;
        val->setValue(sz.kind == ZoneSize::Kind::Rest ? cur : sz.value);
        val->setEnabled(!locked && sz.kind != ZoneSize::Kind::Rest);
        kind->setEnabled(!locked);
        val->setSuffix(sz.kind == ZoneSize::Kind::Percent ? " %" : " мм");
        connect(kind, &QComboBox::activated, this, [this, aid, zid, cur, zbW = zb ? (zb->x1 - zb->x0) : 0.0](int i) {
            ZoneSize n{ZoneSize::Kind(i), i == 1 ? cur : i == 2 ? 50.0 : 0.0};
            QTimer::singleShot(0, this, [this, aid, zid, n] { ctl_->zoneSizeCmd(aid, zid, n); });
            (void)zbW;
        });
        connect(val, &QDoubleSpinBox::valueChanged, this, [this, aid, zid, k = sz.kind](double v) {
            ZoneSize n{k, v};
            QTimer::singleShot(0, this, [this, aid, zid, n] { ctl_->zoneSizeCmd(aid, zid, n); });
        });
        row->addWidget(kind);
        row->addWidget(val, 1);
        auto* f2 = new QFormLayout;
        f2->addRow(par->split == SplitAxis::X ? "Ширина в свету:" : "Высота в свету:", row);
        sl->addLayout(f2);
    }
    // разделители выбранной ниши
    if (!z->leaf()) {
        auto* dl = new QFormLayout;
        for (size_t k = 0; k < z->dividers.size(); ++k) {
            const Divider d = z->dividers[k];
            auto* row = new QHBoxLayout;
            auto* panel = new QCheckBox("панель");
            panel->setChecked(d.panel);
            panel->setToolTip("Без панели — деление только для фасадов и ящиков (стопка ящиков)");
            auto* adj = new QCheckBox("съёмная");
            adj->setChecked(d.adjustable);
            adj->setVisible(z->split == SplitAxis::Z);
            adj->setEnabled(!locked && d.panel);
            adj->setToolTip("Съёмная полка — на полкодержателях; иначе жёсткая на крепеже");
            panel->setEnabled(!locked);
            auto* rm = new QToolButton;
            rm->setText("✕");
            rm->setToolTip("Убрать разделитель — соседние ниши сольются (если одна из них пустая)");
            rm->setEnabled(!locked);
            const int kk = int(k);
            connect(panel, &QCheckBox::toggled, this, [this, aid, zid, kk, d](bool on) {
                Divider n = d; n.panel = on;
                QTimer::singleShot(0, this, [=] { ctl_->dividerCmd(aid, zid, kk, n); });
            });
            connect(adj, &QCheckBox::toggled, this, [this, aid, zid, kk, d](bool on) {
                Divider n = d; n.adjustable = on;
                QTimer::singleShot(0, this, [=] { ctl_->dividerCmd(aid, zid, kk, n); });
            });
            connect(rm, &QToolButton::clicked, this, [this, aid, zid, kk] { QTimer::singleShot(0, this, [=] { ctl_->removeDividerCmd(aid, zid, kk); }); });
            row->addWidget(panel);
            row->addWidget(adj);
            row->addStretch(1);
            row->addWidget(rm);
            dl->addRow(QString("%1 %2:").arg(z->split == SplitAxis::X ? "Стойка" : "Полка").arg(k + 1), row);
        }
        sl->addLayout(dl);
    }
    lay_->addWidget(sec);
}

// Свойства фасада: тип, наложение, зазоры, открывание и ручка, вид, материал, подъёмник — поверх метода
void PropertyPanel::buildFrontEditor(const Assembly& a, const Front& f, QFormLayout* ff) {
    const Project& prj = ctl_->project();
    const Id aid = a.id;
    const bool locked = a.locked;
    auto apply = [this, aid, f](std::function<void(Front&)> fn) {
        Front n = f;
        fn(n);
        QTimer::singleShot(0, this, [this, aid, n] { ctl_->setFrontCmd(aid, n); });
    };
    auto combo = [&](const QString& label, QStringList items, int cur, std::function<void(Front&, int)> fn) {
        auto* c = new QComboBox;
        c->addItems(items);
        c->setCurrentIndex(cur);
        c->setEnabled(!locked);
        connect(c, &QComboBox::activated, this, [apply, fn](int i) { apply([&](Front& n) { fn(n, i); }); });
        ff->addRow(label, c);
        return c;
    };
    auto num = [&](const QString& label, double v, double lo, double hi, const QString& autoText, std::function<void(Front&, double)> fn) {
        auto* sb = new QDoubleSpinBox;
        sb->setRange(lo, hi);
        sb->setDecimals(1);
        sb->setSuffix(" мм");
        if (!autoText.isEmpty()) sb->setSpecialValueText(autoText);   // минимум = «авто / по методу»
        sb->setValue(v < 0 ? lo : v);
        sb->setKeyboardTracking(false);
        sb->setEnabled(!locked);
        connect(sb, &QDoubleSpinBox::valueChanged, this, [apply, fn, lo, autoText](double x) {
            const double val = (!autoText.isEmpty() && x <= lo) ? -1 : x;
            apply([&](Front& n) { fn(n, val); });
        });
        ff->addRow(label, sb);
        return sb;
    };
    const FrontLook& L = f.look;
    if (f.kind != FrontKind::Drawer) {
        combo("Тип:", {"Дверь (пара, если шире максимума)", "Пара дверей", "Откидной (подъёмный)"}, int(f.kind),
              [](Front& n, int i) { n.kind = FrontKind(i); if (n.kind == FrontKind::Flap) n.hinge = HingeSide::Top; else if (n.hinge == HingeSide::Top) n.hinge = HingeSide::Auto; });
        if (f.kind == FrontKind::Door)
            combo("Петли:", {"Авто", "Слева", "Справа"}, f.hinge == HingeSide::Left ? 1 : f.hinge == HingeSide::Right ? 2 : 0,
                  [](Front& n, int i) { n.hinge = i == 1 ? HingeSide::Left : i == 2 ? HingeSide::Right : HingeSide::Auto; });
        if (f.kind != FrontKind::Fixed) {   // какие петли у этого фасада: своя позиция или без петель
            auto* hc = new QComboBox;
            hc->addItem("Как в изделии (по наложению)", QString());
            for (const auto& h : prj.hardware) if (h.category == HwCategory::Hinge) hc->addItem(Q(h.name), Q(h.id));
            hc->addItem("— без петель —", QString(kNoHardware));
            hc->setCurrentIndex(std::max(0, hc->findData(Q(L.hingeId))));
            hc->setEnabled(!locked);
            connect(hc, &QComboBox::activated, this, [apply, hc](int) {
                const Id id = hc->currentData().toString().toStdString();
                apply([&](Front& n) { n.look.hingeId = id; });
            });
            ff->addRow("Модель петель:", hc);
        }
    }
    if (f.kind == FrontKind::Drawer) {
        // ящик: направляющие (они же задают тип короба), длина, высота короба, нагрузка
        auto* rc = new QComboBox;
        rc->addItem("Как в изделии", QString());
        for (const auto& h : prj.hardware)
            if (h.category == HwCategory::Runner) rc->addItem(Q(h.name), Q(h.id));
        rc->addItem("— без направляющих —", QString(kNoHardware));
        rc->setCurrentIndex(std::max(0, rc->findData(Q(f.drawer.runnerId))));
        rc->setEnabled(!locked);
        connect(rc, &QComboBox::activated, this, [apply, rc](int) {
            const Id id = rc->currentData().toString().toStdString();
            apply([&](Front& n) { n.drawer.runnerId = id; });
        });
        ff->addRow("Направляющие:", rc);
        {   // своя конструкция короба из библиотеки (направляющие — выше, выбираются здесь же, при вставке)
            auto* bc = componentCombo(ComponentMount::DrawerBox, f.drawer.componentId, "Встроенная (по направляющим)", locked);
            const QString fz = f.zones.empty() ? QString() : Q(f.zones.front());
            connect(bc, &QComboBox::activated, this, [this, apply, bc, aid, fid = f.id](int) {
                const QString v = bc->currentData().toString();
                if (v == "@lib") { emit libraryPickRequested(int(ComponentMount::DrawerBox), Q(aid), Q(fid)); return; }
                apply([&](Front& n) { n.drawer.componentId = v.toStdString(); n.drawer.hwChoice.clear(); });
            });
            ff->addRow("Конструкция короба:", bc);
            if (const ComponentDef* d = prj.component(f.drawer.componentId)) {
                componentInfo(*d, ff);
                useRows(*d, f.drawer.cmpParams, &f.drawer.cmpOffset, ff, locked, [apply](std::map<std::string, std::string> pv, std::array<double, 3> off) {
                    apply([&](Front& n) { n.drawer.cmpParams = pv; n.drawer.cmpOffset = off; });
                });
                hwChoiceRows(d->body, f.drawer.hwChoice, ff, locked, [apply](std::map<std::string, Id> ch) {
                    apply([&](Front& n) { n.drawer.hwChoice = ch; });
                });
            }
        }
        const Id rid = f.drawer.runnerId.empty() ? prj.hardwareSlot(a, "runner") : f.drawer.runnerId;
        const HardwareDef* rd = prj.hardwareDef(rid);
        const int rtype = rd ? int(rd->p("type")) : 0;
        auto* info = new QLabel(QString("Короб: %1").arg(drawerBoxName(rtype)));
        info->setWordWrap(true);
        info->setStyleSheet("color: gray");
        ff->addRow(info);
        num("Длина направляющих:", f.drawer.length, 199.9, 900, "наибольшая", [](Front& n, double v) { n.drawer.length = v; });
        if (rtype != 2)
            num("Высота короба:", f.drawer.boxHeight, 39.9, 600, "по фасаду", [](Front& n, double v) { n.drawer.boxHeight = v; });
        auto* ld = new QDoubleSpinBox;
        ld->setRange(0, 200);
        ld->setDecimals(0);
        ld->setSuffix(" кг");
        ld->setSpecialValueText("не задана");
        ld->setValue(f.drawer.load < 0 ? 0 : f.drawer.load);
        ld->setKeyboardTracking(false);
        ld->setEnabled(!locked);
        ld->setToolTip(rd ? QString("Допустимо для «%1»: %2 кг").arg(Q(rd->name)).arg(rd->p("maxLoad")) : QString());
        connect(ld, &QDoubleSpinBox::valueChanged, this, [apply](double v) { apply([&](Front& n) { n.drawer.load = v <= 0 ? -1 : v; }); });
        ff->addRow("Нагрузка:", ld);
    }
    combo("Наложение:", {"По методу", "Накладной (на всю стенку)", "Полунакладной (на пол-стойки)", "Вкладной (в проёме)"}, int(L.overlay),
          [](Front& n, int i) { n.look.overlay = FrontLook::Overlay(i); });
    num("Зазор между фасадами:", L.gap, -0.1, 20, "по методу", [](Front& n, double v) { n.look.gap = v; });
    num("Зазор до края:", L.edgeGap, -0.1, 20, "по методу", [](Front& n, double v) { n.look.edgeGap = v; });
    combo("Открывание:", {"Ручка", "Push-to-open (толкатель)", "Профиль Gola"}, int(L.opening),
          [](Front& n, int i) { n.look.opening = FrontLook::Opening(i); });
    if (L.opening == FrontLook::Opening::Handle) {
        auto* hc = new QComboBox;
        hc->addItem("Как в изделии", QString());
        for (const auto& h : prj.hardware)
            if (h.category == HwCategory::Handle) hc->addItem(Q(h.name), Q(h.id));
        hc->addItem("— без ручки —", QString(kNoHardware));
        hc->setCurrentIndex(std::max(0, hc->findData(Q(L.handleId))));
        hc->setEnabled(!locked);
        connect(hc, &QComboBox::activated, this, [apply, hc](int) {
            const Id id = hc->currentData().toString().toStdString();
            apply([&](Front& n) { n.look.handleId = id; });
        });
        ff->addRow("Ручка:", hc);
        combo("Положение ручки:", {"Авто", "Вертикально", "Горизонтально"}, int(L.orient), [](Front& n, int i) { n.look.orient = FrontLook::Orient(i); });
        num("От края до оси:", L.handleEdge, -0.1, 500, "по каталогу", [](Front& n, double v) { n.look.handleEdge = v; });
        num("Высота оси от низа:", L.handleHeight, -0.1, 2500, "авто", [](Front& n, double v) { n.look.handleHeight = v; });
    }
    {   // свой фасад из библиотеки — вместо вида
        auto* fc = componentCombo(ComponentMount::Front, L.componentId, "По виду (встроенный)", locked);
        connect(fc, &QComboBox::activated, this, [this, apply, fc, aid, fid = f.id](int) {
            const QString v = fc->currentData().toString();
            if (v == "@lib") { emit libraryPickRequested(int(ComponentMount::Front), Q(aid), Q(fid)); return; }
            apply([&](Front& n) { n.look.componentId = v.toStdString(); n.look.hwChoice.clear(); });
        });
        ff->addRow("Конструкция фасада:", fc);
        if (const ComponentDef* d = prj.component(L.componentId)) {
            componentInfo(*d, ff);
            useRows(*d, L.cmpParams, nullptr, ff, locked, [apply](std::map<std::string, std::string> pv, std::array<double, 3>) {
                apply([&](Front& n) { n.look.cmpParams = pv; });
            });
            hwChoiceRows(d->body, L.hwChoice, ff, locked, [apply](std::map<std::string, Id> ch) { apply([&](Front& n) { n.look.hwChoice = ch; }); });
        }
    }
    if (L.componentId.empty())
        combo("Вид:", {"Гладкий", "Фрезерованный", "Рамка со стеклом", "Стекло"}, int(L.style), [](Front& n, int i) { n.look.style = FrontLook::Style(i); });
    {
        auto* mc = new QComboBox;
        mc->addItem(L.style == FrontLook::Style::Glass ? "Стекло библиотеки" : "Как в изделии (фасады)", QString());
        for (const auto& m : prj.materials) mc->addItem(Q(m.name), Q(m.id));
        mc->setCurrentIndex(std::max(0, mc->findData(Q(L.materialId))));
        mc->setEnabled(!locked);
        connect(mc, &QComboBox::activated, this, [apply, mc](int) {
            const Id id = mc->currentData().toString().toStdString();
            apply([&](Front& n) { n.look.materialId = id; });
        });
        ff->addRow("Материал фасада:", mc);
    }
    if (L.style == FrontLook::Style::Milled || L.style == FrontLook::Style::FrameGlass)
        num(L.style == FrontLook::Style::Milled ? "Отступ фрезеровки:" : "Ширина рамки:", L.frame, 20, 200, {}, [](Front& n, double v) { n.look.frame = v; });
    if (f.kind == FrontKind::Flap) {
        auto* lc = new QComboBox;
        lc->addItem("Подбор по массе и высоте", QString());
        for (const auto& h : prj.hardware)
            if (h.category == HwCategory::Lift) lc->addItem(Q(h.name), Q(h.id));
        lc->addItem("— без подъёмника —", QString(kNoHardware));
        lc->setCurrentIndex(std::max(0, lc->findData(Q(L.liftId))));
        lc->setEnabled(!locked);
        connect(lc, &QComboBox::activated, this, [apply, lc](int) {
            const Id id = lc->currentData().toString().toStdString();
            apply([&](Front& n) { n.look.liftId = id; });
        });
        ff->addRow("Подъёмник:", lc);
    }
}

// ===================== Кухня: ряд и модуль =====================
void PropertyPanel::buildKitchenRow(const Assembly& a) {
    const Project& prj = ctl_->project();
    const Id aid = a.id;
    const bool locked = a.locked;
    const KitchenRowData d0 = a.row;
    auto* sec = new Section("Ряд кухни", true);
    auto* f = new QFormLayout(sec->body());
    f->setContentsMargins(4, 0, 4, 0);
    auto apply = [this, aid, d0](std::function<void(KitchenRowData&)> fn, const std::string& label) {
        KitchenRowData d = d0;
        fn(d);
        QTimer::singleShot(0, this, [this, aid, d, label] { ctl_->setKitchenRow(aid, d, label); });
    };
    auto* st = new QComboBox;
    for (const auto& s : prj.kitchenStandards) st->addItem(Q(s.name), Q(s.id));
    st->setCurrentIndex(std::max(0, st->findData(Q(prj.kitchenStandard(a.row.standardId).id))));
    st->setEnabled(!locked);
    connect(st, &QComboBox::activated, this, [apply, st](int) {
        const Id id = st->currentData().toString().toStdString();
        apply([&](KitchenRowData& d) { d.standardId = id; }, "стандарт кухни");
    });
    f->addRow("Стандарт:", st);
    auto num = [&](const QString& label, double v, const QString& special, std::function<void(KitchenRowData&, double)> fn, const char* what) {
        auto* sb = new QDoubleSpinBox;
        sb->setRange(0, 20000);
        sb->setDecimals(0);
        sb->setSuffix(" мм");
        if (!special.isEmpty()) sb->setSpecialValueText(special);
        sb->setValue(v);
        sb->setKeyboardTracking(false);
        sb->setEnabled(!locked);
        connect(sb, &QDoubleSpinBox::valueChanged, this, [apply, fn, what](double x) { apply([&](KitchenRowData& d) { fn(d, x); }, what); });
        f->addRow(label, sb);
    };
    num("Длина места у стены:", a.row.length, "по модулям", [](KitchenRowData& d, double x) { d.length = x; }, "длина места");
    num("Нижние от начала ряда:", a.row.baseStart, {}, [](KitchenRowData& d, double x) { d.baseStart = x; }, "отступ нижних");
    num("Навесные от начала ряда:", a.row.wallStart, {}, [](KitchenRowData& d, double x) { d.wallStart = x; }, "отступ навесных");
    auto check = [&](const QString& text, bool v, std::function<void(KitchenRowData&, bool)> fn) {
        auto* cb = new QCheckBox(text);
        cb->setChecked(v);
        cb->setEnabled(!locked);
        connect(cb, &QCheckBox::toggled, this, [apply, fn, text](bool on) { apply([&](KitchenRowData& d) { fn(d, on); }, text.toStdString()); });
        f->addRow(cb);
    };
    check("Столешница", a.row.countertop, [](KitchenRowData& d, bool on) { d.countertop = on; });
    check("Общий цоколь", a.row.plinth, [](KitchenRowData& d, bool on) { d.plinth = on; });
    check("Стеновая панель", a.row.wallPanel, [](KitchenRowData& d, bool on) { d.wallPanel = on; });
    auto* cm = new QComboBox;
    cm->addItem("Столешница из библиотеки", QString());
    for (const auto& m : prj.materials) cm->addItem(Q(m.name), Q(m.id));
    cm->setCurrentIndex(std::max(0, cm->findData(Q(a.row.counterMaterial))));
    cm->setEnabled(!locked);
    connect(cm, &QComboBox::activated, this, [apply, cm](int) {
        const Id id = cm->currentData().toString().toStdString();
        apply([&](KitchenRowData& d) { d.counterMaterial = id; }, "материал столешницы");
    });
    f->addRow("Материал столешницы:", cm);
    // состав ряда: по порядку слева направо
    auto line = [&](const QString& title, const std::vector<Id>& ids) {
        auto* t = new QLabel("<b>" + title + "</b>");
        f->addRow(t);
        int i = 0;
        for (const auto& id : ids) {
            const Assembly* m = prj.assembly(id);
            if (!m) continue;
            auto* row = new QHBoxLayout;
            auto* name = new QLabel(QString("<a href='#'>%1. %2 · %3</a>").arg(++i).arg(Q(m->name).toHtmlEscaped()).arg(m->params.get("W"), 0, 'f', 0));
            const QString mid = Q(id);
            connect(name, &QLabel::linkActivated, this, [this, mid] { emit selectRequested(mid); });
            row->addWidget(name, 1);
            for (auto [txt, dl] : {std::pair<const char*, int>{"◀", -1}, {"▶", 1}}) {
                auto* b = new QToolButton;
                b->setText(txt);
                b->setToolTip(dl < 0 ? "Левее" : "Правее");
                b->setEnabled(!locked);
                const int dd = dl;
                connect(b, &QToolButton::clicked, this, [this, id, dd] { QTimer::singleShot(0, this, [=] { ctl_->moveKitchenModule(id, dd); }); });
                row->addWidget(b);
            }
            auto* rm = new QToolButton;
            rm->setText("✕");
            rm->setToolTip("Удалить модуль");
            rm->setEnabled(!locked);
            connect(rm, &QToolButton::clicked, this, [this, id] { QTimer::singleShot(0, this, [=] { ctl_->removeObject(id); }); });
            row->addWidget(rm);
            f->addRow(row);
        }
        if (ids.empty()) f->addRow(new QLabel("— пусто —"));
    };
    line("Нижние и пеналы (слева направо)", a.row.base);
    line("Навесные (слева направо)", a.row.wall);
    auto* add = new QPushButton("+ Модуль…");
    add->setEnabled(!locked);
    connect(add, &QPushButton::clicked, this, [this, aid, add] {
        QMenu m;
        for (KitchenModule k : {KitchenModule::Base, KitchenModule::BaseDrawers, KitchenModule::Sink, KitchenModule::Oven, KitchenModule::Dishwasher,
                                KitchenModule::Corner, KitchenModule::Filler, KitchenModule::Wall, KitchenModule::WallDryer, KitchenModule::WallHood,
                                KitchenModule::WallCorner, KitchenModule::Tall, KitchenModule::Fridge}) {
            if (k == KitchenModule::Wall || k == KitchenModule::Tall) m.addSeparator();
            m.addAction(kitchenModuleName(k), [this, aid, k] {
                double w = k == KitchenModule::Corner ? 1000 : k == KitchenModule::Filler ? 0 : 600;
                if (k != KitchenModule::Filler) {
                    bool ok = false;
                    w = QInputDialog::getDouble(this, kitchenModuleName(k), "Ширина модуля, мм:", w, 150, 2400, 0, &ok);
                    if (!ok) return;
                }
                QTimer::singleShot(0, this, [=] { ctl_->addKitchenModule(aid, k, w); });
            });
        }
        m.exec(add->mapToGlobal(QPoint(0, add->height())));
    });
    f->addRow(add);
    auto* hint = new QLabel("Модули встают по порядку от начала ряда; высоты и глубины — по стандарту. "
                            "Изделие ряда строит общую столешницу с вырезами под мойку и варочную, цоколь и стеновую панель.");
    hint->setWordWrap(true);
    hint->setStyleSheet("color: gray");
    f->addRow(hint);
    lay_->addWidget(sec);
}

void PropertyPanel::buildKitchenModule(const Assembly& a) {
    const Project& prj = ctl_->project();
    auto* sec = new Section("Кухонный модуль", true);
    auto* f = new QFormLayout(sec->body());
    f->setContentsMargins(4, 0, 4, 0);
    f->addRow("Тип:", new QLabel(kitchenModuleName(a.module)));
    const Assembly* row = prj.assembly(a.kitchenRow);
    if (row) {
        auto* go = new QLabel(QString("<a href='#'>%1</a>").arg(Q(row->name).toHtmlEscaped()));
        const QString rid = Q(row->id);
        connect(go, &QLabel::linkActivated, this, [this, rid] { emit selectRequested(rid); });
        f->addRow("Ряд:", go);
        auto* r = new QHBoxLayout;
        const Id id = a.id;
        for (auto [txt, dl] : {std::pair<const char*, int>{"◀ Левее", -1}, {"Правее ▶", 1}}) {
            auto* b = new QPushButton(txt);
            b->setEnabled(!a.locked && !row->locked);
            const int dd = dl;
            connect(b, &QPushButton::clicked, this, [this, id, dd] { QTimer::singleShot(0, this, [=] { ctl_->moveKitchenModule(id, dd); }); });
            r->addWidget(b);
        }
        f->addRow(r);
        // своя высота и глубина поверх стандарта (0 — по стандарту)
        for (int k = 0; k < 2; ++k) {
            auto* sb = new QDoubleSpinBox;
            sb->setRange(0, 2800);
            sb->setDecimals(0);
            sb->setSuffix(" мм");
            sb->setSpecialValueText("по стандарту");
            sb->setValue(k == 0 ? a.moduleH : a.moduleD);
            sb->setEnabled(!a.locked);
            sb->setToolTip(k == 0 ? "Своя высота модуля (навесной — вниз от линии верха навесных); 0 — по стандарту кухни"
                                  : "Своя глубина модуля (нижний — от линии фасадов, навесной — от стены); 0 — по стандарту");
            const Id mid = a.id;
            connect(sb, &QDoubleSpinBox::editingFinished, this, [this, sb, mid, k] {
                const double v = sb->value();
                QTimer::singleShot(0, this, [=] {
                    ctl_->editAssembly(mid, [&](Assembly& x) {
                        double& t = k == 0 ? x.moduleH : x.moduleD;
                        if (std::fabs(t - v) < 0.5) return false;
                        t = v;
                        return true;
                    }, k == 0 ? "своя высота модуля" : "своя глубина модуля");
                });
            });
            f->addRow(k == 0 ? "Высота:" : "Глубина:", sb);
        }
        auto* note = new QLabel("Положение — от ряда; высота и глубина — по стандарту кухни или свои; ширина — параметр W модуля.");
        note->setWordWrap(true);
        note->setStyleSheet("color: gray");
        f->addRow(note);
    } else {
        f->addRow(new QLabel("Не в ряду — стоит как обычное изделие"));
    }
    if (a.module == KitchenModule::Corner || a.module == KitchenModule::WallCorner) {
        auto* side = new QComboBox;
        side->addItems({"Глухая часть справа", "Глухая часть слева"});
        side->setCurrentIndex(a.mirrored ? 0 : 1);
        side->setEnabled(!a.locked);
        const Id id = a.id;
        connect(side, &QComboBox::activated, this, [this, id](int i) {
            QTimer::singleShot(0, this, [=] { ctl_->editAssembly(id, [i](Assembly& x) { x.mirrored = i == 0; return true; }, "сторона глухой части"); });
        });
        f->addRow("Угол:", side);
    }
    lay_->addWidget(sec);
}

// ===================== Метод конструирования =====================
void PropertyPanel::buildMethod(const Assembly& a) {
    const Project& prj = ctl_->project();
    const Id aid = a.id;
    auto* sec = new Section("Метод конструирования", false);
    auto* f = new QFormLayout(sec->body());
    f->setContentsMargins(4, 0, 4, 0);
    auto* cb = new QComboBox;
    for (const auto& m : prj.methods) cb->addItem(Q(m.name), Q(m.id));
    cb->setCurrentIndex(std::max(0, cb->findData(Q(prj.methodOf(a).id))));
    cb->setEnabled(!a.locked);
    connect(cb, &QComboBox::activated, this, [this, cb, aid](int) {
        const Id mid = cb->currentData().toString().toStdString();
        QTimer::singleShot(0, this, [this, aid, mid] { ctl_->setMethodCmd(aid, mid); });
    });
    f->addRow("Метод:", cb);
    const ConstructionMethod& m = prj.methodOf(a);
    auto* info = new QLabel(QString("Крыша %1, дно %2; задняя стенка %3; %4; фасады %5, зазор %6 мм")
                                .arg(m.top == ConstructionMethod::Mount::Over ? "на боках" : "между боками",
                                     m.bottom == ConstructionMethod::Mount::Over ? "под боками" : "между боками",
                                     m.back == ConstructionMethod::Back::Groove ? "в паз" : m.back == ConstructionMethod::Back::None ? "нет" : "накладная",
                                     m.plinth == ConstructionMethod::Plinth::Legs ? "опоры" : m.plinth == ConstructionMethod::Plinth::None ? "без цоколя" : "цоколь " + mm(m.plinthHeight) + " мм",
                                     m.fronts == ConstructionMethod::Fronts::Inset ? "вкладные" : "накладные", mm(m.doorGap)));
    info->setWordWrap(true);
    info->setStyleSheet("color: gray");
    f->addRow(info);
    auto* row = new QHBoxLayout;
    auto* edit = new QPushButton("✎ Изменить метод…");
    edit->setToolTip("Меняет метод для всех изделий, где он выбран");
    auto* copy = new QPushButton("⧉ Копия");
    copy->setToolTip("Новый метод на основе текущего — чтобы изменить только это изделие");
    connect(edit, &QPushButton::clicked, this, [this, mid = m.id] {
        auto lib = ctl_->project().methods;
        for (auto& x : lib)
            if (x.id == mid) {
                if (!editMethodDialog(this, x, ctl_->project())) return;
                QTimer::singleShot(0, this, [this, lib, name = x.name] { ctl_->setMethods(lib, "Метод «" + name + "» изменён"); });
                return;
            }
    });
    connect(copy, &QPushButton::clicked, this, [this, aid, m] {
        ConstructionMethod c = m;
        c.id = newId();
        c.name = m.name + " (копия)";
        if (!editMethodDialog(this, c, ctl_->project())) return;
        auto lib = ctl_->project().methods;
        lib.push_back(c);
        QTimer::singleShot(0, this, [this, aid, lib, c] {
            ctl_->setMethods(lib, "Новый метод «" + c.name + "»");
            ctl_->setMethodCmd(aid, c.id);
        });
    });
    edit->setEnabled(!a.locked);
    copy->setEnabled(!a.locked);
    row->addWidget(edit);
    row->addWidget(copy);
    f->addRow(row);
    lay_->addWidget(sec);
}

// Диалог метода конструирования: все параметры стыков и зазоров
bool editMethodDialog(QWidget* parent, ConstructionMethod& m, const Project& prj) {
    QDialog dlg(parent);
    dlg.setWindowTitle("Метод конструирования");
    auto* f = new QFormLayout(&dlg);
    auto* name = new QLineEdit(Q(m.name));
    f->addRow("Название:", name);
    auto combo = [&](QStringList items, int cur) {
        auto* c = new QComboBox;
        c->addItems(items);
        c->setCurrentIndex(cur);
        return c;
    };
    auto* top = combo({"между боками", "на бока"}, int(m.top));
    auto* bottom = combo({"между боками", "под бока"}, int(m.bottom));
    auto* back = combo({"накладная", "в паз", "нет"}, int(m.back));
    auto* plinth = combo({"цоколь-планка", "опоры", "нет"}, int(m.plinth));
    auto* fronts = combo({"накладные", "вкладные"}, int(m.fronts));
    auto* split = new QCheckBox("делить по стойкам, если больше листа");
    split->setChecked(m.backSplit);
    f->addRow("Крыша:", top);
    f->addRow("Дно:", bottom);
    f->addRow("Задняя стенка:", back);
    f->addRow("", split);
    f->addRow("Основание:", plinth);
    f->addRow("Фасады:", fronts);
    std::vector<std::pair<QDoubleSpinBox*, double*>> nums;
    auto num = [&](const QString& label, double& v, double lo, double hi, const QString& tip = {}) {
        auto* sb = new QDoubleSpinBox;
        sb->setRange(lo, hi);
        sb->setDecimals(1);
        sb->setSuffix(" мм");
        sb->setValue(v);
        if (!tip.isEmpty()) sb->setToolTip(tip);
        f->addRow(label, sb);
        nums.push_back({sb, &v});
    };
    num("Высота цоколя/опор:", m.plinthHeight, 0, 300);
    num("Отступ цоколя:", m.plinthInset, 0, 200);
    num("Задняя накладная меньше на:", m.backInset, 0, 20);
    num("Паз задней стенки от края:", m.backGrooveOffset, 0, 50);
    num("Глубина паза:", m.backGrooveDepth, 3, 15);
    num("Зазор между фасадами:", m.doorGap, 0, 10);
    num("Зазор до края корпуса:", m.edgeGap, 0, 10);
    num("Зазор вкладного фасада:", m.insetReveal, 0, 10);
    num("Макс. ширина двери:", m.doorMaxWidth, 200, 1200, "Шире — пара дверей (если петли «авто»)");
    num("Отступ стоек от края:", m.dividerSetback, 0, 100, "Для вкладных фасадов — не меньше толщины фасада");
    num("Отступ съёмных полок:", m.shelfSetback, 0, 100);
    num("Зазор полки до стенок:", m.shelfSideGap, 0, 5);
    num("Шаг полок:", m.shelfPitch, 150, 1000);
    num("Высота фасада ящика:", m.drawerHeight, 80, 600);
    num("Зазор под направляющую:", m.runnerGap, 0, 30);
    num("Короб ниже фасада на:", m.drawerBoxReduce, 0, 200);
    num("Мин. ниша в свету:", m.minZone, 30, 500);
    auto* camOut = new QComboBox;
    camOut->addItems({"Внутрь изделия (не видно снаружи)", "Снаружи (на наружной пласти)"});
    camOut->setCurrentIndex(m.camOutside ? 1 : 0);
    camOut->setToolTip("С какой пласти детали сверлится корпус эксцентрика; на отдельном стыке — в свойствах детали");
    f->addRow("Эксцентрик, корпус:", camOut);
    // правила кромления: кромка по видимости торца
    std::vector<std::pair<std::string, QComboBox*>> edgeBoxes;
    auto* eh = new QLabel("<b>Правила кромления</b> — класс торца определяется по готовому изделию: смотрит вперёд — лицевой; "
                          "прижат к детали, полу или задней стенке — скрытый; иначе — видимый");
    eh->setWordWrap(true);
    f->addRow(eh);
    for (const char* cls : kEdgeClasses) {
        auto* cb = new QComboBox;
        cb->addItem("— не кромить —", QString());
        for (const auto& e : prj.edges) cb->addItem(Q(e.name), Q(e.id));
        auto it = m.edges.find(cls);
        cb->setCurrentIndex(std::max(0, cb->findData(it == m.edges.end() ? QString() : Q(it->second))));
        f->addRow(QString(edgeClassName(cls)) + ":", cb);
        edgeBoxes.push_back({cls, cb});
    }
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    f->addRow(bb);
    QObject::connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return false;
    m.name = name->text().trimmed().isEmpty() ? m.name : name->text().trimmed().toStdString();
    m.top = ConstructionMethod::Mount(top->currentIndex());
    m.bottom = ConstructionMethod::Mount(bottom->currentIndex());
    m.back = ConstructionMethod::Back(back->currentIndex());
    m.plinth = ConstructionMethod::Plinth(plinth->currentIndex());
    m.fronts = ConstructionMethod::Fronts(fronts->currentIndex());
    m.backSplit = split->isChecked();
    m.camOutside = camOut->currentIndex() == 1;
    for (auto& [sb, v] : nums) *v = sb->value();
    for (auto& [cls, cb] : edgeBoxes) m.edges[cls] = cb->currentData().toString().toStdString();
    return true;
}

void PropertyPanel::buildPart(const Part& p, const GeneratedAssembly& g) {
    const Project& prj = ctl_->project();
    const Assembly* a = prj.assembly(g.assemblyId);
    lay_->addWidget(title(Q(p.name), QString(roleName(p.role)) + " · " + (a ? Q(a->name) : QString()) + " · ID " + Q(p.id).left(8)));
    const bool locked = a && a->locked;
    // ---- отметка ручной правки ----
    if (p.edited) {
        QStringList dev;
        if (p.custom) dev << "свободная деталь";
        if (a)
            if (auto it = a->overrides.find(p.roleKey); it != a->overrides.end()) {
                if (!it->second.materialId.empty()) dev << "материал";
                if (it->second.edgesSet) dev << "кромка";
                if (it->second.hasOps()) dev << "отверстия";
            }
        auto* badge = new QLabel("✎ Свои свойства: " + dev.join(", "));
        badge->setWordWrap(true);
        badge->setStyleSheet("color: #e0a040; font-weight: bold");
        lay_->addWidget(badge);
    }

    if (const ComponentDef* cd = p.componentId.empty() ? nullptr : prj.component(p.componentId)) {
        auto* cb = new QWidget;
        auto* cl = new QVBoxLayout(cb);
        cl->setContentsMargins(0, 0, 0, 0);
        auto* lbl = new QLabel("◫ Деталь компонента «" + Q(cd->body.name) + "» (" + componentMountName(cd->body.mount) +
                               "). Форма и размеры — в модели компонента: правка меняет все его вставки.");
        lbl->setWordWrap(true);
        lbl->setStyleSheet("color: #3fb6e0");
        cl->addWidget(lbl);
        auto* eb = new QPushButton("✎ Редактировать компонент");
        const Id did = cd->id;
        connect(eb, &QPushButton::clicked, this, [this, did] {
            QTimer::singleShot(0, this, [this, did] {
                const Id ed = ctl_->editComponent(did);
                if (!ed.empty()) emit selectRequested(Q(ed));
            });
        });
        cl->addWidget(eb);
        lay_->addWidget(cb);
    }

    auto* box = new Section("Деталь", true);
    auto* f = new QFormLayout(box->body());
    const Material* m = prj.material(p.materialId);
    f->addRow("Ориентация:", new QLabel(orientName(p.orient)));
    // размер и положение — правятся вручную поверх правил
    auto spin = [&](double v) {
        auto* sb = new QDoubleSpinBox;
        sb->setRange(-100000, 100000);
        sb->setDecimals(1);
        sb->setSingleStep(1);
        sb->setSuffix(" мм");
        sb->setKeyboardTracking(false);
        sb->setValue(v);
        sb->setEnabled(!locked);
        return sb;
    };
    // где деталь в модели: свободная — правится целиком; стойка/полка — положение по оси деления; остальное — нишами и методом
    const bool freePart = p.custom, isDiv = p.divider >= 0;
    bool axisX = false;
    if (isDiv && a)
        if (const Zone* z = a->root.find(p.zoneId)) axisX = z->split == SplitAxis::X;
    auto* sL = spin(p.length);
    auto* sW = spin(p.width);
    sL->setMinimum(1);
    sW->setMinimum(1);
    sL->setEnabled(!locked && freePart);
    sW->setEnabled(!locked && freePart);
    f->addRow("Длина (u):", sL);
    f->addRow("Ширина (v):", sW);
    f->addRow("Толщина:", new QLabel(mm(p.thickness) + " мм — от материала"));
    auto* sX = spin(p.x0);
    auto* sY = spin(p.y0);
    auto* sZ = spin(p.z0);
    sX->setEnabled(!locked && (freePart || (isDiv && axisX)));
    sY->setEnabled(!locked && freePart);
    sZ->setEnabled(!locked && (freePart || (isDiv && !axisX)));
    if (!freePart) {
        auto* where = new QLabel(isDiv ? QString("Положение %1 — меняет размеры соседних ниш").arg(axisX ? "X" : "Z")
                                       : "Размер и положение задаются нишей и методом конструирования");
        where->setWordWrap(true);
        where->setStyleSheet("color: gray");
        f->addRow(where);
    }
    f->addRow("X в изделии:", sX);
    f->addRow("Y в изделии:", sY);
    f->addRow("Z в изделии:", sZ);
    // свободная деталь: размер и положение — числом или формулой (W, H, D изделия, T — толщина, rule.*)
    const CustomPart* cp = nullptr;
    if (freePart && a)
        for (const auto& c : a->customParts) if (c.id == p.id) cp = &c;
    if (cp) {
        QDoubleSpinBox* spins[5] = {sL, sW, sX, sY, sZ};
        static const char* labels[5] = {"Длина (u):", "Ширина (v):", "X в изделии:", "Y в изделии:", "Z в изделии:"};
        const double vals[5] = {p.length, p.width, p.x0, p.y0, p.z0};
        for (int i = 0; i < 5; ++i) {
            auto* ed = new QLineEdit(cp->formula[size_t(i)].empty() ? mm(vals[i]) : Q(cp->formula[size_t(i)]));
            ed->setEnabled(!locked);
            ed->setToolTip("Число (мм) или формула: W − 2*T, D − 20, H/2, rule.door.gap… · сейчас " + mm(vals[i]) + " мм");
            if (!cp->formula[size_t(i)].empty()) ed->setStyleSheet("color: #3fb6e0");   // формула — голубым
            auto* row = new QWidget;
            auto* hl = new QHBoxLayout(row);
            hl->setContentsMargins(0, 0, 0, 0);
            hl->addWidget(ed, 1);
            if (!cp->formula[size_t(i)].empty()) {
                auto* val = new QLabel("= " + mm(vals[i]));
                val->setStyleSheet("color: gray");
                hl->addWidget(val);
            }
            // заменить строку со счётчиком на строку с формулой
            int r = -1;
            QFormLayout::ItemRole role;
            f->getWidgetPosition(spins[i], &r, &role);
            if (r >= 0) f->removeRow(r);
            f->insertRow(r >= 0 ? r : f->rowCount(), labels[i], row);
            const QString pid = Q(p.id), orig = ed->text();
            const int field = i;
            const double L0 = p.length, W0 = p.width, X0 = p.x0, Y0 = p.y0, Z0 = p.z0;
            connect(ed, &QLineEdit::editingFinished, this, [=] {
                QString t = ed->text().trimmed();
                if (t == orig) return;
                QString num = t;
                num.replace(',', '.');
                bool ok = false;
                const double v = num.toDouble(&ok);
                QTimer::singleShot(0, this, [=] {
                    if (ok) {
                        double nv[5] = {L0, W0, X0, Y0, Z0};
                        const bool same = std::fabs(nv[field] - v) < 0.05;
                        nv[field] = v;
                        // число снимает формулу поля (setPartGeometry делает это для изменённого значения)
                        if (same) ctl_->setCustomFormula(pid.toStdString(), field, std::string());
                        else ctl_->setPartGeometry(pid.toStdString(), nv[0], nv[1], nv[2], nv[3], nv[4]);
                    } else {
                        ctl_->setCustomFormula(pid.toStdString(), field, t.toStdString());
                    }
                });
            });
        }
        auto* fh = new QLabel(a && a->freeform
                                  ? "Без формулы панель следует за габаритом: у края — держится за край, в середине — пропорционально; "
                                    "стоявшие вплотную остаются вплотную. Формула (W, H, D, T, свои параметры, runner.*) — точнее."
                                  : "Размеры и положение — числом или формулой от W, H, D изделия и T (толщина детали): "
                                    "модуль из таких панелей пересчитывается при другой ширине.");
        fh->setWordWrap(true);
        fh->setStyleSheet("color: gray");
        f->addRow(fh);
        // назначение, движение, кромка — для спецификации, правил кромки, проверок и анимации
        const Id aid = a->id;
        const CustomPart cur = *cp;
        auto* role = new QComboBox;
        role->addItem(QString("Авто: ") + roleName(p.role), -1);
        for (PartRole r : {PartRole::Side, PartRole::Top, PartRole::Bottom, PartRole::Partition, PartRole::Shelf, PartRole::Divider, PartRole::Back,
                           PartRole::Plinth, PartRole::Door, PartRole::DrawerFront, PartRole::DrawerSide, PartRole::DrawerBack, PartRole::DrawerBottom,
                           PartRole::Glass, PartRole::Rail, PartRole::Filler, PartRole::Panel})
            role->addItem(roleName(r), int(r));
        role->setCurrentIndex(cp->roleSet ? std::max(0, role->findData(int(cp->role))) : 0);
        role->setEnabled(!locked);
        role->setToolTip("Назначение детали: материал по умолчанию (дно ящика — ХДФ, фасад — МДФ), класс кромки, полкодержатели, проверки");
        connect(role, &QComboBox::activated, this, [=](int) {
            CustomPart c = cur;
            const int v = role->currentData().toInt();
            c.roleSet = v >= 0;
            if (v >= 0) c.role = PartRole(v);
            // «Панель N» получает имя по назначению: «Дно», «Полка 2»…
            if (v >= 0 && c.role != PartRole::Panel && c.name.rfind("Панель ", 0) == 0) {
                int n = 1;
                for (const auto& x : a->customParts) if (x.id != c.id && x.roleSet && x.role == c.role) ++n;
                c.name = std::string(roleName(c.role)) + (n > 1 ? " " + std::to_string(n) : std::string());
            }
            QTimer::singleShot(0, this, [=] { ctl_->setCustomPart(aid, c, "«" + c.name + "»: назначение"); });
        });
        f->addRow("Назначение:", role);
        if (cp->roleSet && cp->role == PartRole::Panel) {
            // подсказка по положению в изделии — назначается только по кнопке
            const double W = a->params.get("W"), H = a->params.get("H"), D = a->params.get("D"), T = p.thickness;
            PartRole guess = PartRole::Panel;
            QString why;
            if (p.orient == PanelOrient::Horizontal) {
                if (p.z0 <= 1) { guess = PartRole::Bottom; why = "лежит внизу"; }
                else if (p.z0 + T >= H - 1) { guess = PartRole::Top; why = "наверху"; }
                else { guess = PartRole::Shelf; why = "между низом и верхом"; }
            } else if (p.orient == PanelOrient::Vertical) {
                if (p.x0 <= 1 || p.x0 + T >= W - 1) { guess = PartRole::Side; why = "по краю изделия"; }
                else { guess = PartRole::Partition; why = "внутри изделия"; }
            } else {
                if (p.y0 + T >= D - 1) { guess = PartRole::Back; why = "сзади"; }
                else if (p.y0 <= 1 && p.z0 <= 1 && p.width <= 150) { guess = PartRole::Plinth; why = "спереди внизу, узкая"; }
                else if (p.y0 <= 1 && p.width <= 200) { guess = PartRole::Rail; why = "спереди, узкая"; }
                else if (p.y0 <= 1) { guess = PartRole::Door; why = "спереди"; }
            }
            if (guess != PartRole::Panel) {
                auto* row = new QWidget;
                auto* rl = new QVBoxLayout(row);
                rl->setContentsMargins(0, 0, 0, 0);
                auto* l = new QLabel(QString("Похоже на «%1» (%2)").arg(roleName(guess), why));
                l->setWordWrap(true);
                l->setStyleSheet("color: #9aa3ad;");
                auto* b = new QPushButton("Назначить");
                b->setEnabled(!locked);
                b->setToolTip("Назначение меняет имя, группу в дереве, материал по умолчанию, правила кромки и проверки");
                connect(b, &QPushButton::clicked, this, [=] {
                    const int k = role->findData(int(guess));
                    if (k < 0) return;
                    role->setCurrentIndex(k);
                    emit role->activated(k);
                });
                b->setText(QString("Назначить: %1").arg(roleName(guess)));
                rl->addWidget(l);
                rl->addWidget(b, 0, Qt::AlignLeft);
                f->addRow(row);
            }
        }
        auto* mot = new QComboBox;
        for (int i = 0; i < 6; ++i) mot->addItem(partMotionName(PartMotion(i)));
        mot->setCurrentIndex(int(cp->motion));
        mot->setEnabled(!locked);
        mot->setToolTip("Как деталь двигается в анимации фасадов (O): дверь на петлях, откидная, выдвижная");
        connect(mot, &QComboBox::activated, this, [=](int i) {
            CustomPart c = cur;
            c.motion = PartMotion(i);
            QTimer::singleShot(0, this, [=] { ctl_->setCustomPart(aid, c, "«" + c.name + "»: движение"); });
        });
        f->addRow("Движение:", mot);
        auto* ea = new QCheckBox("Кромка по правилам метода");
        ea->setChecked(cp->edgesAuto);
        ea->setEnabled(!locked);
        ea->setToolTip("Передний торец, видимый, скрытый — по правилам кромления; снимите галочку, чтобы задать кромку по торцам вручную");
        connect(ea, &QCheckBox::toggled, this, [=](bool on) {
            CustomPart c = cur;
            c.edgesAuto = on;
            QTimer::singleShot(0, this, [=] { ctl_->setCustomPart(aid, c, "«" + c.name + "»: кромка " + (on ? "по правилам" : "вручную")); });
        });
        f->addRow(ea);
    }
    if (!cp) {
        const QString pid = Q(p.id);
        const double L0 = p.length, W0 = p.width, X0 = p.x0, Y0 = p.y0, Z0 = p.z0;
        for (auto* sb : {sL, sW, sX, sY, sZ})
            connect(sb, &QDoubleSpinBox::valueChanged, this, [=] {
                const double L = sL->value(), W = sW->value(), X = sX->value(), Y = sY->value(), Z = sZ->value();
                if (std::fabs(L - L0) < 0.05 && std::fabs(W - W0) < 0.05 && std::fabs(X - X0) < 0.05 && std::fabs(Y - Y0) < 0.05 && std::fabs(Z - Z0) < 0.05) return;
                QTimer::singleShot(0, this, [=] { ctl_->setPartGeometry(pid.toStdString(), L, W, X, Y, Z); });
            });
    }
    // материал
    auto* matBox = new QComboBox;
    for (const auto& mt : prj.materials) matBox->addItem(Q(mt.name) + " · " + mm(mt.thickness), Q(mt.id));
    matBox->setCurrentIndex(matBox->findData(Q(p.materialId)));
    matBox->setEnabled(!locked);
    {
        const QString pid = Q(p.id), cur = Q(p.materialId);
        connect(matBox, &QComboBox::currentIndexChanged, this, [=] {
            const QString mid = matBox->currentData().toString();
            if (mid == cur) return;
            QTimer::singleShot(0, this, [=] {
                ctl_->editOverride(pid.toStdString(), [&](PartOverride& e) { e.materialId = mid.toStdString(); },
                                   "«" + p.name + "»: свой материал");
            });
        });
    }
    f->addRow("Материал:", matBox);
    // кромка по четырём торцам
    static const char* sideNames[4] = {"Кромка Ш1 (торец длины)", "Кромка Ш2 (торец длины)", "Кромка Д1 (вдоль длины)", "Кромка Д2 (вдоль длины)"};
    std::array<QComboBox*, 4> eb{};
    for (int i = 0; i < 4; ++i) {
        eb[size_t(i)] = new QComboBox;
        eb[size_t(i)]->addItem("— нет —", QString());
        for (const auto& e : prj.edges) eb[size_t(i)]->addItem(Q(e.name), Q(e.id));
        eb[size_t(i)]->setCurrentIndex(std::max(0, eb[size_t(i)]->findData(Q(p.edges[size_t(i)]))));
        eb[size_t(i)]->setEnabled(!locked);
        f->addRow(QString(sideNames[i]) + ":", eb[size_t(i)]);
    }
    for (int i = 0; i < 4; ++i) {
        const QString pid = Q(p.id);
        connect(eb[size_t(i)], &QComboBox::currentIndexChanged, this, [=] {
            std::array<Id, 4> e4;
            for (int k = 0; k < 4; ++k) e4[size_t(k)] = eb[size_t(k)]->currentData().toString().toStdString();
            if (e4 == p.edges) return;
            QTimer::singleShot(0, this, [=] {
                ctl_->editOverride(pid.toStdString(), [&](PartOverride& e) { e.edgesSet = true; e.edges = e4; }, "«" + p.name + "»: своя кромка");
            });
        });
    }
    // форма в плане: скругления, фаски, вырезы, дуги
    {
        auto* row = new QWidget;
        auto* rl = new QHBoxLayout(row);
        rl->setContentsMargins(0, 0, 0, 0);
        auto* lbl = new QLabel(p.contour.empty() ? QString("прямоугольная") : Q(contourText(p.contour)));
        lbl->setWordWrap(true);
        auto* btn = new QPushButton("Форма…");
        btn->setToolTip("Скругления, фаски и вырезы углов, дуги сторон — с предпросмотром");
        btn->setEnabled(!locked);
        rl->addWidget(lbl, 1);
        rl->addWidget(btn);
        const QString pid = Q(p.id);
        const Part copy = p;
        connect(btn, &QPushButton::clicked, this, [this, pid, copy] {
            std::array<bool, 4> edged;
            for (int k = 0; k < 4; ++k) edged[size_t(k)] = !copy.edges[size_t(k)].empty();
            ContourDialog d(Q(copy.name), copy.length, copy.width, copy.contour, edged, this);
            if (d.exec() != QDialog::Accepted) return;
            const PartContour c = d.contour();
            QTimer::singleShot(0, this, [this, pid, c] { ctl_->setPartContourCmd(pid.toStdString(), c); });
        });
        f->addRow("Форма:", row);
    }
    // столярные соединения этой детали
    if (const Assembly* pa = prj.assembly(p.assemblyId)) {
        QStringList js;
        for (const auto& j : pa->carpentry)
            if (j.a == p.roleKey || j.b == p.roleKey) {
                const std::string other = j.a == p.roleKey ? j.b : j.a;
                QString on;
                for (const auto& x : g.parts) if (x.roleKey == other) on = Q(x.name);
                js << QString(carpentryKindName(j.kind)) + " с «" + on + "»";
            }
        if (!js.isEmpty()) {
            auto* l = new QLabel(js.join("\n"));
            l->setWordWrap(true);
            l->setToolTip("Параметры — в свойствах изделия, раздел «Столярные соединения»");
            f->addRow("Соединения:", l);
        }
    }
    const CutSize cs = cutSize(prj, p);
    f->addRow("Заготовка:", new QLabel(mm(cs.length) + " × " + mm(cs.width) + " мм"));
    f->addRow("Текстура:", new QLabel(m && m->hasGrain ? (QString(p.grainAlongLength ? "вдоль длины, " : "вдоль ширины, ") + ((p.grainAlongLength ? p.orient != PanelOrient::Vertical : p.orient != PanelOrient::Horizontal) ? (p.grainAlongLength ? "горизонтально" : "вертикально") : "в глубину")) : "без направления"));
    // действия
    {
        const QString pid = Q(p.id);
        auto* row = new QWidget;
        auto* rl = new QGridLayout(row);
        rl->setContentsMargins(0, 4, 0, 0);
        int col = 0, rr = 0;
        auto add = [&](QPushButton* b) {
            rl->addWidget(b, rr, col);
            if (++col == 2) { col = 0; ++rr; }
        };
        if (p.edited && !p.custom) {
            auto* b = new QPushButton("↺ Свойства как в методе");
            b->setToolTip("Убрать свой материал, кромку и ручные отверстия этой детали");
            b->setEnabled(!locked);
            connect(b, &QPushButton::clicked, this, [=] { QTimer::singleShot(0, this, [=] { ctl_->resetPart(pid.toStdString()); }); });
            add(b);
        }
        auto* del = new QPushButton("✕ Удалить деталь");
        del->setEnabled(!locked);
        del->setToolTip(p.custom ? "Удалить свободную деталь" : isDiv ? "Убрать разделитель — соседние ниши сольются"
                                 : !p.frontId.empty() ? "Убрать фасад с ниш" : p.zoneId.empty() ? "Деталь корпуса — задаётся методом"
                                                                                                  : "Убрать ящик из ниши");
        del->setEnabled(!locked && (p.custom || isDiv || !p.frontId.empty() || !p.zoneId.empty()));
        connect(del, &QPushButton::clicked, this, [=] { QTimer::singleShot(0, this, [=] { ctl_->removePart(pid.toStdString()); }); });
        add(del);
        auto* b = new QPushButton("Чертёж детали (Ctrl+P)");
        b->setToolTip("Лист А4: виды пласти и торцов, размеры, отверстия с координатами, кромка; печать, PDF, DXF");
        connect(b, &QPushButton::clicked, this, [this, pid] { emit drawingRequested(pid); });
        add(b);
        f->addRow(row);
    }
    if (locked) f->addRow(new QLabel("Изделие заблокировано — правка недоступна"));
    lay_->addWidget(box);

    // ---- соединения детали: крепёж каждого стыка — тип, позиция, число, сторона эксцентрика, удалить штуку ----
    if (a) {
        std::vector<const JointInfo*> js;
        for (const auto& j : g.joints) if (j.facePartId == p.id || j.edgePartId == p.id) js.push_back(&j);
        const bool shelfPins = p.role == PartRole::Shelf && !p.custom;
        if (!js.empty() || shelfPins) {
            auto* jsec = new Section(QString("Соединения (%1)").arg(js.size()), true);
            auto* jl = new QVBoxLayout(jsec->body());
            jl->setContentsMargins(4, 0, 4, 0);
            const Id aid = a->id;
            auto nameOf = [&](const Id& id) {
                for (const auto& q : g.parts) if (q.id == id) return Q(q.name);
                return QString("?");
            };
            static const HwCategory types[] = {HwCategory::Confirmat, HwCategory::Cam, HwCategory::Dowel};
            for (const JointInfo* j : js) {
                const JointOverride cur = [&] {
                    auto it = a->jointOverrides.find(j->key);
                    return it == a->jointOverrides.end() ? JointOverride{} : it->second;
                }();
                const std::string key = j->key;
                auto set = [this, aid, key, cur](std::function<void(JointOverride&)> fn) {
                    JointOverride o = cur;
                    fn(o);
                    QTimer::singleShot(0, this, [=] { ctl_->setJointOverride(aid, key, o); });
                };
                auto* box = new QFrame;
                box->setFrameShape(QFrame::StyledPanel);
                auto* jf = new QFormLayout(box);
                jf->setContentsMargins(6, 4, 6, 4);
                const Id other = j->facePartId == p.id ? j->edgePartId : j->facePartId;
                auto* head = new QLabel("<b>" + (j->facePartId == p.id ? QString("Торец «%1» в эту деталь") : QString("В пласть «%1»")).arg(nameOf(other).toHtmlEscaped()) +
                                        "</b> · шов " + mm(j->length) + " мм" + (j->overridden ? " · <span style='color:#e0a040'>изменён</span>" : QString()));
                head->setWordWrap(true);
                jf->addRow(head);
                // тип
                auto* tc = new QComboBox;
                tc->addItem("Как в изделии", -1);
                for (HwCategory t : types) tc->addItem(hwCategoryName(t), int(t));
                tc->addItem("— без крепежа —", 0);
                tc->setCurrentIndex(std::max(0, tc->findData(cur.type)));
                tc->setEnabled(!locked);
                connect(tc, &QComboBox::activated, this, [tc, set](int) {
                    const int v = tc->currentData().toInt();
                    set([&](JointOverride& o) { o.type = v; o.defId.clear(); o.removed.clear(); });
                });
                jf->addRow("Крепёж:", tc);
                if (j->type == HwCategory::Other) { jl->addWidget(box); continue; }
                // позиция каталога этой категории
                auto* dc = new QComboBox;
                dc->addItem("По умолчанию", QString());
                for (const auto& h : prj.hardware) if (h.category == j->type) dc->addItem(Q(h.name), Q(h.id));
                dc->setCurrentIndex(std::max(0, dc->findData(Q(cur.defId))));
                dc->setEnabled(!locked);
                connect(dc, &QComboBox::activated, this, [dc, set, t = int(j->type)](int) {
                    const Id v = dc->currentData().toString().toStdString();
                    set([&](JointOverride& o) { o.defId = v; if (!v.empty() && o.type < 0) o.type = t; });
                });
                jf->addRow("Позиция:", dc);
                // число штук
                auto* cn = new QSpinBox;
                cn->setRange(0, 50);
                cn->setSpecialValueText(QString("по шагу (%1)").arg(j->at.size()));
                cn->setValue(cur.count);
                cn->setKeyboardTracking(false);
                cn->setEnabled(!locked);
                connect(cn, &QSpinBox::valueChanged, this, [set](int v) { set([&](JointOverride& o) { o.count = v; o.removed.clear(); }); });
                jf->addRow("Штук:", cn);
                if (j->type == HwCategory::Cam) {
                    auto* hc = new QComboBox;
                    hc->addItem(QString("По методу (%1)").arg(prj.methodOf(*a).camOutside ? "снаружи" : "внутрь"), -1);
                    hc->addItem("Внутрь изделия", 0);
                    hc->addItem("Снаружи", 1);
                    hc->setCurrentIndex(std::max(0, hc->findData(cur.housing)));
                    hc->setEnabled(!locked);
                    connect(hc, &QComboBox::activated, this, [hc, set](int) {
                        const int v = hc->currentData().toInt();
                        set([&](JointOverride& o) { o.housing = v; });
                    });
                    jf->addRow("Корпус эксцентрика:", hc);
                }
                // отдельные штуки: щелчок — убрать / вернуть
                auto* row = new QWidget;
                auto* fl = new QHBoxLayout(row);
                fl->setContentsMargins(0, 0, 0, 0);
                fl->setSpacing(2);
                for (size_t m = 0; m < j->at.size(); ++m) {
                    const bool gone = m < j->removed.size() && j->removed[m];
                    auto* b = new QToolButton;
                    b->setText(gone ? QString("✕%1").arg(m + 1) : QString::number(m + 1));
                    b->setToolTip(QString("№%1 на %2 мм от начала шва — %3").arg(m + 1).arg(mm(j->at[m])).arg(gone ? "убран; щелчок — вернуть" : "щелчок — убрать"));
                    if (gone) b->setStyleSheet("color: #e05050");
                    b->setEnabled(!locked);
                    const int idx = int(m);
                    connect(b, &QToolButton::clicked, this, [set, idx, gone] {
                        set([&](JointOverride& o) { if (gone) o.removed.erase(idx); else o.removed.insert(idx); });
                    });
                    fl->addWidget(b);
                }
                fl->addStretch(1);
                jf->addRow("Штуки:", row);
                if (j->overridden) {
                    auto* rs = new QPushButton("↺ Как в изделии");
                    rs->setEnabled(!locked);
                    connect(rs, &QPushButton::clicked, this, [this, aid, key] {
                        QTimer::singleShot(0, this, [=] { ctl_->setJointOverride(aid, key, JointOverride{}); });
                    });
                    jf->addRow(rs);
                }
                jl->addWidget(box);
            }
            if (shelfPins) {   // полкодержатели этой полки
                const std::string key = "pins:" + p.roleKey;
                JointOverride cur;
                if (auto it = a->jointOverrides.find(key); it != a->jointOverrides.end()) cur = it->second;
                auto* pc = new QComboBox;
                pc->addItem("Как в изделии", QString());
                for (const auto& h : prj.hardware) if (h.category == HwCategory::ShelfPin) pc->addItem(Q(h.name), Q(h.id));
                pc->addItem("— без полкодержателей —", QString(kNoHardware));
                pc->setCurrentIndex(cur.type == 0 ? pc->count() - 1 : std::max(0, pc->findData(Q(cur.defId))));
                pc->setEnabled(!locked);
                connect(pc, &QComboBox::activated, this, [this, pc, aid, key](int) {
                    const QString v = pc->currentData().toString();
                    JointOverride o;
                    if (v == kNoHardware) o.type = 0;
                    else o.defId = v.toStdString();
                    QTimer::singleShot(0, this, [=] { ctl_->setJointOverride(aid, key, o); });
                });
                auto* pf = new QFormLayout;
                pf->addRow("Полкодержатели:", pc);
                jl->addLayout(pf);
            }
            lay_->addWidget(jsec);
        }
    }

    // ---- связь «точка к точке» ----
    if (a) {
        auto nameOf = [&](const std::string& key) {
            for (const auto& q : g.parts) if (q.roleKey == key) return Q(q.name);
            return Q(key) + " (нет в изделии)";
        };
        const PartMate* m = a->mateOf(p.roleKey);
        QStringList deps;
        for (const auto& x : a->mates) if (x.target == p.roleKey) deps << "«" + nameOf(x.part) + "»";
        if (m || !deps.isEmpty()) {
            auto* mb = new Section("Связь", true);
            auto* mf = new QFormLayout(mb->body());
            if (m) {
                auto* l = new QLabel(QString("%1 → %2 «%3»").arg(Q(matePointName(m->pf)), Q(matePointName(m->tf)), nameOf(m->target)));
                l->setWordWrap(true);
                mf->addRow(l);
                const Id asmId = a->id, mid = m->id;
                const std::array<double, 3> off = m->off;
                static const char* ax[] = {"Смещение X:", "Смещение Y:", "Смещение Z:"};
                for (int i = 0; i < 3; ++i) {
                    auto* sb = new QDoubleSpinBox;
                    sb->setRange(-10000, 10000); sb->setDecimals(1); sb->setSuffix(" мм");
                    sb->setValue(off[i]);
                    sb->setEnabled(!locked);
                    sb->setKeyboardTracking(false);
                    connect(sb, &QDoubleSpinBox::valueChanged, this, [=](double v) {
                        auto o = off;
                        o[i] = v;
                        QTimer::singleShot(0, this, [=] { ctl_->setMateOffset(asmId, mid, o); });
                    });
                    mf->addRow(ax[i], sb);
                }
                auto* del = new QPushButton("✕ Удалить связь");
                del->setToolTip("Деталь останется на месте, но перестанет следовать за целью");
                del->setEnabled(!locked);
                connect(del, &QPushButton::clicked, this, [=] { QTimer::singleShot(0, this, [=] { ctl_->removeMate(asmId, mid); }); });
                mf->addRow(del);
            }
            if (!deps.isEmpty()) {
                auto* l = new QLabel("К этой детали привязаны: " + deps.join(", "));
                l->setWordWrap(true);
                l->setStyleSheet("color: gray");
                mf->addRow(l);
            }
            lay_->addWidget(mb);
        }
    }

    // фасад детали: те же свойства, что в «Нишах и фасадах»
    if (a && (p.role == PartRole::Door || p.role == PartRole::DrawerFront || p.role == PartRole::Glass)) {
        Front fr;
        bool have = false;
        for (const auto& x : a->fronts)
            if (!p.frontId.empty() && x.id == p.frontId) { fr = x; have = true; }
        if (!have && p.role == PartRole::DrawerFront && !p.zoneId.empty()) {   // фасад ящика без своих свойств
            fr.id = derivedId(p.zoneId, "front.drawer");
            fr.kind = FrontKind::Drawer;
            fr.zones = {p.zoneId};
            have = true;
        }
        if (have) {
            auto* fs = new Section("Фасад", true);
            auto* ff = new QFormLayout(fs->body());
            ff->setContentsMargins(4, 0, 4, 0);
            buildFrontEditor(*a, fr, ff);
            lay_->addWidget(fs);
        }
    }

    // фурнитура детали
    QStringList hw;
    for (const auto& h : g.hardware)
        if (h.hostPartId == p.id) hw << QString("%1 × %2 (%3)").arg(Q(h.name)).arg(h.quantity).arg(Q(h.article));
    if (!hw.isEmpty()) {
        auto* hb = new Section("Фурнитура", true);
        auto* hl = new QVBoxLayout(hb->body());
        hl->addWidget(new QLabel(hw.join("\n")));
        lay_->addWidget(hb);
    }

    // ---- присадка: автоматическая (правила, соединения) + ручная правка ----
    std::set<Id> manualIds;
    bool hasManualOps = false;
    if (a) {
        if (auto it = a->overrides.find(p.roleKey); it != a->overrides.end()) {
            for (const auto& o : it->second.opsAdded) manualIds.insert(o.id);
            hasManualOps = it->second.hasOps();
        }
    }
    auto* obox = new Section(QString("Операции (%1%2)").arg(p.ops.size()).arg(hasManualOps ? ", есть ручные" : ""), hasManualOps);
    auto* ol = new QVBoxLayout(obox->body());
    auto* t = new QTableWidget(int(p.ops.size()), 6);
    t->setHorizontalHeaderLabels({"Назначение", "Грань", "X", "Y", "Ø / ширина", "Глубина"});
    t->verticalHeader()->hide();
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    int r = 0;
    for (const auto& op : p.ops) {
        auto* it0 = new QTableWidgetItem((manualIds.count(op.id) ? "✎ " : "") + Q(op.purpose));
        it0->setData(Qt::UserRole, Q(op.id));
        if (manualIds.count(op.id)) it0->setForeground(QColor(224, 160, 64));
        t->setItem(r, 0, it0);
        t->setItem(r, 1, new QTableWidgetItem(faceName(op.face)));
        if (op.type == OpType::Hole) {
            t->setItem(r, 2, new QTableWidgetItem(mm(op.p1)));
            t->setItem(r, 3, new QTableWidgetItem(mm(op.p2)));
            t->setItem(r, 4, new QTableWidgetItem(mm(op.diameter)));
            t->setItem(r, 5, new QTableWidgetItem(op.through ? "насквозь" : mm(op.depth)));
        } else {
            t->setItem(r, 2, new QTableWidgetItem(op.alongU ? mm(op.start) + "…" + mm(op.end) : mm(op.offset)));
            t->setItem(r, 3, new QTableWidgetItem(op.alongU ? mm(op.offset) : mm(op.start) + "…" + mm(op.end)));
            t->setItem(r, 4, new QTableWidgetItem(mm(op.width)));
            t->setItem(r, 5, new QTableWidgetItem(mm(op.depth)));
        }
        ++r;
    }
    t->setMinimumHeight(std::min(320, t->verticalHeader()->length() + t->horizontalHeader()->height() + 6));
    ol->addWidget(t);
    // окно отверстия: грань, координаты, диаметр, глубина, насквозь, назначение
    const Part pp = p;
    auto opDialog = [this, pp](Operation& o, bool isNew) -> bool {
        QDialog dlg(this);
        dlg.setWindowTitle(isNew ? "Новое отверстие" : "Отверстие");
        auto* f = new QFormLayout(&dlg);
        auto* face = new QComboBox;
        for (auto fc : {PartFace::A, PartFace::B, PartFace::UMin, PartFace::UMax, PartFace::VMin, PartFace::VMax})
            face->addItem(faceName(fc), int(fc));
        face->setCurrentIndex(face->findData(int(o.face)));
        auto sp = [&](double v, const char* label, double lo, double hi) {
            auto* b = new QDoubleSpinBox;
            b->setRange(lo, hi); b->setDecimals(1); b->setSuffix(" мм"); b->setValue(v);
            f->addRow(label, b);
            return b;
        };
        f->addRow("Грань:", face);
        auto* x = sp(o.p1, "X (вдоль грани):", -10000, 10000);
        auto* y = sp(o.p2, "Y (вдоль грани):", -10000, 10000);
        auto* d = sp(o.diameter, "Диаметр:", 1, 100);
        auto* dep = sp(o.depth, "Глубина:", 0.5, 200);
        auto* thr = new QCheckBox("Насквозь");
        thr->setChecked(o.through);
        f->addRow(thr);
        auto* pur = new QLineEdit(Q(o.purpose));
        f->addRow("Назначение:", pur);
        auto* hint = new QLabel(QString("Пласть A/B: X — по длине (%1), Y — по ширине (%2). Торцы U: X — по ширине, Y — по толщине; "
                                        "торцы V: X — по длине, Y — по толщине.").arg(mm(pp.length), mm(pp.width)));
        hint->setWordWrap(true);
        hint->setStyleSheet("color: gray");
        f->addRow(hint);
        auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        f->addRow(bb);
        connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        if (dlg.exec() != QDialog::Accepted) return false;
        o.type = OpType::Hole;
        o.face = PartFace(face->currentData().toInt());
        o.p1 = x->value(); o.p2 = y->value(); o.diameter = d->value(); o.depth = dep->value();
        o.through = thr->isChecked();
        if (o.through) o.depth = pp.thickness;
        o.purpose = pur->text().trimmed().isEmpty() ? std::string("вручную") : pur->text().trimmed().toStdString();
        return true;
    };
    const QString pid = Q(p.id);
    auto selectedOp = [t, pp]() -> const Operation* {
        const int row = t->currentRow();
        if (row < 0) return nullptr;
        const std::string oid = t->item(row, 0)->data(Qt::UserRole).toString().toStdString();
        for (const auto& o : pp.ops) if (o.id == oid) return &o;
        return nullptr;
    };
    auto* ob = new QGridLayout;
    auto* bAdd = new QPushButton("+ Отверстие");
    auto* bEd = new QPushButton("Изменить…");
    auto* bDel = new QPushButton("✕ Удалить");
    auto* bRst = new QPushButton("↺ Автоматическая присадка");
    bRst->setToolTip("Убрать все ручные правки отверстий этой детали");
    bRst->setEnabled(hasManualOps);
    ob->addWidget(bAdd, 0, 0);
    ob->addWidget(bEd, 0, 1);
    ob->addWidget(bDel, 1, 0);
    ob->addWidget(bRst, 1, 1);
    for (auto* b : {bAdd, bEd, bDel, bRst}) b->setEnabled(b->isEnabled() && !locked);
    ol->addLayout(ob);
    connect(bAdd, &QPushButton::clicked, this, [=] {
        Operation o;
        o.face = PartFace::A;
        o.p1 = pp.length / 2;
        o.p2 = pp.width / 2;
        o.diameter = 5;
        o.depth = 10;
        o.purpose = "вручную";
        if (!opDialog(o, true)) return;
        QTimer::singleShot(0, this, [=] { ctl_->addPartOp(pid.toStdString(), o); });
    });
    auto editSel = [=] {
        const Operation* sel = selectedOp();
        if (!sel || sel->type != OpType::Hole) return;
        Operation o = *sel;
        if (!opDialog(o, false)) return;
        QTimer::singleShot(0, this, [=] { ctl_->setPartOp(pid.toStdString(), o); });
    };
    connect(bEd, &QPushButton::clicked, this, editSel);
    connect(t, &QTableWidget::cellDoubleClicked, this, [=] { if (!locked) editSel(); });
    connect(bDel, &QPushButton::clicked, this, [=] {
        const Operation* sel = selectedOp();
        if (!sel) return;
        const std::string oid = sel->id;
        QTimer::singleShot(0, this, [=] { ctl_->removePartOp(pid.toStdString(), oid); });
    });
    connect(bRst, &QPushButton::clicked, this, [=] { QTimer::singleShot(0, this, [=] { ctl_->resetPartOps(pid.toStdString()); }); });
    auto* onote = new QLabel("Автоматическая присадка пересчитывается по фактической геометрии (стыки, полки). "
                             "Изменённое вручную отверстие (✎) заменяет автоматическое и сохраняется при пересчёте.");
    onote->setWordWrap(true);
    onote->setStyleSheet("color: gray");
    ol->addWidget(onote);
    lay_->addWidget(obox);

    auto* goAsm = new QLabel(QString("<a href='#'>Перейти к изделию «%1»</a>").arg(a ? Q(a->name).toHtmlEscaped() : ""));
    const QString aid = Q(g.assemblyId);
    connect(goAsm, &QLabel::linkActivated, this, [this, aid] { emit selectRequested(aid); });
    lay_->addWidget(goAsm);
    auto* note = new QLabel("Размеры детали задаются правилами изделия. Ручная правка хранится как отклонение от правила и "
                            "сохраняется при пересчёте шкафа; если правило изменит деталь — будет предупреждение в журнале.");
    note->setWordWrap(true);
    note->setStyleSheet("color: gray");
    lay_->addWidget(note);
}

// Столярные соединения изделия: вид, детали, зазоры, шипы, радиус фрезы; ✕ — убрать
void PropertyPanel::buildCarpentry(const Assembly& a) {
    auto* sec = new Section(QString("Столярные соединения (%1)").arg(a.carpentry.size()), true);
    auto* v = new QVBoxLayout(sec->body());
    v->setContentsMargins(4, 0, 4, 0);
    auto nameOf = [&](const std::string& key) {
        for (const auto& g : ctl_->generated())
            if (g.assemblyId == a.id)
                for (const auto& p : g.parts) if (p.roleKey == key) return Q(p.name);
        return QString("— нет детали —");
    };
    const Id aid = a.id;
    for (const auto& j : a.carpentry) {
        auto* box = new QFrame;
        box->setFrameShape(QFrame::StyledPanel);
        auto* f = new QFormLayout(box);
        f->setContentsMargins(6, 4, 6, 4);
        auto* head = new QHBoxLayout;
        auto* kind = new QComboBox;
        for (int k = 0; k < 4; ++k) kind->addItem(carpentryKindName(CarpentryJoint::Kind(k)));
        kind->setCurrentIndex(int(j.kind));
        kind->setEnabled(!a.locked);
        auto* swap = new QPushButton("⇄");
        swap->setToolTip("Поменять детали местами (кто закрывает / на ком шипы)");
        swap->setFixedWidth(30);
        auto* del = new QPushButton("✕");
        del->setToolTip("Убрать соединение — детали снова стыкуются крепежом");
        del->setFixedWidth(30);
        swap->setEnabled(!a.locked);
        del->setEnabled(!a.locked);
        head->addWidget(kind, 1);
        head->addWidget(swap);
        head->addWidget(del);
        f->addRow(head);
        QString who;
        switch (j.kind) {
            case CarpentryJoint::Butt: who = "«" + nameOf(j.a) + "» закрывает «" + nameOf(j.b) + "»"; break;
            case CarpentryJoint::Tenon: who = "шипы на «" + nameOf(j.b) + "», гнёзда в «" + nameOf(j.a) + "»"; break;
            default: who = "«" + nameOf(j.a) + "» и «" + nameOf(j.b) + "»";
        }
        auto* wl = new QLabel(who);
        wl->setWordWrap(true);
        f->addRow(wl);
        const CarpentryJoint cur = j;
        auto commitJ = [this, aid](CarpentryJoint x) { QTimer::singleShot(0, this, [this, aid, x] { ctl_->setCarpentryCmd(aid, x); }); };
        auto spin = [&](const QString& label, double val, double lo, double hi, double step, const QString& tip, std::function<void(CarpentryJoint&, double)> set) {
            auto* sb = new QDoubleSpinBox;
            sb->setRange(lo, hi);
            sb->setDecimals(1);
            sb->setSingleStep(step);
            sb->setSuffix(" мм");
            sb->setKeyboardTracking(false);
            sb->setValue(val);
            sb->setToolTip(tip);
            sb->setEnabled(!a.locked);
            connect(sb, &QDoubleSpinBox::valueChanged, this, [cur, set, commitJ](double x) { CarpentryJoint c = cur; set(c, x); commitJ(c); });
            f->addRow(label, sb);
        };
        switch (j.kind) {
            case CarpentryJoint::Butt: {
                spin("Зазор:", j.gap, -50, 50, 0.5, "Зазор между деталями после обрезки", [](CarpentryJoint& c, double x) { c.gap = x; });
                auto* nt = new QCheckBox("Не обрезать (перекрытие допускается)");
                nt->setChecked(j.noTrim);
                nt->setEnabled(!a.locked);
                connect(nt, &QCheckBox::toggled, this, [cur, commitJ](bool on) { CarpentryJoint c = cur; c.noTrim = on; commitJ(c); });
                f->addRow(nt);
                break;
            }
            case CarpentryJoint::Miter:
                spin("Внутр. зазор:", j.gap, 0, 5, 0.1, "Короткая пласть короче на зазор — ус сходится по наружному углу", [](CarpentryJoint& c, double x) { c.gap = x; });
                break;
            case CarpentryJoint::HalfLap:
                spin("Радиус фрезы:", j.toolR, 0, 20, 0.5, "Подрезка внутренних углов (отверстие Ø2R в углу); 0 — без подрезки", [](CarpentryJoint& c, double x) { c.toolR = x; });
                break;
            case CarpentryJoint::Tenon: {
                auto* cnt = new QSpinBox;
                cnt->setRange(1, 20);
                cnt->setValue(j.count);
                cnt->setEnabled(!a.locked);
                connect(cnt, &QSpinBox::valueChanged, this, [cur, commitJ](int n) { CarpentryJoint c = cur; c.count = n; commitJ(c); });
                f->addRow("Шипов:", cnt);
                spin("Длина шипа:", j.length, 0, 100, 1, "0 — две трети толщины детали с гнёздами", [](CarpentryJoint& c, double x) { c.length = x; });
                spin("Толщина шипа:", j.tenonT, 0, 60, 1, "0 — во всю толщину детали с шипами (шип-прорезь); меньше — со щёчками", [](CarpentryJoint& c, double x) { c.tenonT = x; });
                spin("Зазор в гнезде:", j.gap, 0, 2, 0.1, "На сторону, и по глубине гнезда", [](CarpentryJoint& c, double x) { c.gap = x; });
                spin("Радиус фрезы:", j.toolR, 0, 20, 0.5, "Подрезка углов гнезда; 0 — без подрезки", [](CarpentryJoint& c, double x) { c.toolR = x; });
                break;
            }
        }
        connect(kind, &QComboBox::activated, this, [cur, commitJ](int k) { CarpentryJoint c = cur; c.kind = CarpentryJoint::Kind(k); commitJ(c); });
        connect(swap, &QPushButton::clicked, this, [cur, commitJ] { CarpentryJoint c = cur; std::swap(c.a, c.b); commitJ(c); });
        const Id jid = j.id;
        connect(del, &QPushButton::clicked, this, [this, aid, jid] { QTimer::singleShot(0, this, [this, aid, jid] { ctl_->removeCarpentryCmd(aid, jid); }); });
        v->addWidget(box);
    }
    auto* hint = new QLabel("Новое соединение: выделите две детали (Ctrl+щелчок) → правая кнопка → «Соединить».");
    hint->setWordWrap(true);
    hint->setStyleSheet("color: palette(mid);");
    v->addWidget(hint);
    lay_->addWidget(sec);
}

void PropertyPanel::buildImported(const ImportedObject& o) {
    lay_->addWidget(title(Q(o.name), "Импортированный объект · ID " + Q(o.id).left(8)));
    auto* f = new QFormLayout;
    auto* src = new QLabel(Q(o.sourceFile));
    src->setWordWrap(true);
    f->addRow("Файл:", src);
    f->addRow("Данные:", new QLabel(QString("%1 КБ (BREP, встроено в проект)").arg(o.brepData.size() / 1024)));
    auto* w = new QWidget;
    w->setLayout(f);
    lay_->addWidget(w);
    lay_->addWidget(placementEditor(o.id, o.placement, o.locked));
}

// ===================== Компоненты =====================
QComboBox* PropertyPanel::componentCombo(ComponentMount mount, const Id& current, const QString& builtinText, bool locked) {
    const Project& prj = ctl_->project();
    auto* c = new QComboBox;
    c->addItem(builtinText, QString());
    for (const auto& d : prj.components)
        if (d.body.mount == mount) c->addItem("◫ " + Q(d.body.name), Q(d.id));
    c->addItem("Из библиотеки…", QString("@lib"));
    c->setCurrentIndex(std::max(0, c->findData(Q(current))));
    c->setEnabled(!locked);
    c->setToolTip("Своя модель из библиотеки: растянется по месту; фурнитура — выбирается здесь же");
    return c;
}

void PropertyPanel::hwChoiceRows(const Assembly& body, const std::map<std::string, Id>& choice, QFormLayout* f, bool locked,
                                 std::function<void(std::map<std::string, Id>)> apply) {
    const Project& prj = ctl_->project();
    for (const auto& s : body.hwSlots) {
        auto* c = new QComboBox;
        c->addItem("По умолчанию в модели", QString());
        for (const auto& h : prj.hardware)
            if (h.category == s.category && (s.type < 0 || int(h.p("type")) == s.type)) c->addItem(Q(h.name), Q(h.id));
        auto it = choice.find(s.key);
        c->setCurrentIndex(it == choice.end() ? 0 : std::max(0, c->findData(Q(it->second))));
        c->setEnabled(!locked);
        c->setToolTip(QString("Слот «%1» (%2), количество: %3").arg(Q(s.key), hwCategoryName(s.category), Q(s.quantity)));
        const std::string key = s.key;
        const auto cur = choice;
        connect(c, &QComboBox::activated, this, [c, key, cur, apply](int) {
            auto ch = cur;
            const std::string v = c->currentData().toString().toStdString();
            if (v.empty()) ch.erase(key);
            else ch[key] = v;
            apply(ch);
        });
        f->addRow(Q(s.name) + ":", c);
    }
}

// Свободная модель: место установки, основа растяжения, фурнитура по слотам, применение компонента
void PropertyPanel::buildComponentSection(const Assembly& a) {
    const Project& prj = ctl_->project();
    const Id aid = a.id;
    auto* sec = new Section("Компонент", true);
    auto* f = new QFormLayout(sec->body());
    f->setContentsMargins(4, 0, 4, 0);
    f->addRow("Место установки:", new QLabel(componentMountName(a.mount)));
    f->addRow("Основа растяжения:", new QLabel(QString("%1 × %2 × %3 мм (Ш × В × Г)").arg(a.design[0], 0, 'f', 0).arg(a.design[2], 0, 'f', 0)
                                                    .arg(a.design[1], 0, 'f', 0)));
    const bool other = std::fabs(a.params.get("W") - a.design[0]) > 0.01 || std::fabs(a.params.get("D") - a.design[1]) > 0.01 ||
                       std::fabs(a.params.get("H") - a.design[2]) > 0.01;
    if (other) {
        auto* b = new QPushButton("Сделать текущий размер основой");
        b->setToolTip("Панели запомнят положение как сейчас; растяжение дальше — от этого размера");
        b->setEnabled(!a.locked);
        connect(b, &QPushButton::clicked, this, [this, aid] { QTimer::singleShot(0, this, [=] { ctl_->setDesignToCurrent(aid); }); });
        f->addRow(b);
    }
    auto* hint = new QLabel(a.mount == ComponentMount::DrawerBox
                                ? "Габарит: W — между направляющими, D — длина направляющей, H — высота короба. В формулах: runner, runner.sideGap, "
                                  "runner.bottomDeductW…, nicheW, frontH. Направляющие выбираются при вставке."
                            : a.mount == ComponentMount::Front ? "Габарит: W × H — проём фасада, D — толщина модели. Петли и ручка размечаются сами: "
                                                                 "отверстия попадут в ту деталь, где окажутся."
                            : a.mount == ComponentMount::Niche ? "Габарит — ниша в свету (ширина × высота × глубина)."
                                                               : "Добавляйте панели: Свойства → «+ Своя деталь», затем двигайте мышью, Tab — расстояние.");
    hint->setWordWrap(true);
    hint->setStyleSheet("color: gray");
    f->addRow(hint);
    // фурнитура по слотам: назначение и количество в модели, позиция — при вставке
    for (size_t i = 0; i < a.hwSlots.size(); ++i) {
        const HardwareSlot& s = a.hwSlots[i];
        auto* row = new QWidget;
        auto* hl = new QHBoxLayout(row);
        hl->setContentsMargins(0, 0, 0, 0);
        hl->addWidget(new QLabel(QString("%1 · %2 · %3 шт").arg(Q(s.name), hwCategoryName(s.category), Q(s.quantity))), 1);
        auto* rm = new QPushButton("✕");
        rm->setFixedWidth(28);
        rm->setEnabled(!a.locked);
        connect(rm, &QPushButton::clicked, this, [this, aid, i] {
            const Assembly* cur = ctl_->project().assembly(aid);
            if (!cur) return;
            auto v = cur->hwSlots;
            v.erase(v.begin() + long(i));
            const auto ch = cur->hwChoice;
            QTimer::singleShot(0, this, [=] { ctl_->setFreeformSlots(aid, v, ch); });
        });
        hl->addWidget(rm);
        f->addRow("Фурнитура:", row);
    }
    hwChoiceRows(a, a.hwChoice, f, a.locked, [this, aid](std::map<std::string, Id> ch) {
        const Assembly* cur = ctl_->project().assembly(aid);
        if (!cur) return;
        const auto v = cur->hwSlots;
        QTimer::singleShot(0, this, [=] { ctl_->setFreeformSlots(aid, v, ch); });
    });
    auto* add = new QPushButton("+ Фурнитура по схеме…");
    add->setToolTip("Назначение (категория каталога) и количество формулой; конкретную позицию выбирают при вставке");
    add->setEnabled(!a.locked);
    connect(add, &QPushButton::clicked, this, [this, aid] {
        const Assembly* cur = ctl_->project().assembly(aid);
        if (!cur) return;
        QDialog dlg(this);
        dlg.setWindowTitle("Фурнитура компонента");
        auto* fl = new QFormLayout(&dlg);
        auto* name = new QLineEdit;
        name->setPlaceholderText("Полкодержатели");
        auto* cat = new QComboBox;
        for (HwCategory c : allHwCategories()) cat->addItem(hwCategoryName(c), int(c));
        auto* qty = new QLineEdit("1");
        qty->setToolTip("Число или формула: 4, 2*ceil(W/600), if(H > 1500, 3, 2)");
        auto* host = new QComboBox;
        host->addItem("— без привязки —", QString());
        for (const auto& c : cur->customParts) host->addItem(Q(c.name), Q(c.id));
        fl->addRow("Название:", name);
        fl->addRow("Категория:", cat);
        fl->addRow("Количество:", qty);
        fl->addRow("Деталь:", host);
        auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        fl->addRow(bb);
        connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        if (dlg.exec() != QDialog::Accepted) return;
        HardwareSlot s;
        s.category = HwCategory(cat->currentData().toInt());
        s.name = name->text().trimmed().isEmpty() ? hwCategoryName(s.category) : name->text().trimmed().toStdString();
        s.quantity = qty->text().trimmed().isEmpty() ? "1" : qty->text().trimmed().toStdString();
        s.host = host->currentData().toString().toStdString();
        // ключ — латиница категории и номер: в формулах «ключ.параметр»
        std::string key = hwCategoryKey(s.category);
        int n = 1;
        auto taken = [&](const std::string& k) { for (const auto& x : cur->hwSlots) if (x.key == k) return true; return false; };
        while (taken(key)) key = std::string(hwCategoryKey(s.category)) + std::to_string(++n);
        s.key = key;
        auto v = cur->hwSlots;
        v.push_back(s);
        const auto ch = cur->hwChoice;
        QTimer::singleShot(0, this, [=] { ctl_->setFreeformSlots(aid, v, ch); });
    });
    f->addRow(add);
    if (!a.editsComponent.empty()) {
        const ComponentDef* d = prj.component(a.editsComponent);
        int uses = 0;
        for (const auto& x : prj.assemblies) uses += int(usedComponents(x).count(a.editsComponent));
        auto* info = new QLabel(QString("Редактор компонента «%1». Вставок в проекте: %2 — «Применить» обновит их все.")
                                    .arg(d ? Q(d->body.name) : QString("?")).arg(uses));
        info->setWordWrap(true);
        info->setStyleSheet("color: #e0a040; font-weight: bold");
        f->addRow(info);
        auto* ok = new QPushButton("✓ Применить компонент");
        auto* cancel = new QPushButton("Отменить");
        connect(ok, &QPushButton::clicked, this, [this, aid] { QTimer::singleShot(0, this, [=] { ctl_->applyComponentEdit(aid); }); });
        connect(cancel, &QPushButton::clicked, this, [this, aid] { QTimer::singleShot(0, this, [=] { ctl_->cancelComponentEdit(aid); }); });
        auto* row = new QWidget;
        auto* hl = new QHBoxLayout(row);
        hl->setContentsMargins(0, 0, 0, 0);
        hl->addWidget(ok);
        hl->addWidget(cancel);
        f->addRow(row);
    }
    auto* save = new QPushButton("Сохранить в библиотеку…");
    connect(save, &QPushButton::clicked, this, [this, aid] { emit saveToLibraryRequested(Q(aid)); });
    f->addRow(save);
    lay_->addWidget(sec);
}

// Описание компонента: ссылки (каталог поставщика, инструкция) открываются щелчком
void PropertyPanel::componentInfo(const ComponentDef& d, QFormLayout* f) {
    const QString text = Q(d.description.empty() ? d.body.name : d.description);
    if (text.isEmpty()) return;
    QString html = text.toHtmlEscaped();
    static const QRegularExpression url(R"((https?://[^\s<]+))");
    html.replace(url, "<a href=\"\\1\">\\1</a>");
    auto* l = new QLabel(html);
    l->setWordWrap(true);
    l->setTextFormat(Qt::RichText);
    l->setOpenExternalLinks(true);
    l->setStyleSheet("color: gray");
    f->addRow(l);
}

// Открытые параметры компонента у этой вставки (пусто — как в модели) и смещение по X, Y, Z
void PropertyPanel::useRows(const ComponentDef& d, const std::map<std::string, std::string>& cur, const std::array<double, 3>* offset, QFormLayout* f,
                            bool locked, std::function<void(std::map<std::string, std::string>, std::array<double, 3>)> apply) {
    const std::array<double, 3> off = offset ? *offset : std::array<double, 3>{0, 0, 0};
    for (const auto& p : d.body.params.all()) {
        if (!p.exposed) continue;
        auto* e = new QLineEdit;
        e->setPlaceholderText(Q(p.formula) + " (в модели)");
        if (auto it = cur.find(p.name); it != cur.end()) e->setText(Q(it->second));
        e->setEnabled(!locked);
        e->setToolTip("Открытый параметр «" + Q(p.name) + "»: число или формула (W, H, D, tLeft…); пусто — как в модели");
        const std::string nm = p.name;
        connect(e, &QLineEdit::editingFinished, this, [e, nm, cur, off, apply] {
            auto m = cur;
            const std::string v = e->text().trimmed().toStdString();
            if (v.empty()) m.erase(nm); else m[nm] = v;
            if (m != cur) apply(m, off);
        });
        f->addRow(Q(p.label.empty() ? p.name : p.label) + ":", e);
    }
    if (!offset) return;
    auto* row = new QWidget;
    auto* hl = new QHBoxLayout(row);
    hl->setContentsMargins(0, 0, 0, 0);
    static const char* ax[] = {"X", "Y", "Z"};
    for (int k = 0; k < 3; ++k) {
        auto* sb = new QDoubleSpinBox;
        sb->setRange(-2000, 2000);
        sb->setDecimals(1);
        sb->setPrefix(QString(ax[k]) + " ");
        sb->setValue(off[size_t(k)]);
        sb->setKeyboardTracking(false);
        sb->setButtonSymbols(QAbstractSpinBox::NoButtons);
        sb->setEnabled(!locked);
        connect(sb, &QDoubleSpinBox::valueChanged, this, [k, cur, off, apply](double v) {
            auto o = off;
            o[size_t(k)] = v;
            apply(cur, o);
        });
        hl->addWidget(sb);
    }
    row->setToolTip("Смещение компонента от места вставки, мм (в формулах — gLeft, gBottom… зазоры до стенок)");
    f->addRow("Смещение:", row);
}

}  // namespace f3d
