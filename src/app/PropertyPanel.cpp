#include "PropertyPanel.h"

#include <QDialog>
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
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include "furniture/CabinetGenerator.h"
#include "furniture/Room.h"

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
    id_ = id;
    clear();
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
    lay_->addWidget(title(Q(a.name), "Шкаф · ID " + Q(a.id).left(8) + (a.locked ? " · заблокирован" : "")));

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
    lay_->addWidget(selSec);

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

    // Ручные правки деталей: сводка, удалённые детали, свои детали
    {
        int edited = 0;
        std::vector<std::string> removedKeys;
        for (const auto& [k, e] : a.partEdits) {
            if (e.removed) removedKeys.push_back(k);
            else if (!e.empty()) ++edited;
        }
        auto* es = new Section(QString("Ручные правки деталей (%1)").arg(edited + int(removedKeys.size()) + int(a.customParts.size())),
                               edited + removedKeys.size() + a.customParts.size() > 0);
        auto* el = new QVBoxLayout(es->body());
        el->setContentsMargins(4, 0, 4, 0);
        auto* info = new QLabel(QString("Изменено деталей: %1 · удалено: %2 · своих: %3\n"
                                        "Двойной щелчок по детали в 3D — выбрать её и править в свойствах или тянуть мышью.")
                                    .arg(edited).arg(removedKeys.size()).arg(a.customParts.size()));
        info->setWordWrap(true);
        info->setStyleSheet("color: gray");
        el->addWidget(info);
        for (const auto& k : removedKeys) {
            auto* row = new QWidget;
            auto* rl = new QHBoxLayout(row);
            rl->setContentsMargins(0, 0, 0, 0);
            rl->addWidget(new QLabel("Удалена: " + Q(k)), 1);
            auto* rb = new QPushButton("Вернуть");
            rb->setEnabled(!a.locked);
            connect(rb, &QPushButton::clicked, this, [this, id, k] { QTimer::singleShot(0, this, [this, id, k] { ctl_->restorePart(id, k); }); });
            rl->addWidget(rb);
            el->addWidget(row);
        }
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
            auto* X = sp(16, "X (от левого края изделия):");
            auto* Y = sp(0, "Y (от переда):");
            auto* Z = sp(H / 2, "Z (от пола):");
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
    for (const auto& p : a.params.all()) {
        auto* n = new QTableWidgetItem(Q(p.label.empty() ? p.name : p.label));
        n->setToolTip("Имя в формулах: " + Q(p.name));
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
            auto it = a.hardwareSlots.find(slot);
            cb->setCurrentIndex(std::max(0, cb->findData(it == a.hardwareSlots.end() ? QString() : Q(it->second))));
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
    static const std::pair<const char*, const char*> eslots[] = {
        {"bodyFront", "Кромка лицевая"}, {"bodyHidden", "Кромка скрытая"}, {"facade", "Кромка фасадов"}};
    for (const auto& [slot, label] : eslots) {
        auto* cb = new QComboBox;
        cb->setEnabled(!a.locked);
        cb->addItem("— без кромки —", QString());
        for (const auto& e : prj.edges) cb->addItem(Q(e.name), Q(e.id));
        auto it = a.edgeSlots.find(slot);
        cb->setCurrentIndex(std::max(0, cb->findData(it == a.edgeSlots.end() ? QString() : Q(it->second))));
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

void PropertyPanel::buildPart(const Part& p, const GeneratedAssembly& g) {
    const Project& prj = ctl_->project();
    const Assembly* a = prj.assembly(g.assemblyId);
    lay_->addWidget(title(Q(p.name), QString(roleName(p.role)) + " · " + (a ? Q(a->name) : QString()) + " · ID " + Q(p.id).left(8)));
    const bool locked = a && a->locked;
    // ---- отметка ручной правки ----
    if (p.edited) {
        QStringList dev;
        if (p.custom) dev << "своя деталь (добавлена вручную)";
        else {
            auto d = [&](double v, const char* n) { if (std::fabs(v) > 0.05) dev << QString("%1 %2%3").arg(n, v > 0 ? "+" : "", mm(v)); };
            d(p.length - p.ruleLength, "длина");
            d(p.width - p.ruleWidth, "ширина");
            d(p.x0 - p.ruleX, "X");
            d(p.y0 - p.ruleY, "Y");
            d(p.z0 - p.ruleZ, "Z");
            if (auto it = a ? a->partEdits.find(p.roleKey) : decltype(a->partEdits.end()){}; a && it != a->partEdits.end()) {
                if (!it->second.materialId.empty()) dev << "материал";
                if (it->second.edgesSet) dev << "кромка";
            }
        }
        auto* badge = new QLabel("✎ Изменена вручную: " + dev.join(", "));
        badge->setWordWrap(true);
        badge->setStyleSheet("color: #e0a040; font-weight: bold");
        lay_->addWidget(badge);
    }
    bool conflict = false;
    for (const auto& x : g.diag.items) conflict |= x.code == "edit.conflict" && x.objectId == p.id;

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
    auto* sL = spin(p.length);
    auto* sW = spin(p.width);
    sL->setMinimum(1);
    sW->setMinimum(1);
    f->addRow("Длина (u):", sL);
    f->addRow("Ширина (v):", sW);
    f->addRow("Толщина:", new QLabel(mm(p.thickness) + " мм — от материала"));
    auto* sX = spin(p.x0);
    auto* sY = spin(p.y0);
    auto* sZ = spin(p.z0);
    f->addRow("X в изделии:", sX);
    f->addRow("Y в изделии:", sY);
    f->addRow("Z в изделии:", sZ);
    {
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
                ctl_->editPart(pid.toStdString(), [&](PartEdit& e) { e.materialId = mid.toStdString(); },
                               "«" + p.name + "»: материал вручную");
            });
        });
    }
    f->addRow("Материал:", matBox);
    // кромка по четырём торцам
    static const char* sideNames[4] = {"Торец U− (лев.)", "Торец U+ (прав.)", "Торец V− (ниж.)", "Торец V+ (верх.)"};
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
                ctl_->editPart(pid.toStdString(), [&](PartEdit& e) { e.edgesSet = true; e.edges = e4; }, "«" + p.name + "»: кромка вручную");
            });
        });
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
            auto* b = new QPushButton("↺ Вернуть к правилу");
            b->setToolTip("Убрать все ручные правки этой детали");
            b->setEnabled(!locked);
            connect(b, &QPushButton::clicked, this, [=] { QTimer::singleShot(0, this, [=] { ctl_->resetPart(pid.toStdString()); }); });
            add(b);
        }
        if (conflict) {
            auto* b = new QPushButton("✓ Принять пересчёт");
            b->setToolTip("Правило изменило деталь после ручной правки. Принять: оставить правку и убрать предупреждение");
            b->setEnabled(!locked);
            connect(b, &QPushButton::clicked, this, [=] { QTimer::singleShot(0, this, [=] { ctl_->acceptRule(pid.toStdString()); }); });
            add(b);
        }
        auto* del = new QPushButton("✕ Удалить деталь");
        del->setEnabled(!locked);
        del->setToolTip(p.custom ? "Удалить свою деталь" : "Деталь будет исключена из изделия (вернуть — в свойствах изделия)");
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
        if (auto it = a->partEdits.find(p.roleKey); it != a->partEdits.end()) {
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

}  // namespace f3d
