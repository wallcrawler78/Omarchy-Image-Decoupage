#include "core/MarkupModel.h"

#include <QFont>
#include <QFontMetricsF>
#include <QJsonObject>
#include <QPainterPath>
#include <QPen>
#include <QPolygonF>

#include <algorithm>
#include <cmath>

namespace {

QColor effectiveColor(const QColor& c)
{
    return c.isValid() ? c : QColor(0xf7, 0x76, 0x8e);
}

qreal relativeLuminance(const QColor& c)
{
    return (0.2126 * c.redF()) + (0.7152 * c.greenF()) + (0.0722 * c.blueF());
}

QFont makeMarkupFont(qreal fontSize, bool bold = false)
{
    QFont font;
    font.setPixelSize(std::max(8, static_cast<int>(std::lround(fontSize))));
    font.setBold(bold);
    return font;
}

qreal pointToSegmentDistance(QPointF p, QPointF a, QPointF b)
{
    const QPointF ab = b - a;
    const qreal lenSq = ab.x() * ab.x() + ab.y() * ab.y();
    if (lenSq <= 1e-9) {
        return std::hypot(p.x() - a.x(), p.y() - a.y());
    }
    const qreal t = std::clamp(((p.x() - a.x()) * ab.x() + (p.y() - a.y()) * ab.y()) / lenSq,
                               qreal(0.0),
                               qreal(1.0));
    const QPointF proj = a + ab * t;
    return std::hypot(p.x() - proj.x(), p.y() - proj.y());
}

struct LineOrArrowGeometry {
    bool valid = false;
    QPointF p0;
    QPointF p1;
    QPointF wing1;
    QPointF wing2;
    QPointF shaftEnd;
};

LineOrArrowGeometry computeLineOrArrowGeometry(const MarkupItem& item, bool withArrowHead)
{
    LineOrArrowGeometry g;
    if (item.points.size() >= 2) {
        g.p0 = item.points.first();
        g.p1 = item.points.last();
        g.valid = true;
    } else if (!item.rect.isNull()) {
        g.p0 = item.rect.topLeft();
        g.p1 = item.rect.bottomRight();
        g.valid = true;
    } else {
        return g;
    }

    g.shaftEnd = g.p1;
    g.wing1 = g.p1;
    g.wing2 = g.p1;
    if (!withArrowHead) {
        return g;
    }

    const QPointF diff = g.p1 - g.p0;
    const qreal len = std::hypot(diff.x(), diff.y());
    if (len < 1e-3) {
        return g;
    }

    const QPointF dir = diff / len;
    const QPointF perp(-dir.y(), dir.x());
    qreal headLen = std::clamp<qreal>(item.strokeWidth * 3.8 + 8.0, 10.0, 26.0);
    if (len < headLen * 1.4) {
        headLen = std::max<qreal>(6.0, len * 0.65);
    }
    const qreal headHalfWidth = headLen * 0.44;
    g.wing1 = g.p1 - dir * headLen + perp * headHalfWidth;
    g.wing2 = g.p1 - dir * headLen - perp * headHalfWidth;
    g.shaftEnd = (len > headLen * 0.7) ? (g.p1 - dir * (headLen * 0.65)) : g.p0;
    return g;
}

struct TextGeometry {
    bool valid = false;
    QRectF pillRect;
    QRectF textRect;
};

TextGeometry computeTextGeometry(const MarkupItem& item)
{
    TextGeometry tg;
    QPointF anchor;
    bool hasAnchor = false;
    if (!item.points.isEmpty()) {
        anchor = item.points.first();
        hasAnchor = true;
    } else if (!item.rect.isNull() || item.rect.topLeft() != QPointF(0.0, 0.0)) {
        anchor = item.rect.topLeft();
        hasAnchor = true;
    }
    if (!hasAnchor) {
        return tg;
    }

    const QFont font = makeMarkupFont(item.fontSize, false);
    const QFontMetricsF fm(font);
    const QString display = item.text.isEmpty() ? QStringLiteral(" ") : item.text;
    const QRectF measured =
        fm.boundingRect(QRectF(0.0, 0.0, 10000.0, 10000.0), Qt::AlignLeft | Qt::AlignTop, display);
    const qreal textW = std::max<qreal>(measured.width() + 2.0, std::max<qreal>(8.0, item.fontSize * 0.6));
    const qreal textH = std::max<qreal>(measured.height(), fm.height());

    const qreal padX = item.textPillBackdrop ? 10.0 : 3.0;
    const qreal padY = item.textPillBackdrop ? 6.0 : 2.0;
    tg.pillRect = QRectF(anchor.x(), anchor.y(), textW + padX * 2.0, textH + padY * 2.0);
    if (item.rect.isValid() && item.rect.width() > tg.pillRect.width()) {
        tg.pillRect.setWidth(item.rect.width());
    }
    if (item.rect.isValid() && item.rect.height() > tg.pillRect.height()) {
        tg.pillRect.setHeight(item.rect.height());
    }
    tg.textRect = tg.pillRect.adjusted(padX, padY, -padX, -padY);
    tg.valid = true;
    return tg;
}

struct BadgeGeometry {
    bool valid = false;
    QPointF center;
    qreal radius = 14.0;
};

BadgeGeometry computeBadgeGeometry(const MarkupItem& item)
{
    BadgeGeometry bg;
    if (!item.points.isEmpty()) {
        bg.center = item.points.first();
        bg.valid = true;
    } else if (!item.rect.isNull() || item.rect.topLeft() != QPointF(0.0, 0.0)) {
        bg.center = item.rect.center();
        bg.valid = true;
    } else {
        return bg;
    }

    const qreal baseRadius = std::max<qreal>(13.0, item.fontSize * 0.85 + 2.0);
    const int digits = QString::number(std::max(1, item.badgeNumber)).size();
    bg.radius = baseRadius + (digits > 1 ? static_cast<qreal>(digits - 1) * 3.0 : 0.0);
    return bg;
}

QString kindToString(MarkupKind kind)
{
    switch (kind) {
    case MarkupKind::Pencil:
        return QStringLiteral("pencil");
    case MarkupKind::Arrow:
        return QStringLiteral("arrow");
    case MarkupKind::Rect:
        return QStringLiteral("rect");
    case MarkupKind::Ellipse:
        return QStringLiteral("ellipse");
    case MarkupKind::Line:
        return QStringLiteral("line");
    case MarkupKind::Text:
        return QStringLiteral("text");
    case MarkupKind::CalloutBadge:
        return QStringLiteral("callout_badge");
    }
    return QStringLiteral("pencil");
}

MarkupKind kindFromString(const QString& value)
{
    const QString lower = value.trimmed().toLower();
    if (lower == QLatin1String("arrow")) {
        return MarkupKind::Arrow;
    }
    if (lower == QLatin1String("rect")) {
        return MarkupKind::Rect;
    }
    if (lower == QLatin1String("ellipse")) {
        return MarkupKind::Ellipse;
    }
    if (lower == QLatin1String("line")) {
        return MarkupKind::Line;
    }
    if (lower == QLatin1String("text")) {
        return MarkupKind::Text;
    }
    if (lower == QLatin1String("callout_badge")) {
        return MarkupKind::CalloutBadge;
    }
    return MarkupKind::Pencil;
}

} // namespace

