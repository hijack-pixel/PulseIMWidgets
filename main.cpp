#include <QApplication>
#include <QIcon>
#include "mainwindow.h"

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);
    a.setQuitOnLastWindowClosed(true);
    a.setApplicationName("PulseIM Widgets");
    a.setOrganizationName("PulseIM");
    a.setApplicationVersion("0.1.0");
    a.setWindowIcon(QIcon(QStringLiteral(":/app_icon.ico")));

    MainWindow w;
    w.show();

    return a.exec();
}
