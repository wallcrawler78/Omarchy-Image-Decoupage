#include "ui/SpringAnimator.h"

#include <algorithm>
#include <cmath>

namespace {

constexpr qreal kMaxSubStepSec = 0.004;
constexpr qreal kMaxStepSec = 0.1;

int signOf(qreal v)
{
    if (v > 0.5) {
        return 1;
    }
    if (v < -0.5) {
        return -1;
    }
    return 0;
}

void stepDampedSpring(qreal& val, qreal& vel, qreal target, qreal omega, qreal zeta, qreal dt)
{
    const qreal accel = -omega * omega * (val - target) - 2.0 * zeta * omega * vel;
    vel += accel * dt;
    val += vel * dt;
}

bool isEntrySettled(const ChunkVisualTransform& tx,
                    const QPointF& offsetVel,
                    qreal scaleXVel,
                    qreal scaleYVel,
                    qreal rotationVel)
{
    return std::abs(tx.offset.x()) < 0.05
        && std::abs(tx.offset.y()) < 0.05
        && std::abs(offsetVel.x()) < 0.5
        && std::abs(offsetVel.y()) < 0.5
        && std::abs(tx.scaleX - 1.0) < 0.0015
        && std::abs(tx.scaleY - 1.0) < 0.0015
        && std::abs(scaleXVel) < 0.02
        && std::abs(scaleYVel) < 0.02
        && std::abs(tx.rotationDeg) < 0.02
        && std::abs(rotationVel) < 0.2
        && std::abs(tx.opacityBoost) < 0.005;
}

} // namespace

SpringAnimator::SpringAnimator(QObject* parent)
    : QObject(parent)
{
    m_timer.setInterval(16);
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, &SpringAnimator::onTimerTick);
}

void SpringAnimator::setIntensity(int percent)
{
    m_intensity = std::clamp(percent, 0, 100);
    if (m_intensity == 0 && !m_entries.isEmpty()) {
        m_entries.clear();
        m_timer.stop();
        emit frameUpdated();
    }
}

void SpringAnimator::triggerMove(int chunkId, QPointF fromPos, QPointF toPos)
{
    if (m_intensity <= 0) {
        if (m_entries.remove(chunkId) > 0) {
            stopTimerIfIdle();
            emit frameUpdated();
        }
        return;
    }

    const QPointF delta = fromPos - toPos;
    if (std::hypot(delta.x(), delta.y()) < 0.25) {
        return;
    }

    const qreal t = static_cast<qreal>(m_intensity) / 100.0;

    SpringEntry entry = m_entries.value(chunkId);
    entry.offset = delta;
    entry.offsetVel = QPointF(0.0, 0.0);
    entry.posOmega = 20.0 + 4.0 * t;
    entry.posZeta = 0.92 - 0.30 * t; // ~0.71 at 70% -> ~4.2% overshoot (2-6px on 120px move)

    entry.scaleOmega = 26.0;
    entry.scaleZeta = 0.58;
    entry.rotOmega = 24.0;
    entry.rotZeta = 0.65;
    entry.coupleVelocityTilt = true;

    entry.squashOnSnap = true;
    entry.initialSignX = signOf(delta.x());
    entry.initialSignY = signOf(delta.y());
    entry.snapSquashed = false;

    m_entries.insert(chunkId, entry);
    ensureTimerRunning();
}

void SpringAnimator::triggerBlockedRecoil(int chunkId, Direction dir)
{
    if (m_intensity <= 0) {
        return;
    }

    const qreal t = static_cast<qreal>(m_intensity) / 100.0;
    QPointF axis;
    qreal rotSign = 1.0;
    switch (dir) {
    case Direction::Left:
        axis = QPointF(-1.0, 0.0);
        rotSign = -1.0;
        break;
    case Direction::Right:
        axis = QPointF(1.0, 0.0);
        rotSign = 1.0;
        break;
    case Direction::Up:
        axis = QPointF(0.0, -1.0);
        rotSign = -1.0;
        break;
    case Direction::Down:
        axis = QPointF(0.0, 1.0);
        rotSign = 1.0;
        break;
    }

    SpringEntry entry = m_entries.value(chunkId);
    entry.offset = QPointF(0.0, 0.0);
    entry.offsetVel = axis * (440.0 * t);
    entry.posOmega = 42.0;
    entry.posZeta = 0.22;

    entry.rotationDeg = 0.0;
    entry.rotationVel = rotSign * 42.0 * t;
    entry.rotOmega = 38.0;
    entry.rotZeta = 0.25;
    entry.coupleVelocityTilt = false;
    entry.squashOnSnap = false;

    m_entries.insert(chunkId, entry);
    ensureTimerRunning();
}

void SpringAnimator::triggerPopIn(int chunkId)
{
    if (m_intensity <= 0) {
        return;
    }

    const qreal t = static_cast<qreal>(m_intensity) / 100.0;
    const qreal startScale = 1.0 - 0.08 * t; // ~0.944 at 70%

    SpringEntry entry = m_entries.value(chunkId);
    entry.scaleX = startScale;
    entry.scaleY = startScale;
    entry.scaleXVel = 0.0;
    entry.scaleYVel = 0.0;
    entry.scaleOmega = 24.0;
    entry.scaleZeta = 0.42; // overshoots to ~1.013 before settling at 1.0

    m_entries.insert(chunkId, entry);
    ensureTimerRunning();
}

