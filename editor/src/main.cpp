#include <QApplication>
#include <QWidget>

#include "theme/OmarchyTheme.h"

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("omarchy-decoupage"));

    OmarchyTheme theme;
    theme.watchCurrentTheme();

    QWidget window;
    window.setWindowTitle(QStringLiteral("Omarchy Image Decoupage"));
    window.setStyleSheet(theme.buildStyleSheet(0.94));
    window.resize(960, 640);
    window.show();

    return app.exec();
}
