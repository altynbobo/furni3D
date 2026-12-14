#include <QApplication>
#include <QIcon>
#include <QLibraryInfo>
#include <QTranslator>
#include <QLocale>
#include <QSettings>
#include <QSurfaceFormat>

#include "MainWindow.h"
#include "Theme.h"

int main(int argc, char** argv) {
    QApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QApplication app(argc, argv);
    QLocale::setDefault(QLocale(QLocale::Russian, QLocale::Russia));  // десятичная запятая в полях ввода
    // Русские подписи стандартных кнопок и окон Qt (Да/Нет, Сохранить/Отмена, выбор файла)
    static QTranslator qtTr;
    if (qtTr.load(QLocale(QLocale::Russian), "qtbase", "_", QCoreApplication::applicationDirPath() + "/translations") ||
        qtTr.load(QLocale(QLocale::Russian), "qtbase", "_", QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
        app.installTranslator(&qtTr);
    QApplication::setOrganizationName("Furni3D");
    QApplication::setApplicationName("Furni3D");
    QApplication::setApplicationVersion("0.1.0");
    QApplication::setWindowIcon(QIcon(":/furni3d.png"));
    f3d::applyTheme(app, QSettings().value("ui/dark", true).toBool());

    f3d::MainWindow w;
    w.show();
    const QStringList args = app.arguments();
    if (args.size() > 2 && args.at(1) == "--render-test") w.runRenderTest(args.at(2));
    else if (args.size() > 1) w.openFile(args.at(1));
    return app.exec();
}
