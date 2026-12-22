#include "MainWindow.h"
#include "LibraryPanel.h"
#include "RadialMenu.h"
#include "UnderlayDialog.h"
#include "ContourDialog.h"
#include "furniture/Contour.h"
#include <QRegularExpression>
#include "geom/ShapeBuilder.h"
#include <BRepPrimAPI_MakeBox.hxx>
#include "furniture/Layout.h"
#include "furniture/Kitchen.h"
#include "furniture/Room.h"

#include <Bnd_Box.hxx>
#include "app/DrawingDialog.h"
#include "app/DrawingEditor.h"
#include "app/HardwareCatalog.h"
#include <cstring>
#include <map>
#include <set>
#include <QListWidget>
#include <QPushButton>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QUrl>
#include <QDesktopServices>
#include "io/Templates.h"
#include "io/Archive.h"

#include <QAction>
#include <QActionGroup>
#include <QMenu>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColorDialog>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QSet>
#include <QSettings>
#include <QShortcut>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyle>
#include <QTabWidget>
#include <QSignalBlocker>
#include <QSlider>
#include <QTableWidget>
#include <QTextStream>
#include <QToolBar>
#include <QToolButton>
#include <tuple>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <Standard_Version.hxx>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>

#include "CommandPalette.h"
#include "PropertyPanel.h"
#include "Theme.h"
#include "furniture/Room.h"
#include "geom/Exchange.h"
#include "io/Specification.h"
#include "io/Examples.h"
#include "io/ModuleLibrary.h"
#include <QImage>
#include <QPainter>
#include <QBuffer>

namespace f3d {

static QString Q(const std::string& s) { return QString::fromStdString(s); }
static QString num(double v) { return QString::number(v, 'f', 1).replace('.', ','); }

static bool writeText(QWidget* parent, const QString& path, const QString& text);

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setObjectName("MainWindow");
    resize(1500, 920);
    ctl_ = new SceneController(this);
    view_ = new OcctView(this);
    view_->setContextMenuPolicy(Qt::CustomContextMenu);
    setCentralWidget(view_);

    buildDocks();
    buildActions();
    buildStatusBar();

    connect(ctl_, &SceneController::structureChanged, this, [this] {
        QSet<QString> locked;
        for (const auto& a : ctl_->project().assemblies) if (a.locked) locked.insert(Q(a.id));
        for (const auto& o : ctl_->project().imported) if (o.locked) locked.insert(Q(o.id));
        for (const auto& r : ctl_->project().rooms) if (r.locked) locked.insert(Q(r.id));
        view_->setLockedIds(locked);
        QHash<QString, QString> names;
        for (const auto& a : ctl_->project().assemblies) names.insert(Q(a.id), Q(a.name));
        for (const auto& o : ctl_->project().imported) names.insert(Q(o.id), Q(o.name));
        for (const auto& r : ctl_->project().rooms) {
            names.insert(Q(r.id), Q(r.name));
            for (size_t i = 0; i < r.points.size(); ++i)
                names.insert(Q(derivedId(r.id, "wall." + std::to_string(i))), QString("стене %1").arg(i + 1));
        }
        view_->setObjectNames(names);
        rebuildTree();
        rebuildLibrary();
        props_->showObject(selected_);
        updateTitle();
        updateUndoActions();
    });
    connect(ctl_, &SceneController::shapesReady, this,
            [this](const std::vector<PartShape>& changed, const std::vector<Id>& removed, bool full) {
                if (full) view_->setPartShapes(ctl_->project(), changed, true);
                else view_->updatePartShapes(ctl_->project(), changed, removed);
                view_->setUnderlays(ctl_->project().underlays);
                if (firstShapes_ && !changed.empty()) { view_->fitAll(); firstShapes_ = false; }
                if (!selected_.isEmpty() && !changed.empty()) view_->selectObject(selected_.toStdString());  // новые детали изделия
            });
    connect(ctl_, &SceneController::importedChanged, this, [this] { view_->setImported(ctl_->project()); });
    connect(ctl_, &SceneController::roomsChanged, this, [this] { view_->setRooms(ctl_->project()); });
    connect(ctl_, &SceneController::guidesChanged, this, [this] {
        view_->setGuides(ctl_->project().guides);
        props_->showObject(selected_);
        updateTitle();
        updateUndoActions();
    });
    connect(ctl_, &SceneController::diagnosticsChanged, this, [this] {
        rebuildJournal();
        const QStringList out = ctl_->outdatedDocuments();
        docsLabel_->setText(out.isEmpty() ? QString() : "Требуют проверки: " + out.join(", "));
        docsLabel_->setVisible(!out.isEmpty());
    });
    connect(ctl_, &SceneController::recomputeState, this, [this](const QString& t, bool busy) {
        stateLabel_->setText((busy ? "⏳ " : "✓ ") + t);
    });
    connect(ctl_, &SceneController::modelChanged, this, [this](const QString& what) {
        auto* it = new QTreeWidgetItem({QTime::currentTime().toString("HH:mm:ss"), what});
        changes_->insertTopLevelItem(0, it);
        statusBar()->showMessage(what, 5000);
        view_->setUnderlays(ctl_->project().underlays);
        if (underlayDlg_ && underlayDlg_->isVisible()) underlayDlg_->refresh();
        props_->showObject(selected_);
        QTimer::singleShot(0, this, [this] { updateResizeHandles(); });
        updateTitle();
        updateUndoActions();
    });
    connect(view_, &OcctView::objectSelected, this, [this](const QString& id) { selectId(id, true); });
    connect(view_, &OcctView::moveFinished, this, [this](const QStringList& ids, double dx, double dy) {
        std::vector<Id> v;
        for (const auto& q : ids) v.push_back(q.toStdString());
        ctl_->moveObjects(v, dx, dy);
    });
    connect(view_, &OcctView::dragInfo, this, [this](const QString& t) {
        if (t.isEmpty()) statusBar()->clearMessage();
        else statusBar()->showMessage(t);
    });
    connect(view_, &OcctView::nudgeRequested, this, [this](double dx, double dy) { ctl_->moveObjects(targets(), dx, dy); });
    connect(view_, &OcctView::cursorWorld, this, [this](double x, double y, double, bool ok) {
        coordLabel_->setText(ok ? QString("X %1   Y %2 мм").arg(num(x), num(y)) : QString("X —   Y —"));
    });
    connect(view_, &OcctView::progressiveFrame, this, [this](int n) {
        if (n % 16 == 0) stateLabel_->setText(QString("Трассировка путей: %1 проходов").arg(n));
    });
    connect(view_, &OcctView::hideRequested, this, [this] { hideSelection(); });
    connect(view_, &OcctView::isolateRequested, this, [this] { isolateSelection(); });
    connect(view_, &QWidget::customContextMenuRequested, this, [this](const QPoint& p) {
        QMenu m(this);
        m.addAction("Показать всё", view_, &OcctView::fitAll);
        m.addAction("Фокус на выбранном", view_, &OcctView::focusSelection);
        const int hidden = ctl_->hiddenCount();
        if (!view_->pickedItems().empty()) {
            const bool part = ctl_->findPart(view_->pickedItems().front()) != nullptr;
            m.addAction(part ? "Скрыть деталь\tH" : "Скрыть\tH", this, [this] { hideSelection(); });
            m.addAction("Показать только выбранное\tShift+H", this, [this] { isolateSelection(); });
        }
        QAction* sh = m.addAction(QString("Показать все скрытые (%1)").arg(hidden), this, [this] { ctl_->showAllHidden(); });
        sh->setShortcut(QKeySequence("Ctrl+Shift+H"));
        sh->setEnabled(hidden > 0);
        if (!selected_.isEmpty()) {
            m.addSeparator();
            const Id id = selected_.toStdString();
            if (const Part* tp = ctl_->findPart(id)) {
                QAction* dr = m.addAction("Чертёж детали", this, [this] { showPartDrawing(selected_); });
                dr->setShortcut(QKeySequence("Ctrl+P"));
                // поворот, зеркало, копия: свободная деталь меняется; деталь по правилам — свободная копия
                const QString pid = Q(tp->id);
                auto pick = [this](const Id& nid) { if (!nid.empty()) { selectId(Q(nid), false); view_->selectObject(nid); } };
                QMenu* rot = m.addMenu("Повернуть деталь");
                static const char* ax[] = {"X", "Y", "Z"};
                for (int k = 0; k < 3; ++k)
                    rot->addAction(QString("90° вокруг %1").arg(ax[k]), this, [this, pid, k, pick] { pick(ctl_->rotatePartCmd(pid.toStdString(), k, 1)); });
                rot->addAction("Перевернуть (180°)", this, [this, pid, pick] { pick(ctl_->rotatePartCmd(pid.toStdString(), 0, 2)); });
                m.addAction("Отразить деталь", this, [this, pid, pick] { pick(ctl_->mirrorPartCmd(pid.toStdString(), false)); });
                m.addAction("Зеркальная копия (по центру изделия)", this, [this, pid, pick] { pick(ctl_->mirrorPartCmd(pid.toStdString(), true)); });
                QAction* cp = m.addAction("Копировать деталь…", this, [this, pid] { copyPartDialog(pid); });
                cp->setShortcut(QKeySequence("Ctrl+D"));
                // две выделенные детали — столярное соединение пересечением
                const std::vector<Id> pk = view_->pickedItems();
                const Part* p1 = pk.size() == 2 ? ctl_->findPart(pk[0]) : nullptr;
                const Part* p2 = pk.size() == 2 ? ctl_->findPart(pk[1]) : nullptr;
                if (p1 && p2 && p1->assemblyId == p2->assemblyId) {
                    const Id i1 = p1->id, i2 = p2->id;
                    const QString n1 = Q(p1->name), n2 = Q(p2->name);
                    QMenu* jm = m.addMenu("Соединить «" + n1 + "» и «" + n2 + "»");
                    auto addJ = [this, jm](const QString& text, Id a, Id b, CarpentryJoint::Kind k) {
                        jm->addAction(text, this, [this, a, b, k] {
                            if (!ctl_->addCarpentryCmd(a, b, k).empty())
                                statusBar()->showMessage("Соединение добавлено — параметры в свойствах изделия, раздел «Столярные соединения»", 5000);
                        });
                    };
                    addJ("На ус 45°", i1, i2, CarpentryJoint::Miter);
                    addJ("Вполдерева", i1, i2, CarpentryJoint::HalfLap);
                    jm->addSeparator();
                    addJ("Шипы на «" + n2 + "», гнёзда в «" + n1 + "»", i1, i2, CarpentryJoint::Tenon);
                    addJ("Шипы на «" + n1 + "», гнёзда в «" + n2 + "»", i2, i1, CarpentryJoint::Tenon);
                    jm->addSeparator();
                    addJ("«" + n1 + "» закрывает «" + n2 + "»", i1, i2, CarpentryJoint::Butt);
                    addJ("«" + n2 + "» закрывает «" + n1 + "»", i2, i1, CarpentryJoint::Butt);
                    if (const Assembly* ja = ctl_->project().assembly(p1->assemblyId))
                        for (const auto& cj : ja->carpentry)
                            if ((cj.a == p1->roleKey && cj.b == p2->roleKey) || (cj.a == p2->roleKey && cj.b == p1->roleKey)) {
                                const Id aid = ja->id, jid = cj.id;
                                jm->addSeparator();
                                jm->addAction("Убрать соединение (" + QString(carpentryKindName(cj.kind)) + ")", this,
                                              [this, aid, jid] { ctl_->removeCarpentryCmd(aid, jid); });
                            }
                }
            }
            QString asmId = selected_;
            if (const Part* part = ctl_->findPart(id)) asmId = Q(part->assemblyId);
            if (ctl_->project().assembly(asmId.toStdString())) {
                m.addAction("Сохранить в библиотеку…", this, [this, asmId] { saveToModuleLibrary(asmId); });
                if (const Assembly* ea = ctl_->project().assembly(asmId.toStdString()); ea && !ea->editsComponent.empty()) {
                    m.addAction("✓ Применить компонент", this, [this, asmId] { ctl_->applyComponentEdit(asmId.toStdString()); });
                    m.addAction("Отменить редактирование компонента", this, [this, asmId] { ctl_->cancelComponentEdit(asmId.toStdString()); });
                }
                if (const Part* pp = ctl_->findPart(id); pp && !pp->componentId.empty())
                    if (const ComponentDef* cd = ctl_->project().component(pp->componentId)) {
                        const Id did = cd->id;
                        m.addAction("✎ Редактировать компонент «" + Q(cd->body.name) + "»", this, [this, did] {
                            const Id ed = ctl_->editComponent(did);
                            if (!ed.empty()) { selectId(Q(ed), false); view_->selectObject(ed); }
                        });
                    }
                m.addAction("Сохранить как шаблон…", this, [this, asmId] { saveAsTemplate(asmId); });
            }
            if (ctl_->project().assembly(asmId.toStdString()))
                m.addAction("Сборочный чертёж", this, [this, asmId] { showAssemblyDrawing(asmId); })->setShortcut(QKeySequence("Ctrl+Shift+P"));
            m.addAction("Скрыть изделие", this, [this, asmId] { ctl_->setVisible(asmId.toStdString(), false); });
            m.addAction("Удалить изделие", this, [this, asmId] { ctl_->removeObject(asmId.toStdString()); });
        }
        m.exec(view_->mapToGlobal(p));
    });
    connect(props_, &PropertyPanel::focusRequested, this, [this](const QString& id) {
        view_->selectObject(id.toStdString());
        view_->focusSelection();
    });
    connect(props_, &PropertyPanel::toggleOperationsRequested, this, [this] { actShowOps_->trigger(); });
    connect(props_, &PropertyPanel::drawingRequested, this, &MainWindow::showPartDrawing);
    connect(props_, &PropertyPanel::selectRequested, this, [this](const QString& id) {
        selectId(id, true);
        view_->selectObject(id.toStdString());
    });

    autosaveTimer_.setInterval(3 * 60 * 1000);
    connect(&autosaveTimer_, &QTimer::timeout, this, &MainWindow::autosave);
    autosaveTimer_.start();

    QSettings s;
    restoreGeometry(s.value("ui/geometry").toByteArray());
    if (!restoreState(s.value("ui/state").toByteArray())) {
        // раскладка по умолчанию: журнал невысокий, боковые панели ~330 px
        if (auto* j = findChild<QDockWidget*>("dockJournal")) resizeDocks({j}, {180}, Qt::Vertical);
        if (auto* pr = findChild<QDockWidget*>("dockProps")) resizeDocks({pr}, {330}, Qt::Horizontal);
    }
    setMode(WorkMode::Model3D);

    ctl_->newProject(true);
    // Восстановление после сбоя: безымянный проект из автосохранения
    const QString as = autosavePath();
    if (QFileInfo::exists(as)) {
        if (QMessageBox::question(this, "Восстановление",
                                  "Найдено автосохранение несохранённого проекта от " +
                                      QFileInfo(as).lastModified().toString("dd.MM.yyyy HH:mm") + ". Восстановить?") ==
            QMessageBox::Yes) {
            Diagnostics d;
            QString err;
            if (ctl_->open(as, d, &err)) {
                statusBar()->showMessage("Проект восстановлен из автосохранения", 8000);
                ctl_->setFilePath({});
            }
        }
        QFile::remove(as);
    }
    updateTitle();
}

// ---------- панели ----------

void MainWindow::buildDocks() {
    setDockNestingEnabled(true);
    setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
    setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);

    // Слева: дерево проекта с поиском, скрытием и блокировкой
    auto* left = new QDockWidget("ДЕРЕВО ОБЪЕКТОВ", this);
    left->setObjectName("dockProject");
    auto* lw = new QWidget;
    auto* ll = new QVBoxLayout(lw);
    ll->setContentsMargins(4, 4, 4, 4);
    search_ = new QLineEdit;
    search_->setPlaceholderText("Поиск по проекту…");
    search_->addAction(QIcon(":/icons/search.png"), QLineEdit::LeadingPosition);
    search_->setClearButtonEnabled(true);
    tree_ = new QTreeWidget;
    tree_->setHeaderLabels({"Объект", "Размер"});
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(1, QHeaderView::Interactive);
    tree_->header()->setStretchLastSection(false);
    tree_->setColumnWidth(1, 105);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    ll->addWidget(search_);
    ll->addWidget(tree_);
    left->setWidget(lw);
    left->setMinimumWidth(290);
    addDockWidget(Qt::RightDockWidgetArea, left);
    connect(search_, &QLineEdit::textChanged, this, &MainWindow::applyFilter);
    connect(tree_, &QTreeWidget::itemSelectionChanged, this, [this] {
        if (updating_) return;
        auto items = tree_->selectedItems();
        if (items.isEmpty()) return;
        const QString id = items.first()->data(0, Qt::UserRole).toString();
        if (id.isEmpty()) return;
        selectId(id, false);
        view_->selectObject(id.toStdString());
    });
    connect(tree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* it, int col) {
        if (updating_ || col != 0 || !(it->flags() & Qt::ItemIsUserCheckable)) return;
        const Id id = it->data(0, Qt::UserRole).toString().toStdString();
        const bool vis = it->checkState(0) == Qt::Checked;
        QTimer::singleShot(0, this, [this, id, vis] {
            if (ctl_->findPart(id)) ctl_->setPartsHidden({id}, !vis);
            else ctl_->setVisible(id, vis);
        });
    });
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it) {
        const int cam = it->data(0, Qt::UserRole + 1).toInt();
        if (cam > 0 && cam <= int(ctl_->project().cameras.size())) view_->applyCamera(ctl_->project().cameras[cam - 1]);
        else view_->focusSelection();
    });
    connect(tree_, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& p) {
        auto* it = tree_->itemAt(p);
        if (!it) return;
        const Id id = it->data(0, Qt::UserRole).toString().toStdString();
        if (id.empty()) return;
        bool locked = false;
        bool isTop = false;
        if (const Assembly* a = ctl_->project().assembly(id)) { locked = a->locked; isTop = true; }
        for (const auto& o : ctl_->project().imported) if (o.id == id) { locked = o.locked; isTop = true; }
        if (const Room* r = ctl_->project().room(id)) { locked = r->locked; isTop = true; }
        QMenu m(this);
        m.addAction("Фокус", view_, &OcctView::focusSelection);
        // скрыть/показать: изделие, деталь, помещение, объект
        {
            bool shown = true;
            const Part* part = ctl_->findPart(id);
            if (part) {
                if (const Assembly* pa = ctl_->project().assembly(part->assemblyId)) shown = !pa->hiddenParts.count(id);
            } else if (const Assembly* a = ctl_->project().assembly(id)) shown = a->visible;
            else if (const Room* r = ctl_->project().room(id)) shown = r->visible;
            else for (const auto& o : ctl_->project().imported) if (o.id == id) shown = o.visible;
            if (part || isTop)
                m.addAction(shown ? "Скрыть" : "Показать", this, [this, id, part, shown] {
                    if (part) ctl_->setPartsHidden({id}, shown);
                    else ctl_->setVisible(id, !shown);
                });
            if (part || ctl_->project().assembly(id))
                m.addAction("Показать только это", this, [this, id] { ctl_->isolate({id}); });
            const int hidden = ctl_->hiddenCount();
            m.addAction(QString("Показать все скрытые (%1)").arg(hidden), this, [this] { ctl_->showAllHidden(); })->setEnabled(hidden > 0);
            m.addSeparator();
        }
        if (isTop) {
            m.addAction(locked ? "Разблокировать" : "Заблокировать", this, [this, id, locked] { ctl_->setLocked(id, !locked); });
            m.addAction("Переименовать…", this, [this, id, it] {
                bool ok = false;
                const QString n = QInputDialog::getText(this, "Переименовать", "Название:", QLineEdit::Normal, it->text(0), &ok);
                if (ok && !n.trimmed().isEmpty()) ctl_->rename(id, n.trimmed().toStdString());
            });
            m.addAction("Удалить", this, [this, id] { ctl_->removeObject(id); });
        }
        m.exec(tree_->viewport()->mapToGlobal(p));
    });

    // Справа: контекстные свойства
    auto* right = new QDockWidget("СВОЙСТВА", this);
    right->setObjectName("dockProps");
    props_ = new PropertyPanel(ctl_);
    right->setWidget(props_);
    right->setMinimumWidth(340);
    addDockWidget(Qt::LeftDockWidgetArea, right);

    // Справа (вкладкой): библиотека материалов, кромок и правил
    auto* lib = new QDockWidget("БИБЛИОТЕКА И ПРАВИЛА", this);
    lib->setObjectName("dockLibrary");
    auto* tabs = new QTabWidget;
    matTable_ = new QTableWidget;
    edgeTable_ = new QTableWidget;
    ruleTable_ = new QTableWidget;
    tabs->addTab(matTable_, "Материалы");
    tabs->addTab(edgeTable_, "Кромка");
    tabs->addTab(ruleTable_, "Правила");
    lib->setWidget(tabs);
    addDockWidget(Qt::RightDockWidgetArea, lib);
    tabifyDockWidget(left, lib);
    // Справа (вкладкой): библиотека модулей и компонентов — плитки для перетаскивания в 3D
    auto* comps = new QDockWidget("КОМПОНЕНТЫ", this);
    comps->setObjectName("dockComponents");
    libPanel_ = new LibraryPanel;
    comps->setWidget(libPanel_);
    addDockWidget(Qt::RightDockWidgetArea, comps);
    tabifyDockWidget(left, comps);
    left->raise();
    connect(libPanel_, &LibraryPanel::insertRequested, this, &MainWindow::insertFromLibrary);
    connect(libPanel_, &LibraryPanel::manageRequested, this, [this] { moduleLibraryDialog(-1, {}, {}); libPanel_->reload(); });
    connect(view_, &OcctView::libraryDropped, this, &MainWindow::libraryDrop);
    QTimer::singleShot(0, this, [this] { libPanel_->setDir(modulesDir()); });

    connect(matTable_, &QTableWidget::cellChanged, this, [this](int r, int c) {
        if (updating_) return;
        const auto& mats = ctl_->project().materials;
        if (r < 0 || r >= int(mats.size())) return;
        Material m = mats[r];
        const QString t = matTable_->item(r, c)->text();
        bool ok = true;
        auto d = [&](double& v) { double x = QString(t).replace(',', '.').toDouble(&ok); if (ok) v = x; };
        switch (c) {
            case 0: m.name = t.toStdString(); break;
            case 2: d(m.thickness); break;
            case 3: if (QColor(t).isValid()) m.color = QColor(t).name().toStdString(); break;
            case 4: d(m.roughness); break;
            case 5: m.hasGrain = matTable_->item(r, c)->checkState() == Qt::Checked; break;
            case 6: d(m.pricePerM2); break;
            case 7: d(m.sheetLength); break;
            case 8: d(m.sheetWidth); break;
            default: return;
        }
        QTimer::singleShot(0, this, [this, m] { ctl_->setMaterial(m); });
    });
    connect(edgeTable_, &QTableWidget::cellChanged, this, [this](int r, int c) {
        if (updating_) return;
        const auto& es = ctl_->project().edges;
        if (r < 0 || r >= int(es.size())) return;
        EdgeBand e = es[r];
        QString t = edgeTable_->item(r, c)->text();
        const double v = t.replace(',', '.').toDouble();
        switch (c) {
            case 0: e.name = edgeTable_->item(r, c)->text().toStdString(); break;
            case 1: e.thickness = v; break;
            case 2: e.width = v; break;
            case 3: e.pricePerM = v; break;
            case 4: {   // тип по названию
                const QString k = edgeTable_->item(r, c)->text().trimmed().toLower();
                for (int i = 0; i < 5; ++i) if (k == QString(edgeKindName(EdgeKind(i))).toLower()) e.kind = EdgeKind(i);
                break;
            }
            case 5: if (QColor(edgeTable_->item(r, c)->text()).isValid()) e.color = QColor(edgeTable_->item(r, c)->text()).name().toStdString(); break;
            case 6: e.premill = v; break;
            case 7: e.lengthAllowance = v; break;
            default: return;
        }
        QTimer::singleShot(0, this, [this, e] { ctl_->setEdge(e); });
    });
    connect(ruleTable_, &QTableWidget::cellChanged, this, [this](int r, int c) {
        if (updating_ || c != 2) return;
        const std::string key = ruleTable_->item(r, 1)->text().toStdString();
        bool ok = false;
        const double v = ruleTable_->item(r, 2)->text().replace(',', '.').toDouble(&ok);
        if (!ok) { rebuildLibrary(); return; }
        QTimer::singleShot(0, this, [this, key, v] { ctl_->setRule(key, v); });
    });

    // Снизу: журнал проверок и история изменений
    auto* bottom = new QDockWidget("ЖУРНАЛ", this);
    bottom->setObjectName("dockJournal");
    auto* btabs = new QTabWidget;
    journal_ = new QTreeWidget;
    journal_->setHeaderLabels({"Тип", "Сообщение", "Объект"});
    journal_->setRootIsDecorated(false);
    journal_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    changes_ = new QTreeWidget;
    changes_->setHeaderLabels({"Время", "Изменение"});
    changes_->setRootIsDecorated(false);
    changes_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    btabs->addTab(journal_, "Проверки и предупреждения");
    btabs->addTab(changes_, "История изменений");
    bottom->setWidget(btabs);
    addDockWidget(Qt::BottomDockWidgetArea, bottom);
    connect(journal_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* it) {
        const QString id = it->data(0, Qt::UserRole).toString();
        if (id.isEmpty()) return;
        selectId(id, false);
        view_->selectObject(id.toStdString());
        view_->focusSelection();
    });
}

