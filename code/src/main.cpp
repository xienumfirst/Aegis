#include <QApplication>
#include <QCoreApplication>
#include <QFile>
#include <QFontDatabase>

#include "core/WindowsLinkHelper.h"
#include "gui/MainWindow.h"

namespace {

void loadApplicationFonts()
{
    const QStringList fontPaths = {
        QStringLiteral(":/fonts/SpaceGrotesk.ttf"),
        QStringLiteral(":/fonts/Inter.ttf"),
        QStringLiteral(":/fonts/JetBrainsMono.ttf")
    };
    for (const QString &fontPath : fontPaths) {
        QFontDatabase::addApplicationFont(fontPath);
    }
}

void loadApplicationStyleSheet(QApplication *app)
{
    QFile styleFile(QStringLiteral(":/theme.qss"));
    if (!styleFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return;
    }
    app->setStyleSheet(QString::fromUtf8(styleFile.readAll()));
}

} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    loadApplicationFonts();
    loadApplicationStyleSheet(&app);

    int helperExitCode = 0;
    if (backup::WindowsLinkHelper::handleCommandLine(QCoreApplication::arguments(), &helperExitCode)) {
        return helperExitCode;
    }

    MainWindow window;
    window.show();

    return app.exec();
}