void SpringAnimator::triggerVariantSwap(int chunkId)
{
    if (m_intensity <= 0) {
        return;
    }

    const qreal t = static_cast<qreal>(m_intensity) / 100.0;

    SpringEntry entry = m_entries.value(chunkId);
    entry.scaleX = 1.0 - 0.05 * t;
    entry.scaleY = 1.0 - 0.05 * t;
    entry.scaleXVel = 0.0;
    entry.scaleYVel = 0.0;
    entry.scaleOmega = 26.0;
    entry.scaleZeta = 0.48;
    entry.opacityBoost = 0.45 * t;

    m_entries.insert(chunkId, entry);
    ensureTimerRunning();
}

void SpringAnimator::step(qreal dtSeconds)
{
    if (dtSeconds <= 0.0 || m_entries.isEmpty()) {
        return;
    }

    const qreal clampedDt = std::min(dtSeconds, kMaxStepSec);
    const int subSteps = std::max(1, static_cast<int>(std::ceil(clampedDt / kMaxSubStepSec)));
    const qreal subDt = clampedDt / static_cast<qreal>(subSteps);
    const qreal intensityScale = static_cast<qreal>(m_intensity) / 100.0;

    QList<int> toRemove;

    for (auto it = m_entries.begin(); it != m_entries.end(); ++it) {
        SpringEntry& s = it.value();

        for (int stepIdx = 0; stepIdx < subSteps; ++stepIdx) {
            qreal ox = s.offset.x();
            qreal oy = s.offset.y();
            qreal vx = s.offsetVel.x();
            qreal vy = s.offsetVel.y();

            stepDampedSpring(ox, vx, 0.0, s.posOmega, s.posZeta, subDt);
            stepDampedSpring(oy, vy, 0.0, s.posOmega, s.posZeta, subDt);

            s.offset.setX(ox);
            s.offset.setY(oy);
            s.offsetVel.setX(vx);
            s.offsetVel.setY(vy);

            // Detect first zero-crossing / magnetic edge snap for tactile micro-squash.
            if (s.squashOnSnap && !s.snapSquashed) {
                const bool crossedX =
                    (s.initialSignX < 0 && ox >= 0.0) || (s.initialSignX > 0 && ox <= 0.0);
                const bool crossedY =
                    (s.initialSignY < 0 && oy >= 0.0) || (s.initialSignY > 0 && oy <= 0.0);
                if (crossedX || crossedY) {
                    s.snapSquashed = true;
                    const qreal squashAmp = 0.035 * intensityScale;
                    if (std::abs(vx) >= std::abs(vy)) {
                        s.scaleXVel -= squashAmp * 18.0;
                        s.scaleYVel += squashAmp * 14.0;
                    } else {
                        s.scaleYVel -= squashAmp * 18.0;
                        s.scaleXVel += squashAmp * 14.0;
                    }
                }
            }

            stepDampedSpring(s.scaleX, s.scaleXVel, 1.0, s.scaleOmega, s.scaleZeta, subDt);
            stepDampedSpring(s.scaleY, s.scaleYVel, 1.0, s.scaleOmega, s.scaleZeta, subDt);

            qreal targetRot = 0.0;
            if (s.coupleVelocityTilt) {
                const qreal maxTilt = std::min<qreal>(1.4, 1.2 * (intensityScale / 0.7));
                targetRot = std::clamp(vx * 0.0014 * intensityScale, -maxTilt, maxTilt);
            }
            stepDampedSpring(s.rotationDeg, s.rotationVel, targetRot, s.rotOmega, s.rotZeta, subDt);

            if (s.opacityBoost > 0.0) {
                s.opacityBoost *= std::exp(-10.0 * subDt);
                if (s.opacityBoost < 0.005) {
                    s.opacityBoost = 0.0;
                }
            }
        }

        const ChunkVisualTransform tx{
            s.offset,
            s.scaleX,
            s.scaleY,
            s.rotationDeg,
            s.opacityBoost,
        };
        if (isEntrySettled(tx, s.offsetVel, s.scaleXVel, s.scaleYVel, s.rotationVel)) {
            toRemove.push_back(it.key());
        }
    }

    for (int id : toRemove) {
        m_entries.remove(id);
    }

    stopTimerIfIdle();
    emit frameUpdated();
}

void SpringAnimator::clear()
{
    if (m_entries.isEmpty()) {
        return;
    }
    m_entries.clear();
    m_timer.stop();
    emit frameUpdated();
}

bool SpringAnimator::isActive() const
{
    return !m_entries.isEmpty();
}

ChunkVisualTransform SpringAnimator::transformFor(int chunkId) const
{
    const auto it = m_entries.constFind(chunkId);
    if (it == m_entries.constEnd()) {
        return ChunkVisualTransform{};
    }
    const SpringEntry& s = it.value();
    return ChunkVisualTransform{
        s.offset,
        s.scaleX,
        s.scaleY,
        s.rotationDeg,
        s.opacityBoost,
    };
}

void SpringAnimator::ensureTimerRunning()
{
    if (!m_timer.isActive()) {
        m_elapsed.restart();
        m_timer.start();
    }
}

void SpringAnimator::stopTimerIfIdle()
{
    if (m_entries.isEmpty() && m_timer.isActive()) {
        m_timer.stop();
    }
}

void SpringAnimator::onTimerTick()
{
    if (m_entries.isEmpty()) {
        m_timer.stop();
        return;
    }
    const qreal dt =
        std::clamp(static_cast<qreal>(m_elapsed.restart()) / 1000.0, 0.001, 0.05);
    step(dt);
}
