#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QTimer>

#include "ui/MainWindow.h"

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("omarchy-decoupage"));
    app.setApplicationDisplayName(QStringLiteral("Omarchy Image Decoupage"));
    app.setOrganizationName(QStringLiteral("omarchy"));
    app.setApplicationVersion(QStringLiteral("0.1.0"));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("Two-layer tactile screenshot slicer, layout editor & markup studio for Omarchy."));
    parser.addHelpOption();
    parser.addVersionOption();

    const QCommandLineOption openDialogOpt(
        QStringLiteral("open-dialog"),
        QStringLiteral("Prompt with a file dialog to open an image or .decoupage session."));
    const QCommandLineOption clipboardOpt(
        QStringLiteral("clipboard"),
        QStringLiteral("Load an image directly from the system clipboard."));
    const QCommandLineOption settingsOpt(
        QStringLiteral("settings"),
        QStringLiteral("Open the Settings dialog immediately on launch."));

    parser.addOption(openDialogOpt);
    parser.addOption(clipboardOpt);
    parser.addOption(settingsOpt);
    parser.addPositionalArgument(
        QStringLiteral("target"),
        QStringLiteral("Optional <image.png> or <session.decoupage> bundle to open."),
        QStringLiteral("[target]"));

    parser.process(app);

    MainWindow window;
    window.show();

    const QStringList positional = parser.positionalArguments();
    if (!positional.isEmpty()) {
        const QString target = positional.first();
        const QFileInfo info(target);
        if (info.isDir() || target.endsWith(QStringLiteral(".decoupage"), Qt::CaseInsensitive)) {
            window.openSessionDir(target);
        } else {
            window.openImageFile(target);
        }
    } else if (parser.isSet(clipboardOpt)) {
        window.openFromClipboard();
    } else if (parser.isSet(openDialogOpt)) {
        QTimer::singleShot(0, &window, [&window]() {
            const QString path = QFileDialog::getOpenFileName(
                &window,
                QStringLiteral("Open Screenshot or Session"),
                QDir::homePath(),
                QStringLiteral("Images & Sessions (*.png *.jpg *.jpeg *.webp *.bmp session.json);;"
                               "Images (*.png *.jpg *.jpeg *.webp *.bmp);;"
                               "Decoupage Sessions (session.json);;All Files (*)"));
            if (!path.isEmpty()) {
                window.openImageFile(path);
            }
        });
    }

    if (parser.isSet(settingsOpt)) {
        QTimer::singleShot(0, &window, &MainWindow::openSettingsDialog);
    }

    return app.exec();
}
