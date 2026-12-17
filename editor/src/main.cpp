#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QTimer>

#include <cstdio>
#include <cstring>

#include "core/NativeScrollCapture.h"
#include "ui/MainWindow.h"

namespace {

bool hasFlag(int argc, char* argv[], const char* flag)
{
    for (int i = 1; i < argc; ++i) {
        if (argv[i] && std::strcmp(argv[i], flag) == 0) {
            return true;
        }
    }
    return false;
}

int runHeadlessScrollCapture(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("omarchy-decoupage"));
    app.setOrganizationName(QStringLiteral("omarchy"));
    app.setApplicationVersion(QStringLiteral("0.1.0"));

    QCommandLineParser parser;
    const QCommandLineOption geomOpt(
        QStringLiteral("capture-scroll-geom"),
        QStringLiteral("Logical geometry 'X,Y WxH' for native pill-free scroll capture."),
        QStringLiteral("geometry"));
    const QCommandLineOption outOpt(
        QStringLiteral("capture-scroll-out"),
        QStringLiteral("Destination PNG path for native pill-free scroll capture."),
        QStringLiteral("path"));
    parser.addOption(geomOpt);
    parser.addOption(outOpt);
    parser.process(app);

    NativeScrollCaptureOptions opts;
    opts.geometry = parser.value(geomOpt);
    opts.outputPngPath = parser.value(outOpt);

    const NativeScrollCaptureResult res = NativeScrollCapture::run(opts);
    if (!res.ok) {
        const QByteArray errUtf8 = res.error.toUtf8();
        std::fprintf(stderr, "omarchy-decoupage: %s\n", errUtf8.constData());
        return 1;
    }
    return 0;
}

} // namespace

int main(int argc, char* argv[])
{
    if (hasFlag(argc, argv, "--capture-scroll-out") || hasFlag(argc, argv, "--capture-scroll-geom")) {
        return runHeadlessScrollCapture(argc, argv);
    }

    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("omarchy-decoupage"));
    app.setApplicationDisplayName(QStringLiteral("Omarchy Image Decoupage"));
    app.setOrganizationName(QStringLiteral("omarchy"));
    app.setApplicationVersion(QStringLiteral("0.1.0"));
    QGuiApplication::setDesktopFileName(QStringLiteral("omarchy-decoupage"));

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
    const QCommandLineOption scrollGeomOpt(
        QStringLiteral("capture-scroll-geom"),
        QStringLiteral("Headless native scroll capture geometry ('X,Y WxH')."),
        QStringLiteral("geometry"));
    const QCommandLineOption scrollOutOpt(
        QStringLiteral("capture-scroll-out"),
        QStringLiteral("Headless native scroll capture destination PNG path."),
        QStringLiteral("path"));

    parser.addOption(openDialogOpt);
    parser.addOption(clipboardOpt);
    parser.addOption(settingsOpt);
    parser.addOption(scrollGeomOpt);
    parser.addOption(scrollOutOpt);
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
