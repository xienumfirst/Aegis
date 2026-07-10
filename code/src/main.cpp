#include <QApplication>
#include <QCoreApplication>
#include <QFile>
#include <QFontDatabase>
#include <QMessageBox>

#include "core/WindowsLinkHelper.h"
#include "gui/MainWindow.h"
#include "service/SingleInstanceGuard.h"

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
    QCoreApplication::setOrganizationName(QStringLiteral("Aegis"));
    QCoreApplication::setApplicationName(QStringLiteral("Aegis"));
    loadApplicationFonts();
    loadApplicationStyleSheet(&app);

    int helperExitCode = 0;
    if (backup::WindowsLinkHelper::handleCommandLine(QCoreApplication::arguments(), &helperExitCode)) {
        return helperExitCode;
    }

    backup::SingleInstanceGuard instanceGuard;
    QString instanceError;
    const backup::SingleInstanceGuard::AcquireResult acquireResult =
        instanceGuard.tryAcquire(&instanceError);
    if (acquireResult == backup::SingleInstanceGuard::AcquireResult::AlreadyRunning) {
        QMessageBox::information(nullptr,
                                 QStringLiteral("Aegis"),
                                 QStringLiteral("Aegis 已经在运行，请从系统托盘打开现有窗口。"));
        return 0;
    }
    if (acquireResult == backup::SingleInstanceGuard::AcquireResult::Error) {
        QMessageBox::critical(nullptr,
                              QStringLiteral("Aegis"),
                              instanceError);
        return 1;
    }

    MainWindow window;
    window.show();

    return app.exec();
}