void MainWindow::buildActions() {
    auto icon = [](const char* n) { return QIcon(QString(":/icons/%1.png").arg(n)); };
    auto act = [this](QMenu* m, const QString& text, const QKeySequence& ks, auto slot, const QString& tip = {}) {
        QAction* a = m->addAction(text);
        if (!ks.isEmpty()) a->setShortcut(ks);
        if (!tip.isEmpty()) { a->setToolTip(tip); a->setStatusTip(tip); }
        connect(a, &QAction::triggered, this, slot);
        return a;
    };

    // Файл
    QMenu* file = menuBar()->addMenu("&Файл");
    QAction* aNew = act(file, "Новый проект", QKeySequence::New, [this] { newProject(); });
    aNew->setIcon(icon("new"));
    QAction* aOpen = act(file, "Открыть…", QKeySequence::Open, [this] { openDialog(); });
    aOpen->setIcon(icon("open"));
    recentMenu_ = file->addMenu("Последние проекты");
    {
        // контрольные проекты приёмки (ТЗ, разд. 16): открываются как новый несохранённый проект
        QMenu* ex = file->addMenu("Примеры");
        auto openExample = [this](Project p) {
            if (!maybeSave()) return;
            selected_.clear();
            changes_->clear();
            firstShapes_ = true;
            ctl_->openProject(std::move(p));
            updateTitle();
        };
        act(ex, "Контрольный проект A — шкаф", QKeySequence(), [openExample] { openExample(controlProjectA()); },
            "Шкаф 1800×2400×600 в спальне: полки, двери, ящики, фурнитура");
        act(ex, "Контрольный проект B — кухня", QKeySequence(), [openExample] { openExample(controlProjectB()); },
            "Г-образная кухня: угловые модули, пенал, мойка, ПММ, духовка, вытяжка, столешница");
    }
    QAction* aSave = act(file, "Сохранить", QKeySequence::Save, [this] { saveProjectFile(); });
    aSave->setIcon(icon("save"));
    act(file, "Сохранить как…", QKeySequence::SaveAs, [this] { saveProjectAs(); });
    file->addSeparator();
    act(file, "Архив проекта (.zip)…", QKeySequence(), [this] { exportArchive(); });
    act(file, "Открыть архив проекта…", QKeySequence(), [this] { openArchive(); });
    file->addSeparator();
    QAction* aImport = act(file, "Импорт геометрии (STEP, IGES, STL, OBJ, glTF)…", QKeySequence("Ctrl+I"), [this] { importGeometry(); },
        "Импорт справочной геометрии: техника, мойка, интерьер");
    file->addSeparator();
    act(file, "Выход", QKeySequence::Quit, [this] { close(); });
    auto refreshRecent = [this] {
        recentMenu_->clear();
        for (const QString& p : QSettings().value("recent").toStringList())
            recentMenu_->addAction(p, this, [this, p] { if (maybeSave()) openFile(p); });
        recentMenu_->setEnabled(!recentMenu_->isEmpty());
    };
    connect(recentMenu_, &QMenu::aboutToShow, this, refreshRecent);
    refreshRecent();

    // Правка
    QMenu* edit = menuBar()->addMenu("&Правка");
    actUndo_ = act(edit, "Отменить", QKeySequence::Undo, [this] { ctl_->undo(); });
    actUndo_->setIcon(icon("undo"));
    actRedo_ = act(edit, "Повторить", QKeySequence::Redo, [this] { ctl_->redo(); });
    actRedo_->setIcon(icon("redo"));
    edit->addSeparator();
    QAction* aDel = act(edit, "Удалить выбранное", QKeySequence::Delete, [this] {
        // внутри изделия (двойной щелчок) Delete удаляет выбранную деталь, а не изделие
        if (!view_->enteredAssembly().isEmpty())
            if (const Part* p = ctl_->findPart(selected_.toStdString())) {
                const Id pid = p->id;
                selected_.clear();
                ctl_->removePart(pid);
                return;
            }
        const auto ids = targets();
        if (ids.empty()) return;
        selected_.clear();
        ctl_->removeObjects(ids);
    });
    edit->addSeparator();
    act(edit, "Переместить на…", QKeySequence("M"), [this] {
        const auto ids = targets();
        if (ids.empty()) { statusBar()->showMessage("Сначала выберите изделие", 3000); return; }
        QDialog dlg(this);
        dlg.setWindowTitle("Переместить на");
        auto* f = new QFormLayout(&dlg);
        auto* dx = new QDoubleSpinBox;
        auto* dy = new QDoubleSpinBox;
        for (auto* s : {dx, dy}) { s->setRange(-100000, 100000); s->setDecimals(1); s->setSuffix(" мм"); }
        f->addRow("Сдвиг по X (вправо +):", dx);
        f->addRow("Сдвиг по Y (вглубь +):", dy);
        auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        f->addRow(bb);
        connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        dx->setFocus();
        dx->selectAll();
        if (dlg.exec() == QDialog::Accepted) ctl_->moveObjects(ids, dx->value(), dy->value());
    }, "Точный сдвиг выбранного с клавиатуры");
    QAction* aRot = act(edit, "Повернуть на 90°", QKeySequence("R"), [this] { ctl_->rotateObjects(targets(), 90); },
                        "Повернуть выбранное на 90° против часовой стрелки вокруг своего центра");
    act(edit, "Повернуть на −90°", QKeySequence("Shift+R"), [this] { ctl_->rotateObjects(targets(), -90); });
    act(edit, "Повернуть на угол…", QKeySequence("Ctrl+R"), [this] {
        if (targets().empty()) return;
        bool ok = false;
        const double a = QInputDialog::getDouble(this, "Поворот", "Угол, ° (против часовой стрелки):", 45, -360, 360, 1, &ok);
        if (ok) ctl_->rotateObjects(targets(), a);
    });
    QAction* aMirror = act(edit, "Зеркальное исполнение", QKeySequence("Ctrl+M"), [this] { ctl_->mirrorObjects(targets()); },
                           "Отразить изделие по ширине: петли, ящики и присадка — с другой стороны");
    QAction* aDup = act(edit, "Дублировать", QKeySequence("Ctrl+D"), [this] {
        if (ctl_->findPart(selected_.toStdString())) { copyPartDialog(selected_); return; }   // выбрана деталь — копия детали
        const auto ids = ctl_->duplicateObjects(targets());
        if (!ids.empty()) { selectId(Q(ids.front()), true); view_->selectObject(ids.front()); }
    }, "Копия выбранного справа от него");
    act(edit, "Копировать", QKeySequence::Copy, [this] {
        clipAsms_.clear();
        clipObjs_.clear();
        for (const auto& id : targets()) {
            if (const Assembly* a = ctl_->project().assembly(id)) clipAsms_.push_back(*a);
            for (const auto& o : ctl_->project().imported) if (o.id == id) clipObjs_.push_back(o);
        }
        statusBar()->showMessage(QString("Скопировано: %1").arg(clipAsms_.size() + clipObjs_.size()), 3000);
    });
    act(edit, "Вставить", QKeySequence::Paste, [this] {
        const auto ids = ctl_->pasteObjects(clipAsms_, clipObjs_);
        if (!ids.empty()) { selectId(Q(ids.front()), true); view_->selectObject(ids.front()); }
    });
    aDel->setIcon(icon("delete"));

    // Кухня: ряды у стен, модули, стандарты — на общей модели изделий
    QMenu* kit = menuBar()->addMenu("&Кухня");
    act(kit, "Ряд кухни у стены…", QKeySequence(), [this] { kitchenRowDialog(); },
        "Ряд вдоль стены помещения: модули спиной к стене, общая столешница, цоколь и стеновая панель");
    act(kit, "Ряд кухни без помещения", QKeySequence(), [this] {
        const Id id = ctl_->addKitchenRow(-1, 0, {});
        selectId(Q(id), false);
        view_->selectObject(id);
    });
    // «Добавить модуль» строится из библиотеки модулей (общая папка): группы → модули; стандартные — там же
    QMenu* km = kit->addMenu("Добавить модуль");
    connect(km, &QMenu::aboutToShow, this, [this, km] {
        km->clear();
        const auto mods = listModules(modulesDir());
        std::map<std::string, QMenu*> groups;
        for (const auto& m : mods) {
            if (m.mount != ComponentMount::Room && m.mount != ComponentMount::Row) continue;   // ящики, фасады, наполнение — не модули
            QMenu*& g = groups[m.group];
            if (!g) g = km->addMenu(Q(m.group));
            QPixmap pm;
            QAction* a = g->addAction(Q(m.name) + QString("  (%1)").arg(m.W, 0, 'f', 0));
            if (pm.loadFromData(m.preview)) a->setIcon(QIcon(pm));
            a->setToolTip(Q(m.description));
            const QString path = m.path;
            connect(a, &QAction::triggered, this, [this, path] { insertModuleFile(path, 0); });
        }
        if (mods.empty()) km->addAction("Библиотека пуста")->setEnabled(false);
        km->addSeparator();
        km->addAction("Пустой модуль…", this, [this] { emptyModuleDialog(); });
        km->addAction("Библиотека модулей…", this, [this] { moduleLibraryDialog(); });
    });
    act(kit, "Библиотека модулей…", QKeySequence("Ctrl+Shift+L"), [this] { moduleLibraryDialog(); },
        "Свои и стандартные модули и компоненты: вставить в ряд, помещение, нишу, ящик или фасад");
    act(kit, "Пустой модуль…", QKeySequence(), [this] { emptyModuleDialog(); },
        "Корпус без наполнения: соберите своё из ниш и панелей, затем «Сохранить в библиотеку модулей»");
    kit->addSeparator();
    act(kit, "Стандарты кухни…", QKeySequence(), [this] { kitchenStandardsDialog(); },
        "Свои размеры кухни: высота столешницы, глубины, подвес навесных, цоколь — все модули ряда пересчитываются");

    // Библиотека компонентов: любые свои модели из панелей — изделия, модули, короба ящиков, фасады, наполнение ниш
    QMenu* libm = menuBar()->addMenu("&Библиотека");
    act(libm, "Библиотека компонентов…", QKeySequence(), [this] { moduleLibraryDialog(); },
        "Все свои модели: вставить в помещение, ряд, выбранную нишу, ящик или фасад; удалить, переименовать");
    act(libm, "Новый компонент…", QKeySequence("Ctrl+Alt+N"), [this] { newComponentDialog(); },
        "Модель из панелей с нуля: изделие, модуль кухни, короб ящика, фасад, наполнение ниши — затем в библиотеку");
    act(libm, "Сохранить выбранное в библиотеку…", QKeySequence(), [this] {
        QString aid = selected_;
        if (const Part* p = ctl_->findPart(selected_.toStdString())) aid = Q(p->assemblyId);
        saveToModuleLibrary(aid);
    });
    libm->addSeparator();
    act(libm, "Обновить компоненты из библиотеки", QKeySequence(), [this] {
        std::vector<std::string> notes;
        const int n = ctl_->updateComponentsFromLibrary(&notes);
        QString msg = n ? QString("Обновлено компонентов: %1").arg(n) : QString("Компоненты проекта уже как в библиотеке (или взяты не из неё)");
        for (const auto& x : notes) msg += " · " + Q(x);
        statusBar()->showMessage(msg, 10000);
    }, "Исправили ящик или фасад в библиотеке — обновятся все его вставки в этом проекте");
    act(libm, "Открыть папку библиотеки", QKeySequence(), [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(modulesDir())); });

    // Инструменты
    QMenu* tools = menuBar()->addMenu("&Инструменты");
    QAction* aCab = act(tools, "Добавить шкаф", QKeySequence("Ctrl+Shift+N"), [this] {
        const Id id = ctl_->addCabinet();
        selectId(Q(id), false);
        view_->selectObject(id);
    }, "Корпусный шкаф по правилам (параметрический)");
    aCab->setIcon(icon("cabinet"));
    QMenu* roomMenu = tools->addMenu(icon("room"), "Помещение");
    act(roomMenu, "Прямоугольная комната…", QKeySequence(), [this] { addRoomDialog(false); },
        "Комната по внутренним размерам: ширина, длина, высота потолка, толщина стен");
    act(roomMenu, "Г-образная комната…", QKeySequence(), [this] { addRoomDialog(true); });
    QAction* aCheck = act(tools, "Проверить проект", QKeySequence("F7"), [this] { runChecks(); },
        "Пересечения, зазоры, открывание, присадка, ограничения станка, полнота данных");
    actShowOps_ = act(tools, "Показывать присадку (тела с отверстиями)", QKeySequence("Ctrl+H"), [this] {
        ctl_->setShowOperations(actShowOps_->isChecked());
    }, "Точные тела с отверстиями и пазами (булевы операции OCCT) — медленнее");
    actShowOps_->setCheckable(true);
    tools->addSeparator();
    act(tools, "Поиск команд…", QKeySequence("Ctrl+K"), [this] {
        CommandPalette p(findChildren<QAction*>(), this);
        p.move(geometry().center() - QPoint(260, 260));
        p.exec();
    });

    // Материалы, фурнитура, чертежи
    QMenu* mats = menuBar()->addMenu("&Материалы");
    QAction* aMats = act(mats, "Библиотека материалов и правил", QKeySequence("F8"), [this] {
        if (auto* d = findChild<QDockWidget*>("dockLibrary")) { d->show(); d->raise(); }
    });
    act(mats, "Добавить материал", QKeySequence(), [this] {
        Material m;
        m.id = newId();
        m.name = "Новый материал";
        ctl_->setMaterial(m);
    });
    act(mats, "Добавить кромку", QKeySequence(), [this] {
        EdgeBand e;
        e.id = newId();
        e.name = "Новая кромка";
        ctl_->setEdge(e);
    });
    QMenu* hw = menuBar()->addMenu("Ф&урнитура");
    act(hw, "Каталог фурнитуры и крепежа…", QKeySequence("Ctrl+Shift+K"), [this] {
        HardwareCatalogDialog dlg(ctl_, this);
        dlg.exec();
    });
    hw->addSeparator();
    act(hw, "Ведомость фурнитуры (CSV)…", QKeySequence(), [this] { exportHardware(); });
    QMenu* drw = menuBar()->addMenu("&Чертежи");
    act(drw, "Чертёж выбранной детали…", QKeySequence("Ctrl+P"), [this] { showPartDrawing(selected_); });
    act(drw, "Сборочный чертёж изделия…", QKeySequence("Ctrl+Shift+P"), [this] { showAssemblyDrawing(selected_); });
    act(drw, "Все чертежи проекта…", QKeySequence(), [this] { showAssemblyDrawing(QString()); });
    drw->addSeparator();
    act(drw, "Спецификация деталей (CSV)…", QKeySequence("Ctrl+E"), [this] { exportSpecification(); });

    // Шаблоны изделий
    QMenu* tpl = menuBar()->addMenu("Ш&аблоны");
    act(tpl, "Вставить из библиотеки…", QKeySequence("Ctrl+T"), [this] { templateLibrary(); });
    act(tpl, "Сохранить изделие как шаблон…", QKeySequence("Ctrl+Alt+T"), [this] {
        QString id = selected_;
        if (const Part* p = ctl_->findPart(id.toStdString())) id = Q(p->assemblyId);
        if (!ctl_->project().assembly(id.toStdString()) && ctl_->project().assemblies.size() == 1) id = Q(ctl_->project().assemblies[0].id);
        saveAsTemplate(id);
    });
    tpl->addSeparator();
    act(tpl, "Папка шаблонов…", QKeySequence(), [this] {
        const QString cur = QSettings().value("templates/dir", defaultTemplatesDir()).toString();
        const QString d = QFileDialog::getExistingDirectory(this, "Папка шаблонов (например, общая сетевая папка цеха)", cur);
        if (!d.isEmpty()) {
            QSettings().setValue("templates/dir", d);
            statusBar()->showMessage("Папка шаблонов: " + d, 6000);
        }
    });
    act(tpl, "Открыть папку шаблонов", QKeySequence(), [this] {
        const QString d = QSettings().value("templates/dir", defaultTemplatesDir()).toString();
        QDir().mkpath(d);
        QDesktopServices::openUrl(QUrl::fromLocalFile(d));
    });

    // Рендер
    QMenu* rnd = menuBar()->addMenu("&Рендер");
    modeGroup_ = new QActionGroup(this);
    act2D_ = act(rnd, "Режим 2D — план", QKeySequence("Ctrl+1"), [this] { setMode(WorkMode::Plan2D); });
    act3D_ = act(rnd, "Режим 3D — конструирование", QKeySequence("Ctrl+2"), [this] { setMode(WorkMode::Model3D); });
    actRender_ = act(rnd, "Режим Render — материалы, свет, камеры", QKeySequence("Ctrl+3"), [this] { setMode(WorkMode::Render); });
    for (QAction* a : {act2D_, act3D_, actRender_}) { a->setCheckable(true); modeGroup_->addAction(a); }
    act3D_->setChecked(true);
    rnd->addSeparator();
    QAction* aShot = act(rnd, "Сохранить изображение…", QKeySequence("Ctrl+Shift+R"), [this] { exportImage(); });
    act(rnd, "Сохранить ракурс камеры…", QKeySequence("Ctrl+Shift+C"), [this] { saveCamera(); });
    camerasMenu_ = rnd->addMenu("Камеры");
    connect(camerasMenu_, &QMenu::aboutToShow, this, [this] {
        camerasMenu_->clear();
        const auto& cams = ctl_->project().cameras;
        for (size_t i = 0; i < cams.size(); ++i)
            camerasMenu_->addAction(Q(cams[i].name), this, [this, i] { view_->applyCamera(ctl_->project().cameras[i]); });
        if (cams.empty()) camerasMenu_->addAction("нет сохранённых камер")->setEnabled(false);
    });

    // Экспорт
    QMenu* exp = menuBar()->addMenu("&Экспорт");
    for (ExportFormat f : {ExportFormat::STEP, ExportFormat::IGES, ExportFormat::STL, ExportFormat::OBJ, ExportFormat::GLTF,
                           ExportFormat::GLB, ExportFormat::BREP})
        act(exp, QString("Геометрия %1…").arg(exportFormatName(f)), QKeySequence(), [this, f] { exportGeometry(f); });
    exp->addSeparator();
    act(exp, "Спецификация деталей (CSV)…", QKeySequence(), [this] { exportSpecification(); });
    act(exp, "Ведомость фурнитуры (CSV)…", QKeySequence(), [this] { exportHardware(); });
    act(exp, "Расход кромки (CSV)…", QKeySequence(), [this] {
        const QString p = QFileDialog::getSaveFileName(this, "Расход кромки", QSettings().value("lastDir").toString() + "/Расход кромки.csv",
                                                       "CSV (*.csv)");
        if (p.isEmpty()) return;
        if (writeText(this, p, edgeConsumptionCsv(ctl_->project(), ctl_->generated()))) {
            ctl_->markDocumentIssued("Расход кромки");
            statusBar()->showMessage("Расход кромки сохранён: " + p, 5000);
        }
    });
    act(exp, "Изображение (PNG, JPG, TIFF)…", QKeySequence(), [this] { exportImage(); });

    // Вид
    QMenu* vw = menuBar()->addMenu("&Вид");
    QAction* aFit = act(vw, "Показать всё", QKeySequence("F"), [this] { view_->fitAll(); });
    QAction* aFocus = act(vw, "Фокус на выбранном", QKeySequence("Shift+F"), [this] { view_->focusSelection(); });
    QMenu* std = vw->addMenu("Стандартные виды");
    viewGroup_ = new QActionGroup(this);
    viewGroup_->setExclusionPolicy(QActionGroup::ExclusionPolicy::ExclusiveOptional);
    struct V { const char* n; V3d_TypeOfOrientation o; const char* k; const char* ic; };
    for (const V& v : {V{"Спереди", V3d_Yneg, "Ctrl+Alt+1", "view_front"}, V{"Сзади", V3d_Ypos, "Ctrl+Alt+2", "view_back"},
                       V{"Слева", V3d_Xneg, "Ctrl+Alt+3", "view_left"}, V{"Справа", V3d_Xpos, "Ctrl+Alt+4", "view_right"},
                       V{"Сверху", V3d_Zpos, "Ctrl+Alt+5", "view_top"}, V{"Аксонометрия", V3d_XposYnegZpos, "Ctrl+Alt+0", "view_iso"}}) {
        QAction* a = act(std, v.n, QKeySequence(v.k), [this, o = v.o] { view_->setStandardView(o); },
                         QString("Вид %1 (%2)").arg(QString(v.n).toLower(), v.k));
        a->setIcon(icon(v.ic));
        a->setCheckable(true);
        viewGroup_->addAction(a);
        viewActions_ << a;
    }
    connect(view_, &OcctView::standardViewLeft, this, [this] {
        if (QAction* c = viewGroup_->checkedAction()) c->setChecked(false);
    });
    QSettings st0;
    gridStep_ = st0.value("snap/gridStep", 10.0).toDouble();
    actSnap_ = act(vw, "Привязки к изделиям", QKeySequence("F3"), [this] {
        QSettings().setValue("snap/objects", actSnap_->isChecked());
        updateSnapButtons();
    }, "Вплотную, по краю, по центру других изделий при перемещении (Alt при перетаскивании — временно выключить)");
    actSnap_->setCheckable(true);
    actSnap_->setChecked(st0.value("snap/objects", true).toBool());
    actGrid_ = act(vw, "Привязка к сетке", QKeySequence("F9"), [this] {
        QSettings().setValue("snap/grid", actGrid_->isChecked());
        updateSnapButtons();
    }, "Край изделия встаёт на узел сетки (шаг — в меню кнопки в строке состояния)");
    actGrid_->setCheckable(true);
    actGrid_->setChecked(st0.value("snap/grid", false).toBool());
    act(vw, "Скрыть выбранное\tH", QKeySequence(), [this] { hideSelection(); },
        "Скрыть выбранные детали (внутри изделия) или изделия целиком — чтобы добраться до внутренних");
    act(vw, "Показать только выбранное\tShift+H", QKeySequence(), [this] { isolateSelection(); },
        "Изоляция: остальное временно скрыто; вернуть — Ctrl+Shift+H");
    act(vw, "Показать все скрытые", QKeySequence("Ctrl+Shift+H"), [this] {
        if (ctl_->showAllHidden() == 0) statusBar()->showMessage("Скрытых объектов нет", 3000);
    }, "Вернуть видимость всем скрытым изделиям, деталям и объектам, снять изоляцию");
    QAction* aWalls = act(vw, "Стены полупрозрачные", QKeySequence("Ctrl+Shift+W"), [this] {},
                          "В режимах 2D и 3D стены помещения полупрозрачные — видно мебель; в рендере всегда сплошные");
    aWalls->setCheckable(true);
    aWalls->setChecked(QSettings().value("ui/wallsXray", true).toBool());
    aWalls->setIcon(icon("walls"));
    view_->setWallsTransparent(aWalls->isChecked());
    connect(aWalls, &QAction::toggled, this, [this](bool on) {
        view_->setWallsTransparent(on);
        QSettings().setValue("ui/wallsXray", on);
    });
    // Доступ к внутренним деталям
    QAction* aOuter = act(vw, "Прозрачные внешние", QKeySequence("X"), [] {},
                          "Бока, крыша, дно, задняя стенка и фасады полупрозрачные и не выбираются — щелчок попадает в полки за ними (X)");
    aOuter->setCheckable(true);
    connect(aOuter, &QAction::toggled, this, [this](bool on) {
        view_->setOuterXray(on);
        statusBar()->showMessage(on ? "Внешние детали прозрачные — щёлкайте по полкам и внутренним деталям (X — выключить)"
                                    : "Внешние детали снова обычные", 4000);
    });
    {
        // Сечение: панель внизу окна — ось, положение (ползунок и мм), сторона
        auto* bar = new QToolBar("Сечение", this);
        bar->setObjectName("barSection");
        bar->setMovable(false);
        addToolBar(Qt::BottomToolBarArea, bar);
        bar->hide();
        bar->addWidget(new QLabel("  Сечение: "));
        auto* axis = new QComboBox;
        axis->addItems({"по ширине (X)", "по глубине (Y)", "по высоте (Z)"});
        axis->setCurrentIndex(1);
        bar->addWidget(axis);
        auto* slider = new QSlider(Qt::Horizontal);
        slider->setMinimumWidth(320);
        slider->setRange(0, 1000);
        bar->addWidget(slider);
        auto* pos = new QDoubleSpinBox;
        pos->setRange(-100000, 100000);
        pos->setDecimals(0);
        pos->setSuffix(" мм");
        pos->setToolTip("Положение плоскости сечения (мировые координаты), можно ввести число");
        bar->addWidget(pos);
        auto* flip = new QCheckBox("Другая сторона");
        bar->addWidget(flip);
        auto range = [this, axis](double& lo, double& hi) {
            if (!view_->sceneRange(axis->currentIndex(), lo, hi)) { lo = 0; hi = 1000; }
        };
        auto apply = [this, bar, axis, pos, flip] { view_->setSection(bar->isVisible(), axis->currentIndex(), pos->value(), flip->isChecked()); };
        connect(slider, &QSlider::valueChanged, this, [range, pos](int v) {
            double lo, hi;
            range(lo, hi);
            QSignalBlocker b(pos);
            pos->setValue(lo + (hi - lo) * v / 1000.0);
        });
        connect(slider, &QSlider::valueChanged, this, apply);
        connect(pos, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [range, slider, apply](double v) {
            double lo, hi;
            range(lo, hi);
            QSignalBlocker b(slider);
            slider->setValue(hi > lo ? int(std::lround((v - lo) / (hi - lo) * 1000)) : 0);
            apply();
        });
        connect(flip, &QCheckBox::toggled, this, apply);
        connect(axis, qOverload<int>(&QComboBox::currentIndexChanged), this, [slider, apply] {
            slider->setValue(500);
            emit slider->valueChanged(500);
            apply();
        });
        QAction* aSec = act(vw, "Сечение", QKeySequence("Shift+X"), [] {},
                            "Секущая плоскость через изделия: видно полки и внутренние детали; срез закрашен (Shift+X)");
        aSec->setCheckable(true);
        bar->addAction(aSec);
        connect(aSec, &QAction::toggled, this, [this, bar, slider, apply](bool on) {
            bar->setVisible(on);
            if (on) {
                slider->setValue(500);
                emit slider->valueChanged(500);
            }
            apply();
            statusBar()->showMessage(on ? "Сечение: двигайте ползунок или введите положение в мм (Shift+X — выключить)" : "Сечение выключено", 4000);
        });
    }
    QAction* aNear = act(vw, "Скрывать ближние стены", QKeySequence(), [this] {},
                         "Стены между камерой и комнатой скрываются автоматически («кукольный домик»)");
    aNear->setCheckable(true);
    aNear->setChecked(QSettings().value("ui/hideNearWalls", true).toBool());
    view_->setHideNearWalls(aNear->isChecked());
    connect(aNear, &QAction::toggled, this, [this](bool on) {
        view_->setHideNearWalls(on);
        QSettings().setValue("ui/hideNearWalls", on);
    });
    QAction* persp = act(vw, "Перспектива", QKeySequence("P"), [this] {});
    persp->setCheckable(true);
    connect(persp, &QAction::toggled, view_, &OcctView::setPerspective);
    vw->addSeparator();
    actDark_ = act(vw, "Тёмная тема", QKeySequence("Ctrl+Shift+T"), [this] {
        const bool d = actDark_->isChecked();
        applyTheme(*qApp, d);
        view_->setDarkBackground(d);
        QSettings().setValue("ui/dark", d);
    });
    actDark_->setCheckable(true);
    actDark_->setChecked(QSettings().value("ui/dark", true).toBool());
    view_->setDarkBackground(actDark_->isChecked());
    QMenu* panels = vw->addMenu("Панели");
    for (QDockWidget* d : findChildren<QDockWidget*>()) panels->addAction(d->toggleViewAction());
    act(vw, "Сохранить рабочее пространство", QKeySequence(), [this] {
        QSettings().setValue("ui/workspace", saveState());
        statusBar()->showMessage("Рабочее пространство сохранено", 3000);
    });
    act(vw, "Загрузить рабочее пространство", QKeySequence(), [this] {
        restoreState(QSettings().value("ui/workspace").toByteArray());
    });

    // Справка
    QMenu* help = menuBar()->addMenu("Сп&равка");
    act(help, "Замер производительности просмотра", QKeySequence(), [this] { showPerformance(); });
    act(help, "О программе", QKeySequence(), [this] { showAbout(); });

    // Панели инструментов: крупные иконки с подписями, по группам
    for (auto [a, ic, t] : {std::tuple<QAction*, const char*, const char*>{aImport, "import", "Импорт"},
                            {aCheck, "check", "Проверка"}, {aMats, "materials", "Материалы"},
                            {aFit, "fit", "Показать всё"}, {aFocus, "focus", "Фокус"}, {aShot, "image", "Снимок"},
                            {actShowOps_, "holes", "Присадка"}, {act2D_, "plan2d", "2D"}, {act3D_, "model3d", "3D"},
                            {actRender_, "render", "Рендер"}}) {
        a->setIcon(icon(ic));
        a->setIconText(t);
    }
    aNew->setIconText("Новый");
    aOpen->setIconText("Открыть");
    aSave->setIconText("Сохранить");
    actUndo_->setIconText("Отменить");
    actRedo_->setIconText("Повторить");
    aDel->setIconText("Удалить");
    aRot->setIcon(icon("rotate"));
    aRot->setIconText("Повернуть");
    aMirror->setIcon(icon("mirror"));
    aMirror->setIconText("Зеркало");
    aDup->setIcon(icon("copy"));
    aDup->setIconText("Копия");
    aCab->setIconText("Шкаф");
    auto bar = [this](const char* name, const char* obj) {
        QToolBar* t = addToolBar(name);
        t->setObjectName(obj);
        t->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        t->setIconSize(QSize(28, 28));
        t->setMovable(true);
        return t;
    };
    QToolBar* tbFile = bar("Файл и правка", "tbFile");
    for (QAction* a : {aNew, aOpen, aSave}) tbFile->addAction(a);
    tbFile->addSeparator();
    for (QAction* a : {actUndo_, actRedo_, aDel}) tbFile->addAction(a);
    // Режим выбора: изделие целиком или деталь первым щелчком (F4 — переключить)
    QToolBar* tbSel = bar("Выбор", "tbSelect");
    {
        auto* grp = new QActionGroup(this);
        grp->setExclusive(true);
        QAction* selAsm = new QAction(icon("assembly"), "Изделие", grp);
        QAction* selPart = new QAction(icon("part"), "Деталь", grp);
        selAsm->setCheckable(true);
        selPart->setCheckable(true);
        selAsm->setToolTip("Выбор изделия: щелчок выбирает шкаф целиком (двойной щелчок — деталь). F4 — переключить");
        selPart->setToolTip("Выбор детали: щелчок сразу выбирает деталь (её свойства, присадка, перетаскивание). F4 — переключить");
        const bool part = QSettings().value("ui/selectParts", false).toBool();
        (part ? selPart : selAsm)->setChecked(true);
        view_->setPartSelectMode(part);
        auto apply = [this, selPart] {
            const bool on = selPart->isChecked();
            view_->setPartSelectMode(on);
            QSettings().setValue("ui/selectParts", on);
            statusBar()->showMessage(on ? "Выбор: деталь — щелчок сразу выбирает деталь" : "Выбор: изделие — щелчок выбирает изделие целиком", 4000);
        };
        connect(selAsm, &QAction::toggled, this, apply);
        connect(selPart, &QAction::toggled, this, apply);
        auto* toggle = new QAction("Переключить выбор: изделие / деталь", this);
        toggle->setShortcut(QKeySequence("F4"));
        connect(toggle, &QAction::triggered, this, [selAsm, selPart] { (selPart->isChecked() ? selAsm : selPart)->setChecked(true); });
        addAction(toggle);
        edit->addSeparator();
        edit->addAction(selAsm);
        edit->addAction(selPart);
        edit->addAction(toggle);
        tbSel->addAction(selAsm);
        tbSel->addAction(selPart);
    }
    QToolBar* tbEdit = bar("Изделие", "tbEdit");
    for (QAction* a : {aRot, aMirror, aDup}) tbEdit->addAction(a);
    // Рисование деталей мышью — проектирование с нуля
    {
        QToolBar* tbDraw = bar("Рисование", "tbDraw");
        QAction* aNewItem = new QAction(icon("new_item"), "Новое изделие с нуля", this);
        aNewItem->setIconText("Новое");
        aNewItem->setShortcut(QKeySequence("Ctrl+Shift+E"));
        aNewItem->setToolTip("Пустое изделие: рисуйте панели мышью (Ctrl+Shift+E)");
        actDrawPanel_ = new QAction(icon("draw_panel"), "Нарисовать панель", this);
        actDrawPanel_->setIconText("Панель");
        actDrawPanel_->setShortcut(QKeySequence("D"));
        actDrawPanel_->setToolTip("Панель по двум углам (D): щелчок — первый угол на полу или на детали, щелчок — второй. "
                                  "Размер можно ввести числом, Tab — другой размер");
        actDrawOpening_ = new QAction(icon("draw_opening"), "Панель в проём", this);
        actDrawOpening_->setIconText("В проём");
        actDrawOpening_->setShortcut(QKeySequence("G"));
        actDrawOpening_->setToolTip("Панель в проём (G): наведите между деталями — панель впишется между ними, щелчок — поставить");
        for (QAction* a : {actDrawPanel_, actDrawOpening_}) a->setCheckable(true);
        auto* og = new QActionGroup(this);
        og->setExclusive(true);
        const char* oi[3] = {"orient_h", "orient_v", "orient_f"};
        const char* on[3] = {"Гориз.", "Верт.", "Фронт."};
        const char* ot[3] = {"Горизонтальная — полка, дно, крыша (1)", "Вертикальная — бок, стойка, перегородка (2)",
                             "Фронтальная — задняя стенка, фасад, царга (3)"};
        const PanelOrient om[3] = {PanelOrient::Horizontal, PanelOrient::Vertical, PanelOrient::Frontal};
        for (int i = 0; i < 3; ++i) {
            actOrient_[i] = new QAction(icon(oi[i]), on[i], og);
            actOrient_[i]->setCheckable(true);
            actOrient_[i]->setToolTip(ot[i]);
            const PanelOrient o = om[i];
            connect(actOrient_[i], &QAction::triggered, this, [this, o] {
                if (view_->drawTool() != OcctView::DrawTool::None) view_->setDrawTool(view_->drawTool(), o, 0);
            });
        }
        actOrient_[0]->setChecked(true);
        connect(actDrawPanel_, &QAction::triggered, this, [this](bool on) { startDraw(on ? 1 : 0); });
        connect(actDrawOpening_, &QAction::triggered, this, [this](bool on) { startDraw(on ? 2 : 0); });
        connect(aNewItem, &QAction::triggered, this, [this] {
            const Id id = ctl_->newEmptyAssemblyCmd();
            selectId(Q(id), false);
            drawTarget_ = Q(id);
            startDraw(1);
        });
        connect(view_, &OcctView::drawToolChanged, this, [this](int tool, int orient) {
            actDrawPanel_->setChecked(tool == 1);
            actDrawOpening_->setChecked(tool == 2);
            const int idx = orient == int(PanelOrient::Horizontal) ? 0 : orient == int(PanelOrient::Vertical) ? 1 : 2;
            actOrient_[idx]->setChecked(true);
        });
        connect(view_, &OcctView::panelDrawn, this, [this](int o, double x0, double y0, double z0, double x1, double y1, double z1) {
            const double lo[3] = {x0, y0, z0}, hi[3] = {x1, y1, z1};
            if (drawTarget_.isEmpty()) {   // приёмник не выбран — изделие, в габарите которого стоит панель
                gp_Pnt c((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2);
                for (const auto& a : ctl_->project().assemblies) {
                    if (a.type == AssemblyType::KitchenRow) continue;
                    gp_Pnt l = c;
                    l.Transform(assemblyTrsf(a.placement).Inverted());
                    const double W = a.params.get("W"), D = a.params.get("D"), H = a.params.get("H");
                    if (l.X() >= -1 && l.X() <= W + 1 && l.Y() >= -1 && l.Y() <= D + 1 && l.Z() >= -1 && l.Z() <= H + 1) { drawTarget_ = Q(a.id); break; }
                }
            }
            const auto [aid, pid] = ctl_->drawPanelCmd(drawTarget_.toStdString(), PanelOrient(o), lo, hi);
            if (aid.empty()) return;
            const bool fresh = drawTarget_ != Q(aid);
            drawTarget_ = Q(aid);
            view_->setDrawScope(drawTarget_);
            view_->setDrawThickness(ctl_->drawThickness(aid));
            const Assembly* a = ctl_->project().assembly(aid);
            statusBar()->showMessage(QString("%1«%2»: панель добавлена. Рисуйте дальше · Esc — выход · деталь правится как обычно (Tab — размеры, ручки, «Форма…»)")
                                         .arg(fresh ? "Новое изделие " : "", a ? Q(a->name) : QString()), 6000);
        });
        QAction* aUnder = new QAction(icon("image"), "Подложки (фото, эскиз)…", this);
        aUnder->setIconText("Подложка");
        aUnder->setToolTip("Фото или эскиз заказчика на пол или стену — обводить панелями, калибровать по двум точкам");
        connect(aUnder, &QAction::triggered, this, [this] {
            if (!underlayDlg_) underlayDlg_ = new UnderlayDialog(ctl_, view_, this);
            underlayDlg_->refresh();
            underlayDlg_->show();
            underlayDlg_->raise();
        });
        tbDraw->addAction(aUnder);
        tools->addAction(aUnder);
        tbDraw->addAction(aNewItem);
        tbDraw->addSeparator();
        tbDraw->addAction(actDrawPanel_);
        tbDraw->addAction(actDrawOpening_);
        tbDraw->addSeparator();
        for (QAction* a : actOrient_) tbDraw->addAction(a);
        // меню у курсора: S — кольцо команд вокруг курсора (как «коробка команд»)
        QAction* aRadial = new QAction("Меню у курсора", this);
        aRadial->setShortcut(QKeySequence("S"));
        aRadial->setToolTip("Кольцо команд у курсора (S): щелчок по сектору или мазок к нему с отпусканием S");
        connect(aRadial, &QAction::triggered, this, &MainWindow::showRadialMenu);
        addAction(aRadial);
        tools->addSeparator();
        tools->addAction(aRadial);
        tools->addAction(aNewItem);
        tools->addAction(actDrawPanel_);
        tools->addAction(actDrawOpening_);
    }
    QToolBar* tbBuild = bar("Построение", "tbBuild");
    tbBuild->addAction(aCab);
    auto* roomBtn = new QToolButton;
    roomBtn->setIcon(icon("room"));
    roomBtn->setText("Комната");
    roomBtn->setToolTip("Помещение: прямоугольная или Г-образная комната");
    roomBtn->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    roomBtn->setPopupMode(QToolButton::InstantPopup);
    roomBtn->setMenu(roomMenu);
    tbBuild->addWidget(roomBtn);
    for (QAction* a : {aImport, actShowOps_, aCheck}) tbBuild->addAction(a);
    tbBuild->addSeparator();
    for (QAction* a : {act2D_, act3D_, actRender_}) tbBuild->addAction(a);
    QToolBar* tbView = bar("Вид и данные", "tbView");
    for (QAction* a : {aFit, aFocus}) tbView->addAction(a);
    tbView->addSeparator();
    tbView->addAction(aMats);
    auto* expBtn = new QToolButton;
    expBtn->setIcon(icon("export"));
    expBtn->setText("Экспорт");
    expBtn->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    expBtn->setPopupMode(QToolButton::InstantPopup);
    expBtn->setMenu(exp);
    tbView->addWidget(expBtn);
    tbView->addAction(aShot);
    addToolBarBreak();

    // Вид отображения (как панель видов в Базисе): каркас, тонированный, с рёбрами, скрытые линии, рентген, оси, сетка
    QToolBar* tbStyle = bar("Вид отображения", "tbStyle");
    tbStyle->setToolButtonStyle(Qt::ToolButtonIconOnly);
    tbStyle->setIconSize(QSize(24, 24));
    for (QAction* a : viewActions_) tbStyle->addAction(a);  // виды: спереди, сзади, слева, справа, сверху, аксонометрия
    tbStyle->addSeparator();
    auto* styleGroup = new QActionGroup(this);
    QMenu* styleMenu = vw->addMenu("Вид отображения");
    const int savedStyle = QSettings().value("ui/displayStyle", int(DisplayStyle::ShadedEdges)).toInt();
    struct St { DisplayStyle s; const char* ic; const char* name; const char* key; };
    for (const St& v : {St{DisplayStyle::Wireframe, "style_wire", "Каркас", "Alt+1"},
                        St{DisplayStyle::Shaded, "style_shaded", "Тонированный", "Alt+2"},
                        St{DisplayStyle::ShadedEdges, "style_edges", "Тонированный с рёбрами", "Alt+3"},
                        St{DisplayStyle::HiddenLines, "style_hidden", "Без невидимых линий (чертёжный)", "Alt+4"},
                        St{DisplayStyle::XRay, "style_xray", "Полупрозрачный (рентген)", "Alt+5"}}) {
        QAction* a = styleMenu->addAction(icon(v.ic), v.name);
        a->setShortcut(QKeySequence(v.key));
        a->setToolTip(QString("%1 (%2)").arg(v.name, v.key));
        a->setCheckable(true);
        a->setChecked(int(v.s) == savedStyle);
        styleGroup->addAction(a);
        tbStyle->addAction(a);
        connect(a, &QAction::triggered, this, [this, s = v.s] {
            if (actRender_->isChecked()) setMode(WorkMode::Model3D);  // виды отображения — рабочие, рендер — «фото»
            view_->setDisplayStyle(s);
            QSettings().setValue("ui/displayStyle", int(s));
        });
    }
    view_->setDisplayStyle(DisplayStyle(savedStyle));
    tbStyle->addSeparator();
    QAction* aAxes = styleMenu->addAction(icon("axes"), "Система координат");
    aAxes->setCheckable(true);
    aAxes->setChecked(QSettings().value("ui/axes", true).toBool());
    aAxes->setToolTip("Показать/скрыть оси координат");
    connect(aAxes, &QAction::toggled, this, [this](bool on) {
        view_->setAxesVisible(on);
        QSettings().setValue("ui/axes", on);
    });
    view_->setAxesVisible(aAxes->isChecked());
    tbStyle->addAction(aAxes);
    actGrid_->setIcon(icon("grid"));
    tbStyle->addAction(actGrid_);

    // Вспомогательные линии (как в Базисе): строятся в плоскости текущего вида
    tbStyle->addSeparator();
    QMenu* gmenu = vw->addMenu("Вспомогательные линии");
    guideGroup_ = new QActionGroup(this);
    guideGroup_->setExclusionPolicy(QActionGroup::ExclusionPolicy::ExclusiveOptional);
    struct Gt { GuideTool t; const char* ic; const char* name; const char* tip; };
    for (const Gt& g : {Gt{GuideTool::Horizontal, "guide_h", "Горизонтальная линия", "Через точку щелчка или по координате (набрать число и Enter)"},
                        Gt{GuideTool::Vertical, "guide_v", "Вертикальная линия", "Через точку щелчка или по координате (набрать число и Enter)"},
                        Gt{GuideTool::Parallel, "guide_par", "Параллельная со смещением", "Щёлкните по линии или по изделию (берётся ближайший край), затем смещение"},
                        Gt{GuideTool::Angled, "guide_ang", "Линия под углом", "Щёлкните точку, затем угол к горизонтали"}}) {
        QAction* a = gmenu->addAction(icon(g.ic), g.name);
        a->setCheckable(true);
        a->setToolTip(QString("%1 — %2. Строится в плоскости текущего вида; Esc — выход").arg(g.name, g.tip));
        guideGroup_->addAction(a);
        tbStyle->addAction(a);
        connect(a, &QAction::toggled, this, [this, t = g.t](bool on) {
            if (on) { view_->setGuideTool(t); view_->setFocus(); }
            else if (view_->guideTool() == t) view_->setGuideTool(GuideTool::None);
        });
    }
    connect(view_, &OcctView::guideToolEnded, this, [this] {
        if (QAction* c = guideGroup_->checkedAction()) c->setChecked(false);
    });
    QAction* aGShow = gmenu->addAction(icon("guide_show"), "Показывать вспомогательные линии");
    aGShow->setCheckable(true);
    aGShow->setChecked(true);
    aGShow->setToolTip("Показать/скрыть вспомогательные линии (скрытые не участвуют в привязке)");
    connect(aGShow, &QAction::toggled, view_, &OcctView::setGuidesVisible);
    tbStyle->addAction(aGShow);
    QAction* aGClear = gmenu->addAction(icon("guide_clear"), "Удалить все вспомогательные линии");
    aGClear->setToolTip("Удалить все вспомогательные линии (Ctrl+Z — вернуть)");
    connect(aGClear, &QAction::triggered, this, [this] { ctl_->clearGuides(); });
    tbStyle->addAction(aGClear);
    connect(view_, &OcctView::guidePicked, this, &MainWindow::onGuidePicked);
    connect(view_, &OcctView::guideTyped, this, &MainWindow::onGuideTyped);
    {  // Esc в дереве — тот же шаг назад, что и в 3D
        auto* esc = new QShortcut(QKeySequence(Qt::Key_Escape), tree_, nullptr, nullptr, Qt::WidgetWithChildrenShortcut);
        connect(esc, &QShortcut::activated, view_, [this] { view_->stepBackSelection(); });
    }
    connect(view_, &OcctView::guideMoved, this, [this](const QString& id, double dx, double dy, double dz) {
        ctl_->moveGuide(id.toStdString(), dx, dy, dz);
    });

    // Линейка и закреплённые размеры
    tbStyle->addSeparator();
    QAction* aRuler = act(vw, "Линейка (измерить расстояние)", QKeySequence("L"), [] {});
    aRuler->setIcon(icon("dimension"));
    aRuler->setCheckable(true);
    aRuler->setToolTip("Линейка (L): два щелчка — расстояние; притягивается к углам, серединам рёбер и центрам граней деталей. "
                       "X/Y/Z — только по оси, Enter — закрепить размер в модели, Esc — выход");
    tbStyle->addAction(aRuler);
    // Позиционирование «точка к точке» (как сопряжение в Fusion 360 / Inventor)
    QAction* aMate = act(edit, "Позиционировать деталь (точка к точке)", QKeySequence("J"), [] {});
    aMate->setIcon(icon("move"));
    aMate->setCheckable(true);
    aMate->setToolTip("Позиционировать (J): щелчок — точка детали, которую ставим; щелчок — точка другой детали того же изделия; "
                      "затем смещение в мм. Связь сохраняется: цель сдвинулась — деталь едет следом");
    tbStyle->addAction(aMate);
    connect(aRuler, &QAction::toggled, this, [this, aMate](bool on) {
        if (on && view_->guideTool() != GuideTool::None)
            if (QAction* c = guideGroup_->checkedAction()) c->setChecked(false);
        if (on && aMate->isChecked()) { QSignalBlocker b(aMate); aMate->setChecked(false); }
        if (on || (view_->rulerMode() && !view_->mateMode())) view_->setRulerMode(on);
        if (on) view_->setFocus();
    });
    connect(aMate, &QAction::toggled, this, [this, aRuler](bool on) {
        if (on && view_->guideTool() != GuideTool::None)
            if (QAction* c = guideGroup_->checkedAction()) c->setChecked(false);
        if (on && aRuler->isChecked()) { QSignalBlocker b(aRuler); aRuler->setChecked(false); }
        if (on || view_->mateMode()) view_->setMateMode(on);
        if (on) view_->setFocus();
    });
    connect(view_, &OcctView::rulerEnded, this, [aRuler] { QSignalBlocker b(aRuler); aRuler->setChecked(false); });
    connect(view_, &OcctView::mateEnded, this, [aMate] { QSignalBlocker b(aMate); aMate->setChecked(false); });
    connect(view_, &OcctView::matePicked, this, [this](const DimPick& a, const DimPick& b) { mateDialog(a, b); });

    // Анимация фасадов: двери открываются на петлях, ящики выдвигаются
    QAction* aFronts = act(vw, "Открыть фасады (анимация)", QKeySequence("O"), [] {});
    aFronts->setIcon(icon("cabinet"));
    aFronts->setCheckable(true);
    aFronts->setToolTip("Открыть/закрыть фасады (O): двери поворачиваются на петлях, ящики выдвигаются");
    tbStyle->addAction(aFronts);
    connect(aFronts, &QAction::toggled, this, [this](bool on) {
        updateFrontAnims();
        view_->setFrontsOpen(on);
        statusBar()->showMessage(on ? "Фасады открыты (O — закрыть)" : "Фасады закрыты", 2500);
    });
    connect(ctl_, &SceneController::shapesReady, this, [this] { updateFrontAnims(); });

    // Кромка в 3D: цветные полоски на кромлёных торцах (цвет — декор кромки)
    QAction* aEdges = act(vw, "Кромка в 3D", QKeySequence("Shift+E"), [] {});
    aEdges->setCheckable(true);
    aEdges->setToolTip("Показывать кромку на торцах деталей цветом её декора (Shift+E)");
    connect(aEdges, &QAction::toggled, this, [this](bool on) {
        showEdges_ = on;
        updateEdgeStrips();
        statusBar()->showMessage(on ? "Кромка показана на торцах деталей" : "Кромка скрыта", 2500);
    });
    connect(ctl_, &SceneController::shapesReady, this, [this] { updateEdgeStrips(); });

    // Режим «Ниши»: работа с нишами прямо в 3D — те же команды, что в панели свойств
    QAction* aZones = act(vw, "Ниши (работа с нишами в 3D)", QKeySequence("N"), [] {});
    aZones->setIcon(icon("assembly"));
    aZones->setCheckable(true);
    aZones->setToolTip("Ниши (N): фасады прозрачные; наведите — ниша подсветится; щелчок — выбрать (свойства → «Ниши и фасады»); "
                       "правый щелчок — действия; V / H — стойка / полка в точке курсора");
    tbStyle->addAction(aZones);
    connect(aZones, &QAction::toggled, this, [this](bool on) {
        updateZoneViews();
        view_->setZoneMode(on);
        if (on) view_->setFocus();
    });
    connect(ctl_, &SceneController::shapesReady, this, [this] { updateZoneViews(); });
    connect(view_, &OcctView::zonePicked, this, [this](const QString& asmId, const QString& zoneId, bool add) {
        props_->setZone(asmId, zoneId, add);
        if (add) statusBar()->showMessage(QString("Выбрано ниш: %1 — «▭ Дверь» в свойствах повесит один фасад на все").arg(props_->zoneCount()), 4000);
        view_->setSelectedZone(asmId, zoneId);
        if (selected_ != asmId) view_->selectObject(asmId.toStdString());
        selected_ = asmId;
        props_->showObject(asmId);
    });
    connect(props_, &PropertyPanel::zoneSelected, this, [this](const QString& asmId, const QString& zoneId) {
        zoneSelAsm_ = asmId;
        zoneSelId_ = zoneId;
        view_->setSelectedZone(asmId, zoneId);
    });
    connect(view_, &OcctView::partResized, this, [this](const QString& partId, int axis, double lo, double hi) {
        QTimer::singleShot(0, this, [=] { ctl_->resizePartCmd(partId.toStdString(), axis, lo, hi); });
    });
    connect(props_, &PropertyPanel::libraryPickRequested, this, [this](int mount, const QString& asmId, const QString& target) {
        QTimer::singleShot(0, this, [=] { moduleLibraryDialog(mount, asmId, target); });
    });
    connect(props_, &PropertyPanel::saveToLibraryRequested, this, [this](const QString& asmId) {
        QTimer::singleShot(0, this, [=] { saveToModuleLibrary(asmId); });
    });
    connect(view_, &OcctView::zoneMenuRequested, this, &MainWindow::zoneMenu);
    connect(view_, &OcctView::zoneInsertRequested, this, &MainWindow::insertPanelAt);
    connect(view_, &OcctView::dimPicked, this, [this](const DimPick& a, const DimPick& b, int axis) {
        auto anc = [](const DimPick& p) {
            DimAnchor x;
            x.partId = p.partId.toStdString();
            x.fx = p.fx; x.fy = p.fy; x.fz = p.fz;
            x.x = p.x; x.y = p.y; x.z = p.z;
            return x;
        };
        ModelDim d;
        d.a = anc(a);
        d.b = anc(b);
        d.axis = axis;
        ctl_->addModelDim(d);
    });
    connect(ctl_, &SceneController::dimsChanged, this, &MainWindow::updateModelDims);
    connect(ctl_, &SceneController::shapesReady, this, [this] { updateModelDims(); });
    connect(view_, &OcctView::roomContourEdited, this,
            [this](const QString& id, const std::vector<std::array<double, 2>>& pts, const QString& what) {
                const Room* r = ctl_->project().room(id.toStdString());
                if (!r) return;
                Room n = *r;
                n.points = pts;
                std::string why;
                if (!contourValid(n, &why)) {
                    statusBar()->showMessage("Контур не изменён: " + Q(why), 6000);
                    return;
                }
                ctl_->setRoom(n, "Помещение «" + n.name + "»: " + what.toStdString());
            });
    connect(view_, &OcctView::partMoveFinished, this, [this](const QString& id, double dx, double dy, double dz) {
        ctl_->movePart(id.toStdString(), dx, dy, dz);
    });

    renderBar_ = addToolBar("Рендер");
    renderBar_->setObjectName("tbRender");
    renderBar_->addWidget(new QLabel(" Качество: "));
    qualityBox_ = new QComboBox;
    qualityBox_->addItems({"Черновой", "Стандартный (PBR, тени)", "Высокий (трассировка лучей)", "Максимальный (трассировка путей)"});
    qualityBox_->setCurrentIndex(1);
    renderBar_->addWidget(qualityBox_);
    renderBar_->addWidget(new QLabel("  Экспозиция: "));
    exposureBox_ = new QDoubleSpinBox;
    exposureBox_->setRange(-5, 5);
    exposureBox_->setSingleStep(0.25);
    exposureBox_->setSuffix(" EV");
    renderBar_->addWidget(exposureBox_);
    auto* shadows = new QCheckBox("Тени");
    shadows->setChecked(true);
    renderBar_->addWidget(shadows);
    renderBar_->addAction("Изображение…", this, [this] { exportImage(); });
    connect(qualityBox_, &QComboBox::currentIndexChanged, view_, &OcctView::setRenderQuality);
    connect(exposureBox_, &QDoubleSpinBox::valueChanged, view_, &OcctView::setExposure);
    connect(shadows, &QCheckBox::toggled, view_, &OcctView::setShadows);
    view_->setRenderQuality(1);
}

