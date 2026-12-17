#include "theme/IconLoader.h"

#include <QByteArray>
#include <QFile>
#include <QPainter>
#include <QSvgRenderer>
#include <QtGlobal>

#include <mutex>

static void initDecoupageIconsResource()
{
    Q_INIT_RESOURCE(icons);
}

namespace {

void ensureIconsLoaded()
{
    static std::once_flag flag;
    std::call_once(flag, initDecoupageIconsResource);
}

} // namespace

QStringList IconLoader::allIconNames()
{
    ensureIconsLoaded();
    return {
        QStringLiteral("select-hand"),
        QStringLiteral("slice-h"),
        QStringLiteral("slice-v"),
        QStringLiteral("mode-cull"),
        QStringLiteral("mode-stop"),
        QStringLiteral("slice-eraser"),
        QStringLiteral("auto-slice"),
        QStringLiteral("apply-cuts"),
        QStringLiteral("ghost"),
        QStringLiteral("pin"),
        QStringLiteral("stage-tray"),
        QStringLiteral("duplicate"),
        QStringLiteral("delete-hole"),
        QStringLiteral("ripple-h"),
        QStringLiteral("ripple-v"),
        QStringLiteral("weld"),
        QStringLiteral("group"),
        QStringLiteral("edge-align"),
        QStringLiteral("reset-pos"),
        QStringLiteral("diff-outline"),
        QStringLiteral("ai-sparkle"),
        QStringLiteral("markup-select"),
        QStringLiteral("pencil"),
        QStringLiteral("arrow"),
        QStringLiteral("rect"),
        QStringLiteral("ellipse"),
        QStringLiteral("line"),
        QStringLiteral("text"),
        QStringLiteral("callout-badge"),
        QStringLiteral("markup-eraser"),
        QStringLiteral("settings-cog"),
        QStringLiteral("help-guide"),
        QStringLiteral("close-window"),
        QStringLiteral("revisions"),
        QStringLiteral("copy"),
        QStringLiteral("copy-notes"),
        QStringLiteral("export-single"),
        QStringLiteral("export-slices"),
        QStringLiteral("undo"),
        QStringLiteral("redo"),
        QStringLiteral("zoom-in"),
        QStringLiteral("zoom-out"),
        QStringLiteral("zoom-fit"),
        QStringLiteral("zoom-100"),
        QStringLiteral("capture-region"),
        QStringLiteral("capture-window"),
        QStringLiteral("capture-fullscreen"),
        QStringLiteral("capture-scroll"),
        QStringLiteral("capture-clipboard"),
        QStringLiteral("capture-open"),
        QStringLiteral("layers-chunks"),
        QStringLiteral("layers-markup"),
        QStringLiteral("save"),
    };
}

QPixmap IconLoader::renderPixmap(const QString& name, const QColor& tint, int px, qreal dpr)
{
    ensureIconsLoaded();
    if (name.isEmpty() || px <= 0 || dpr <= 0.0) {
        return {};
    }

    QFile svgFile(QStringLiteral(":/icons/%1.svg").arg(name));
    if (!svgFile.open(QIODevice::ReadOnly)) {
        return {};
    }

    QByteArray svgData = svgFile.readAll();
    if (svgData.isEmpty()) {
        return {};
    }

    const QColor effectiveTint = tint.isValid() ? tint : QColor(QStringLiteral("#c0caf5"));
    svgData.replace("currentColor", effectiveTint.name(QColor::HexRgb).toUtf8());

    QSvgRenderer renderer(svgData);
    if (!renderer.isValid()) {
        return {};
    }

    const int targetPx = qMax(1, qRound(static_cast<qreal>(px) * dpr));
    QPixmap pixmap(targetPx, targetPx);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    renderer.render(&painter, QRectF(0.0, 0.0, targetPx, targetPx));
    painter.end();

    pixmap.setDevicePixelRatio(dpr);
    return pixmap;
}

QIcon IconLoader::load(const QString& name, const QColor& tint, int px)
{
    ensureIconsLoaded();
    QIcon icon;
    const QPixmap pm1x = renderPixmap(name, tint, px, 1.0);
    if (pm1x.isNull()) {
        return {};
    }
    icon.addPixmap(pm1x);

    const QPixmap pm2x = renderPixmap(name, tint, px, 2.0);
    if (!pm2x.isNull()) {
        icon.addPixmap(pm2x);
    }
    return icon;
}
