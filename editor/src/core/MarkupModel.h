#pragma once

#include <QColor>
#include <QJsonArray>
#include <QPainter>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>

#include <optional>

enum class MarkupKind {
    Pencil,
    Arrow,
    Rect,
    Ellipse,
    Line,
    Text,
    CalloutBadge,
};

struct MarkupItem {
    int id = 0;
    MarkupKind kind = MarkupKind::Pencil;
    QVector<QPointF> points;
    QRectF rect;
    QColor color = QColor(0xf7, 0x76, 0x8e);
    qreal strokeWidth = 3.0;
    bool filled = false;
    QString text;
    bool textPillBackdrop = true;
    int badgeNumber = 0;
    qreal fontSize = 15.0;

    bool operator==(const MarkupItem& other) const = default;
};

class MarkupModel {
public:
    int addItem(MarkupItem item);
    bool removeItem(int id);
    bool updateItem(const MarkupItem& item);

    const QVector<MarkupItem>& items() const { return m_items; }
    MarkupItem* find(int id);
    const MarkupItem* find(int id) const;

    void clear();
    bool isEmpty() const { return m_items.isEmpty(); }
    int nextId() const { return m_nextId; }

    bool operator==(const MarkupModel& other) const = default;

    QRectF itemBoundingRect(const MarkupItem& item) const;
    std::optional<int> hitTest(QPointF pt, qreal tol = 8.0) const;
    void translateItem(int id, QPointF delta);

    int nextBadgeNumber() const;
    QRectF boundingRect() const;
    void paint(QPainter& p) const;

    QJsonArray toJson() const;
    static MarkupModel fromJson(const QJsonArray& arr);

private:
    QVector<MarkupItem> m_items;
    int m_nextId = 1;
};