void MainWindow::buildStatusBar() {
    coordLabel_ = new QLabel("X —   Y —");
    coordLabel_->setMinimumWidth(220);
    auto* units = new QLabel("Единицы: мм");
    // Привязки и сетка — переключатели прямо в строке состояния
    snapBtn_ = new QToolButton;
    snapBtn_->setAutoRaise(true);
    snapBtn_->setDefaultAction(actSnap_);
    gridBtn_ = new QToolButton;
    gridBtn_->setAutoRaise(true);
    gridBtn_->setPopupMode(QToolButton::MenuButtonPopup);
    gridBtn_->setDefaultAction(actGrid_);
    auto* gm = new QMenu(gridBtn_);
    for (double st : {1.0, 5.0, 10.0, 50.0, 100.0})
        gm->addAction(QString("Шаг %1 мм").arg(st), this, [this, st] {
            gridStep_ = st;
            actGrid_->setChecked(true);
            QSettings().setValue("snap/gridStep", st);
            updateSnapButtons();
        });
    gridBtn_->setMenu(gm);
    updateSnapButtons();
    stateLabel_ = new QLabel;
    diagLabel_ = new QLabel;
    diagLabel_->setTextFormat(Qt::RichText);
    docsLabel_ = new QLabel;
    docsLabel_->setStyleSheet("color: #c77700");
    docsLabel_->hide();
    statusBar()->addPermanentWidget(docsLabel_);
    statusBar()->addPermanentWidget(diagLabel_);
    statusBar()->addPermanentWidget(stateLabel_);
    statusBar()->addPermanentWidget(units);
    statusBar()->addPermanentWidget(snapBtn_);
    statusBar()->addPermanentWidget(gridBtn_);
    statusBar()->addPermanentWidget(coordLabel_);
}

