#include "ui/AiPromptPopup.h"

#include "theme/IconLoader.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

AiPromptPopup::AiPromptPopup(QWidget* parent)
    : QFrame(parent)
    , m_palette(OmarchyTheme::tokyoNightFallback())
{
    setObjectName(QStringLiteral("AiPromptPopup"));
    setProperty("card", true);
    setFrameShape(QFrame::StyledPanel);
    setFixedWidth(430);
    hide();

    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(12, 10, 12, 10);
    rootLayout->setSpacing(8);

    // Header row: sparkle icon + target info + close button
    auto* headerRow = new QHBoxLayout();
    headerRow->setContentsMargins(0, 0, 0, 0);
    headerRow->setSpacing(6);

    m_iconLabel = new QLabel(this);
    m_iconLabel->setFixedSize(18, 18);
    headerRow->addWidget(m_iconLabel);

    m_targetLabel = new QLabel(QStringLiteral("AI Fill"), this);
    m_targetLabel->setObjectName(QStringLiteral("AiPopupTargetLabel"));
    headerRow->addWidget(m_targetLabel, 1);

    m_cancelButton = new QPushButton(QStringLiteral("✕"), this);
    m_cancelButton->setObjectName(QStringLiteral("AiPopupCancelBtn"));
    m_cancelButton->setToolTip(QStringLiteral("Cancel (Esc)"));
    m_cancelButton->setFixedSize(24, 24);
    m_cancelButton->setCursor(Qt::PointingHandCursor);
    headerRow->addWidget(m_cancelButton);
    rootLayout->addLayout(headerRow);

    // Prompt input
    m_promptEdit = new QLineEdit(this);
    m_promptEdit->setObjectName(QStringLiteral("AiPopupPromptEdit"));
    m_promptEdit->setPlaceholderText(
        QStringLiteral("Describe replacement/element, or use Auto-Fill Context…"));
    m_promptEdit->installEventFilter(this);
    rootLayout->addWidget(m_promptEdit);

    // Provider + Actions row
    auto* bottomRow = new QHBoxLayout();
    bottomRow->setContentsMargins(0, 0, 0, 0);
    bottomRow->setSpacing(6);

    m_providerCombo = new QComboBox(this);
    m_providerCombo->setObjectName(QStringLiteral("AiPopupProviderCombo"));
    m_providerCombo->setMinimumWidth(165);
    m_providerCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    bottomRow->addWidget(m_providerCombo, 1);

    m_autoFillButton = new QPushButton(QStringLiteral("Auto-Fill Context"), this);
    m_autoFillButton->setObjectName(QStringLiteral("AiPopupAutoFillBtn"));
    m_autoFillButton->setToolTip(
        QStringLiteral("Synthesize seamlessly from surrounding canvas context"));
    bottomRow->addWidget(m_autoFillButton);

    m_runButton = new QPushButton(QStringLiteral("Run"), this);
    m_runButton->setObjectName(QStringLiteral("AiPopupRunBtn"));
    m_runButton->setProperty("primary", true);
    m_runButton->setToolTip(QStringLiteral("Generate AI Fill (Enter)"));
    bottomRow->addWidget(m_runButton);

    rootLayout->addLayout(bottomRow);

    connect(m_cancelButton, &QPushButton::clicked, this, &AiPromptPopup::handleCancel);
    connect(m_autoFillButton, &QPushButton::clicked, this, [this]() {
        handleSubmit(QString());
    });
    connect(m_runButton, &QPushButton::clicked, this, [this]() {
        handleSubmit(m_promptEdit->text().trimmed());
    });
    connect(m_promptEdit, &QLineEdit::returnPressed, this, [this]() {
        handleSubmit(m_promptEdit->text().trimmed());
    });
    connect(m_providerCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { updateActionStates(); });

    setTheme(m_palette);
    updateActionStates();
}

