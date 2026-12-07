#include "ui/main_window.h"

#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Lynds Corp Music Studio"));
    QApplication::setOrganizationName(QStringLiteral("Lynds Corp"));
    QApplication::setOrganizationDomain(QStringLiteral("lyndscorp.com"));

    lcms::MainWindow window;
    window.show();
    return app.exec();
}