void MainWindow::updateSnapButtons() {
    if (!actSnap_ || !actGrid_) return;
    view_->setSnapObjects(actSnap_->isChecked());
    view_->setGridStep(actGrid_->isChecked() ? gridStep_ : 0);
    actSnap_->setText(actSnap_->isChecked() ? "Привязки: вкл" : "Привязки: выкл");
    actGrid_->setText(actGrid_->isChecked() ? QString("Сетка: %1 мм").arg(gridStep_) : "Сетка: выкл");
}

// ---------- вспомогательные линии ----------

static GuideLine makeGuide(GuidePlane pl, const gp_Pnt& p, const gp_Dir& d) {
    GuideLine g;
    g.plane = pl;
    g.px = p.X(); g.py = p.Y(); g.pz = p.Z();
    g.dx = std::fabs(d.X()) < 1e-12 ? 0 : d.X();
    g.dy = std::fabs(d.Y()) < 1e-12 ? 0 : d.Y();
    g.dz = std::fabs(d.Z()) < 1e-12 ? 0 : d.Z();
    return g;
}

static QString num0(double v) { return QString::number(v, 'f', v == std::floor(v) ? 0 : 1); }

void MainWindow::onGuideTyped(int tool, int plane, double value) {
    const GuidePlane pl = GuidePlane(plane);
    gp_Dir h, v;
    OcctView::planeAxes(pl, h, v);
    const bool horiz = GuideTool(tool) == GuideTool::Horizontal;
    // горизонталь: координата по вертикальной оси плоскости; вертикаль — по горизонтальной
    const gp_Dir axis = horiz ? v : h;
    const gp_Pnt p(axis.X() * value, axis.Y() * value, axis.Z() * value);
    static const char* an[] = {"X", "Y", "Z"};
    const int ai = std::fabs(axis.X()) > 0.5 ? 0 : std::fabs(axis.Y()) > 0.5 ? 1 : 2;
    ctl_->addGuide(makeGuide(pl, p, horiz ? h : v),
                   QString("Линия %1: %2 = %3 мм").arg(horiz ? "горизонтальная" : "вертикальная", an[ai], num0(value)).toStdString());
}

void MainWindow::onGuidePicked(int tool, int plane, double x, double y, double z, const QString& picked) {
    const GuidePlane pl = GuidePlane(plane);
    gp_Dir h, v;
    OcctView::planeAxes(pl, h, v);
    const gp_Pnt p(x, y, z);
    auto coordAlong = [](const gp_Pnt& q, const gp_Dir& d) { return q.X() * d.X() + q.Y() * d.Y() + q.Z() * d.Z(); };
    switch (GuideTool(tool)) {
        case GuideTool::Horizontal:
        case GuideTool::Vertical: {
            const bool horiz = GuideTool(tool) == GuideTool::Horizontal;
            // точку округляем до 1 мм, чтобы линии не получались «1234,567»
            const double c = std::round(coordAlong(p, horiz ? v : h));
            onGuideTyped(tool, plane, c);
            break;
        }
        case GuideTool::Parallel: {
            const Id pid = picked.toStdString();
            gp_Pnt base;
            gp_Dir dir;
            QString what;
            if (const GuideLine* g = ctl_->guide(pid)) {
                base = gp_Pnt(g->px, g->py, g->pz);
                dir = gp_Dir(g->dx, g->dy, g->dz);
                what = "от линии";
            } else {
                Box3 bb;
                if (picked.isEmpty() || !ctl_->worldBox(pid, bb)) {
                    statusBar()->showMessage("Щёлкните по вспомогательной линии или по изделию", 4000);
                    return;
                }
                // ближайший к щелчку край габарита изделия в плоскости вида
                const double u = coordAlong(p, h), w = coordAlong(p, v);
                auto range = [&](const gp_Dir& d, double& lo, double& hi) {
                    const int i = std::fabs(d.X()) > 0.5 ? 0 : std::fabs(d.Y()) > 0.5 ? 1 : 2;
                    lo = bb.lo[i]; hi = bb.hi[i];
                };
                double u0, u1, w0, w1;
                range(h, u0, u1);
                range(v, w0, w1);
                const double d[4] = {std::fabs(u - u0), std::fabs(u - u1), std::fabs(w - w0), std::fabs(w - w1)};
                int k = 0;
                for (int i = 1; i < 4; ++i) if (d[i] < d[k]) k = i;
                const double c = k == 0 ? u0 : k == 1 ? u1 : k == 2 ? w0 : w1;
                const gp_Dir axis = k < 2 ? h : v;
                dir = k < 2 ? v : h;
                base = gp_Pnt(axis.X() * c, axis.Y() * c, axis.Z() * c);
                // смещение наружу от изделия: для «левого/нижнего» края — в минус
                if (k == 0 || k == 2) dir.Reverse();
                what = "от края изделия";
            }
            bool ok = false;
            const double off = QInputDialog::getDouble(this, "Параллельная линия", QString("Смещение %1, мм:").arg(what), 600, -100000,
                                                       100000, 1, &ok);
            if (!ok) return;
            // перпендикуляр к линии в плоскости вида
            gp_Vec nrm = gp_Vec(h).Crossed(gp_Vec(v));
            gp_Vec perp = nrm.Crossed(gp_Vec(dir));
            if (what == "от края изделия") {
                // наружу: направление от центра изделия к краю
                perp = gp_Vec(dir).Crossed(nrm).Reversed();
                Box3 bb;
                ctl_->worldBox(pid, bb);
                const gp_Pnt center((bb.lo[0] + bb.hi[0]) / 2, (bb.lo[1] + bb.hi[1]) / 2, (bb.lo[2] + bb.hi[2]) / 2);
                const gp_Vec out(center, base);
                if (perp.Dot(out) < 0) perp.Reverse();
            }
            perp.Normalize();
            const gp_Pnt np = base.Translated(off * perp);
            ctl_->addGuide(makeGuide(pl, np, dir), QString("Параллельная линия: смещение %1 мм %2").arg(num0(off), what).toStdString());
            break;
        }
        case GuideTool::Angled: {
            bool ok = false;
            const double ang = QInputDialog::getDouble(this, "Линия под углом", "Угол к горизонтали, °:", 45, -360, 360, 1, &ok);
            if (!ok) return;
            const double a = ang * M_PI / 180.0;
            const gp_Vec d = gp_Vec(h) * std::cos(a) + gp_Vec(v) * std::sin(a);
            const gp_Pnt q(std::round(x), std::round(y), std::round(z));
            ctl_->addGuide(makeGuide(pl, q, gp_Dir(d)), QString("Линия под углом %1°").arg(num0(ang)).toStdString());
            break;
        }
        default: break;
    }
}

void MainWindow::addRoomDialog(bool lShape) {
    QDialog dlg(this);
    dlg.setWindowTitle(lShape ? "Г-образная комната" : "Прямоугольная комната");
    auto* f = new QFormLayout(&dlg);
    auto spin = [&](double v, const char* label) {
        auto* s = new QDoubleSpinBox;
        s->setRange(10, 100000);
        s->setDecimals(0);
        s->setSingleStep(100);
        s->setSuffix(" мм");
        s->setValue(v);
        f->addRow(label, s);
        return s;
    };
    f->addRow(new QLabel("Размеры внутренние — как при замере. Стены строятся наружу."));
    auto* w = spin(4000, "Ширина (по X):");
    auto* l = spin(3000, "Длина (по Y, вглубь):");
    QDoubleSpinBox* cw = nullptr;
    QDoubleSpinBox* cl = nullptr;
    if (lShape) {
        w->setValue(5000);
        l->setValue(4000);
        cw = spin(2000, "Вырез справа сзади — ширина:");
        cl = spin(1500, "Вырез — длина:");
    }
    auto* h = spin(2700, "Высота потолка:");
    auto* t = spin(120, "Толщина стен:");
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    f->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return;
    if (lShape && (cw->value() >= w->value() || cl->value() >= l->value())) {
        QMessageBox::warning(this, "Комната", "Вырез должен быть меньше габарита комнаты");
        return;
    }
    Room r = lShape ? makeLRoom(w->value(), l->value(), cw->value(), cl->value(), h->value(), t->value())
                    : makeRectRoom(w->value(), l->value(), h->value(), t->value());
    // Если шкафы уже стоят — комната так, чтобы они оказались у задней стены (фасадами в комнату)
    {
        double x0 = 1e300, y1 = -1e300;
        for (const auto& as : ctl_->project().assemblies) {
            Box3 b;
            if (ctl_->worldBox(as.id, b)) { x0 = std::min(x0, b.lo[0]); y1 = std::max(y1, b.hi[1]); }
        }
        if (x0 < 1e299) {
            const double dx = x0, dy = y1 - l->value();
            for (auto& p : r.points) { p[0] += dx; p[1] += dy; }
        }
    }
    const Id id = ctl_->addRoom(r);
    selectId(Q(id), true);
    view_->fitAll();
    statusBar()->showMessage("Помещение добавлено. Стены заблокированы от перемещения; шкафы встают к стенам вплотную.", 6000);
}

std::vector<Id> MainWindow::targets() const {
    std::vector<Id> ids = view_->selectedObjects();
    if (ids.empty() && !selected_.isEmpty()) {
        Id id = selected_.toStdString();
        if (const Part* p = ctl_->findPart(id)) id = p->assemblyId;
        ids.push_back(id);
    }
    return ids;
}

void MainWindow::setMode(WorkMode m) {
    view_->setWorkMode(m);
    if (m == WorkMode::Plan2D && viewActions_.size() > 4) viewActions_[4]->setChecked(true);  // план — вид сверху
    renderBar_->setVisible(m == WorkMode::Render);
    act2D_->setChecked(m == WorkMode::Plan2D);
    act3D_->setChecked(m == WorkMode::Model3D);
    actRender_->setChecked(m == WorkMode::Render);
    static const char* names[] = {"2D — план (ЛКМ по изделию — перемещение, по пустому — сдвиг вида)", "3D — конструирование (ЛКМ по изделию — перемещение, по пустому — вращение; СКМ — сдвиг)",
                                  "Render — материалы, свет, камеры"};
    statusBar()->showMessage(QString("Режим ") + names[int(m)], 4000);
}

// ---------- дерево, журнал, библиотека ----------

void MainWindow::rebuildTree() {
    updating_ = true;
    tree_->clear();
    const Project& prj = ctl_->project();
    auto ic = [](const char* n) { return QIcon(QString(":/icons/%1.png").arg(n)); };
    auto* root = new QTreeWidgetItem(tree_, {Q(prj.info.name)});
    root->setIcon(0, ic("assembly"));
    root->setFont(0, [&] { QFont f = tree_->font(); f.setBold(true); return f; }());
    auto* asms = new QTreeWidgetItem(root, {QString("Изделия (%1)").arg(prj.assemblies.size())});
    asms->setIcon(0, ic("folder"));
    // Папки как в макете: панели корпуса, полки, фасады, ящики, фурнитура и крепёж
    auto folderOf = [](PartRole r) -> int {
        switch (r) {
            case PartRole::Shelf: return 1;
            case PartRole::Door: case PartRole::DrawerFront: return 2;
            case PartRole::DrawerSide: case PartRole::DrawerBack: case PartRole::DrawerBottom: return 3;
            case PartRole::Panel: return 4;   // нарисованные, назначение не задано
            default: return 0;
        }
    };
    static const char* folderNames[] = {"Панели корпуса", "Полки", "Фасады", "Ящики", "Панели"};
    for (const auto& a : prj.assemblies) {
        const Parameter* W = a.params.find("W");
        const Parameter* H = a.params.find("H");
        const Parameter* D = a.params.find("D");
        auto* ai = new QTreeWidgetItem(asms, {Q(a.name),
                                             W && H && D ? QString("%1×%2×%3").arg(W->value).arg(H->value).arg(D->value) : QString()});
        ai->setIcon(0, ic(a.locked ? "lock" : "cabinet"));
        ai->setData(0, Qt::UserRole, Q(a.id));
        ai->setFlags(ai->flags() | Qt::ItemIsUserCheckable);
        ai->setCheckState(0, a.visible ? Qt::Checked : Qt::Unchecked);
        if (!a.visible) {
            ai->setForeground(0, QColor(128, 136, 146));
            ai->setForeground(1, QColor(128, 136, 146));
            ai->setToolTip(0, "Скрыто. Поставьте галочку или Вид → Показать все скрытые (Ctrl+Shift+H)");
        }
        if (const GeneratedAssembly* g = ctl_->generatedFor(a.id)) {
            QTreeWidgetItem* folders[5] = {};
            for (int f = 0; f < 5; ++f) {
                bool any = false;
                for (const auto& p : g->parts) any = any || folderOf(p.role) == f;
                if (!any) continue;
                folders[f] = new QTreeWidgetItem(ai, {folderNames[f]});
                folders[f]->setIcon(0, ic("folder"));
            }
            for (const auto& p : g->parts) {
                auto* pi = new QTreeWidgetItem(folders[folderOf(p.role)],
                                               {Q(p.name), QString("%1×%2×%3").arg(p.length, 0, 'f', 0).arg(p.width, 0, 'f', 0).arg(p.thickness, 0, 'f', 0)});
                pi->setIcon(0, ic("part"));
                pi->setData(0, Qt::UserRole, Q(p.id));
                pi->setFlags(pi->flags() | Qt::ItemIsUserCheckable);
                const bool hid = a.hiddenParts.count(p.id) > 0;
                pi->setCheckState(0, hid ? Qt::Unchecked : Qt::Checked);
                if (hid) {
                    pi->setForeground(0, QColor(128, 136, 146));
                    pi->setToolTip(0, "Деталь скрыта. Поставьте галочку или Ctrl+Shift+H");
                }
            }
            for (auto* f : folders) if (f) f->setText(1, QString("%1 шт").arg(f->childCount()));
            // Фурнитура и крепёж: сводно по артикулам; щелчок выделяет деталь-носитель
            std::map<std::string, std::pair<const HardwareItem*, int>> hw;
            for (const auto& h : g->hardware) {
                auto& e = hw[h.article];
                if (!e.first) e.first = &h;
                e.second += h.quantity;
            }
            if (!hw.empty()) {
                auto* comp = new QTreeWidgetItem(ai, {"Фурнитура и крепёж"});
                comp->setIcon(0, ic("folder"));
                for (const auto& [art, e] : hw) {
                    auto* hi = new QTreeWidgetItem(comp, {Q(e.first->name), QString("%1 шт").arg(e.second)});
                    hi->setIcon(0, ic("fastener"));
                    hi->setToolTip(0, "Артикул: " + Q(art));
                }
            }
        }
    }
    auto* roomsItem = new QTreeWidgetItem(root, {QString("Помещения (%1)").arg(prj.rooms.size())});
    roomsItem->setIcon(0, ic("folder"));
    for (const auto& r : prj.rooms) {
        double rw = 0, rl = 0;
        const bool rect = isRectRoom(r, &rw, &rl);
        auto* it = new QTreeWidgetItem(roomsItem, {Q(r.name), rect ? QString("%1×%2").arg(rw).arg(rl) : QString("%1 стен").arg(r.points.size())});
        it->setIcon(0, ic(r.locked ? "lock" : "room"));
        it->setData(0, Qt::UserRole, Q(r.id));
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(0, r.visible ? Qt::Checked : Qt::Unchecked);
        if (!r.visible) it->setForeground(0, QColor(128, 136, 146));
    }
    roomsItem->setExpanded(true);
    auto* imp = new QTreeWidgetItem(root, {QString("Импорт (%1)").arg(prj.imported.size())});
    imp->setIcon(0, ic("folder"));
    for (const auto& o : prj.imported) {
        auto* it = new QTreeWidgetItem(imp, {Q(o.name)});
        it->setIcon(0, ic(o.locked ? "lock" : "import"));
        it->setData(0, Qt::UserRole, Q(o.id));
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(0, o.visible ? Qt::Checked : Qt::Unchecked);
        if (!o.visible) it->setForeground(0, QColor(128, 136, 146));
    }
    auto* cams = new QTreeWidgetItem(root, {QString("Камеры (%1)").arg(prj.cameras.size())});
    cams->setIcon(0, ic("folder"));
    for (size_t i = 0; i < prj.cameras.size(); ++i) {
        auto* it = new QTreeWidgetItem(cams, {Q(prj.cameras[i].name)});
        it->setIcon(0, ic("camera"));
        it->setData(0, Qt::UserRole + 1, int(i + 1));
        it->setToolTip(0, "Двойной щелчок — применить ракурс");
    }
    root->setExpanded(true);
    asms->setExpanded(true);
    for (int i = 0; i < asms->childCount(); ++i) asms->child(i)->setExpanded(true);
    imp->setExpanded(true);
    if (!search_->text().isEmpty()) applyFilter(search_->text());
    // восстановить выделение
    if (!selected_.isEmpty()) {
        QTreeWidgetItemIterator it(tree_);
        for (; *it; ++it)
            if ((*it)->data(0, Qt::UserRole).toString() == selected_) {
                (*it)->setSelected(true);
                tree_->scrollToItem(*it);
                break;
            }
    }
    updating_ = false;
}

void MainWindow::applyFilter(const QString& text) {
    const QString t = text.trimmed().toLower();
    std::function<bool(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* it) {
        bool any = t.isEmpty() || it->text(0).toLower().contains(t) || it->text(1).toLower().contains(t);
        bool child = false;
        for (int i = 0; i < it->childCount(); ++i) child = walk(it->child(i)) || child;
        const bool show = any || child;
        it->setHidden(!show);
        if (!t.isEmpty() && child) it->setExpanded(true);
        return show;
    };
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) walk(tree_->topLevelItem(i));
}

void MainWindow::rebuildJournal() {
    journal_->clear();
    const Diagnostics& d = ctl_->diagnostics();
    auto nameOf = [this](const Id& id) -> QString {
        if (id.empty()) return {};
        if (const Assembly* a = ctl_->project().assembly(id)) return Q(a->name);
        if (const Part* p = ctl_->findPart(id)) return Q(p->name);
        for (const auto& o : ctl_->project().imported) if (o.id == id) return Q(o.name);
        return {};
    };
    for (const auto& x : d.items) {
        auto* it = new QTreeWidgetItem(journal_, {severityName(x.severity), Q(x.message), nameOf(x.objectId)});
        it->setData(0, Qt::UserRole, Q(x.objectId));
        it->setToolTip(1, Q(x.message) + "\nКод: " + Q(x.code));
        const QColor c = x.severity == Severity::Error ? QColor(210, 50, 50) : x.severity == Severity::Warning ? QColor(200, 130, 0) : QColor(80, 130, 200);
        it->setForeground(0, c);
    }
    for (const auto& n : ctl_->lastNotes()) {
        auto* it = new QTreeWidgetItem(journal_, {"Пересчёт", Q(n), {}});
        it->setForeground(0, QColor(80, 130, 200));
    }
    const int e = d.count(Severity::Error), w = d.count(Severity::Warning);
    diagLabel_->setText(e ? QString("<span style='color:#d23232'>● Ошибок: %1</span>  Предупр.: %2").arg(e).arg(w)
                          : w ? QString("<span style='color:#c88200'>● Предупреждений: %1</span>").arg(w)
                              : QString("<span style='color:#2a9d4b'>● Проверки пройдены</span>"));
}