void AiPromptPopup::setTheme(const ThemePalette& palette)
{
    m_palette = palette;
    const QColor accent = palette.accent.isValid() ? palette.accent : QColor(0x7a, 0xa2, 0xf7);
    const QColor bg =
        palette.surfaceElevated.isValid() ? palette.surfaceElevated : QColor(0x29, 0x2e, 0x42);
    const QColor surface = palette.surface.isValid() ? palette.surface : QColor(0x24, 0x28, 0x3b);
    const QColor fg = palette.foreground.isValid() ? palette.foreground : QColor(0xc0, 0xca, 0xf5);
    const QColor muted =
        palette.foregroundMuted.isValid() ? palette.foregroundMuted : QColor(0x56, 0x5f, 0x89);
    const QColor border = palette.border.isValid() ? palette.border : QColor(0x41, 0x48, 0x68);
    const QColor accentText =
        accent.lightnessF() > 0.62 ? QColor(QStringLiteral("#11131b"))
                                   : QColor(QStringLiteral("#ffffff"));

    if (m_iconLabel) {
        m_iconLabel->setPixmap(IconLoader::renderPixmap(QStringLiteral("ai-sparkle"), accent, 16));
    }
    if (m_autoFillButton) {
        m_autoFillButton->setIcon(IconLoader::load(QStringLiteral("ai-sparkle"), accent, 14));
    }

    setStyleSheet(QStringLiteral(R"(
QFrame#AiPromptPopup {
    background-color: %1;
    border: 1.5px solid %2;
    border-radius: 10px;
}
QLabel#AiPopupTargetLabel {
    color: %3;
    font-weight: 600;
    font-size: 12px;
}
QLineEdit#AiPopupPromptEdit {
    background-color: %4;
    color: %3;
    border: 1px solid %5;
    border-radius: 6px;
    padding: 6px 8px;
    font-size: 12px;
}
QLineEdit#AiPopupPromptEdit:focus {
    border-color: %2;
}
QComboBox#AiPopupProviderCombo {
    background-color: %4;
    color: %3;
    border: 1px solid %5;
    border-radius: 6px;
    padding: 4px 8px;
}
QPushButton#AiPopupCancelBtn {
    background-color: transparent;
    color: %6;
    border: none;
    border-radius: 5px;
    padding: 0px;
    font-weight: 600;
}
QPushButton#AiPopupCancelBtn:hover {
    background-color: %4;
    color: %3;
}
QPushButton#AiPopupRunBtn {
    background-color: %2;
    color: %7;
    border: 1px solid %2;
    border-radius: 6px;
    padding: 5px 12px;
    font-weight: 600;
}
)")
                      .arg(bg.name(QColor::HexRgb),
                           accent.name(QColor::HexRgb),
                           fg.name(QColor::HexRgb),
                           surface.name(QColor::HexRgb),
                           border.name(QColor::HexRgb),
                           muted.name(QColor::HexRgb),
                           accentText.name(QColor::HexRgb)));
}

void AiPromptPopup::setProviders(const QVector<AiProviderInfo>& providers,
                                 const QString& defaultProviderId)
{
    const QString prevSelection = selectedProviderId();
    m_providerCombo->blockSignals(true);
    m_providerCombo->clear();

    int desiredIdx = -1;
    int firstAvailableIdx = -1;
    for (const AiProviderInfo& p : providers) {
        if (!p.supportsRasterFill && !p.supportsSvgFill) {
            continue;
        }

        const QString modeTag = p.supportsRasterFill ? QStringLiteral("Raster") : QStringLiteral("SVG");
        const QString baseTitle = p.displayName.isEmpty() ? p.id : p.displayName;
        const QString label = p.available
            ? QStringLiteral("%1 [%2]").arg(baseTitle, modeTag)
            : QStringLiteral("%1 [%2 · unavailable]").arg(baseTitle, modeTag);

        const int idx = m_providerCombo->count();
        m_providerCombo->addItem(label, p.id);
        m_providerCombo->setItemData(idx, p.available, Qt::UserRole + 1);
        m_providerCombo->setItemData(
            idx,
            p.statusLabel.isEmpty() ? label : QStringLiteral("%1 — %2").arg(label, p.statusLabel),
            Qt::ToolTipRole);

        if (p.available && firstAvailableIdx < 0) {
            firstAvailableIdx = idx;
        }
        if (p.id == defaultProviderId && p.available) {
            desiredIdx = idx;
        } else if (desiredIdx < 0 && !prevSelection.isEmpty() && p.id == prevSelection && p.available) {
            desiredIdx = idx;
        }
    }

    if (m_providerCombo->count() == 0) {
        m_providerCombo->addItem(QStringLiteral("No AI fill provider configured"), QString());
        m_providerCombo->setItemData(0, false, Qt::UserRole + 1);
    } else if (desiredIdx >= 0) {
        m_providerCombo->setCurrentIndex(desiredIdx);
    } else if (firstAvailableIdx >= 0) {
        m_providerCombo->setCurrentIndex(firstAvailableIdx);
    } else {
        m_providerCombo->setCurrentIndex(0);
    }

    m_providerCombo->blockSignals(false);
    updateActionStates();
}

