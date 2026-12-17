#pragma once

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QString>
#include <QStringList>

class IconLoader {
public:
    static QIcon load(const QString& name, const QColor& tint, int px = 20);
    static QPixmap renderPixmap(const QString& name, const QColor& tint, int px, qreal dpr = 1.0);
    static QStringList allIconNames();
};