void MainWindow::rebuildLibrary() {
    updating_ = true;
    const Project& prj = ctl_->project();
    matTable_->clear();
    matTable_->setColumnCount(9);
    matTable_->setHorizontalHeaderLabels({"Название", "Тип", "Толщина", "Цвет", "Шерох.", "Текстура", "Цена/м²", "Лист Д", "Лист Ш"});
    matTable_->setRowCount(int(prj.materials.size()));
    for (int r = 0; r < int(prj.materials.size()); ++r) {
        const Material& m = prj.materials[r];
        auto ro = [](QTableWidgetItem* i) { i->setFlags(i->flags() & ~Qt::ItemIsEditable); return i; };
        matTable_->setItem(r, 0, new QTableWidgetItem(Q(m.name)));
        matTable_->setItem(r, 1, ro(new QTableWidgetItem(materialKindName(m.kind))));
        matTable_->setItem(r, 2, new QTableWidgetItem(num(m.thickness)));
        auto* col = new QTableWidgetItem(Q(m.color));
        col->setBackground(QColor(Q(m.color)));
        col->setForeground(QColor(Q(m.color)).lightness() > 128 ? Qt::black : Qt::white);
        matTable_->setItem(r, 3, col);
        matTable_->setItem(r, 4, new QTableWidgetItem(QString::number(m.roughness, 'f', 2)));
        auto* gr = new QTableWidgetItem;
        gr->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        gr->setCheckState(m.hasGrain ? Qt::Checked : Qt::Unchecked);
        matTable_->setItem(r, 5, gr);
        matTable_->setItem(r, 6, new QTableWidgetItem(num(m.pricePerM2)));
        matTable_->setItem(r, 7, new QTableWidgetItem(num(m.sheetLength)));
        matTable_->setItem(r, 8, new QTableWidgetItem(num(m.sheetWidth)));
    }
    matTable_->resizeColumnsToContents();

    edgeTable_->clear();
    edgeTable_->setColumnCount(8);
    edgeTable_->setHorizontalHeaderLabels({"Название", "Толщина", "Ширина", "Цена/м", "Тип", "Декор", "Предфрез./стор.", "Припуск длины/торец"});
    edgeTable_->setRowCount(int(prj.edges.size()));
    for (int r = 0; r < int(prj.edges.size()); ++r) {
        const EdgeBand& e = prj.edges[r];
        edgeTable_->setItem(r, 0, new QTableWidgetItem(Q(e.name)));
        edgeTable_->setItem(r, 1, new QTableWidgetItem(num(e.thickness)));
        edgeTable_->setItem(r, 2, new QTableWidgetItem(num(e.width)));
        edgeTable_->setItem(r, 3, new QTableWidgetItem(num(e.pricePerM)));
        edgeTable_->setItem(r, 4, new QTableWidgetItem(edgeKindName(e.kind)));
        auto* col = new QTableWidgetItem(Q(e.color));
        col->setBackground(QColor(Q(e.color)));
        edgeTable_->setItem(r, 5, col);
        edgeTable_->setItem(r, 6, new QTableWidgetItem(num(e.premill)));
        edgeTable_->setItem(r, 7, new QTableWidgetItem(num(e.lengthAllowance)));
    }
    edgeTable_->resizeColumnsToContents();

    ruleTable_->clear();
    ruleTable_->setColumnCount(5);
    ruleTable_->setHorizontalHeaderLabels({"Группа", "Правило", "Значение", "Ед.", "Описание"});
    std::vector<std::pair<std::string, Rule>> rules(prj.rules.begin(), prj.rules.end());
    std::stable_sort(rules.begin(), rules.end(), [](const auto& a, const auto& b) { return a.second.group < b.second.group; });
    ruleTable_->setRowCount(int(rules.size()));
    for (int r = 0; r < int(rules.size()); ++r) {
        auto ro = [](QTableWidgetItem* i) { i->setFlags(i->flags() & ~Qt::ItemIsEditable); return i; };
        ruleTable_->setItem(r, 0, ro(new QTableWidgetItem(Q(rules[r].second.group))));
        ruleTable_->setItem(r, 1, ro(new QTableWidgetItem(Q(rules[r].first))));
        ruleTable_->setItem(r, 2, new QTableWidgetItem(QString::number(rules[r].second.value).replace('.', ',')));
        ruleTable_->setItem(r, 3, ro(new QTableWidgetItem(Q(rules[r].second.unit))));
        ruleTable_->setItem(r, 4, ro(new QTableWidgetItem(Q(rules[r].second.description))));
    }
    ruleTable_->resizeColumnsToContents();
    ruleTable_->horizontalHeader()->setStretchLastSection(true);
    updating_ = false;
}

void MainWindow::selectId(const QString& id, bool fromView) {
    selected_ = id;
    props_->showObject(id);
    updateResizeHandles();
    if (fromView) {
        updating_ = true;
        tree_->clearSelection();
        QTreeWidgetItemIterator it(tree_);
        for (; *it; ++it)
            if (!id.isEmpty() && (*it)->data(0, Qt::UserRole).toString() == id) {
                (*it)->setSelected(true);
                tree_->scrollToItem(*it);
                break;
            }
        updating_ = false;
    }
}

// Ручки растяжения у выбранной свободной детали (габарит и соседи — в осях изделия)
void MainWindow::updateResizeHandles() {
    const GeneratedAssembly* g = nullptr;
    const Part* p = ctl_->findPart(selected_.toStdString(), &g);
    const Assembly* a = p ? ctl_->project().assembly(p->assemblyId) : nullptr;
    if (!p || !p->custom || !g || !a || a->locked) {
        view_->setResizeHandles({}, {}, {}, 2, {});
        return;
    }
    auto box = [](const Part& q) {
        OcctView::ResizeBox b;
        const auto e = q.extent();
        b.lo[0] = q.x0; b.lo[1] = q.y0; b.lo[2] = q.z0;
        for (int k = 0; k < 3; ++k) b.hi[k] = b.lo[k] + e[size_t(k)];
        b.name = Q(q.name);
        return b;
    };
    std::vector<OcctView::ResizeBox> others;
    for (const auto& q : g->parts) if (q.id != p->id) others.push_back(box(q));
    const int thick = p->orient == PanelOrient::Horizontal ? 2 : p->orient == PanelOrient::Frontal ? 1 : 0;
    view_->setResizeHandles(Q(p->id), Q(a->id), box(*p), thick, others);
}

// ---------- шаблоны ----------

static QString templatesDir() { return QSettings().value("templates/dir", defaultTemplatesDir()).toString(); }

void MainWindow::saveAsTemplate(const QString& asmId) {
    const Assembly* a = ctl_->project().assembly(asmId.toStdString());
    if (!a) {
        statusBar()->showMessage("Выберите изделие, чтобы сохранить его как шаблон", 6000);
        return;
    }
    QDialog dlg(this);
    dlg.setWindowTitle("Сохранить как шаблон");
    auto* f = new QFormLayout(&dlg);
    auto* name = new QLineEdit(Q(a->name));
    auto* desc = new QLineEdit;
    desc->setPlaceholderText("например: с антресолью, под ТВ");
    f->addRow("Название:", name);
    f->addRow("Описание:", desc);
    auto* where = new QLabel("Папка: " + templatesDir());
    where->setWordWrap(true);
    where->setStyleSheet("color: gray");
    f->addRow(where);
    auto* note = new QLabel("В шаблон войдут параметры, материалы, кромка, ручные правки деталей и свои детали.");
    note->setWordWrap(true);
    note->setStyleSheet("color: gray");
    f->addRow(note);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    f->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return;
    const QString n = name->text().trimmed().isEmpty() ? Q(a->name) : name->text().trimmed();
    QString file = n;
    for (QChar& c : file) if (!(c.isLetterOrNumber() || c == ' ' || c == '-' || c == '_' || c == '.')) c = ' ';
    const QString path = templatesDir() + "/" + file.simplified() + "." + kTemplateSuffix;
    if (QFileInfo::exists(path) &&
        QMessageBox::question(this, "Шаблон", "Шаблон «" + n + "» уже есть. Заменить?") != QMessageBox::Yes)
        return;
    QString err;
    if (!saveTemplateFile(path, templateToJson(ctl_->project(), *a, n.toStdString(), desc->text().trimmed().toStdString()), &err)) {
        QMessageBox::critical(this, "Шаблон", "Не удалось сохранить шаблон:\n" + err);
        return;
    }
    statusBar()->showMessage("Шаблон сохранён: " + path, 8000);
}

void MainWindow::templateLibrary() {
    QDialog dlg(this);
    dlg.setWindowTitle("Библиотека шаблонов");
    dlg.resize(620, 460);
    auto* lay = new QVBoxLayout(&dlg);
    auto* where = new QLabel;
    where->setWordWrap(true);
    where->setStyleSheet("color: gray");
    lay->addWidget(where);
    auto* list = new QListWidget;
    lay->addWidget(list, 1);
    auto* row = new QHBoxLayout;
    auto* bIns = new QPushButton("Вставить в проект");
    auto* bDel = new QPushButton("Удалить шаблон");
    auto* bDir = new QPushButton("Открыть папку");
    auto* bClose = new QPushButton("Закрыть");
    row->addWidget(bIns);
    row->addWidget(bDel);
    row->addWidget(bDir);
    row->addStretch(1);
    row->addWidget(bClose);
    lay->addLayout(row);
    auto fill = [list, where] {
        list->clear();
        const QString dir = templatesDir();
        where->setText("Папка шаблонов: " + dir + "  (сменить — меню «Шаблоны → Папка шаблонов…»)");
        for (const auto& t : listTemplates(dir)) {
            auto* it = new QListWidgetItem(QString("%1   ·   %2 × %3 × %4 мм%5")
                                               .arg(Q(t.name)).arg(t.W).arg(t.H).arg(t.D)
                                               .arg(t.description.empty() ? QString() : "   ·   " + Q(t.description)));
            it->setData(Qt::UserRole, t.path);
            it->setToolTip(t.path + "\nизменён " + t.modified.toString("dd.MM.yyyy hh:mm"));
            list->addItem(it);
        }
        if (list->count() == 0) {
            auto* it = new QListWidgetItem("Шаблонов пока нет. Сохраните изделие: правой кнопкой по шкафу → «Сохранить как шаблон…»");
            it->setFlags(Qt::NoItemFlags);
            list->addItem(it);
        }
    };
    fill();
    auto insert = [this, list, &dlg] {
        auto* it = list->currentItem();
        if (!it || it->data(Qt::UserRole).toString().isEmpty()) return;
        QFile f(it->data(Qt::UserRole).toString());
        AssemblyTemplate t;
        Diagnostics d;
        if (!f.open(QIODevice::ReadOnly) || !templateFromJson(f.readAll(), t, d)) {
            QMessageBox::critical(this, "Шаблон", "Не удалось прочитать шаблон.");
            return;
        }
        std::vector<std::string> notes;
        const Id id = ctl_->insertTemplate(t, &notes);
        for (const auto& n : notes) statusBar()->showMessage(Q(n), 8000);
        selectId(Q(id), true);
        view_->selectObject(id);
        dlg.accept();
    };
    connect(bIns, &QPushButton::clicked, &dlg, insert);
    connect(list, &QListWidget::itemDoubleClicked, &dlg, insert);
    connect(bDel, &QPushButton::clicked, &dlg, [this, list, fill] {
        auto* it = list->currentItem();
        if (!it || it->data(Qt::UserRole).toString().isEmpty()) return;
        if (QMessageBox::question(this, "Удалить шаблон", "Удалить файл шаблона?\n" + it->data(Qt::UserRole).toString()) != QMessageBox::Yes) return;
        QFile::remove(it->data(Qt::UserRole).toString());
        fill();
    });
    connect(bDir, &QPushButton::clicked, &dlg, [] {
        QDir().mkpath(templatesDir());
        QDesktopServices::openUrl(QUrl::fromLocalFile(templatesDir()));
    });
    connect(bClose, &QPushButton::clicked, &dlg, &QDialog::reject);
    dlg.exec();
}

// ---------- архив проекта ----------

void MainWindow::exportArchive() {
    const Project& prj = ctl_->project();
    QString base = Q(prj.info.name);
    for (QChar& c : base) if (!(c.isLetterOrNumber() || c == ' ' || c == '-' || c == '_')) c = ' ';
    base = base.simplified();
    if (base.isEmpty()) base = "Проект";
    const QString dir = ctl_->filePath().isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                                                   : QFileInfo(ctl_->filePath()).absolutePath();
    const QString fn = QFileDialog::getSaveFileName(this, "Архив проекта", dir + "/" + base + " " + QDate::currentDate().toString("yyyy-MM-dd") + ".zip",
                                                    "Архив ZIP (*.zip)");
    if (fn.isEmpty()) return;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    ZipWriter z;
    QStringList contents;
    z.add(base + ".furni3d", serializeProject(prj), false);  // без сжатия — Furni3D откроет прямо из архива
    contents << base + ".furni3d — проект (открывается в Furni3D: «Файл → Открыть архив проекта»)";
    const QByteArray bom("\xEF\xBB\xBF");  // UTF-8 с BOM — Excel откроет кириллицу правильно
    z.add("Спецификация деталей.csv", specificationCsv(prj, ctl_->generated()).toUtf8());
    z.add("Фурнитура.csv", hardwareCsv(prj, ctl_->generated()).toUtf8());
    z.add("Расход кромки.csv", edgeConsumptionCsv(prj, ctl_->generated()).toUtf8());
    contents << "Спецификация деталей.csv, Фурнитура.csv, Расход кромки.csv — таблицы для Excel";
    // чертежи: листы проекта, а если их нет — сборочный чертёж каждого изделия
    std::vector<DrawingSheetDef> defs = prj.drawings;
    if (defs.empty())
        for (const auto& a : prj.assemblies) {
            auto s = makeAssemblySheets(a.id, a.name);
            defs.insert(defs.end(), s.begin(), s.end());
        }
    int pages = 0;
    const QByteArray pdf = drawingsPdf(prj, ctl_->generated(), defs, &pages);
    if (pages > 0) {
        z.add("Чертежи.pdf", pdf);
        contents << QString("Чертежи.pdf — листов: %1").arg(pages);
    }
    // исходные файлы импортированных моделей (если доступны на этом компьютере)
    int models = 0;
    std::set<QString> used;
    for (const auto& o : prj.imported) {
        const QFileInfo fi(Q(o.sourceFile));
        if (o.sourceFile.empty() || !fi.exists() || used.count(fi.absoluteFilePath())) continue;
        QFile f(fi.absoluteFilePath());
        if (!f.open(QIODevice::ReadOnly)) continue;
        used.insert(fi.absoluteFilePath());
        z.add("Модели/" + fi.fileName(), f.readAll());
        ++models;
    }
    if (models) contents << QString("Модели/ — исходные файлы импортированных моделей: %1").arg(models);
    else if (!prj.imported.empty()) contents << "Импортированные модели встроены в файл проекта";
    QString txt = "Архив проекта Furni3D\n" + Q(prj.info.name) + "\nСоздан " + QDateTime::currentDateTime().toString("dd.MM.yyyy hh:mm") +
                  "\n\nСостав:\n";
    for (const auto& c : contents) txt += " • " + c + "\n";
    txt += QString("\nИзделий: %1\n").arg(prj.assemblies.size());
    z.add("Состав архива.txt", bom + txt.toUtf8());
    QFile f(fn);
    const bool ok = f.open(QIODevice::WriteOnly) && f.write(z.finish()) > 0;
    f.close();
    QApplication::restoreOverrideCursor();
    if (!ok) {
        QMessageBox::critical(this, "Архив", "Не удалось записать архив:\n" + fn);
        return;
    }
    statusBar()->showMessage(QString("Архив сохранён (%1 файлов): %2").arg(z.count()).arg(fn), 10000);
}

void MainWindow::openArchive() {
    if (!maybeSave()) return;
    const QString fn = QFileDialog::getOpenFileName(this, "Открыть архив проекта", QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
                                                    "Архив ZIP (*.zip)");
    if (fn.isEmpty()) return;
    QFile f(fn);
    if (!f.open(QIODevice::ReadOnly)) {
        QMessageBox::critical(this, "Архив", f.errorString());
        return;
    }
    std::vector<ZipEntry> entries;
    QString err;
    if (!readZip(f.readAll(), entries, &err)) {
        QMessageBox::critical(this, "Архив", "Не удалось прочитать архив: " + err);
        return;
    }
    const ZipEntry* proj = nullptr;
    for (const auto& e : entries)
        if (e.name.endsWith(".furni3d") && e.stored && !e.name.contains('/')) proj = &e;
    if (!proj) {
        QMessageBox::warning(this, "Архив", "В архиве нет файла проекта Furni3D.");
        return;
    }
    // проект распаковывается рядом с архивом и открывается
    const QFileInfo fi(fn);
    QString out = fi.absolutePath() + "/" + QFileInfo(proj->name).completeBaseName() + " (из архива).furni3d";
    for (int k = 2; QFileInfo::exists(out); ++k)
        out = fi.absolutePath() + "/" + QFileInfo(proj->name).completeBaseName() + QString(" (из архива %1).furni3d").arg(k);
    QFile o(out);
    if (!o.open(QIODevice::WriteOnly) || o.write(proj->data) != proj->data.size()) {
        QMessageBox::critical(this, "Архив", "Не удалось распаковать проект:\n" + out);
        return;
    }
    o.close();
    if (openFile(out)) statusBar()->showMessage("Проект распакован из архива: " + out, 10000);
}

// Закреплённые размеры: концы привязаны к деталям (доли их габарита в мире) — пересчёт после каждого изменения
void MainWindow::updateModelDims() {
    std::vector<DimView> out;
    auto point = [this](const DimAnchor& a, gp_Pnt& p) {
        if (a.partId.empty()) { p.SetCoord(a.x, a.y, a.z); return true; }
        const GeneratedAssembly* g = nullptr;
        const Part* part = ctl_->findPart(a.partId, &g);
        if (!part) return false;
        const Assembly* as = ctl_->project().assembly(part->assemblyId);
        if (!as) return false;
        const gp_Trsf tr = assemblyTrsf(as->placement);
        const auto e = part->extent();
        Bnd_Box b;
        for (int i = 0; i < 8; ++i) {
            gp_Pnt c(part->x0 + (i & 1 ? e[0] : 0), part->y0 + (i & 2 ? e[1] : 0), part->z0 + (i & 4 ? e[2] : 0));
            b.Add(c.Transformed(tr));
        }
        double x0, y0, z0, x1, y1, z1;
        b.Get(x0, y0, z0, x1, y1, z1);
        p.SetCoord(x0 + a.fx * (x1 - x0), y0 + a.fy * (y1 - y0), z0 + a.fz * (z1 - z0));
        return true;
    };
    for (const auto& d : ctl_->project().dims) {
        DimView v;
        v.id = Q(d.id);
        if (!point(d.a, v.a) || !point(d.b, v.b)) continue;  // деталь удалена — размер не показываем
        if (d.axis >= 0) {
            gp_Pnt q = v.a;
            q.SetCoord(d.axis + 1, v.b.Coord(d.axis + 1));
            v.b = q;
        }
        out.push_back(v);
    }
    view_->setModelDims(out);
}

// Сборочный чертёж: окно чертежей; для выбранного изделия (или изделия выбранной детали) — его листы
void MainWindow::showAssemblyDrawing(const QString& id) {
    if (!drawingEditor_) drawingEditor_ = new DrawingEditor(ctl_, this);
    drawingEditor_->setWindowFlag(Qt::Window, true);
    QString asmId = id;
    if (const Part* p = id.isEmpty() ? nullptr : ctl_->findPart(id.toStdString())) asmId = Q(p->assemblyId);
    if (asmId.isEmpty() && ctl_->project().assemblies.size() == 1 && ctl_->project().drawings.empty())
        asmId = Q(ctl_->project().assemblies.front().id);
    if (!asmId.isEmpty() && ctl_->project().assembly(asmId.toStdString())) drawingEditor_->openSheetsFor(asmId);
    else {
        drawingEditor_->show();
        drawingEditor_->raise();
    }
}

// Чертёж детали: окно с листом, печать, PDF, DXF
void MainWindow::showPartDrawing(const QString& id) {
    const GeneratedAssembly* g = nullptr;
    const Part* part = id.isEmpty() ? nullptr : ctl_->findPart(id.toStdString(), &g);
    if (!part) {
        statusBar()->showMessage(ctl_->project().assembly(id.toStdString())
                                     ? "Чертёж делается для детали: двойной щелчок по детали шкафа, затем Ctrl+P"
                                     : "Выберите деталь (двойной щелчок по детали шкафа), затем Ctrl+P",
                                 7000);
        return;
    }
    DrawingInfo info;
    if (const Assembly* a = ctl_->project().assembly(part->assemblyId)) info.assemblyName = a->name;
    info.projectName = ctl_->project().info.name;
    info.date = QDate::currentDate().toString("dd.MM.yyyy").toStdString();
    auto* dlg = new DrawingDialog(makePartDrawing(ctl_->project(), *part, info),
                                  Q(part->name) + (info.assemblyName.empty() ? "" : " - " + Q(info.assemblyName)), this);
    dlg->show();
}

void MainWindow::updateTitle() {
    const QString name = ctl_->filePath().isEmpty() ? Q(ctl_->project().info.name) : QFileInfo(ctl_->filePath()).fileName();
    setWindowTitle(name + (ctl_->isModified() ? " *" : "") + " — Furni3D");
}

void MainWindow::updateUndoActions() {
    actUndo_->setEnabled(ctl_->history().canUndo());
    actRedo_->setEnabled(ctl_->history().canRedo());
    actUndo_->setToolTip(ctl_->history().canUndo() ? "Отменить: " + Q(ctl_->history().undoLabel()) : "Отменить");
    actRedo_->setToolTip(ctl_->history().canRedo() ? "Повторить: " + Q(ctl_->history().redoLabel()) : "Повторить");
}

// ---------- файлы ----------

bool MainWindow::maybeSave() {
    if (!ctl_->isModified()) return true;
    auto r = QMessageBox::question(this, "Несохранённые изменения", "Сохранить изменения в проекте?",
                                   QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (r == QMessageBox::Cancel) return false;
    if (r == QMessageBox::Save) return saveProjectFile();
    return true;
}

void MainWindow::newProject() {
    if (!maybeSave()) return;
    selected_.clear();
    changes_->clear();
    firstShapes_ = true;
    ctl_->newProject(true);
    updateTitle();
}

void MainWindow::openDialog() {
    if (!maybeSave()) return;
    const QString p = QFileDialog::getOpenFileName(this, "Открыть проект", QSettings().value("lastDir").toString(),
                                                   QString("Проект Furni3D (*.%1)").arg(kFileSuffix));
    if (!p.isEmpty()) openFile(p);
}

bool MainWindow::openFile(const QString& path0) {
    QString path = path0;
    const QString as = path + ".autosave";
    if (QFileInfo::exists(as) && QFileInfo(as).lastModified() > QFileInfo(path).lastModified()) {
        if (QMessageBox::question(this, "Автосохранение",
                                  "Есть автосохранение новее файла (вероятно, после сбоя). Открыть автосохранение?") == QMessageBox::Yes)
            path = as;
    }
    Diagnostics d;
    QString err;
    selected_.clear();
    firstShapes_ = true;
    if (!ctl_->open(path, d, &err)) {
        QStringList msgs;
        for (const auto& x : d.items) msgs << Q(x.message);
        QMessageBox::critical(this, "Открытие проекта", "Не удалось открыть проект.\n" + err + "\n" + msgs.join("\n"));
        return false;
    }
    if (path != path0) {
        ctl_->setFilePath(path0);
        QFile::remove(as);
    }
    if (!d.items.empty()) {
        QStringList msgs;
        for (const auto& x : d.items) msgs << QString(severityName(x.severity)) + ": " + Q(x.message);
        QMessageBox::warning(this, "Проверка целостности", msgs.join("\n"));
    }
    changes_->clear();
    addRecent(path0);
    QSettings().setValue("lastDir", QFileInfo(path0).absolutePath());
    updateTitle();
    return true;
}

bool MainWindow::saveProjectFile() {
    if (ctl_->filePath().isEmpty()) return saveProjectAs();
    QString err;
    if (!ctl_->save(ctl_->filePath(), &err)) {
        QMessageBox::critical(this, "Сохранение", "Не удалось сохранить: " + err);
        return false;
    }
    QFile::remove(ctl_->filePath() + ".autosave");
    QFile::remove(autosavePath());
    statusBar()->showMessage("Сохранено: " + ctl_->filePath(), 4000);
    updateTitle();
    return true;
}

bool MainWindow::saveProjectAs() {
    QString p = QFileDialog::getSaveFileName(this, "Сохранить проект",
                                             QSettings().value("lastDir").toString() + "/" + Q(ctl_->project().info.name) + "." + kFileSuffix,
                                             QString("Проект Furni3D (*.%1)").arg(kFileSuffix));
    if (p.isEmpty()) return false;
    if (!p.endsWith(QString(".") + kFileSuffix)) p += QString(".") + kFileSuffix;
    QString err;
    if (!ctl_->save(p, &err)) {
        QMessageBox::critical(this, "Сохранение", "Не удалось сохранить: " + err);
        return false;
    }
    addRecent(p);
    QSettings().setValue("lastDir", QFileInfo(p).absolutePath());
    QFile::remove(autosavePath());
    updateTitle();
    return true;
}

void MainWindow::addRecent(const QString& path) {
    QSettings s;
    QStringList r = s.value("recent").toStringList();
    r.removeAll(path);
    r.prepend(path);
    while (r.size() > 10) r.removeLast();
    s.setValue("recent", r);
}

QString MainWindow::autosavePath() const {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + "/untitled.furni3d.autosave";
}

void MainWindow::autosave() {
    if (!ctl_->isModified()) return;
    const QString p = ctl_->filePath().isEmpty() ? autosavePath() : ctl_->filePath() + ".autosave";
    if (ctl_->writeAutosave(p)) statusBar()->showMessage("Автосохранение: " + QTime::currentTime().toString("HH:mm"), 3000);
}

void MainWindow::closeEvent(QCloseEvent* e) {
    if (!maybeSave()) { e->ignore(); return; }
    QSettings s;
    s.setValue("ui/geometry", saveGeometry());
    s.setValue("ui/state", saveState());
    if (!ctl_->filePath().isEmpty()) QFile::remove(ctl_->filePath() + ".autosave");
    QFile::remove(autosavePath());
    e->accept();
}

// ---------- импорт / экспорт ----------

void MainWindow::importGeometry() {
    const QString p = QFileDialog::getOpenFileName(this, "Импорт геометрии", QSettings().value("lastDir").toString(),
                                                   "Геометрия (*.step *.stp *.iges *.igs *.stl *.obj *.gltf *.glb *.brep);;Все файлы (*)");
    if (p.isEmpty()) return;
    ImportedObject o;
    Diagnostics d;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = importFile(p.toStdString(), o, d);
    QApplication::restoreOverrideCursor();
    QStringList msgs;
    for (const auto& x : d.items) msgs << QString(severityName(x.severity)) + ": " + Q(x.message);
    if (!ok) {
        QMessageBox::critical(this, "Импорт", "Не удалось импортировать файл.\n" + msgs.join("\n"));
        return;
    }
    if (!msgs.isEmpty()) QMessageBox::information(this, "Импорт: проверка единиц и масштаба", msgs.join("\n"));
    ctl_->addImported(o);
    selectId(Q(o.id), false);
}

void MainWindow::exportGeometry(ExportFormat f) {
    if (ctl_->diagnostics().hasErrors() &&
        QMessageBox::question(this, "Экспорт", "В проекте есть ошибки проверок. Экспортировать всё равно?") != QMessageBox::Yes)
        return;
    const QString suffix = exportFormatSuffix(f);
    QString p = QFileDialog::getSaveFileName(this, QString("Экспорт %1").arg(exportFormatName(f)),
                                             QSettings().value("lastDir").toString() + "/" + Q(ctl_->project().info.name) + "." + suffix,
                                             QString("%1 (*.%2)").arg(exportFormatName(f), suffix));
    if (p.isEmpty()) return;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QElapsedTimer t;
    t.start();
    auto shapes = ctl_->productionShapes();
    ExportResult r = exportScene(ctl_->project(), shapes, p.toStdString(), f);
    QApplication::restoreOverrideCursor();
    if (!r.ok) QMessageBox::critical(this, "Экспорт", Q(r.error));
    else {
        ctl_->markDocumentIssued(QString("Геометрия %1").arg(exportFormatName(f)));
        statusBar()->showMessage(QString("Экспортировано %1 деталей за %2 с: %3").arg(r.parts).arg(t.elapsed() / 1000.0, 0, 'f', 1).arg(p), 8000);
    }
}

static bool writeText(QWidget* parent, const QString& path, const QString& text) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        QMessageBox::critical(parent, "Запись файла", f.errorString());
        return false;
    }
    f.write(text.toUtf8());
    return true;
}