int MarkupModel::addItem(MarkupItem item)
{
    if (item.id <= 0 || find(item.id) != nullptr) {
        item.id = m_nextId++;
    } else {
        m_nextId = std::max(m_nextId, item.id + 1);
    }

    if (item.kind == MarkupKind::CalloutBadge && item.badgeNumber <= 0) {
        item.badgeNumber = nextBadgeNumber();
    }

    m_items.push_back(std::move(item));
    return m_items.last().id;
}

bool MarkupModel::removeItem(int id)
{
    for (int i = 0; i < m_items.size(); ++i) {
        if (m_items[i].id == id) {
            m_items.removeAt(i);
            return true;
        }
    }
    return false;
}

bool MarkupModel::updateItem(const MarkupItem& item)
{
    for (MarkupItem& existing : m_items) {
        if (existing.id == item.id) {
            existing = item;
            return true;
        }
    }
    return false;
}

MarkupItem* MarkupModel::find(int id)
{
    for (MarkupItem& item : m_items) {
        if (item.id == id) {
            return &item;
        }
    }
    return nullptr;
}

const MarkupItem* MarkupModel::find(int id) const
{
    for (const MarkupItem& item : m_items) {
        if (item.id == id) {
            return &item;
        }
    }
    return nullptr;
}

void MarkupModel::clear()
{
    m_items.clear();
    m_nextId = 1;
}

