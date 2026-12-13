#include "Theme.h"

#include <QApplication>
#include <QPalette>
#include <QStyle>
#include <QStyleFactory>

namespace f3d {

void applyTheme(QApplication& app, bool dark) {
    app.setStyle(QStyleFactory::create("Fusion"));
    QPalette p;
    if (dark) {
        const QColor bg(37, 40, 44), base(28, 30, 34), text(222, 225, 230), mid(60, 64, 70), accent(255, 140, 40);
        p.setColor(QPalette::Window, bg);
        p.setColor(QPalette::WindowText, text);
        p.setColor(QPalette::Base, base);
        p.setColor(QPalette::AlternateBase, bg);
        p.setColor(QPalette::ToolTipBase, base);
        p.setColor(QPalette::ToolTipText, text);
        p.setColor(QPalette::Text, text);
        p.setColor(QPalette::Button, bg);
        p.setColor(QPalette::ButtonText, text);
        p.setColor(QPalette::BrightText, Qt::red);
        p.setColor(QPalette::Mid, mid);
        p.setColor(QPalette::Highlight, accent);
        p.setColor(QPalette::HighlightedText, Qt::black);
        p.setColor(QPalette::Link, QColor(110, 170, 255));
        p.setColor(QPalette::PlaceholderText, QColor(130, 135, 140));
        p.setColor(QPalette::Disabled, QPalette::Text, QColor(120, 120, 120));
        p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(120, 120, 120));
        p.setColor(QPalette::Disabled, QPalette::WindowText, QColor(120, 120, 120));
    } else {
        p = QStyleFactory::create("Fusion")->standardPalette();
        p.setColor(QPalette::Window, QColor(246, 247, 249));
        p.setColor(QPalette::Highlight, QColor(255, 140, 40));
        p.setColor(QPalette::HighlightedText, Qt::black);
    }
    app.setPalette(p);
    app.setStyleSheet(
        "QDockWidget::title { padding: 6px 8px; font-weight: 600; }"
        "QGroupBox { font-weight: 600; margin-top: 14px; }"
        "QGroupBox::title { subcontrol-origin: margin; left: 6px; padding: 0 4px; }"
        "QGroupBox QLabel, QGroupBox QTableWidget, QGroupBox QComboBox { font-weight: normal; }"
        "QToolBar { spacing: 4px; padding: 3px; }"
        "QToolButton:checked { background: palette(highlight); color: black; border-radius: 4px; }");
}

}  // namespace f3d