void MainWindow::exportSpecification() {
    if (ctl_->diagnostics().count(Severity::Error) &&
        QMessageBox::question(this, "Спецификация",
                              "Проверка полноты данных нашла ошибки. Сформировать спецификацию всё равно?") != QMessageBox::Yes)
        return;
    const QString p = QFileDialog::getSaveFileName(this, "Спецификация деталей",
                                                   QSettings().value("lastDir").toString() + "/Спецификация.csv", "CSV (*.csv)");
    if (p.isEmpty()) return;
    if (writeText(this, p, specificationCsv(ctl_->project(), ctl_->generated()))) {
        ctl_->markDocumentIssued("Спецификация");
        statusBar()->showMessage("Спецификация сохранена: " + p, 5000);
    }
}

void MainWindow::exportHardware() {
    const QString p = QFileDialog::getSaveFileName(this, "Ведомость фурнитуры",
                                                   QSettings().value("lastDir").toString() + "/Фурнитура.csv", "CSV (*.csv)");
    if (p.isEmpty()) return;
    if (writeText(this, p, hardwareCsv(ctl_->project(), ctl_->generated()))) {
        ctl_->markDocumentIssued("Ведомость фурнитуры");
        statusBar()->showMessage("Ведомость фурнитуры сохранена: " + p, 5000);
    }
}

void MainWindow::exportImage() {
    QDialog dlg(this);
    dlg.setWindowTitle("Сохранить изображение");
    auto* f = new QFormLayout(&dlg);
    auto* w = new QSpinBox;
    auto* h = new QSpinBox;
    w->setRange(64, 8192);
    h->setRange(64, 8192);
    w->setValue(ctl_->project().render.outWidth);
    h->setValue(ctl_->project().render.outHeight);
    f->addRow("Ширина, px:", w);
    f->addRow("Высота, px:", h);
    f->addRow(new QLabel("Качество — как выбрано на панели «Рендер».\nФорматы: PNG, JPG, TIFF (по расширению файла)."));
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    f->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return;
    QString p = QFileDialog::getSaveFileName(this, "Сохранить изображение", QSettings().value("lastDir").toString() + "/Рендер.png",
                                             "PNG (*.png);;JPEG (*.jpg *.jpeg);;TIFF (*.tif *.tiff)");
    if (p.isEmpty()) return;
    RenderSettings rs = ctl_->project().render;
    rs.outWidth = w->value();
    rs.outHeight = h->value();
    rs.quality = qualityBox_->currentIndex();
    rs.exposure = exposureBox_->value();
    ctl_->setRenderSettings(rs);
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QString err;
    QImage img = view_->renderImage(w->value(), h->value(), &err);
    QApplication::restoreOverrideCursor();
    if (img.isNull() || !img.save(p, nullptr, 95)) {
        QMessageBox::critical(this, "Изображение", err.isEmpty() ? "Не удалось сохранить изображение (формат не поддерживается?)" : err);
        return;
    }
    statusBar()->showMessage("Изображение сохранено: " + p, 5000);
}

void MainWindow::saveCamera() {
    bool ok = false;
    const QString n = QInputDialog::getText(this, "Сохранить ракурс", "Название камеры:", QLineEdit::Normal,
                                            QString("Камера %1").arg(ctl_->project().cameras.size() + 1), &ok);
    if (!ok || n.trimmed().isEmpty()) return;
    ctl_->addCamera(view_->currentCamera(n.trimmed().toStdString()));
}

void MainWindow::runChecks() {
    if (auto* d = findChild<QDockWidget*>("dockJournal")) { d->show(); d->raise(); }
    const Diagnostics& d = ctl_->diagnostics();
    statusBar()->showMessage(QString("Проверка: ошибок %1, предупреждений %2").arg(d.count(Severity::Error)).arg(d.count(Severity::Warning)), 6000);
}

void MainWindow::showPerformance() {
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const double ms = view_->measureRedraw(60);
    QApplication::restoreOverrideCursor();
    size_t parts = 0;
    for (const auto& g : ctl_->generated()) parts += g.parts.size();
    QMessageBox::information(this, "Замер производительности просмотра",
                             QString("Объектов в сцене: %1 (деталей %2)\nПерерисовка кадра: %3 мс (≈ %4 кадров/с)\n"
                                     "Присадка в отображении: %5\n\n%6")
                                 .arg(view_->displayedCount())
                                 .arg(parts)
                                 .arg(ms, 0, 'f', 2)
                                 .arg(ms > 0 ? 1000.0 / ms : 0, 0, 'f', 0)
                                 .arg(ctl_->showOperations() ? "включена" : "выключена (бруски)")
                                 .arg(view_->glInfo()));
}

void MainWindow::runRenderTest(const QString& dir) {
    QDir().mkpath(dir);
    auto* t = new QTimer(this);
    auto step = std::make_shared<int>(0);
    connect(t, &QTimer::timeout, this, [this, t, step, dir] {
        const int q = *step;
        if (q == 0) { setMode(WorkMode::Model3D); view_->setStandardView(V3d_XposYnegZpos); }
        if (q >= 1 && q <= 4) {
            setMode(WorkMode::Render);
            qualityBox_->setCurrentIndex(q - 1);
        }
        QElapsedTimer et;
        et.start();
        QString err;
        if (q == 4) {  // накопление: 1 проход против 64
            view_->setRenderPasses(1);
            view_->renderImage(960, 600, &err).save(dir + "/render_q3_1pass.png");
            view_->setRenderPasses(128);
        }
        const QImage img = view_->renderImage(960, 600, &err);
        const QString name = q == 0 ? "model3d" : QString("render_q%1").arg(q - 1);
        img.save(dir + "/" + name + ".png");
        std::printf("%s: %s, %lld мс %s\n", name.toUtf8().constData(), img.isNull() ? "ОШИБКА" : "ok", et.elapsed(),
                    err.toUtf8().constData());
        std::fflush(stdout);
        if (++*step > 4) {
            t->stop();
            std::printf("%s\nКадр 3D: %.2f мс\n", view_->glInfo().toUtf8().constData(), view_->measureRedraw(30));
            qApp->exit(0);
        }
    });
    QTimer::singleShot(4000, t, [t] { t->start(1500); });
}

void MainWindow::showAbout() {
    QMessageBox::about(this, "О программе",
                       QString("<b>Furni3D</b> 0.1.0 — технический прототип (этап 1 ТЗ FURNITURE CAD PRO)<br><br>"
                               "Геометрическое ядро: Open CASCADE Technology %1<br>Интерфейс: Qt %2<br><br>"
                               "Одна модель → пересчёт по правилам → проверки → тела OCCT → 3D, рендер, спецификация, экспорт.")
                           .arg(OCC_VERSION_COMPLETE, qVersion()));
}


// Связь «точка к точке»: точка A детали встаёт в точку B другой детали со смещением (мм, оси изделия)
void MainWindow::mateDialog(const DimPick& a, const DimPick& b) {
    const Part* pa = ctl_->findPart(a.partId.toStdString());
    const Part* pb = ctl_->findPart(b.partId.toStdString());
    if (!pa || !pb) return;
    const std::string asmId = pa->assemblyId;
    const auto d = ctl_->worldToAssembly(asmId, {a.x - b.x, a.y - b.y, a.z - b.z}, true);   // где точка A сейчас относительно B
    std::array<double, 3> fa{}, fb{};
    ctl_->partPointFractions(pa->id, {a.x, a.y, a.z}, fa);
    ctl_->partPointFractions(pb->id, {b.x, b.y, b.z}, fb);
    QDialog dlg(this);
    dlg.setWindowTitle("Позиционировать деталь");
    auto* f = new QFormLayout(&dlg);
    auto* head = new QLabel(QString("<b>%1</b> «%2»<br>→ %3 «%4»")
                                .arg(QString::fromStdString(matePointName(fa)), QString::fromStdString(pa->name),
                                     QString::fromStdString(matePointName(fb)), QString::fromStdString(pb->name)));
    f->addRow(head);
    std::array<QDoubleSpinBox*, 3> sp{};
    static const char* names[] = {"Смещение X:", "Смещение Y:", "Смещение Z:"};
    for (int i = 0; i < 3; ++i) {
        sp[i] = new QDoubleSpinBox;
        sp[i]->setRange(-10000, 10000);
        sp[i]->setDecimals(1);
        sp[i]->setSuffix(" мм");
        sp[i]->setValue(0);
        f->addRow(names[i], sp[i]);
    }
    auto* cur = new QPushButton(QString("Как сейчас (%1; %2; %3)")
                                    .arg(QString::number(d[0], 'f', 0), QString::number(d[1], 'f', 0), QString::number(d[2], 'f', 0)));
    cur->setToolTip("Оставить деталь где она есть — только запомнить связь");
    connect(cur, &QPushButton::clicked, &dlg, [sp, d] { for (int i = 0; i < 3; ++i) sp[i]->setValue(d[i]); });
    f->addRow(cur);
    auto* hint = new QLabel("0 — точки совпадают. Оси — изделия (у неповёрнутого — как у мира). "
                            "Связь сохраняется: «" + QString::fromStdString(pb->name) + "» сдвинется — деталь поедет следом. "
                            "Изменить или удалить — в свойствах детали, раздел «Связь».");
    hint->setWordWrap(true);
    hint->setStyleSheet("color: gray");
    f->addRow(hint);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    f->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    sp[0]->setFocus();
    sp[0]->selectAll();
    if (dlg.exec() != QDialog::Accepted) return;
    const QString pid = a.partId;
    if (!ctl_->addMate(pa->id, {a.x, a.y, a.z}, pb->id, {b.x, b.y, b.z}, {sp[0]->value(), sp[1]->value(), sp[2]->value()}).empty())
        view_->selectObject(pid.toStdString());
}

// Анимация фасадов: для каждой двери — ось петель (сторона — по чашкам петель), для ящика — выдвижение всех его деталей
void MainWindow::updateFrontAnims() {
    std::vector<FrontAnim> out;
    const Project& prj = ctl_->project();
    for (const auto& g : ctl_->generated()) {
        const Assembly* a = prj.assembly(g.assemblyId);
        if (!a) continue;
        const Placement& pl = a->placement;
        const double ang = pl.rotZ * M_PI / 180.0, c = std::cos(ang), s = std::sin(ang);
        auto toWorld = [&](double x, double y, double z) { return gp_Pnt(pl.x + c * x - s * y, pl.y + s * x + c * y, pl.z + z); };
        // фасад из своего компонента — несколько деталей: поворачиваются вокруг края всего фасада
        struct Group { double x0 = 1e18, x1 = -1e18, z0 = 1e18, z1 = -1e18, y0 = 1e18; int left = 0, right = 0; };
        std::map<std::string, Group> groups;
        for (const auto& p : g.parts) {
            if (p.groupKey.empty() || (p.role != PartRole::Door && p.role != PartRole::DrawerFront)) continue;
            Group& gr = groups[p.groupKey];
            const auto e = p.extent();
            gr.x0 = std::min(gr.x0, p.x0); gr.x1 = std::max(gr.x1, p.x0 + e[0]);
            gr.z0 = std::min(gr.z0, p.z0); gr.z1 = std::max(gr.z1, p.z0 + e[2]);
            gr.y0 = std::min(gr.y0, p.y0);
        }
        for (const auto& p : g.parts)
            if (auto it = groups.find(p.groupKey); it != groups.end())
                for (const auto& o : p.ops)
                    if (o.purpose == "чашка петли") (p.x0 + o.p1 < (it->second.x0 + it->second.x1) / 2 ? it->second.left : it->second.right)++;
        // ящик → длина направляющей (из ведомости: встроенный и свой короб одинаково)
        auto runnerLen = [&](const Id& zone) {
            for (const auto& h : g.hardware) if (h.id == derivedId(a->id, "hw.runner." + zone) && h.length > 0) return h.length;
            for (const auto& p : g.parts) if (p.roleKey == "dbottom." + zone) return p.width;
            return 400.0;
        };
        for (const auto& p : g.parts) {
            const auto e = p.extent();
            bool flap = false, fixed = false;
            for (const auto& fr : a->fronts) {
                flap |= fr.id == p.frontId && fr.kind == FrontKind::Flap;
                fixed |= fr.id == p.frontId && fr.kind == FrontKind::Fixed;
            }
            if (fixed) continue;   // фальш-панель не открывается
            const Group* grp = nullptr;
            if (auto it = groups.find(p.groupKey); it != groups.end()) grp = &it->second;
            if ((p.role == PartRole::Door || p.role == PartRole::Glass) && flap) {   // откидной: ось — верхняя кромка, поднимается вверх
                FrontAnim f;
                f.partId = QString::fromStdString(p.id);
                f.rotate = true;
                f.axisPt = toWorld(grp ? grp->x0 : p.x0, grp ? grp->y0 : p.y0, grp ? grp->z1 : p.z0 + e[2]);
                f.axisDir = gp_Dir(c, s, 0);
                f.angleDeg = -100;
                out.push_back(f);
                continue;
            }
            if (p.role == PartRole::Door && !p.frontId.empty()) {
                // петли — где чашки; без чашек — по названию («правая» — справа)
                int left = 0, right = 0;
                if (grp) { left = grp->left; right = grp->right; }
                else for (const auto& o : p.ops) if (o.purpose == "чашка петли") (o.p1 < p.length / 2 ? left : right)++;
                bool hingeLeft = left || right ? left >= right : p.roleKey.size() < 2 || p.roleKey.substr(p.roleKey.size() - 2) != ".R";
                FrontAnim f;
                f.partId = QString::fromStdString(p.id);
                f.rotate = true;
                const double ex0 = grp ? grp->x0 : p.x0, ex1 = grp ? grp->x1 : p.x0 + e[0];
                f.axisPt = toWorld(hingeLeft ? ex0 : ex1, grp ? grp->y0 : p.y0, p.z0);
                f.angleDeg = hingeLeft ? -100 : 100;
                out.push_back(f);
                // стекло рамочной двери поворачивается вместе с ней
                for (const auto& q : g.parts)
                    if (q.role == PartRole::Glass && q.roleKey == "glass." + p.roleKey) {
                        FrontAnim gf = f;
                        gf.partId = QString::fromStdString(q.id);
                        out.push_back(gf);
                    }
                continue;
            }
            // своя подвижная панель свободной модели: петли слева/справа, откидная, выдвижная
            if (p.custom && p.motion != PartMotion::None) {
                FrontAnim f;
                f.partId = QString::fromStdString(p.id);
                switch (p.motion) {
                    case PartMotion::HingeLeft: case PartMotion::HingeRight: {
                        const bool L = p.motion == PartMotion::HingeLeft;
                        f.rotate = true;
                        f.axisPt = toWorld(L ? p.x0 : p.x0 + e[0], p.y0, p.z0);
                        f.angleDeg = L ? -100 : 100;
                        break;
                    }
                    case PartMotion::FlapUp: case PartMotion::FlapDown: {
                        const bool up = p.motion == PartMotion::FlapUp;
                        f.rotate = true;
                        f.axisPt = toWorld(p.x0, p.y0, up ? p.z0 + e[2] : p.z0);
                        f.axisDir = gp_Dir(c, s, 0);
                        f.angleDeg = up ? -100 : 90;
                        break;
                    }
                    default: {
                        double depth = 0;
                        for (const auto& q : g.parts) depth = std::max(depth, q.y0 + q.extent()[1]);
                        f.rotate = false;
                        f.slide = gp_Vec(s * depth * 0.6, -c * depth * 0.6, 0);
                        break;
                    }
                }
                out.push_back(f);
                continue;
            }
            const bool drawerPart = p.role == PartRole::DrawerFront || p.role == PartRole::DrawerSide || p.role == PartRole::DrawerBack ||
                                    p.role == PartRole::DrawerBottom || p.motion == PartMotion::Slide;
            if (!drawerPart || p.zoneId.empty() || p.custom) continue;
            const double len = runnerLen(p.zoneId);
            FrontAnim f;
            f.partId = QString::fromStdString(p.id);
            f.rotate = false;
            f.slide = gp_Vec(s * len * 0.75, -c * len * 0.75, 0);   // (0, −выдвижение, 0) в осях изделия
            out.push_back(f);
        }
    }
    view_->setFrontAnims(out);
}

// Ниши всех видимых изделий для 3D (габарит в свету + переход в мир); фасады — прозрачные в режиме «Ниши»
void MainWindow::updateZoneViews() {
    std::vector<ZoneView> out;
    QSet<QString> ghost;
    const Project& prj = ctl_->project();
    for (const auto& g : ctl_->generated()) {
        const Assembly* a = prj.assembly(g.assemblyId);
        if (!a || !a->visible) continue;
        gp_Trsf tr;
        tr.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), a->placement.rotZ * M_PI / 180.0);
        gp_Trsf mv;
        mv.SetTranslation(gp_Vec(a->placement.x, a->placement.y, a->placement.z));
        const gp_Trsf toWorld = mv * tr;
        for (const auto& z : g.zones) {
            ZoneView v;
            v.asmId = QString::fromStdString(a->id);
            v.zoneId = QString::fromStdString(z.id);
            v.name = QString::fromStdString(z.name);
            v.leaf = z.leaf;
            v.lo[0] = z.x0; v.lo[1] = z.y0; v.lo[2] = z.z0;
            v.hi[0] = z.x1; v.hi[1] = z.y1; v.hi[2] = z.z1;
            if (a->mirrored) {   // ниши считаются до зеркала — отражаем по ширине, как детали
                const double W = a->params.get("W");
                v.lo[0] = W - z.x1; v.hi[0] = W - z.x0;
            }
            v.toWorld = toWorld;
            out.push_back(v);
        }
        for (const auto& p : g.parts)
            if (p.role == PartRole::Door || p.role == PartRole::DrawerFront || p.role == PartRole::Glass) ghost.insert(QString::fromStdString(p.id));
    }
    view_->setZones(out, ghost);
}

// Меню ниши в 3D — те же команды, что в панели свойств
void MainWindow::zoneMenu(const QString& asmIdQ, const QString& zoneIdQ, const QPoint& at, double ax, double az) {
    const Id aid = asmIdQ.toStdString(), zid = zoneIdQ.toStdString();
    const Assembly* a = ctl_->project().assembly(aid);
    if (!a) return;
    const Zone* z = a->root.find(zid);
    if (!z) return;
    QMenu m(this);
    auto askInt = [this](const QString& t, const QString& l, int def, int lo, int hi, int& out) {
        bool ok = false;
        out = QInputDialog::getInt(this, t, l, def, lo, hi, 1, &ok);
        return ok;
    };
    if (z->leaf()) {
        m.addAction(QString("⫴ Стойка здесь (X = %1)").arg(ax, 0, 'f', 0), this, [=] { insertPanelAt(asmIdQ, zoneIdQ, true, ax, az); });
        m.addAction(QString("▤ Полка здесь (Z = %1)").arg(az, 0, 'f', 0), this, [=] { insertPanelAt(asmIdQ, zoneIdQ, false, ax, az); });
        m.addSeparator();
        m.addAction("⫴ Стойки поровну…", this, [=] { int n = 2; if (askInt("Стойки", "На сколько частей разделить по ширине:", 2, 2, 12, n)) ctl_->splitZoneCmd(aid, zid, SplitAxis::X, n); });
        m.addAction("☰ Полки поровну…", this, [=] { int n = 3; if (askInt("Полки", "Сколько полок:", 3, 1, 30, n)) ctl_->shelvesCmd(aid, zid, n, true); });
        m.addAction("☰ Полки по шагу", this, [=] { ctl_->shelvesCmd(aid, zid, 0, true); });
        m.addAction("▥ Ящики…", this, [=] { int n = 2; if (askInt("Ящики", "Сколько ящиков:", 2, 1, 10, n)) ctl_->drawersCmd(aid, zid, n); });
        m.addAction("⎯ Штанга", this, [=] { ctl_->fillCmd(aid, zid, ZoneFill::Rod); });
        if (z->fill != ZoneFill::Empty) m.addAction("○ Пусто", this, [=] { ctl_->fillCmd(aid, zid, ZoneFill::Empty); });
    }
    // родительское деление: очистить нишу целиком (все разделители)
    int idx = -1;
    Assembly tmp = *a;
    if (const Zone* par = tmp.root.parentOf(zid, &idx)) {
        const Id pid = par->id;
        m.addAction("✕ Очистить родительскую нишу", this, [=] { ctl_->clearZoneCmd(aid, pid); });
    }
    m.addSeparator();
    if (const Front* f = frontOf(*a, zid)) {
        const Id fid = f->id;
        m.addAction("✕ Убрать фасад", this, [=] { ctl_->removeFrontCmd(aid, fid); });
    } else {
        m.addAction("▭ Дверь на нишу", this, [=] { ctl_->addFrontCmd(aid, {zid}, FrontKind::Door); });
        m.addAction("▭ Откидной фасад", this, [=] { ctl_->addFrontCmd(aid, {zid}, FrontKind::Flap, HingeSide::Top); });
    }
    m.exec(at);
}

// Панель в точке курсора: стойка (по X) или полка (по Z) делит нишу там, куда указали
void MainWindow::insertPanelAt(const QString& asmIdQ, const QString& zoneIdQ, bool vertical, double ax, double az) {
    const Id aid = asmIdQ.toStdString(), zid = zoneIdQ.toStdString();
    const ZoneBox* zb = ctl_->zoneBox(aid, zid);
    const Assembly* a = ctl_->project().assembly(aid);
    if (!zb || !a) return;
    double pos = vertical ? ax : az;
    if (vertical && a->mirrored) pos = a->params.get("W") - ax;
    double t = 16;
    if (auto it = a->materialSlots.find("body"); it != a->materialSlots.end())
        if (const Material* m = ctl_->project().material(it->second)) t = m->thickness;
    const double at = (vertical ? pos - zb->x0 : pos - zb->z0) - t / 2;   // ниша до панели — в свету
    const double minZ = ctl_->project().methodOf(*a).minZone;
    const double span = vertical ? zb->x1 - zb->x0 : zb->z1 - zb->z0;
    if (at < minZ || span - at - t < minZ) {
        statusBar()->showMessage(QString("Слишком близко к краю ниши: остаток меньше %1 мм").arg(minZ, 0, 'f', 0), 4000);
        return;
    }
    if (!ctl_->splitZoneCmd(aid, zid, vertical ? SplitAxis::X : SplitAxis::Z, 2, std::round(at)))
        statusBar()->showMessage("Панель ставится в пустую нишу (без деления)", 4000);
}