QRectF MarkupModel::itemBoundingRect(const MarkupItem& item) const
{
    const qreal strokeW = std::max<qreal>(0.5, item.strokeWidth);
    const qreal halfStroke = std::max<qreal>(1.0, strokeW * 0.5 + 0.5);

    switch (item.kind) {
    case MarkupKind::Pencil: {
        if (item.points.isEmpty()) {
            return item.rect.isNull() ? QRectF()
                                      : item.rect.normalized().adjusted(-halfStroke, -halfStroke, halfStroke, halfStroke);
        }
        qreal minX = item.points.first().x();
        qreal minY = item.points.first().y();
        qreal maxX = minX;
        qreal maxY = minY;
        for (const QPointF& pt : item.points) {
            minX = std::min(minX, pt.x());
            minY = std::min(minY, pt.y());
            maxX = std::max(maxX, pt.x());
            maxY = std::max(maxY, pt.y());
        }
        return QRectF(minX, minY, maxX - minX, maxY - minY)
            .adjusted(-halfStroke, -halfStroke, halfStroke, halfStroke);
    }
    case MarkupKind::Line: {
        const LineOrArrowGeometry g = computeLineOrArrowGeometry(item, false);
        if (!g.valid) {
            return {};
        }
        const qreal minX = std::min(g.p0.x(), g.p1.x());
        const qreal minY = std::min(g.p0.y(), g.p1.y());
        const qreal maxX = std::max(g.p0.x(), g.p1.x());
        const qreal maxY = std::max(g.p0.y(), g.p1.y());
        return QRectF(minX, minY, maxX - minX, maxY - minY)
            .adjusted(-halfStroke, -halfStroke, halfStroke, halfStroke);
    }
    case MarkupKind::Arrow: {
        const LineOrArrowGeometry g = computeLineOrArrowGeometry(item, true);
        if (!g.valid) {
            return {};
        }
        const qreal minX = std::min({g.p0.x(), g.p1.x(), g.wing1.x(), g.wing2.x()});
        const qreal minY = std::min({g.p0.y(), g.p1.y(), g.wing1.y(), g.wing2.y()});
        const qreal maxX = std::max({g.p0.x(), g.p1.x(), g.wing1.x(), g.wing2.x()});
        const qreal maxY = std::max({g.p0.y(), g.p1.y(), g.wing1.y(), g.wing2.y()});
        return QRectF(minX, minY, maxX - minX, maxY - minY)
            .adjusted(-halfStroke, -halfStroke, halfStroke, halfStroke);
    }
    case MarkupKind::Rect:
    case MarkupKind::Ellipse: {
        const QRectF r = item.rect.normalized();
        if (r.isNull() && item.rect.topLeft() == QPointF(0.0, 0.0)) {
            return {};
        }
        return r.adjusted(-halfStroke, -halfStroke, halfStroke, halfStroke);
    }
    case MarkupKind::Text: {
        const TextGeometry tg = computeTextGeometry(item);
        return tg.valid ? tg.pillRect.adjusted(-2.0, -2.0, 2.0, 2.0) : QRectF();
    }
    case MarkupKind::CalloutBadge: {
        const BadgeGeometry bg = computeBadgeGeometry(item);
        if (!bg.valid) {
            return {};
        }
        return QRectF(bg.center.x() - bg.radius,
                      bg.center.y() - bg.radius,
                      bg.radius * 2.0,
                      bg.radius * 2.0)
            .adjusted(-2.0, -2.0, 2.0, 2.0);
    }
    }

    return {};
}

