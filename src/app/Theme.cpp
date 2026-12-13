#include "Theme.h"

#include <QApplication>
#include <QPalette>
#include <QStyle>
#include <QStyleFactory>

namespace f3d {

// Тёмно-синяя тема с бирюзовым акцентом (основная) и светлая с тем же акцентом.
void applyTheme(QApplication& app, bool dark) {
    app.setStyle(QStyleFactory::create("Fusion"));
    const QColor accent(34, 195, 230);
    QPalette p;
    if (dark) {
        const QColor bg(18, 22, 28), panel(26, 31, 39), base(21, 26, 33), text(214, 224, 233), mid(48, 56, 68);
        p.setColor(QPalette::Window, bg);
        p.setColor(QPalette::WindowText, text);
        p.setColor(QPalette::Base, base);
        p.setColor(QPalette::AlternateBase, panel);
        p.setColor(QPalette::ToolTipBase, panel);
        p.setColor(QPalette::ToolTipText, text);
        p.setColor(QPalette::Text, text);
        p.setColor(QPalette::Button, panel);
        p.setColor(QPalette::ButtonText, text);
        p.setColor(QPalette::BrightText, QColor(255, 90, 90));
        p.setColor(QPalette::Mid, mid);
        p.setColor(QPalette::Dark, QColor(12, 15, 19));
        p.setColor(QPalette::Light, QColor(60, 70, 84));
        p.setColor(QPalette::Highlight, accent.darker(140));
        p.setColor(QPalette::HighlightedText, Qt::white);
        p.setColor(QPalette::Link, accent);
        p.setColor(QPalette::PlaceholderText, QColor(120, 132, 145));
        for (auto r : {QPalette::Text, QPalette::ButtonText, QPalette::WindowText})
            p.setColor(QPalette::Disabled, r, QColor(100, 110, 122));
    } else {
        p = QStyleFactory::create("Fusion")->standardPalette();
        p.setColor(QPalette::Window, QColor(243, 246, 249));
        p.setColor(QPalette::Highlight, accent);
        p.setColor(QPalette::HighlightedText, Qt::black);
        p.setColor(QPalette::Link, QColor(0, 130, 170));
    }
    app.setPalette(p);

    const QString panel = dark ? "#1a1f27" : "#ffffff";
    const QString border = dark ? "#2a313c" : "#d5dbe2";
    const QString head = dark ? "#c9d6e2" : "#2b3440";
    const QString hover = dark ? "#232a35" : "#e8f6fb";
    const QString css = QString(R"(
QMainWindow::separator { background: %2; width: 4px; height: 4px; }
QDockWidget::title { padding: 8px 10px; background: %1; color: %3; font-weight: 600; }
QDockWidget > QWidget { background: %1; border: 1px solid %2; }
QToolBar { background: %1; border: 1px solid %2; border-radius: 10px; margin: 6px 3px; padding: 4px 8px; spacing: 2px; }
QToolBar::separator { background: %2; width: 1px; margin: 6px 8px; }
QToolButton { padding: 4px 6px; border-radius: 6px; color: %3; }
QToolButton:hover { background: %4; }
QToolButton:checked { background: %4; color: #22c3e6; border-bottom: 2px solid #22c3e6; }
QGroupBox { font-weight: 600; margin-top: 14px; border: 1px solid %2; border-radius: 6px; padding-top: 6px; }
QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 4px; }
QGroupBox QLabel, QGroupBox QTableWidget, QGroupBox QComboBox { font-weight: normal; }
QLineEdit, QDoubleSpinBox, QSpinBox, QComboBox { border: 1px solid %2; border-radius: 5px; padding: 4px 6px; min-height: 20px; }
QLineEdit:focus, QDoubleSpinBox:focus, QSpinBox:focus, QComboBox:focus { border-color: #22c3e6; }
QTabBar::tab { padding: 6px 12px; border: 1px solid %2; border-bottom: none; border-top-left-radius: 6px; border-top-right-radius: 6px; margin-right: 2px; }
QTabBar::tab:selected { color: #22c3e6; }
QTreeWidget, QTableWidget { border: none; }
QTreeView::item { padding: 3px 0; }
QStatusBar { border-top: 1px solid %2; }
QStatusBar QLabel { padding: 0 8px; border-left: 1px solid %2; }
QToolButton#sectionHeader { border: none; border-radius: 6px; background: %4; font-weight: 600; text-align: left; padding: 7px 6px; }
QPushButton#actionButton { border: 1px solid %2; border-radius: 6px; padding: 6px; min-width: 34px; }
QPushButton#actionButton:hover { border-color: #22c3e6; background: %4; }
)").arg(panel, border, head, hover);
    app.setStyleSheet(css);
}

}  // namespace f3d
