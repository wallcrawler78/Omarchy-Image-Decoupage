#pragma once

#include "core/ChunkModel.h"

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointF>
#include <QTimer>

struct ChunkVisualTransform {
    QPointF offset;
    qreal scaleX = 1.0;
    qreal scaleY = 1.0;
    qreal rotationDeg = 0.0;
    qreal opacityBoost = 0.0;

    bool operator==(const ChunkVisualTransform& other) const = default;
};

class SpringAnimator : public QObject {
    Q_OBJECT

public:
    explicit SpringAnimator(QObject* parent = nullptr);

    void setIntensity(int percent);
    int intensity() const { return m_intensity; }

    void triggerMove(int chunkId, QPointF fromPos, QPointF toPos);
    void triggerBlockedRecoil(int chunkId, Direction dir);
    void triggerPopIn(int chunkId);
    void triggerVariantSwap(int chunkId);

    void step(qreal dtSeconds);
    void clear();
    bool isActive() const;
    ChunkVisualTransform transformFor(int chunkId) const;

signals:
    void frameUpdated();

private:
    struct SpringEntry {
        QPointF offset;
        QPointF offsetVel;
        qreal posOmega = 22.8;
        qreal posZeta = 0.71;

        qreal scaleX = 1.0;
        qreal scaleY = 1.0;
        qreal scaleXVel = 0.0;
        qreal scaleYVel = 0.0;
        qreal scaleOmega = 24.0;
        qreal scaleZeta = 0.45;

        qreal rotationDeg = 0.0;
        qreal rotationVel = 0.0;
        qreal rotOmega = 26.0;
        qreal rotZeta = 0.55;
        bool coupleVelocityTilt = false;

        qreal opacityBoost = 0.0;

        bool squashOnSnap = false;
        int initialSignX = 0;
        int initialSignY = 0;
        bool snapSquashed = false;
    };

    void ensureTimerRunning();
    void stopTimerIfIdle();
    void onTimerTick();

    int m_intensity = 70;
    QHash<int, SpringEntry> m_entries;
    QTimer m_timer;
    QElapsedTimer m_elapsed;
};