void AiPromptPopup::openForTarget(int targetChunkId,
                                  const QRect& canvasRect,
                                  const QRect& localSubRect,
                                  const QPoint& anchorWidgetPos,
                                  const QRect& boundsWidgetRect)
{
    m_targetChunkId = targetChunkId;
    m_canvasRect = canvasRect;
    m_localSubRect = localSubRect;

    const QSize targetSize =
        (targetChunkId >= 0 && !localSubRect.isEmpty()) ? localSubRect.size() : canvasRect.size();

    if (targetChunkId >= 0 && !localSubRect.isEmpty()) {
        m_targetLabel->setText(QStringLiteral("AI Sub-Region · Chunk #%1 (%2×%3)")
                                   .arg(targetChunkId)
                                   .arg(targetSize.width())
                                   .arg(targetSize.height()));
    } else if (targetChunkId >= 0) {
        m_targetLabel->setText(QStringLiteral("AI Variant · Chunk #%1 (%2×%3)")
                                   .arg(targetChunkId)
                                   .arg(targetSize.width())
                                   .arg(targetSize.height()));
    } else {
        m_targetLabel->setText(QStringLiteral("AI Fill Slot (%1×%2)")
                                   .arg(targetSize.width())
                                   .arg(targetSize.height()));
    }

    m_promptEdit->clear();
    adjustSize();

    const int margin = 10;
    const int minX = boundsWidgetRect.left() + margin;
    const int maxX = std::max(minX, boundsWidgetRect.right() - width() - margin);
    const int minY = boundsWidgetRect.top() + margin;
    const int maxY = std::max(minY, boundsWidgetRect.bottom() - height() - margin);

    const int x = std::clamp(anchorWidgetPos.x() - width() / 2, minX, maxX);
    int y = anchorWidgetPos.y() + 14;
    if (y > maxY) {
        y = std::clamp(anchorWidgetPos.y() - height() - 14, minY, maxY);
    }
    y = std::clamp(y, minY, maxY);

    move(x, y);
    show();
    raise();
    m_promptEdit->setFocus();
}

QString AiPromptPopup::selectedProviderId() const
{
    if (!m_providerCombo) {
        return {};
    }
    return m_providerCombo->currentData(Qt::UserRole).toString();
}

void AiPromptPopup::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape) {
        handleCancel();
        event->accept();
        return;
    }
    QFrame::keyPressEvent(event);
}

bool AiPromptPopup::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_promptEdit && event->type() == QEvent::KeyPress) {
        auto* keyEv = static_cast<QKeyEvent*>(event);
        if (keyEv->key() == Qt::Key_Escape) {
            handleCancel();
            return true;
        }
    }
    return QFrame::eventFilter(watched, event);
}

void AiPromptPopup::handleSubmit(const QString& promptText)
{
    const QString providerId = selectedProviderId();
    hide();
    emit submitted(promptText, providerId);
}

void AiPromptPopup::handleCancel()
{
    hide();
    emit cancelled();
}

void AiPromptPopup::updateActionStates()
{
    const bool hasProvider = !selectedProviderId().isEmpty()
        && m_providerCombo->currentData(Qt::UserRole + 1).toBool();
    if (m_autoFillButton) {
        m_autoFillButton->setEnabled(hasProvider);
    }
    if (m_runButton) {
        m_runButton->setEnabled(hasProvider);
    }
}