std::optional<int> MarkupModel::hitTest(QPointF pt, qreal tol) const
{
    const qreal clampedTol = std::max<qreal>(1.0, tol);

    for (int i = m_items.size() - 1; i >= 0; --i) {
        const MarkupItem& item = m_items[i];
        const qreal strokeTol = clampedTol + std::max<qreal>(0.5, item.strokeWidth) * 0.5;

        switch (item.kind) {
        case MarkupKind::Pencil: {
            if (item.points.isEmpty()) {
                break;
            }
            if (item.points.size() == 1) {
                const QPointF d = pt - item.points.first();
                if (std::hypot(d.x(), d.y()) <= strokeTol) {
                    return item.id;
                }
                break;
            }
            for (int k = 0; k + 1 < item.points.size(); ++k) {
                if (pointToSegmentDistance(pt, item.points[k], item.points[k + 1]) <= strokeTol) {
                    return item.id;
                }
            }
            break;
        }
        case MarkupKind::Line: {
            const LineOrArrowGeometry g = computeLineOrArrowGeometry(item, false);
            if (g.valid && pointToSegmentDistance(pt, g.p0, g.p1) <= strokeTol) {
                return item.id;
            }
            break;
        }
        case MarkupKind::Arrow: {
            const LineOrArrowGeometry g = computeLineOrArrowGeometry(item, true);
            if (!g.valid) {
                break;
            }
            if (pointToSegmentDistance(pt, g.p0, g.p1) <= strokeTol
                || pointToSegmentDistance(pt, g.p1, g.wing1) <= clampedTol
                || pointToSegmentDistance(pt, g.p1, g.wing2) <= clampedTol
                || pointToSegmentDistance(pt, g.wing1, g.wing2) <= clampedTol) {
                return item.id;
            }
            break;
        }
        case MarkupKind::Rect: {
            const QRectF r = item.rect.normalized();
            if (!r.adjusted(-strokeTol, -strokeTol, strokeTol, strokeTol).contains(pt)) {
                break;
            }
            if (item.filled || r.width() <= strokeTol * 2.0 || r.height() <= strokeTol * 2.0) {
                return item.id;
            }
            if (!r.adjusted(strokeTol, strokeTol, -strokeTol, -strokeTol).contains(pt)) {
                return item.id;
            }
            break;
        }
        case MarkupKind::Ellipse: {
            const QRectF r = item.rect.normalized();
            const qreal rx = r.width() * 0.5;
            const qreal ry = r.height() * 0.5;
            if (rx <= 0.0 || ry <= 0.0) {
                break;
            }
            const QPointF c = r.center();
            const qreal dx = pt.x() - c.x();
            const qreal dy = pt.y() - c.y();
            const qreal outerRx = rx + strokeTol;
            const qreal outerRy = ry + strokeTol;
            const qreal outerNorm = (dx * dx) / (outerRx * outerRx) + (dy * dy) / (outerRy * outerRy);
            if (outerNorm > 1.0) {
                break;
            }
            if (item.filled || rx <= strokeTol || ry <= strokeTol) {
                return item.id;
            }
            const qreal innerRx = rx - strokeTol;
            const qreal innerRy = ry - strokeTol;
            const qreal innerNorm = (dx * dx) / (innerRx * innerRx) + (dy * dy) / (innerRy * innerRy);
            if (innerNorm >= 1.0) {
                return item.id;
            }
            break;
        }
        case MarkupKind::Text: {
            const TextGeometry tg = computeTextGeometry(item);
            if (tg.valid && tg.pillRect.adjusted(-clampedTol, -clampedTol, clampedTol, clampedTol).contains(pt)) {
                return item.id;
            }
            break;
        }
        case MarkupKind::CalloutBadge: {
            const BadgeGeometry bg = computeBadgeGeometry(item);
            if (!bg.valid) {
                break;
            }
            const QPointF d = pt - bg.center;
            if (std::hypot(d.x(), d.y()) <= bg.radius + clampedTol) {
                return item.id;
            }
            break;
        }
        }
    }

    return std::nullopt;
}

void MarkupModel::translateItem(int id, QPointF delta)
{
    MarkupItem* item = find(id);
    if (!item) {
        return;
    }

    for (QPointF& pt : item->points) {
        pt += delta;
    }
    if (item->kind == MarkupKind::Rect || item->kind == MarkupKind::Ellipse
        || !item->rect.isEmpty() || item->rect.topLeft() != QPointF(0.0, 0.0)
        || item->points.isEmpty()) {
        item->rect.translate(delta);
    }
}

int MarkupModel::nextBadgeNumber() const
{
    int maxBadge = 0;
    for (const MarkupItem& item : m_items) {
        if (item.kind == MarkupKind::CalloutBadge && item.badgeNumber > maxBadge) {
            maxBadge = item.badgeNumber;
        }
    }
    return maxBadge + 1;
}

QRectF MarkupModel::boundingRect() const
{
    QRectF total;
    for (const MarkupItem& item : m_items) {
        const QRectF b = itemBoundingRect(item);
        if (b.isValid() && !b.isEmpty()) {
            total = total.isValid() ? total.united(b) : b;
        }
    }
    return total;
}

