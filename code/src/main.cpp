#include <QApplication>
#include <QCoreApplication>

#include "core/WindowsLinkHelper.h"
#include "gui/MainWindow.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    int helperExitCode = 0;
    if (backup::WindowsLinkHelper::handleCommandLine(QCoreApplication::arguments(), &helperExitCode)) {
        return helperExitCode;
    }

    MainWindow window;
    window.resize(900, 600);
    window.show();

    return app.exec();
}