// Ряд кухни у стены: помещение, стена (с длиной), стандарт
void MainWindow::kitchenRowDialog() {
    const Project& prj = ctl_->project();
    if (prj.rooms.empty()) {
        statusBar()->showMessage("Сначала постройте помещение (Инструменты → Помещение) или выберите «Ряд кухни без помещения»", 6000);
        return;
    }
    QDialog dlg(this);
    dlg.setWindowTitle("Ряд кухни у стены");
    auto* f = new QFormLayout(&dlg);
    auto* room = new QComboBox;
    for (const auto& r : prj.rooms) room->addItem(QString::fromStdString(r.name));
    auto* wall = new QComboBox;
    auto fillWalls = [&prj, room, wall] {
        wall->clear();
        const Room& r = prj.rooms[size_t(std::max(0, room->currentIndex()))];
        for (int i = 0; i < int(r.points.size()); ++i)
            wall->addItem(QString("Стена %1 — %2 мм").arg(i + 1).arg(wallLength(r, i), 0, 'f', 0));
    };
    fillWalls();
    connect(room, &QComboBox::currentIndexChanged, &dlg, fillWalls);
    auto* st = new QComboBox;
    for (const auto& s : prj.kitchenStandards) st->addItem(QString::fromStdString(s.name), QString::fromStdString(s.id));
    f->addRow("Помещение:", room);
    f->addRow("Стена:", wall);
    f->addRow("Стандарт кухни:", st);
    auto* hint = new QLabel("Модули встанут спиной к стене, фасадами в комнату. Длина ряда = длина стены; "
                            "доборная панель возьмёт остаток. Модули — меню «Кухня → Добавить модуль».");
    hint->setWordWrap(true);
    hint->setStyleSheet("color: gray");
    f->addRow(hint);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    f->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return;
    const Id id = ctl_->addKitchenRow(room->currentIndex(), wall->currentIndex(), st->currentData().toString().toStdString());
    if (id.empty()) return;
    selectId(Q(id), false);
    view_->selectObject(id);
}

// Модуль в ряд: выбранный ряд или ряд выбранного модуля (вставка после выбранного модуля)
void MainWindow::addKitchenModuleUI(KitchenModule kind) {
    const Project& prj = ctl_->project();
    const Assembly* sel = prj.assembly(selected_.toStdString());
    if (!sel)
        if (const Part* p = ctl_->findPart(selected_.toStdString())) sel = prj.assembly(p->assemblyId);
    Id rowId, after;
    if (sel && sel->type == AssemblyType::KitchenRow) rowId = sel->id;
    else if (sel && !sel->kitchenRow.empty()) { rowId = sel->kitchenRow; after = sel->id; }
    if (rowId.empty()) {
        for (const auto& a : prj.assemblies) if (a.type == AssemblyType::KitchenRow) rowId = a.id;   // единственный/последний ряд
        if (rowId.empty()) {
            statusBar()->showMessage("Сначала создайте ряд кухни (Кухня → Ряд кухни у стены)", 5000);
            return;
        }
    }
    double w = kind == KitchenModule::Corner ? 1000 : kind == KitchenModule::WallCorner ? 600 : kind == KitchenModule::Filler ? 0 : 600;
    if (kind != KitchenModule::Filler) {
        bool ok = false;
        w = QInputDialog::getDouble(this, kitchenModuleName(kind), "Ширина модуля, мм:", w, 150, 2400, 0, &ok);
        if (!ok) return;
    }
    const Id id = ctl_->addKitchenModule(rowId, kind, w, after);
    if (id.empty()) return;
    selectId(Q(id), false);
    view_->selectObject(id);
    if (kind == KitchenModule::Filler)
        statusBar()->showMessage("Доборная панель берёт остаток длины ряда (задайте длину места у стены в свойствах ряда)", 6000);
}

// Стандарты кухни: свои наборы размеров
void MainWindow::kitchenStandardsDialog() {
    std::vector<KitchenStandard> lib = ctl_->project().kitchenStandards;
    QDialog dlg(this);
    dlg.setWindowTitle("Стандарты кухни");
    auto* lay = new QHBoxLayout(&dlg);
    auto* list = new QListWidget;
    list->setMinimumWidth(200);
    auto* right = new QVBoxLayout;
    auto* form = new QFormLayout;
    auto* name = new QLineEdit;
    form->addRow("Название:", name);
    struct Field { const char* label; double KitchenStandard::*m; double lo, hi; };
    const Field fields[] = {
        {"Верх столешницы от пола:", &KitchenStandard::counterTop, 600, 1100},
        {"Толщина столешницы:", &KitchenStandard::counterThickness, 10, 80},
        {"Свес столешницы спереди:", &KitchenStandard::counterOverhang, 0, 100},
        {"Глубина нижних:", &KitchenStandard::baseDepth, 250, 800},
        {"Опоры / цоколь:", &KitchenStandard::plinth, 0, 250},
        {"Цоколь от края корпуса:", &KitchenStandard::plinthInset, 0, 150},
        {"Низ навесных от пола:", &KitchenStandard::wallBottom, 1000, 2000},
        {"Высота навесных:", &KitchenStandard::wallHeight, 200, 1200},
        {"Глубина навесных:", &KitchenStandard::wallDepth, 150, 600},
        {"Высота пеналов:", &KitchenStandard::tallHeight, 1200, 2800},
        {"Стеновая панель (0 — нет):", &KitchenStandard::wallPanel, 0, 20},
        {"От варочной до вытяжки, не меньше:", &KitchenStandard::hoodClearance, 400, 900},
    };
    std::vector<QDoubleSpinBox*> spins;
    for (const auto& fd : fields) {
        auto* sb = new QDoubleSpinBox;
        sb->setRange(fd.lo, fd.hi);
        sb->setDecimals(0);
        sb->setSuffix(" мм");
        form->addRow(fd.label, sb);
        spins.push_back(sb);
    }
    right->addLayout(form);
    auto* row = new QHBoxLayout;
    auto* copy = new QPushButton("⧉ Копия");
    auto* del = new QPushButton("✕ Удалить");
    row->addWidget(copy);
    row->addWidget(del);
    right->addLayout(row);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    right->addWidget(bb);
    lay->addWidget(list);
    lay->addLayout(right, 1);
    int cur = -1;
    auto load = [&](int i) {
        cur = i;
        if (i < 0 || i >= int(lib.size())) return;
        const QSignalBlocker b0(name);
        name->setText(QString::fromStdString(lib[size_t(i)].name));
        for (size_t k = 0; k < spins.size(); ++k) {
            const QSignalBlocker b(spins[k]);
            spins[k]->setValue(lib[size_t(i)].*(fields[k].m));
        }
    };
    auto store = [&] {
        if (cur < 0 || cur >= int(lib.size())) return;
        lib[size_t(cur)].name = name->text().trimmed().isEmpty() ? lib[size_t(cur)].name : name->text().trimmed().toStdString();
        for (size_t k = 0; k < spins.size(); ++k) lib[size_t(cur)].*(fields[k].m) = spins[k]->value();
        if (QListWidgetItem* it = list->item(cur)) it->setText(QString::fromStdString(lib[size_t(cur)].name));
    };
    for (const auto& s : lib) list->addItem(QString::fromStdString(s.name));
    connect(list, &QListWidget::currentRowChanged, &dlg, [&](int i) { store(); load(i); });
    connect(name, &QLineEdit::editingFinished, &dlg, [&] { store(); });
    for (auto* sb : spins) connect(sb, &QDoubleSpinBox::valueChanged, &dlg, [&](double) { store(); });
    connect(copy, &QPushButton::clicked, &dlg, [&] {
        store();
        KitchenStandard s = lib[size_t(std::max(0, cur))];
        s.id = newId();
        s.name += " (копия)";
        lib.push_back(s);
        list->addItem(QString::fromStdString(s.name));
        list->setCurrentRow(int(lib.size()) - 1);
    });
    connect(del, &QPushButton::clicked, &dlg, [&] {
        if (lib.size() <= 1 || cur < 0) return;
        for (const auto& a : ctl_->project().assemblies)
            if (a.type == AssemblyType::KitchenRow && a.row.standardId == lib[size_t(cur)].id) {
                QMessageBox::information(&dlg, "Стандарты кухни", "Стандарт используется рядом «" + QString::fromStdString(a.name) + "»");
                return;
            }
        lib.erase(lib.begin() + cur);
        delete list->takeItem(cur);
        cur = -1;
        list->setCurrentRow(0);
    });
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    list->setCurrentRow(0);
    if (dlg.exec() != QDialog::Accepted) return;
    store();
    ctl_->setKitchenStandards(lib);
}

// Кромка в 3D: полоска толщиной кромки (не меньше 0,6 мм) вдоль кромлёного торца, чуть наружу — поверх тела детали
void MainWindow::updateEdgeStrips() {
    std::vector<std::pair<TopoDS_Shape, Quantity_Color>> out;
    if (showEdges_) {
        const Project& prj = ctl_->project();
        for (const auto& g : ctl_->generated()) {
            const Assembly* a = prj.assembly(g.assemblyId);
            if (!a || !a->visible) continue;
            const gp_Trsf at = assemblyTrsf(a->placement);
            for (const auto& p : g.parts) {
                if (!ctl_->partShown(*a, p)) continue;
                std::string cerr;
                const auto segs = p.contour.empty() ? std::vector<ContourSeg>{} : contourSegments(p.contour, p.length, p.width, &cerr);
                if (!segs.empty() && cerr.empty()) {
                    // фигурная деталь: полоска по участкам контура (дуги — ломаной), углы — по кромке соседних сторон
                    std::array<bool, 4> edged;
                    for (int k = 0; k < 4; ++k) edged[size_t(k)] = prj.edge(p.edges[size_t(k)]) != nullptr;
                    for (size_t si = 0; si < segs.size(); ++si) {
                        const int side = segmentEdgeSide(segs, si, edged);
                        if (side < 0) continue;
                        const EdgeBand* e = prj.edge(p.edges[size_t(side)]);
                        if (!e) continue;
                        const double th = std::max(0.6, e->thickness), o = 0.3, T = p.thickness;
                        std::vector<ContourSeg> one{segs[si]};
                        auto pts = contourPolyline(one);
                        pts.push_back({segs[si].u1, segs[si].v1});
                        const QColor c(QString::fromStdString(e->color));
                        const QColor shown = c.lightness() > 200 ? c.darker(125) : c;
                        for (size_t k = 0; k + 1 < pts.size(); ++k) {
                            const double du = pts[k + 1].first - pts[k].first, dv = pts[k + 1].second - pts[k].second;
                            const double l = std::hypot(du, dv);
                            if (l < 1e-6) continue;
                            // полоска вдоль участка: от −o снаружи до th внутрь (правая нормаль — наружу)
                            TopoDS_Shape box = BRepPrimAPI_MakeBox(gp_Pnt(0, -o, -o), gp_Pnt(l, th, T + o)).Shape();
                            gp_Trsf rot, mv;
                            rot.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp_Dir(0, 0, 1)), std::atan2(dv, du));
                            mv.SetTranslation(gp_Vec(pts[k].first, pts[k].second, 0));
                            box = box.Moved(TopLoc_Location(at.Multiplied(partLocalTrsf(p)).Multiplied(mv).Multiplied(rot)));
                            out.push_back({box, Quantity_Color(shown.redF(), shown.greenF(), shown.blueF(), Quantity_TOC_sRGB)});
                        }
                    }
                    continue;
                }
                for (int i = 0; i < 4; ++i) {
                    const EdgeBand* e = prj.edge(p.edges[size_t(i)]);
                    if (!e) continue;
                    const double th = std::max(0.6, e->thickness), o = 0.3, T = p.thickness;
                    gp_Pnt lo, hi;
                    if (i == 0) { lo = gp_Pnt(-o, 0, -o); hi = gp_Pnt(th, p.width, T + o); }
                    else if (i == 1) { lo = gp_Pnt(p.length - th, 0, -o); hi = gp_Pnt(p.length + o, p.width, T + o); }
                    else if (i == 2) { lo = gp_Pnt(0, -o, -o); hi = gp_Pnt(p.length, th, T + o); }
                    else { lo = gp_Pnt(0, p.width - th, -o); hi = gp_Pnt(p.length, p.width + o, T + o); }
                    TopoDS_Shape box = BRepPrimAPI_MakeBox(lo, hi).Shape();
                    box = box.Moved(TopLoc_Location(at.Multiplied(partLocalTrsf(p))));
                    const QColor c(QString::fromStdString(e->color));
                    // светлый декор — чуть темнее, чтобы полоска была видна на белой детали
                    const QColor shown = c.lightness() > 200 ? c.darker(125) : c;
                    out.push_back({box, Quantity_Color(shown.redF(), shown.greenF(), shown.blueF(), Quantity_TOC_sRGB)});
                }
            }
        }
    }
    view_->setEdgeStrips(out);
}

// Скрыть выбранное: внутри изделия — детали, иначе изделия целиком
void MainWindow::hideSelection() {
    std::vector<Id> ids = view_->pickedItems();
    if (ids.empty() && !selected_.isEmpty()) ids.push_back(selected_.toStdString());
    if (ids.empty()) { statusBar()->showMessage("Выберите деталь или изделие, затем H", 3000); return; }
    std::vector<Id> parts;
    for (const auto& id : ids) {
        if (ctl_->findPart(id)) parts.push_back(id);
        else ctl_->setVisible(id, false);
    }
    if (!parts.empty()) ctl_->setPartsHidden(parts, true);
    while (view_->stepBackSelection()) {}   // снять выделение и размеры скрытого
    selected_.clear();
    props_->showObject(QString());
}

// Показать только выбранное (изоляция, не сохраняется в файле)
void MainWindow::isolateSelection() {
    std::vector<Id> ids = view_->pickedItems();
    if (ids.empty() && !selected_.isEmpty()) ids.push_back(selected_.toStdString());
    if (ids.empty()) { statusBar()->showMessage("Выберите детали или изделия, затем Shift+H", 3000); return; }
    ctl_->isolate(ids);
}

// ===================== Библиотека модулей =====================
// Превью: вид спереди, детали сзади наперёд (фасады сверху), без освещения — как схема в каталоге
static QByteArray modulePreviewPng(const Project& prj0, const Assembly& a0) {
    Project q = prj0;
    Assembly a = a0;
    a.kitchenRow.clear();
    a.placement = Placement{};
    a.hiddenParts.clear();
    applyStandardSize(q, a);
    q.assemblies = {a};
    const auto gen = regenerateAll(q);
    if (gen.empty() || gen[0].parts.empty()) return {};
    std::vector<const Part*> parts;
    double x0 = 1e9, x1 = -1e9, z0 = 1e9, z1 = -1e9;
    for (const auto& p : gen[0].parts) {
        const Box3 b = partBox(p);
        x0 = std::min(x0, b.lo[0]); x1 = std::max(x1, b.hi[0]);
        z0 = std::min(z0, b.lo[2]); z1 = std::max(z1, b.hi[2]);
        parts.push_back(&p);
    }
    std::sort(parts.begin(), parts.end(), [](const Part* l, const Part* r) { return partBox(*l).lo[1] > partBox(*r).lo[1]; });
    const int S = 160, m = 8;
    QImage img(S, S, QImage::Format_ARGB32);
    img.fill(Qt::transparent);
    QPainter g(&img);
    g.setRenderHint(QPainter::Antialiasing);
    const double k = std::min((S - 2 * m) / std::max(1.0, x1 - x0), (S - 2 * m) / std::max(1.0, z1 - z0));
    const double ox = (S - (x1 - x0) * k) / 2, oy = (S - (z1 - z0) * k) / 2;
    for (const Part* p : parts) {
        const Box3 b = partBox(*p);
        const QRectF r(ox + (b.lo[0] - x0) * k, S - oy - (b.hi[2] - z0) * k, (b.hi[0] - b.lo[0]) * k, (b.hi[2] - b.lo[2]) * k);
        QColor fill(247, 247, 244);
        switch (p->role) {
            case PartRole::Door: case PartRole::DrawerFront: case PartRole::Filler: fill = QColor(233, 228, 218); break;
            case PartRole::Back: fill = QColor(205, 205, 205); break;
            case PartRole::Appliance: fill = QColor(150, 160, 170); break;
            case PartRole::Countertop: fill = QColor(184, 154, 116); break;
            case PartRole::Glass: fill = QColor(180, 215, 230, 160); break;
            default: break;
        }
        g.setBrush(fill);
        g.setPen(QPen(QColor(60, 64, 70), 1.0));
        g.drawRect(r);
    }
    g.end();
    QByteArray png;
    QBuffer buf(&png);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "PNG");
    return png;
}

QString MainWindow::modulesDir() {
    const QString dir = QSettings().value("modules/dir", defaultModulesDir()).toString();
    const int n = seedStandardModules(dir, ctl_->project(), modulePreviewPng);   // один раз: стандартные модули — файлами
    const int e = seedExampleComponents(dir, ctl_->project(), modulePreviewPng);  // и примеры компонентов (ящики, фасад, наполнение)
    if (n + e > 0) statusBar()->showMessage(QString("В библиотеку записаны стандартные модули и примеры: %1 · %2").arg(n + e).arg(dir), 8000);
    return dir;
}

// Куда ставить модуль: выбранный ряд или ряд выбранного модуля (после него); иначе последний ряд проекта
void MainWindow::currentRow(Id& rowId, Id& after) const {
    rowId.clear();
    after.clear();
    const Project& prj = ctl_->project();
    const Assembly* sel = prj.assembly(selected_.toStdString());
    if (!sel)
        if (const Part* p = ctl_->findPart(selected_.toStdString())) sel = prj.assembly(p->assemblyId);
    if (sel && sel->type == AssemblyType::KitchenRow) rowId = sel->id;
    else if (sel && !sel->kitchenRow.empty()) { rowId = sel->kitchenRow; after = sel->id; }
    if (rowId.empty())
        for (const auto& a : prj.assemblies) if (a.type == AssemblyType::KitchenRow) rowId = a.id;
}

void MainWindow::insertModuleFile(const QString& path, double width) {
    AssemblyTemplate t;
    ModuleInfo info;
    Diagnostics d;
    if (!loadModule(path, t, &info, d)) {
        QMessageBox::critical(this, "Модуль", "Не удалось прочитать модуль:\n" + path);
        return;
    }
    Id rowId, after;
    currentRow(rowId, after);
    std::vector<std::string> notes;
    const Id id = ctl_->insertLibraryModule(t, width, rowId, after, &notes);
    if (id.empty()) return;
    selectId(Q(id), false);
    view_->selectObject(id);
    QString msg = QString("«%1» — %2").arg(Q(info.name), rowId.empty() ? QString("в помещении (рядов кухни нет)") : QString("в ряду"));
    for (const auto& n : notes) msg += " · " + Q(n);
    statusBar()->showMessage(msg, 8000);
}

void MainWindow::saveToModuleLibrary(const QString& asmId) {
    const Assembly* a = ctl_->project().assembly(asmId.toStdString());
    if (!a || a->type == AssemblyType::KitchenRow) {
        statusBar()->showMessage("Выберите модуль или изделие, чтобы сохранить его в библиотеку", 5000);
        return;
    }
    const QString dir = modulesDir();
    QDialog dlg(this);
    dlg.setWindowTitle("Сохранить в библиотеку");
    auto* f = new QFormLayout(&dlg);
    QString cleanName = Q(a->name);
    if (cleanName.startsWith("✎ ")) cleanName = cleanName.mid(2);
    auto* name = new QLineEdit(cleanName);
    auto* group = new QComboBox;
    group->setEditable(true);
    QStringList groups{"Нижние", "Навесные", "Пеналы", "Изделия", "Ящики", "Фасады", "Наполнение ниш"};
    for (const auto& m : listModules(dir)) if (!groups.contains(Q(m.group))) groups << Q(m.group);
    group->addItems(groups);
    group->setCurrentText(mountGroup(mountOf(*a), a->module));
    f->addRow("Место установки:", new QLabel(componentMountName(mountOf(*a))));
    auto* desc = new QLineEdit;
    desc->setPlaceholderText("например: под встраиваемую микроволновку, с выдвижной корзиной");
    auto* wmin = new QDoubleSpinBox;
    auto* wmax = new QDoubleSpinBox;
    const Parameter* W = a->params.find("W");
    for (auto* sb : {wmin, wmax}) { sb->setRange(1, 4000); sb->setDecimals(0); sb->setSuffix(" мм"); }
    wmin->setValue(W ? W->minValue : 200);
    wmax->setValue(W ? W->maxValue : 1200);
    auto* wr = new QHBoxLayout;
    wr->addWidget(new QLabel("от"));
    wr->addWidget(wmin);
    wr->addWidget(new QLabel("до"));
    wr->addWidget(wmax);
    f->addRow("Название:", name);
    f->addRow("Группа:", group);
    f->addRow("Описание:", desc);
    f->addRow("Ширина при вставке:", wr);
    QPixmap pm;
    const QByteArray png = modulePreviewPng(ctl_->project(), *a);
    if (pm.loadFromData(png)) {
        auto* pv = new QLabel;
        pv->setPixmap(pm);
        f->addRow("Превью:", pv);
    }
    auto* note = new QLabel(QString("Папка: %1\nВ модуль войдут корпус, ниши, фасады, ящики, свои панели с формулами, материалы, "
                                    "кромка и метод. Своя ширина при вставке пересчитает панели по формулам.").arg(dir));
    note->setWordWrap(true);
    note->setStyleSheet("color: gray");
    f->addRow(note);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    f->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return;
    const std::string n = name->text().trimmed().isEmpty() ? cleanName.toStdString() : name->text().trimmed().toStdString();
    const std::string gname = group->currentText().trimmed().isEmpty() ? std::string("Изделия") : group->currentText().trimmed().toStdString();
    const QString path = moduleFileName(dir, gname, n);
    if (QFileInfo::exists(path) &&
        QMessageBox::question(this, "Модуль", "Модуль «" + Q(n) + "» уже есть в группе «" + Q(gname) + "». Заменить?") != QMessageBox::Yes)
        return;
    Assembly copy = *a;
    copy.name = n;
    if (copy.freeform) copy.design = {copy.params.get("W"), copy.params.get("D"), copy.params.get("H")};
    if (copy.freeform && (std::fabs(a->design[0] - copy.design[0]) > 0.01 || std::fabs(a->design[1] - copy.design[1]) > 0.01 ||
                          std::fabs(a->design[2] - copy.design[2]) > 0.01)) {
        // в файл — как видно сейчас: основа растяжения = текущий размер
        ctl_->setDesignToCurrent(a->id);
        if (const Assembly* re = ctl_->project().assembly(a->id)) { copy = *re; copy.name = n; }
    }
    const Id editsDef = copy.editsComponent;
    copy.editsComponent.clear();
    if (Parameter* p = copy.params.find("W")) { p->minValue = wmin->value(); p->maxValue = std::max(wmin->value(), wmax->value()); }
    QString err;
    if (!saveTemplateFile(path, moduleToJson(ctl_->project(), copy, n, gname, desc->text().trimmed().toStdString(), png), &err)) {
        QMessageBox::critical(this, "Модуль", "Не удалось сохранить модуль:\n" + err);
        return;
    }
    if (!editsDef.empty()) ctl_->setComponentSource(editsDef, path.toStdString(), gname);   // обновления — из этого файла
    statusBar()->showMessage("«" + Q(n) + "» сохранён в библиотеку: " + path, 8000);
    if (libPanel_) libPanel_->reload();
}

void MainWindow::emptyModuleDialog() {
    QDialog dlg(this);
    dlg.setWindowTitle("Пустой модуль");
    auto* f = new QFormLayout(&dlg);
    auto* line = new QComboBox;
    line->addItems({"Нижний (под столешницу)", "Навесной", "Пенал (высокий)"});
    auto* w = new QDoubleSpinBox;
    w->setRange(100, 2400); w->setDecimals(0); w->setSuffix(" мм"); w->setValue(600);
    auto* h = new QDoubleSpinBox;
    auto* d = new QDoubleSpinBox;
    for (auto* sb : {h, d}) { sb->setRange(0, 2800); sb->setDecimals(0); sb->setSuffix(" мм"); sb->setSpecialValueText("по стандарту"); }
    auto* name = new QLineEdit;
    name->setPlaceholderText("Свой модуль");
    f->addRow("Линия:", line);
    f->addRow("Ширина:", w);
    f->addRow("Высота:", h);
    f->addRow("Глубина:", d);
    f->addRow("Название:", name);
    Id rowId, after;
    currentRow(rowId, after);
    const Assembly* row = ctl_->project().assembly(rowId);
    auto* where = new QLabel(row ? "Встанет в ряд «" + Q(row->name) + "»" + (after.empty() ? QString(" в конец") : QString(" после выбранного модуля"))
                                 : QString("Рядов кухни нет — модуль встанет в помещение как изделие"));
    where->setWordWrap(true);
    where->setStyleSheet("color: gray");
    f->addRow(where);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    f->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return;
    const Id id = ctl_->addEmptyModule(line->currentIndex(), w->value(), name->text().trimmed().toStdString(), h->value(), d->value(), rowId, after);
    if (id.empty()) return;
    selectId(Q(id), false);
    view_->selectObject(id);
    statusBar()->showMessage("Пустой модуль: делите нишу (режим «Ниши», N), добавляйте свои панели (Свойства → «+ Своя деталь», "
                             "размеры формулами W, H, D, T), затем правой кнопкой → «Сохранить в библиотеку модулей»", 15000);
}