void MarkupModel::paint(QPainter& p) const
{
    if (m_items.isEmpty()) {
        return;
    }

    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    for (const MarkupItem& item : m_items) {
        const QColor color = effectiveColor(item.color);
        const qreal strokeW = std::max<qreal>(0.5, item.strokeWidth);

        switch (item.kind) {
        case MarkupKind::Pencil: {
            if (item.points.isEmpty()) {
                break;
            }
            if (item.points.size() == 1) {
                const qreal r = std::max<qreal>(1.0, strokeW * 0.5);
                p.setPen(Qt::NoPen);
                p.setBrush(color);
                p.drawEllipse(item.points.first(), r, r);
                break;
            }
            QPainterPath path;
            path.moveTo(item.points.first());
            if (item.points.size() == 2) {
                path.lineTo(item.points.last());
            } else {
                for (int i = 1; i + 1 < item.points.size(); ++i) {
                    const QPointF mid = (item.points[i] + item.points[i + 1]) * 0.5;
                    path.quadTo(item.points[i], mid);
                }
                path.lineTo(item.points.last());
            }
            QPen pen(color, strokeW, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawPath(path);
            break;
        }
        case MarkupKind::Line: {
            const LineOrArrowGeometry g = computeLineOrArrowGeometry(item, false);
            if (!g.valid) {
                break;
            }
            QPen pen(color, strokeW, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawLine(g.p0, g.p1);
            break;
        }
        case MarkupKind::Arrow: {
            const LineOrArrowGeometry g = computeLineOrArrowGeometry(item, true);
            if (!g.valid) {
                break;
            }
            QPen pen(color, strokeW, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            if (g.shaftEnd != g.p0) {
                p.drawLine(g.p0, g.shaftEnd);
            }
            QPolygonF head;
            head << g.p1 << g.wing1 << g.wing2;
            p.setPen(Qt::NoPen);
            p.setBrush(color);
            p.drawPolygon(head);
            break;
        }
        case MarkupKind::Rect: {
            const QRectF r = item.rect.normalized();
            if (r.isEmpty()) {
                break;
            }
            QPen pen(color, strokeW, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin);
            p.setPen(pen);
            if (item.filled) {
                QColor fill = color;
                if (fill.alpha() == 255) {
                    fill.setAlphaF(0.22);
                }
                p.setBrush(fill);
            } else {
                p.setBrush(Qt::NoBrush);
            }
            p.drawRect(r);
            break;
        }
        case MarkupKind::Ellipse: {
            const QRectF r = item.rect.normalized();
            if (r.isEmpty()) {
                break;
            }
            QPen pen(color, strokeW, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
            p.setPen(pen);
            if (item.filled) {
                QColor fill = color;
                if (fill.alpha() == 255) {
                    fill.setAlphaF(0.22);
                }
                p.setBrush(fill);
            } else {
                p.setBrush(Qt::NoBrush);
            }
            p.drawEllipse(r);
            break;
        }
        case MarkupKind::Text: {
            const TextGeometry tg = computeTextGeometry(item);
            if (!tg.valid || item.text.isEmpty()) {
                break;
            }
            const QFont font = makeMarkupFont(item.fontSize, false);
            p.setFont(font);
            if (item.textPillBackdrop) {
                const bool lightText = relativeLuminance(color) >= 0.35;
                const QColor pillBg =
                    lightText ? QColor(20, 22, 32, 225) : QColor(244, 246, 252, 235);
                QColor border = color;
                border.setAlpha(195);
                p.setPen(QPen(border, 1.25));
                p.setBrush(pillBg);
                p.drawRoundedRect(tg.pillRect, 6.0, 6.0);
            } else {
                const QColor shadow =
                    relativeLuminance(color) >= 0.35 ? QColor(0, 0, 0, 180) : QColor(255, 255, 255, 180);
                p.setPen(shadow);
                p.drawText(tg.textRect.translated(1.0, 1.0), Qt::AlignLeft | Qt::AlignTop, item.text);
            }
            p.setPen(color);
            p.drawText(tg.textRect, Qt::AlignLeft | Qt::AlignTop, item.text);
            break;
        }
        case MarkupKind::CalloutBadge: {
            const BadgeGeometry bg = computeBadgeGeometry(item);
            if (!bg.valid) {
                break;
            }
            const bool brightFill = relativeLuminance(color) > 0.55;
            const QColor ring = brightFill ? QColor(21, 22, 30, 220) : QColor(255, 255, 255, 225);
            const QColor digitColor = brightFill ? QColor(21, 22, 30) : QColor(255, 255, 255);

            p.setPen(QPen(ring, 1.75));
            p.setBrush(color);
            p.drawEllipse(bg.center, bg.radius, bg.radius);

            const qreal labelSize = std::max<qreal>(11.0, item.fontSize * 0.9);
            p.setFont(makeMarkupFont(labelSize, true));
            p.setPen(digitColor);
            const QRectF circleBox(bg.center.x() - bg.radius,
                                   bg.center.y() - bg.radius,
                                   bg.radius * 2.0,
                                   bg.radius * 2.0);
            p.drawText(circleBox, Qt::AlignCenter, QString::number(std::max(1, item.badgeNumber)));
            break;
        }
        }
    }

    p.restore();
}

QJsonArray MarkupModel::toJson() const
{
    QJsonArray arr;
    for (const MarkupItem& item : m_items) {
        QJsonObject obj;
        obj.insert(QStringLiteral("id"), item.id);
        obj.insert(QStringLiteral("kind"), kindToString(item.kind));

        QJsonArray ptsArr;
        for (const QPointF& pt : item.points) {
            ptsArr.append(QJsonObject{
                {QStringLiteral("x"), pt.x()},
                {QStringLiteral("y"), pt.y()},
            });
        }
        obj.insert(QStringLiteral("points"), ptsArr);

        obj.insert(QStringLiteral("rect"), QJsonObject{
                                               {QStringLiteral("x"), item.rect.x()},
                                               {QStringLiteral("y"), item.rect.y()},
                                               {QStringLiteral("w"), item.rect.width()},
                                               {QStringLiteral("h"), item.rect.height()},
                                           });
        obj.insert(QStringLiteral("color"), effectiveColor(item.color).name(QColor::HexArgb));
        obj.insert(QStringLiteral("strokeWidth"), item.strokeWidth);
        obj.insert(QStringLiteral("filled"), item.filled);
        obj.insert(QStringLiteral("text"), item.text);
        obj.insert(QStringLiteral("textPillBackdrop"), item.textPillBackdrop);
        obj.insert(QStringLiteral("badgeNumber"), item.badgeNumber);
        obj.insert(QStringLiteral("fontSize"), item.fontSize);

        arr.append(obj);
    }
    return arr;
}

MarkupModel MarkupModel::fromJson(const QJsonArray& arr)
{
    MarkupModel model;
    int maxId = 0;

    for (const QJsonValue& val : arr) {
        if (!val.isObject()) {
            continue;
        }
        const QJsonObject obj = val.toObject();
        MarkupItem item;
        item.id = obj.value(QStringLiteral("id")).toInt();
        if (item.id <= 0) {
            item.id = maxId + 1;
        }
        maxId = std::max(maxId, item.id);

        item.kind = kindFromString(obj.value(QStringLiteral("kind")).toString());

        const QJsonArray ptsArr = obj.value(QStringLiteral("points")).toArray();
        item.points.reserve(ptsArr.size());
        for (const QJsonValue& pVal : ptsArr) {
            if (!pVal.isObject()) {
                continue;
            }
            const QJsonObject pObj = pVal.toObject();
            item.points.push_back(QPointF(pObj.value(QStringLiteral("x")).toDouble(),
                                          pObj.value(QStringLiteral("y")).toDouble()));
        }

        const QJsonObject rObj = obj.value(QStringLiteral("rect")).toObject();
        if (!rObj.isEmpty()) {
            item.rect = QRectF(rObj.value(QStringLiteral("x")).toDouble(),
                               rObj.value(QStringLiteral("y")).toDouble(),
                               rObj.value(QStringLiteral("w")).toDouble(),
                               rObj.value(QStringLiteral("h")).toDouble());
        }

        const QColor parsedColor(obj.value(QStringLiteral("color")).toString());
        if (parsedColor.isValid()) {
            item.color = parsedColor;
        }
        item.strokeWidth = obj.value(QStringLiteral("strokeWidth")).toDouble(3.0);
        item.filled = obj.value(QStringLiteral("filled")).toBool(false);
        item.text = obj.value(QStringLiteral("text")).toString();
        item.textPillBackdrop = obj.value(QStringLiteral("textPillBackdrop")).toBool(true);
        item.badgeNumber = obj.value(QStringLiteral("badgeNumber")).toInt(0);
        item.fontSize = obj.value(QStringLiteral("fontSize")).toDouble(15.0);

        model.m_items.push_back(std::move(item));
    }

    model.m_nextId = maxId + 1;
    return model;
}