void MainWindow::moduleLibraryDialog(int mountFilter, const QString& asmId, const QString& target) {
    const QString dir = modulesDir();
    QDialog dlg(this);
    dlg.setWindowTitle(mountFilter < 0 ? QString("Библиотека компонентов") : QString("Библиотека: ") + componentMountName(ComponentMount(mountFilter)));
    dlg.resize(860, 560);
    auto* hl = new QHBoxLayout(&dlg);
    auto* leftCol = new QVBoxLayout;
    auto* search = new QLineEdit;
    search->setPlaceholderText("Поиск: название, группа, описание");
    search->setClearButtonEnabled(true);
    leftCol->addWidget(search);
    auto* tree = new QTreeWidget;
    tree->setHeaderLabels({"Модуль", "Размер"});
    tree->setIconSize(QSize(40, 40));
    tree->setColumnWidth(0, 300);
    leftCol->addWidget(tree, 1);
    hl->addLayout(leftCol, 3);
    auto* right = new QVBoxLayout;
    hl->addLayout(right, 2);
    auto* pv = new QLabel;
    pv->setMinimumSize(170, 170);
    pv->setAlignment(Qt::AlignCenter);
    right->addWidget(pv);
    auto* info = new QLabel;
    info->setWordWrap(true);
    info->setTextFormat(Qt::RichText);
    info->setOpenExternalLinks(true);   // ссылки в описании (каталог поставщика, инструкция)
    right->addWidget(info);
    auto* ff = new QFormLayout;
    auto* width = new QDoubleSpinBox;
    width->setDecimals(0);
    width->setSuffix(" мм");
    ff->addRow("Ширина:", width);
    right->addLayout(ff);
    Id rowId, after;
    currentRow(rowId, after);
    const Assembly* row = ctl_->project().assembly(rowId);
    auto* where = new QLabel;
    where->setWordWrap(true);
    where->setStyleSheet("color: gray");
    right->addWidget(where);
    auto whereText = [=](const ModuleInfo* m) -> QString {
        if (!m) return {};
        switch (m->mount) {
            case ComponentMount::Niche: return "Встанет в нишу: " + (target.isEmpty() && zoneSelId_.isEmpty() ? QString("выберите нишу (режим «Ниши», N) и вставьте")
                                                                                                         : QString("выбранную"));
            case ComponentMount::DrawerBox: return "Станет коробом ящика: выбранного (деталь или ниша ящика)";
            case ComponentMount::Front: return "Станет фасадом: выбранного (деталь фасада)";
            default:
                return row ? "Вставка в ряд «" + Q(row->name) + "»" + (after.empty() ? QString(" (в конец)") : QString(" (после выбранного)"))
                           : QString("Рядов кухни нет — встанет в помещение");
        }
    };
    auto* bIns = new QPushButton("Вставить");
    auto* bRen = new QPushButton("Переименовать / группа…");
    auto* bDel = new QPushButton("Удалить из библиотеки");
    auto* bDir = new QPushButton("Открыть папку");
    auto* bClose = new QPushButton("Закрыть");
    for (auto* b : {bIns, bRen, bDel, bDir}) right->addWidget(b);
    right->addStretch(1);
    right->addWidget(new QLabel("<span style='color:gray'>Папка: " + dir.toHtmlEscaped() + "</span>"));
    right->addWidget(bClose);
    std::vector<ModuleInfo> mods;
    auto reload = [&] {
        tree->clear();
        mods = listModules(dir);
        std::map<std::string, QTreeWidgetItem*> groups;
        const QString q = search->text().trimmed();
        for (size_t i = 0; i < mods.size(); ++i) {
            const ModuleInfo& m = mods[i];
            if (mountFilter >= 0 && int(m.mount) != mountFilter) continue;
            if (!q.isEmpty() && !(Q(m.name) + " " + Q(m.group) + " " + Q(m.description)).contains(q, Qt::CaseInsensitive)) continue;
            QTreeWidgetItem*& g = groups[m.group];
            if (!g) {
                g = new QTreeWidgetItem(tree, {Q(m.group)});
                g->setExpanded(true);
                g->setFlags(Qt::ItemIsEnabled);
            }
            auto* it = new QTreeWidgetItem(g, {Q(m.name) + (m.standard ? "  · стандартный" : ""),
                                               QString("%1×%2×%3").arg(m.W, 0, 'f', 0).arg(m.H, 0, 'f', 0).arg(m.D, 0, 'f', 0)});
            QPixmap pm;
            if (pm.loadFromData(m.preview)) it->setIcon(0, QIcon(pm));
            it->setData(0, Qt::UserRole, int(i));
        }
        tree->expandAll();
    };
    QObject::connect(search, &QLineEdit::textChanged, &dlg, [&] { reload(); });
    auto current = [&]() -> const ModuleInfo* {
        auto* it = tree->currentItem();
        if (!it || !it->parent()) return nullptr;
        const int i = it->data(0, Qt::UserRole).toInt();
        return i >= 0 && i < int(mods.size()) ? &mods[size_t(i)] : nullptr;
    };
    auto show = [&] {
        const ModuleInfo* m = current();
        for (auto* b : {bIns, bRen, bDel}) b->setEnabled(m != nullptr);
        width->setEnabled(m != nullptr);
        if (!m) { pv->clear(); info->clear(); return; }
        QPixmap pm;
        if (pm.loadFromData(m->preview)) pv->setPixmap(pm);
        else pv->setText("нет превью");
        QString desc = Q(m->description).toHtmlEscaped();
        static const QRegularExpression url(R"((https?://[^\s<]+))");
        desc.replace(url, "<a href=\"\\1\">\\1</a>");
        info->setText(QString("<b>%1</b><br>%2<br>%3 · своих панелей: %4")
                          .arg(Q(m->name).toHtmlEscaped(), desc,
                               m->mount != ComponentMount::Room && m->mount != ComponentMount::Row ? QString(componentMountName(m->mount))
                               : m->kind == KitchenModule::None ? QString("изделие") : QString(kitchenModuleName(m->kind)))
                          .arg(m->panels));
        width->setRange(m->wMax > m->wMin ? m->wMin : 1, m->wMax > m->wMin ? m->wMax : 4000);
        width->setValue(m->W);
        const bool sized = m->mount == ComponentMount::Room || m->mount == ComponentMount::Row;
        width->setEnabled(sized);   // ниша, ящик, фасад — размер от места
        where->setText(whereText(m));
    };
    connect(tree, &QTreeWidget::currentItemChanged, &dlg, show);
    auto doInsert = [&] {
        const ModuleInfo* m = current();
        if (!m) return;
        if (m->mount == ComponentMount::Room || m->mount == ComponentMount::Row) {
            insertModuleFile(m->path, width->value());
            dlg.accept();
            return;
        }
        AssemblyTemplate t;
        ModuleInfo mi;
        Diagnostics d;
        if (!loadModule(m->path, t, &mi, d)) { QMessageBox::critical(&dlg, "Библиотека", "Не удалось прочитать:\n" + m->path); return; }
        const Id def = ctl_->importLibraryComponent(t, m->path.toStdString());
        if (def.empty()) return;
        if (placeComponent(def, m->mount, asmId, target)) dlg.accept();
        else QMessageBox::information(&dlg, "Библиотека", "Компонент взят в проект, но не поставлен: " + whereText(m) +
                                                         ".\nЕго можно выбрать и потом — в свойствах ниши, ящика или фасада.");
    };
    connect(bIns, &QPushButton::clicked, &dlg, doInsert);
    connect(tree, &QTreeWidget::itemDoubleClicked, &dlg, [&](QTreeWidgetItem* it) { if (it && it->parent()) doInsert(); });
    connect(bDel, &QPushButton::clicked, &dlg, [&] {
        const ModuleInfo* m = current();
        if (!m) return;
        if (QMessageBox::question(&dlg, "Удалить модуль", "Удалить «" + Q(m->name) + "» из библиотеки? Файл будет удалён из папки.") != QMessageBox::Yes)
            return;
        QFile::remove(m->path);
        reload();
        show();
    });
    connect(bRen, &QPushButton::clicked, &dlg, [&] {
        const ModuleInfo* m = current();
        if (!m) return;
        bool ok = false;
        const QString n = QInputDialog::getText(&dlg, "Переименовать", "Название:", QLineEdit::Normal, Q(m->name), &ok).trimmed();
        if (!ok || n.isEmpty()) return;
        QStringList gl{"Нижние", "Навесные", "Пеналы", "Изделия", "Ящики", "Фасады", "Наполнение ниш"};
        for (const auto& x : mods) if (!gl.contains(Q(x.group))) gl << Q(x.group);
        const QString g = QInputDialog::getItem(&dlg, "Группа", "Группа:", gl, std::max(0, int(gl.indexOf(Q(m->group)))), true, &ok).trimmed();
        if (!ok || g.isEmpty()) return;
        AssemblyTemplate t;
        ModuleInfo mi;
        Diagnostics d;
        if (!loadModule(m->path, t, &mi, d)) return;
        Assembly a = t.data.assemblies.front();
        a.name = n.toStdString();
        const QString path = moduleFileName(dir, g.toStdString(), n.toStdString());
        if (path != m->path && QFileInfo::exists(path)) { QMessageBox::warning(&dlg, "Модуль", "Модуль с таким названием в этой группе уже есть"); return; }
        // правила и материалы модуля сохраняются из его же мини-проекта
        if (saveTemplateFile(path, moduleToJson(t.data, a, n.toStdString(), g.toStdString(), mi.description, mi.preview, mi.standard)) &&
            path != m->path)
            QFile::remove(m->path);
        reload();
    });
    connect(bDir, &QPushButton::clicked, &dlg, [dir] { QDesktopServices::openUrl(QUrl::fromLocalFile(dir)); });
    connect(bClose, &QPushButton::clicked, &dlg, &QDialog::reject);
    reload();
    show();
    dlg.exec();
}

void MainWindow::shapeOfSelection() {
    const Part* p = ctl_->findPart(selected_.toStdString());
    if (!p) { statusBar()->showMessage("«Форма…» — выберите деталь", 4000); return; }
    const Part copy = *p;
    std::array<bool, 4> edged;
    for (int k = 0; k < 4; ++k) edged[size_t(k)] = !copy.edges[size_t(k)].empty();
    ContourDialog d(Q(copy.name), copy.length, copy.width, copy.contour, edged, this);
    if (d.exec() == QDialog::Accepted) ctl_->setPartContourCmd(copy.id, d.contour());
}

void MainWindow::showRadialMenu() {
    const bool any = !selected_.isEmpty() || !view_->pickedItems().empty();
    const bool part = ctl_->findPart(selected_.toStdString()) != nullptr;
    auto find = [this](const QString& text) -> QAction* {
        for (QAction* a : findChildren<QAction*>()) if (a->text() == text) return a;
        return nullptr;
    };
    using Item = RadialMenu::Item;
    std::vector<Item> items;
    auto add = [&](const char* ic, const QString& text, const QString& hint, bool en, std::function<void()> fn) {
        items.push_back(Item{QIcon(QString(":/icons/%1.png").arg(ic)), text, hint, [this, text, fn] { lastRadial_ = fn; lastRadialText_ = text; fn(); }, en});
    };
    auto trig = [find](const QString& t) { return [find, t] { if (QAction* a = find(t)) a->trigger(); }; };
    add("draw_panel", "Панель", "Нарисовать панель по двум углам (D)", true, [this] { actDrawPanel_->setChecked(true); startDraw(1); });
    add("draw_opening", "В проём", "Панель в проём между деталями (G)", true, [this] { actDrawOpening_->setChecked(true); startDraw(2); });
    add("copy", "Копия", "Дублировать выбранное (Ctrl+D)", any, trig("Дублировать"));
    add("rotate", "Повернуть", "Повернуть на 90° (R)", any, trig("Повернуть на 90°"));
    add("delete", "Удалить", "Удалить выбранное (Del)", any, trig("Удалить выбранное"));
    add("mirror", "Зеркало", "Зеркальное исполнение (Ctrl+M)", any, trig("Зеркальное исполнение"));
    add("part", "Форма…", "Скругления, фаски, вырезы, дуги выбранной детали", part, [this] { shapeOfSelection(); });
    add("eye", "Скрыть", "Скрыть выбранное (H)", any, [this] { hideSelection(); });
    Item center{QIcon(), lastRadialText_, "Повторить", lastRadial_, bool(lastRadial_)};
    auto* m = new RadialMenu(std::move(items), center, this);
    m->popupAt(QCursor::pos(), Qt::Key_S);
}

QString MainWindow::selectedAssembly() const {
    if (selected_.isEmpty()) return {};
    if (const Part* p = ctl_->findPart(selected_.toStdString())) return Q(p->assemblyId);
    if (const Assembly* a = ctl_->project().assembly(selected_.toStdString()); a && a->type != AssemblyType::KitchenRow) return selected_;
    return {};
}

// Рисование: изделие-приёмник — выбранное (или уже начатое рисованием); пусто — первая панель создаст новое изделие
void MainWindow::startDraw(int tool) {
    if (tool == 0) { view_->setDrawTool(OcctView::DrawTool::None, view_->drawOrient(), 0); return; }
    const QString sel = selectedAssembly();
    if (!sel.isEmpty()) drawTarget_ = sel;
    else if (!ctl_->project().assembly(drawTarget_.toStdString())) drawTarget_.clear();
    PanelOrient o = PanelOrient::Horizontal;
    if (actOrient_[1] && actOrient_[1]->isChecked()) o = PanelOrient::Vertical;
    if (actOrient_[2] && actOrient_[2]->isChecked()) o = PanelOrient::Frontal;
    view_->setDrawScope(drawTarget_);
    view_->setDrawTool(tool == 1 ? OcctView::DrawTool::Corners : OcctView::DrawTool::Opening, o, ctl_->drawThickness(drawTarget_.toStdString()));
    const Assembly* a = ctl_->project().assembly(drawTarget_.toStdString());
    statusBar()->showMessage(a ? QString("Рисование в «%1»").arg(Q(a->name)) : QString("Рисование: первая панель создаст новое изделие"), 5000);
}

// Двойной щелчок в панели библиотеки: изделие — в ряд/помещение, компонент — на выбранное (как «Вставить» в окне)
void MainWindow::insertFromLibrary(const QString& path) {
    AssemblyTemplate t;
    ModuleInfo mi;
    Diagnostics d;
    if (!loadModule(path, t, &mi, d)) { statusBar()->showMessage("Не удалось прочитать: " + path, 6000); return; }
    if (mi.mount == ComponentMount::Room || mi.mount == ComponentMount::Row) { insertModuleFile(path, mi.W); return; }
    const Id def = ctl_->importLibraryComponent(t, path.toStdString());
    if (!def.empty()) placeComponent(def, mi.mount, {}, {});
}

// Брошено из панели библиотеки в 3D: изделие — на пол под курсором или в ряд кухни, на который брошено;
// компонент — в нишу под курсором (по точке попадания), на ящик или фасад под курсором. Shift — связанная копия.
void MainWindow::libraryDrop(const QString& path, const QString& owner, double x, double y, double z, bool hit, bool shift) {
    AssemblyTemplate t;
    ModuleInfo mi;
    Diagnostics d;
    if (!loadModule(path, t, &mi, d)) { statusBar()->showMessage("Не удалось прочитать: " + path, 6000); return; }
    const Project& prj = ctl_->project();
    const Part* part = ctl_->findPart(owner.toStdString());
    const Assembly* a = part ? prj.assembly(part->assemblyId) : prj.assembly(owner.toStdString());
    if (mi.mount == ComponentMount::Room || mi.mount == ComponentMount::Row) {
        Id rowId, after;
        if (a && a->type == AssemblyType::KitchenRow) rowId = a->id;
        else if (a && !a->kitchenRow.empty()) { rowId = a->kitchenRow; after = a->id; }
        std::vector<std::string> notes;
        // на полу — центром под курсором, передом к курсору
        const Id id = ctl_->insertLibraryModule(t, mi.W, rowId, after, &notes, rowId.empty() ? x - mi.W / 2 : std::numeric_limits<double>::quiet_NaN(),
                                                rowId.empty() ? y : 0, shift, path.toStdString());
        if (id.empty()) return;
        selectId(Q(id), false);
        view_->selectObject(id);
        QString msg = QString("«%1» — %2").arg(Q(mi.name), rowId.empty() ? QString("на полу") : QString("в ряду"));
        if (shift) msg += " · связанная копия: правка любой копии меняет все";
        for (const auto& n : notes) msg += " · " + Q(n);
        statusBar()->showMessage(msg, 8000);
        return;
    }
    if (!a) {
        statusBar()->showMessage(QString("«%1» — компонент: бросьте его на %2").arg(Q(mi.name),
                                     mi.mount == ComponentMount::Niche ? "нишу шкафа" : mi.mount == ComponentMount::DrawerBox ? "ящик" : "фасад"), 6000);
        return;
    }
    QString target;
    if (mi.mount == ComponentMount::Niche) {
        // ниша-лист, в которую попала точка (в координатах изделия); самая маленькая из подходящих
        gp_Pnt lp(x, y, z);
        lp.Transform(assemblyTrsf(a->placement).Inverted());
        double best = 1e300;
        for (const auto& g : ctl_->generated()) {
            if (g.assemblyId != a->id) continue;
            for (const auto& zb : g.zones) {
                if (!zb.leaf) continue;
                const double tol = 20;
                // по ширине и высоте; глубину не ограничиваем — точка часто на фасаде перед нишей
                if (lp.X() < zb.x0 - tol || lp.X() > zb.x1 + tol || lp.Z() < zb.z0 - tol || lp.Z() > zb.z1 + tol) continue;
                const double vol = (zb.x1 - zb.x0) * (zb.y1 - zb.y0) * (zb.z1 - zb.z0);
                if (vol < best) { best = vol; target = Q(zb.id); }
            }
        }
        if (target.isEmpty() && part) target = Q(part->zoneId);
        (void)hit;
    } else if (part) {
        target = mi.mount == ComponentMount::Front && !part->frontId.empty() ? Q(part->frontId) : Q(part->zoneId);
    }
    const QString asmId = Q(a->id);   // импорт добавляет изделия в проект — указатель a после него недействителен
    const Id def = ctl_->importLibraryComponent(t, path.toStdString());
    if (def.empty()) return;
    if (placeComponent(def, mi.mount, asmId, target) && shift)
        statusBar()->showMessage("Компонент поставлен. Компоненты ниш, ящиков и фасадов и так связаны: правка определения меняет все вставки", 8000);
}

// Компонент проекта → на место. Цель: явная (из свойств) или по выбору: ниша, деталь фасада, деталь ящика.
bool MainWindow::placeComponent(const Id& defId, ComponentMount mount, const QString& asmId0, const QString& target0) {
    const Project& prj = ctl_->project();
    QString asmId = asmId0, target = target0;
    if (target.isEmpty()) {
        if (mount == ComponentMount::Niche && !zoneSelId_.isEmpty()) { asmId = zoneSelAsm_; target = zoneSelId_; }
        else if (const Part* p = ctl_->findPart(selected_.toStdString())) {
            asmId = Q(p->assemblyId);
            target = mount == ComponentMount::Front && !p->frontId.empty() ? Q(p->frontId) : Q(p->zoneId);
        }
    }
    const Assembly* a = prj.assembly(asmId.toStdString());
    if (!a || target.isEmpty()) {
        statusBar()->showMessage(mount == ComponentMount::Niche ? "Выберите нишу (режим «Ниши», N) — компонент встанет в неё"
                                                                 : "Выберите деталь ящика или фасада — компонент встанет на него", 8000);
        return false;
    }
    const Id tid = target.toStdString();
    if (mount == ComponentMount::Niche) {
        const Zone* z = a->root.find(tid);
        if (!z || !z->leaf()) { statusBar()->showMessage("Компонент ставится в нишу без деления — выберите конечную нишу", 6000); return false; }
        return ctl_->setZoneComponent(a->id, tid, defId);
    }
    // фасад: по id фасада или по нише (фасад ящика); у ящика без записи фасада — запись создаётся
    Front f;
    bool found = false;
    for (const auto& x : a->fronts)
        if (x.id == tid || (x.kind == FrontKind::Drawer && !x.zones.empty() && x.zones.front() == tid)) { f = x; found = true; break; }
    if (!found) {
        const Zone* z = a->root.find(tid);
        if (!z || z->fill != ZoneFill::Drawer) {
            statusBar()->showMessage(mount == ComponentMount::DrawerBox ? "Выберите деталь ящика — короб встанет в него" : "Выберите деталь фасада", 6000);
            return false;
        }
        f.id = newId();
        f.kind = FrontKind::Drawer;
        f.zones = {tid};
    }
    if (mount == ComponentMount::DrawerBox) {
        if (f.kind != FrontKind::Drawer) { statusBar()->showMessage("Короб ставится в ящик — выберите деталь ящика", 6000); return false; }
        f.drawer.componentId = defId;
        f.drawer.hwChoice.clear();
    } else {
        f.look.componentId = defId;
        f.look.hwChoice.clear();
    }
    const bool ok = ctl_->setFrontCmd(a->id, f);
    if (ok) statusBar()->showMessage("Компонент поставлен. Фурнитуру (направляющие, петли…) выберите в свойствах — она подставится в формулы", 8000);
    return ok;
}

void MainWindow::newComponentDialog() {
    QDialog dlg(this);
    dlg.setWindowTitle("Новый компонент");
    dlg.setMinimumWidth(520);
    auto* f = new QFormLayout(&dlg);
    auto* mount = new QComboBox;
    for (int i = 0; i < 5; ++i) mount->addItem(componentMountName(ComponentMount(i)), i);
    auto* line = new QComboBox;
    line->addItems({"Нижний", "Навесной", "Пенал"});
    auto mk = [] {
        auto* sb = new QDoubleSpinBox;
        sb->setRange(1, 6000);
        sb->setDecimals(0);
        sb->setSuffix(" мм");
        return sb;
    };
    auto *w = mk(), *h = mk(), *d = mk();
    auto* name = new QLineEdit;
    name->setPlaceholderText("Свой компонент");
    auto* hint = new QLabel;
    hint->setWordWrap(true);
    hint->setStyleSheet("color: gray");
    f->addRow("Место установки:", mount);
    f->addRow("Линия кухни:", line);
    f->addRow("Ширина:", w);
    f->addRow("Высота:", h);
    f->addRow("Глубина:", d);
    f->addRow("Название:", name);
    f->addRow(hint);
    auto preset = [=, &dlg](int i) {
        static const double sz[5][3] = {{800, 1800, 300}, {600, 720, 560}, {600, 900, 520}, {400, 150, 450}, {400, 700, 19}};
        w->setValue(sz[i][0]); h->setValue(sz[i][1]); d->setValue(sz[i][2]);
        line->setEnabled(i == int(ComponentMount::Row));
        static const char* hints[5] = {
            "Изделие из панелей для помещения: стеллаж, тумба, шкаф своей конструкции.",
            "Модуль в ряд кухни: высоту, глубину и место задаёт ряд; модель растянется по ширине.",
            "Наполнение ниши: полки, стойки, перегородки. Габарит — ниша в свету; вставка растянет модель по нише.",
            "Короб ящика: W — между направляющими, D — длина направляющей, H — высота короба. Направляющие выбираются при вставке, "
            "их размеры доступны в формулах (runner.sideGap, runner.bottomDeductW…).",
            "Фасад: W × H — проём фасада, D — толщина модели. Петли и ручка размечаются автоматически — отверстия попадут в нужную деталь."};
        hint->setText(QString(hints[i]) + "\nДальше: «+ Своя деталь» в свойствах, двигайте мышью, Tab — расстояние; затем «Применить» и «Сохранить в библиотеку».");
        hint->setMinimumHeight(hint->heightForWidth(480));
        dlg.adjustSize();
    };
    connect(mount, &QComboBox::currentIndexChanged, &dlg, preset);
    preset(0);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    f->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return;
    Id rowId, after;
    currentRow(rowId, after);
    const Id id = ctl_->newComponent(ComponentMount(mount->currentData().toInt()), w->value(), h->value(), d->value(),
                                     name->text().trimmed().toStdString(), line->currentIndex(), rowId, after);
    if (id.empty()) return;
    selectId(Q(id), false);
    view_->selectObject(id);
    statusBar()->showMessage("Новый компонент: габарит виден в режиме «Ниши» (N). Добавляйте панели: Свойства → «+ Своя деталь»", 12000);
}

// Копия детали со сдвигом; несколько — массив с одинаковым шагом
void MainWindow::copyPartDialog(const QString& partId) {
    const Part* p = ctl_->findPart(partId.toStdString());
    if (!p) return;
    QDialog dlg(this);
    dlg.setWindowTitle("Копировать деталь");
    auto* f = new QFormLayout(&dlg);
    auto mk = [](double v) {
        auto* sb = new QDoubleSpinBox;
        sb->setRange(-10000, 10000);
        sb->setDecimals(1);
        sb->setSuffix(" мм");
        sb->setValue(v);
        return sb;
    };
    // по умолчанию — по оси толщины: полка выше, стойка правее, задняя стенка дальше
    const double step = p->orient == PanelOrient::Frontal ? 100 : 300;
    auto* dx = mk(p->orient == PanelOrient::Vertical ? step : 0);
    auto* dy = mk(p->orient == PanelOrient::Frontal ? step : 0);
    auto* dz = mk(p->orient == PanelOrient::Horizontal ? step : 0);
    auto* n = new QSpinBox;
    n->setRange(1, 50);
    n->setValue(1);
    f->addRow(new QLabel("«" + Q(p->name) + "»" + (p->custom ? QString() : QString(" — деталь по правилам: копии станут свободными деталями"))));
    f->addRow("Сдвиг X:", dx);
    f->addRow("Сдвиг Y:", dy);
    f->addRow("Сдвиг Z:", dz);
    f->addRow("Копий (массив):", n);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    f->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted) return;
    const auto ids = ctl_->copyPartCmd(partId.toStdString(), dx->value(), dy->value(), dz->value(), n->value());
    if (!ids.empty()) { selectId(Q(ids.back()), false); view_->selectObject(ids.back()); }
}

}  // namespace f3d
