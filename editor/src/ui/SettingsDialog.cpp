#include "ui/SettingsDialog.h"

#include "theme/IconLoader.h"
#include "ui/SpringAnimator.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFocusEvent>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyCombination>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPen>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QStyle>
#include <QTabWidget>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace {

bool isModifierOnlyKey(int key)
{
    switch (key) {
    case Qt::Key_Shift:
    case Qt::Key_Control:
    case Qt::Key_Meta:
    case Qt::Key_Alt:
    case Qt::Key_AltGr:
    case Qt::Key_CapsLock:
    case Qt::Key_NumLock:
    case Qt::Key_ScrollLock:
    case Qt::Key_Super_L:
    case Qt::Key_Super_R:
    case Qt::Key_Hyper_L:
    case Qt::Key_Hyper_R:
        return true;
    default:
        return false;
    }
}

void repolishWidget(QWidget* w)
{
    if (!w || !w->style()) {
        return;
    }
    w->style()->unpolish(w);
    w->style()->polish(w);
    w->update();
}

QWidget* wrapInScrollTab(QWidget* page, QWidget* parent)
{
    auto* scroll = new QScrollArea(parent);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(page);
    return scroll;
}

QGroupBox* makeGroupCard(const QString& title, QWidget* parent)
{
    auto* box = new QGroupBox(title, parent);
    box->setObjectName(QStringLiteral("SettingsGroupCard"));
    return box;
}

QLabel* makeHintLabel(const QString& text, QWidget* parent)
{
    auto* lbl = new QLabel(text, parent);
    lbl->setObjectName(QStringLiteral("SettingsMutedHint"));
    lbl->setWordWrap(true);
    return lbl;
}

QSlider* addSliderRow(QGridLayout* grid,
                      int row,
                      const QString& labelText,
                      int minVal,
                      int maxVal,
                      const QString& suffix,
                      QWidget* parent)
{
    auto* titleLbl = new QLabel(labelText, parent);
    auto* slider = new QSlider(Qt::Horizontal, parent);
    slider->setRange(minVal, maxVal);
    auto* readout = new QLabel(QStringLiteral("%1%2").arg(minVal).arg(suffix), parent);
    readout->setObjectName(QStringLiteral("SettingsSliderReadout"));
    readout->setFixedWidth(48);
    readout->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    QObject::connect(slider, &QSlider::valueChanged, readout, [readout, suffix](int val) {
        readout->setText(QStringLiteral("%1%2").arg(val).arg(suffix));
    });

    grid->addWidget(titleLbl, row, 0);
    grid->addWidget(slider, row, 1);
    grid->addWidget(readout, row, 2);
    return slider;
}

QLineEdit* addSecretRow(QFormLayout* form,
                        const QString& labelText,
                        const QString& placeholderText,
                        QWidget* parent)
{
    auto* rowWidget = new QWidget(parent);
    auto* rowLayout = new QHBoxLayout(rowWidget);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->setSpacing(6);

    auto* edit = new QLineEdit(rowWidget);
    edit->setEchoMode(QLineEdit::Password);
    edit->setPlaceholderText(placeholderText);

    auto* toggleBtn = new QToolButton(rowWidget);
    toggleBtn->setText(QStringLiteral("Show"));
    toggleBtn->setCheckable(true);
    toggleBtn->setCursor(Qt::PointingHandCursor);
    toggleBtn->setFocusPolicy(Qt::NoFocus);
    toggleBtn->setMinimumWidth(52);
    QObject::connect(toggleBtn, &QToolButton::toggled, edit, [edit, toggleBtn](bool shown) {
        edit->setEchoMode(shown ? QLineEdit::Normal : QLineEdit::Password);
        toggleBtn->setText(shown ? QStringLiteral("Hide") : QStringLiteral("Show"));
    });

    rowLayout->addWidget(edit, 1);
    rowLayout->addWidget(toggleBtn);
    form->addRow(labelText, rowWidget);
    return edit;
}

int indexForComboData(const QComboBox* combo, const QVariant& value)
{
    if (!combo) {
        return -1;
    }
    for (int i = 0; i < combo->count(); ++i) {
        if (combo->itemData(i) == value) {
            return i;
        }
    }
    return -1;
}

void selectComboByData(QComboBox* combo, const QVariant& value, int fallbackIndex = 0)
{
    if (!combo || combo->count() == 0) {
        return;
    }
    const int idx = indexForComboData(combo, value);
    combo->setCurrentIndex(idx >= 0 ? idx : std::clamp(fallbackIndex, 0, combo->count() - 1));
}

QString formatChunkFillTags(const AiProviderInfo& p)
{
    if (p.supportsRasterFill && p.supportsSvgFill) {
        return QStringLiteral("Raster / UI-SVG");
    }
    if (p.supportsRasterFill) {
        return QStringLiteral("Raster");
    }
    return QStringLiteral("UI-SVG");
}

QString formatCapabilitySummary(const AiProviderInfo& p)
{
    QStringList caps;
    if (p.supportsAutoSlice) {
        caps.push_back(QStringLiteral("Auto-Slice"));
    }
    if (p.supportsRasterFill) {
        caps.push_back(QStringLiteral("Raster"));
    }
    if (p.supportsSvgFill) {
        caps.push_back(QStringLiteral("UI-SVG"));
    }
    return caps.isEmpty() ? QStringLiteral("None") : caps.join(QStringLiteral(" · "));
}

} // namespace

// ============================================================================
// KeyRecorderButton
// ============================================================================

KeyRecorderButton::KeyRecorderButton(QWidget* parent)
    : QPushButton(parent)
{
    setObjectName(QStringLiteral("KeyRecorderButton"));
    setCheckable(true);
    setAutoDefault(false);
    setCursor(Qt::PointingHandCursor);
    setMinimumWidth(160);
    setToolTip(QStringLiteral("Click and press a key combination to rebind"));

    connect(this, &QPushButton::clicked, this, [this]() {
        if (!m_recording) {
            startRecording();
        } else {
            setChecked(true);
        }
    });

    updateVisualState();
}

void KeyRecorderButton::setSequence(const QKeySequence& seq)
{
    m_sequence = QKeySequence::fromString(seq.toString(QKeySequence::PortableText),
                                          QKeySequence::PortableText);
    if (m_recording) {
        m_recording = false;
        emit recordingChanged(false);
    }
    updateVisualState();
}

void KeyRecorderButton::startRecording()
{
    if (m_recording) {
        setFocus(Qt::OtherFocusReason);
        return;
    }
    m_recording = true;
    updateVisualState();
    setFocus(Qt::OtherFocusReason);
    emit recordingChanged(true);
}

void KeyRecorderButton::cancelRecording()
{
    if (!m_recording) {
        return;
    }
    m_recording = false;
    updateVisualState();
    emit recordingChanged(false);
}

bool KeyRecorderButton::event(QEvent* event)
{
    if (m_recording && event) {
        if (event->type() == QEvent::ShortcutOverride) {
            event->accept();
            return true;
        }
        if (event->type() == QEvent::KeyPress) {
            return handleKeyPress(static_cast<QKeyEvent*>(event));
        }
    }
    return QPushButton::event(event);
}

void KeyRecorderButton::focusOutEvent(QFocusEvent* event)
{
    if (m_recording) {
        cancelRecording();
    }
    QPushButton::focusOutEvent(event);
}

void KeyRecorderButton::updateVisualState()
{
    setChecked(m_recording);
    setProperty("recording", m_recording);
    if (m_recording) {
        setText(QStringLiteral("Press shortcut… (Esc cancels)"));
        setProperty("emptyBinding", false);
    } else if (m_sequence.isEmpty()) {
        setText(QStringLiteral("Unassigned"));
        setProperty("emptyBinding", true);
    } else {
        setText(m_sequence.toString(QKeySequence::NativeText));
        setProperty("emptyBinding", false);
    }
    repolishWidget(this);
}

bool KeyRecorderButton::handleKeyPress(QKeyEvent* keyEvent)
{
    if (!keyEvent) {
        return false;
    }

    int rawKey = keyEvent->key();
    if (rawKey == 0 || rawKey == Qt::Key_unknown || isModifierOnlyKey(rawKey)) {
        keyEvent->accept();
        return true;
    }

    Qt::KeyboardModifiers mods = keyEvent->modifiers()
        & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);

    if (rawKey == Qt::Key_Escape && mods == Qt::NoModifier) {
        cancelRecording();
        keyEvent->accept();
        return true;
    }

    if (rawKey == Qt::Key_Backtab) {
        rawKey = Qt::Key_Tab;
        mods |= Qt::ShiftModifier;
    }

    const QKeySequence rawSeq(QKeyCombination(mods, static_cast<Qt::Key>(rawKey)));
    const QKeySequence captured = QKeySequence::fromString(
        rawSeq.toString(QKeySequence::PortableText), QKeySequence::PortableText);

    m_recording = false;
    m_sequence = captured;
    updateVisualState();
    emit recordingChanged(false);
    emit sequenceCaptured(captured);
    keyEvent->accept();
    return true;
}

// ============================================================================
// WigglePreviewWidget
// ============================================================================

WigglePreviewWidget::WigglePreviewWidget(QWidget* parent)
    : QWidget(parent)
    , m_animator(new SpringAnimator(this))
    , m_palette(OmarchyTheme::tokyoNightFallback())
{
    setObjectName(QStringLiteral("WigglePreviewWidget"));
    setFixedHeight(76);
    setMinimumWidth(260);
    connect(m_animator, &SpringAnimator::frameUpdated, this, [this]() { update(); });
}

void WigglePreviewWidget::setThemePalette(const ThemePalette& palette)
{
    m_palette = palette;
    update();
}

void WigglePreviewWidget::setIntensity(int percent)
{
    if (m_animator) {
        m_animator->setIntensity(percent);
    }
    update();
}

void WigglePreviewWidget::triggerWiggle()
{
    const QRect fromRect = tileRectForSide(m_atRight);
    m_atRight = !m_atRight;
    const QRect toRect = tileRectForSide(m_atRight);
    m_animator->triggerMove(1, QPointF(fromRect.topLeft()), QPointF(toRect.topLeft()));
    update();
}

QRect WigglePreviewWidget::tileRectForSide(bool rightSide) const
{
    const int w = std::max(width(), 280);
    const int h = std::max(height(), 76);
    const int tileW = 86;
    const int tileH = 42;
    const int padX = 16;
    const int y = (h - tileH) / 2;
    const int x = rightSide ? std::max(padX, w - tileW - padX) : padX;
    return QRect(x, y, tileW, tileH);
}

void WigglePreviewWidget::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QColor bg = m_palette.background.isValid() ? m_palette.background : QColor(0x1a, 0x1b, 0x26);
    const QColor surface = m_palette.surfaceElevated.isValid() ? m_palette.surfaceElevated : QColor(0x29, 0x2e, 0x42);
    const QColor border = m_palette.border.isValid() ? m_palette.border : QColor(0x41, 0x48, 0x68);
    const QColor accent = m_palette.accent.isValid() ? m_palette.accent : QColor(0x7a, 0xa2, 0xf7);
    const QColor fg = m_palette.foreground.isValid() ? m_palette.foreground : QColor(0xc0, 0xca, 0xf5);
    const QColor muted = m_palette.foregroundMuted.isValid() ? m_palette.foregroundMuted : QColor(0x56, 0x5f, 0x89);

    const QRectF frameRect = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.setBrush(bg);
    p.setPen(QPen(border, 1.0));
    p.drawRoundedRect(frameRect, 8.0, 8.0);

    // Draw subtle left & right snap target slots
    QPen slotPen(border, 1.0, Qt::DashLine);
    p.setPen(slotPen);
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(QRectF(tileRectForSide(false)), 6.0, 6.0);
    p.drawRoundedRect(QRectF(tileRectForSide(true)), 6.0, 6.0);

    const QRect baseTile = tileRectForSide(m_atRight);
    const ChunkVisualTransform tx = m_animator->transformFor(1);

    p.save();
    const QPointF center = QPointF(baseTile.center()) + tx.offset;
    p.translate(center);
    p.rotate(tx.rotationDeg);
    p.scale(tx.scaleX, tx.scaleY);

    const QRectF localTile(-baseTile.width() * 0.5, -baseTile.height() * 0.5,
                           baseTile.width(), baseTile.height());

    // Drop shadow
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 70));
    p.drawRoundedRect(localTile.translated(0.0, 2.5), 6.0, 6.0);

    // Tile body
    p.setBrush(surface);
    p.setPen(QPen(accent, 1.5));
    p.drawRoundedRect(localTile, 6.0, 6.0);

    // Top accent strip
    QRectF strip = localTile.adjusted(6.0, 6.0, -6.0, -localTile.height() + 11.0);
    p.setPen(Qt::NoPen);
    p.setBrush(accent);
    p.drawRoundedRect(strip, 2.0, 2.0);

    // Label
    p.setPen(fg);
    QFont f = p.font();
    f.setPointSize(9);
    f.setWeight(QFont::DemiBold);
    p.setFont(f);
    p.drawText(localTile.adjusted(4.0, 12.0, -4.0, -2.0), Qt::AlignCenter,
               m_animator->intensity() > 0
                   ? QStringLiteral("Chunk %1%").arg(m_animator->intensity())
                   : QStringLiteral("Snap (0%)"));
    p.restore();

    // Subtle track arrow in the middle
    p.setPen(muted);
    f.setPointSize(8);
    f.setWeight(QFont::Normal);
    p.setFont(f);
    p.drawText(rect(), Qt::AlignCenter, QStringLiteral("⇄"));
}

// ============================================================================
// SettingsDialog
// ============================================================================

SettingsDialog::SettingsDialog(AppConfig& config,
                               KeybindManager& keybinds,
                               OmarchyTheme& theme,
                               ProviderRegistry& providers,
                               QWidget* parent)
    : QDialog(parent)
    , m_liveConfig(config)
    , m_liveKeybinds(keybinds)
    , m_theme(theme)
    , m_providers(providers)
    , m_draftConfig(config)
{
    setWindowTitle(QStringLiteral("Omarchy Image Decoupage — Settings"));
    setObjectName(QStringLiteral("SettingsDialog"));
    setModal(true);
    resize(840, 640);
    setMinimumSize(680, 500);

    // Initialize draft keybindings from the live KeybindManager
    AppConfig kbSnapshot;
    m_liveKeybinds.saveToConfig(kbSnapshot);
    m_draftKeybinds.loadFromConfig(kbSnapshot);
    m_draftConfig.keybindings = kbSnapshot.keybindings;

    buildUi();
    loadUiFromDraft();
    populateProviders(m_providers.providers());
    applyThemeStyling();

    connect(&m_theme, &OmarchyTheme::themeChanged, this, [this](const ThemePalette&) {
        updateDetectedThemeBadge();
        applyThemeStyling();
    });
    connect(&m_providers, &ProviderRegistry::providersUpdated, this,
            [this](const QVector<AiProviderInfo>& list) { populateProviders(list); });
    connect(&m_providers, &ProviderRegistry::providerTested, this,
            [this](const QString& providerId, bool ok, const QString& message) {
                if (!m_providerTestLabel) {
                    return;
                }
                const ThemePalette pal = effectivePreviewPalette();
                const QColor col = ok ? pal.success : pal.danger;
                m_providerTestLabel->setStyleSheet(
                    QStringLiteral("color: %1; font-weight: 600;").arg(col.name(QColor::HexRgb)));
                m_providerTestLabel->setText(
                    QStringLiteral("%1 %2: %3")
                        .arg(ok ? QStringLiteral("✓") : QStringLiteral("✕"),
                             providerId,
                             message));
            });
}

SettingsDialog::~SettingsDialog() = default;

SpringAnimator* SettingsDialog::wigglePreviewAnimator() const
{
    return m_wigglePreview ? m_wigglePreview->animator() : nullptr;
}

KeyRecorderButton* SettingsDialog::keyRecorderButton(ActionId id) const
{
    return m_recorderButtons.value(id, nullptr);
}

bool SettingsDialog::isConflictBannerVisible() const
{
    return m_conflictBanner && m_conflictBanner->isVisibleTo(const_cast<SettingsDialog*>(this));
}

QString SettingsDialog::conflictBannerText() const
{
    return m_conflictBannerLabel ? m_conflictBannerLabel->text() : QString();
}

void SettingsDialog::accept()
{
    applyChanges();
    QDialog::accept();
}

void SettingsDialog::buildUi()
{
    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(14, 14, 14, 14);
    rootLayout->setSpacing(10);

    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName(QStringLiteral("SettingsTabWidget"));
    m_tabs->addTab(buildGeneralTab(), QStringLiteral("General && Export"));
    m_tabs->addTab(buildAppearanceTab(), QStringLiteral("Appearance && Motion"));
    m_tabs->addTab(buildAiTab(), QStringLiteral("AI Agents && Models"));
    m_tabs->addTab(buildKeybindingsTab(), QStringLiteral("Keybindings"));
    rootLayout->addWidget(m_tabs, 1);

    auto* footerRow = new QHBoxLayout();
    footerRow->setContentsMargins(0, 4, 0, 0);
    footerRow->setSpacing(8);

    m_applyBtn = new QPushButton(QStringLiteral("Apply"), this);
    m_applyBtn->setObjectName(QStringLiteral("SettingsApplyBtn"));
    m_applyBtn->setAutoDefault(false);
    connect(m_applyBtn, &QPushButton::clicked, this, [this]() { applyChanges(); });

    footerRow->addWidget(m_applyBtn);
    footerRow->addStretch(1);

    m_cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    m_cancelBtn->setObjectName(QStringLiteral("SettingsCancelBtn"));
    m_cancelBtn->setAutoDefault(false);
    connect(m_cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    footerRow->addWidget(m_cancelBtn);

    m_okBtn = new QPushButton(QStringLiteral("OK"), this);
    m_okBtn->setObjectName(QStringLiteral("SettingsOkBtn"));
    m_okBtn->setProperty("primary", true);
    m_okBtn->setAutoDefault(false);
    connect(m_okBtn, &QPushButton::clicked, this, &SettingsDialog::accept);
    footerRow->addWidget(m_okBtn);

    rootLayout->addLayout(footerRow);
}

QWidget* SettingsDialog::buildGeneralTab()
{
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(12);

    // Destination & Naming
    auto* destBox = makeGroupCard(QStringLiteral("Export Destination & Naming"), page);
    auto* destForm = new QFormLayout(destBox);
    destForm->setSpacing(8);

    auto* dirRow = new QWidget(destBox);
    auto* dirLayout = new QHBoxLayout(dirRow);
    dirLayout->setContentsMargins(0, 0, 0, 0);
    dirLayout->setSpacing(6);
    m_exportDirEdit = new QLineEdit(dirRow);
    m_exportDirEdit->setObjectName(QStringLiteral("ExportDirEdit"));
    m_browseExportDirBtn = new QPushButton(QStringLiteral("Browse…"), dirRow);
    m_browseExportDirBtn->setAutoDefault(false);
    connect(m_browseExportDirBtn, &QPushButton::clicked, this, [this]() {
        QString startDir = m_exportDirEdit->text().trimmed();
        if (startDir.startsWith(QLatin1String("~/"))) {
            startDir = QDir::homePath() + startDir.mid(1);
        }
        const QString picked = QFileDialog::getExistingDirectory(
            this, QStringLiteral("Choose Default Export Folder"), startDir);
        if (!picked.isEmpty()) {
            m_exportDirEdit->setText(picked);
        }
    });
    dirLayout->addWidget(m_exportDirEdit, 1);
    dirLayout->addWidget(m_browseExportDirBtn);
    destForm->addRow(QStringLiteral("Default Folder"), dirRow);

    m_filenameTemplateEdit = new QLineEdit(destBox);
    m_filenameTemplateEdit->setObjectName(QStringLiteral("FilenameTemplateEdit"));
    m_filenameTemplateEdit->setPlaceholderText(QStringLiteral("decoupage_{date}_{time}"));
    destForm->addRow(QStringLiteral("Filename Template"), m_filenameTemplateEdit);
    destForm->addRow(QString(), makeHintLabel(
        QStringLiteral("Available placeholders: {date}, {time}, {title}"), destBox));
    layout->addWidget(destBox);

    // Rendering & Export Options
    auto* exportBox = makeGroupCard(QStringLiteral("Export Rendering & Bounds"), page);
    auto* exportForm = new QFormLayout(exportBox);
    exportForm->setSpacing(8);

    m_backdropCombo = new QComboBox(exportBox);
    m_backdropCombo->setObjectName(QStringLiteral("BackdropModeCombo"));
    m_backdropCombo->addItem(QStringLiteral("Sampled Page Background"),
                             static_cast<int>(ExportBackdropMode::SampledPage));
    m_backdropCombo->addItem(QStringLiteral("Theme Surface"),
                             static_cast<int>(ExportBackdropMode::ThemeSurface));
    m_backdropCombo->addItem(QStringLiteral("Subtle Hatched Pattern"),
                             static_cast<int>(ExportBackdropMode::SubtleHatched));
    m_backdropCombo->addItem(QStringLiteral("Transparent Alpha"),
                             static_cast<int>(ExportBackdropMode::Transparent));
    exportForm->addRow(QStringLiteral("Hole Backdrop"), m_backdropCombo);

    m_boundsCombo = new QComboBox(exportBox);
    m_boundsCombo->setObjectName(QStringLiteral("BoundsModeCombo"));
    m_boundsCombo->addItem(QStringLiteral("Auto-Trim to Active Content"),
                           static_cast<int>(ExportBoundsMode::AutoTrim));
    m_boundsCombo->addItem(QStringLiteral("Original Screenshot Frame"),
                           static_cast<int>(ExportBoundsMode::OriginalFrame));
    exportForm->addRow(QStringLiteral("Export Bounds"), m_boundsCombo);

    m_exportMarginSpin = new QSpinBox(exportBox);
    m_exportMarginSpin->setObjectName(QStringLiteral("ExportMarginSpin"));
    m_exportMarginSpin->setRange(0, 256);
    m_exportMarginSpin->setSuffix(QStringLiteral(" px"));
    exportForm->addRow(QStringLiteral("Export Margin"), m_exportMarginSpin);

    m_strictCropCheck = new QCheckBox(QStringLiteral("Strict Crop to Original Screenshot Frame"), exportBox);
    m_includeMarkupCheck = new QCheckBox(QStringLiteral("Include Markup Layer on Export"), exportBox);
    m_includeGhostsCheck = new QCheckBox(QStringLiteral("Include Ghosted Chunks on Export"), exportBox);
    m_includeDiffOutlinesCheck =
        new QCheckBox(QStringLiteral("Include Original-Position Diff Outlines"), exportBox);
    m_autoCopyCheck =
        new QCheckBox(QStringLiteral("Auto-Copy Assembled Image to Clipboard on Export"), exportBox);

    exportForm->addRow(QString(), m_strictCropCheck);
    exportForm->addRow(QString(), m_includeMarkupCheck);
    exportForm->addRow(QString(), m_includeGhostsCheck);
    exportForm->addRow(QString(), m_includeDiffOutlinesCheck);
    exportForm->addRow(QString(), m_autoCopyCheck);
    layout->addWidget(exportBox);

    // Capture & Sessions
    auto* capBox = makeGroupCard(QStringLiteral("Capture & Sessions"), page);
    auto* capForm = new QFormLayout(capBox);
    capForm->setSpacing(8);

    m_captureModeCombo = new QComboBox(capBox);
    m_captureModeCombo->setObjectName(QStringLiteral("CaptureModeCombo"));
    m_captureModeCombo->addItem(QStringLiteral("Region"), static_cast<int>(CaptureMode::Region));
    m_captureModeCombo->addItem(QStringLiteral("Window"), static_cast<int>(CaptureMode::Window));
    m_captureModeCombo->addItem(QStringLiteral("Fullscreen"), static_cast<int>(CaptureMode::Fullscreen));
    m_captureModeCombo->addItem(QStringLiteral("Scroll (Long Page)"), static_cast<int>(CaptureMode::Scroll));
    m_captureModeCombo->addItem(QStringLiteral("Clipboard"), static_cast<int>(CaptureMode::Clipboard));
    capForm->addRow(QStringLiteral("Default Capture Mode"), m_captureModeCombo);

    m_globalActionCombo = new QComboBox(capBox);
    m_globalActionCombo->setObjectName(QStringLiteral("GlobalActionCombo"));
    m_globalActionCombo->addItem(QStringLiteral("Run Default Capture"),
                                 static_cast<int>(GlobalShortcutAction::RunDefaultCapture));
    m_globalActionCombo->addItem(QStringLiteral("Open Capture Menu"),
                                 static_cast<int>(GlobalShortcutAction::OpenCaptureMenu));
    capForm->addRow(QStringLiteral("Global Shortcut Action"), m_globalActionCombo);

    m_maxSessionsSpin = new QSpinBox(capBox);
    m_maxSessionsSpin->setObjectName(QStringLiteral("MaxSessionsSpin"));
    m_maxSessionsSpin->setRange(5, 200);
    m_maxSessionsSpin->setSuffix(QStringLiteral(" sessions"));
    capForm->addRow(QStringLiteral("Max Auto-Saved Sessions"), m_maxSessionsSpin);

    layout->addWidget(capBox);
    layout->addStretch(1);
    return wrapInScrollTab(page, this);
}

QWidget* SettingsDialog::buildAppearanceTab()
{
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(12);

    // Theme & Accent
    auto* themeBox = makeGroupCard(QStringLiteral("Omarchy Theme & Accent"), page);
    auto* themeLayout = new QFormLayout(themeBox);
    themeLayout->setSpacing(8);

    auto* followRow = new QWidget(themeBox);
    auto* followLayout = new QHBoxLayout(followRow);
    followLayout->setContentsMargins(0, 0, 0, 0);
    followLayout->setSpacing(10);

    m_followThemeCheck = new QCheckBox(QStringLiteral("Follow Live Omarchy Theme"), followRow);
    m_followThemeCheck->setObjectName(QStringLiteral("FollowThemeCheck"));
    m_detectedThemeBadge = new QLabel(followRow);
    m_detectedThemeBadge->setObjectName(QStringLiteral("SettingsThemeBadge"));

    followLayout->addWidget(m_followThemeCheck);
    followLayout->addStretch(1);
    followLayout->addWidget(m_detectedThemeBadge);
    themeLayout->addRow(QString(), followRow);

    auto* accentRow = new QWidget(themeBox);
    auto* accentLayout = new QHBoxLayout(accentRow);
    accentLayout->setContentsMargins(0, 0, 0, 0);
    accentLayout->setSpacing(6);

    m_customAccentEdit = new QLineEdit(accentRow);
    m_customAccentEdit->setObjectName(QStringLiteral("CustomAccentEdit"));
    m_customAccentEdit->setPlaceholderText(QStringLiteral("#7aa2f7 (Theme default)"));

    m_accentSwatchBtn = new QPushButton(accentRow);
    m_accentSwatchBtn->setObjectName(QStringLiteral("AccentSwatchBtn"));
    m_accentSwatchBtn->setFixedSize(30, 26);
    m_accentSwatchBtn->setAutoDefault(false);
    m_accentSwatchBtn->setToolTip(QStringLiteral("Pick custom accent color"));

    m_accentClearBtn = new QPushButton(QStringLiteral("Clear"), accentRow);
    m_accentClearBtn->setAutoDefault(false);

    accentLayout->addWidget(m_customAccentEdit, 1);
    accentLayout->addWidget(m_accentSwatchBtn);
    accentLayout->addWidget(m_accentClearBtn);
    themeLayout->addRow(QStringLiteral("Custom Accent Hex"), accentRow);

    connect(m_followThemeCheck, &QCheckBox::toggled, this, [this](bool) {
        updateDetectedThemeBadge();
        updateAccentSwatch();
        applyThemeStyling();
    });
    connect(m_customAccentEdit, &QLineEdit::textChanged, this, [this](const QString&) {
        updateAccentSwatch();
        applyThemeStyling();
    });
    connect(m_accentSwatchBtn, &QPushButton::clicked, this, [this]() {
        const QColor chosen = QColorDialog::getColor(
            effectiveAccentColor(), this, QStringLiteral("Choose Custom Accent Color"));
        if (chosen.isValid()) {
            m_customAccentEdit->setText(chosen.name(QColor::HexRgb));
        }
    });
    connect(m_accentClearBtn, &QPushButton::clicked, this, [this]() {
        m_customAccentEdit->clear();
    });

    layout->addWidget(themeBox);

    // Opacity & Tactile Geometry
    auto* sliderBox = makeGroupCard(QStringLiteral("Opacity & Tactile Grid"), page);
    auto* sliderGrid = new QGridLayout(sliderBox);
    sliderGrid->setSpacing(8);
    sliderGrid->setColumnStretch(1, 1);

    m_chromeOpacitySlider = addSliderRow(
        sliderGrid, 0, QStringLiteral("Window / Chrome Opacity"), 50, 100, QStringLiteral("%"), sliderBox);
    m_chromeOpacitySlider->setObjectName(QStringLiteral("ChromeOpacitySlider"));

    m_ghostOpacitySlider = addSliderRow(
        sliderGrid, 1, QStringLiteral("Ghost Chunk Opacity"), 15, 90, QStringLiteral("%"), sliderBox);
    m_ghostOpacitySlider->setObjectName(QStringLiteral("GhostOpacitySlider"));

    m_diffOutlineOpacitySlider = addSliderRow(
        sliderGrid, 2, QStringLiteral("Diff Outline Opacity"), 10, 100, QStringLiteral("%"), sliderBox);
    m_diffOutlineOpacitySlider->setObjectName(QStringLiteral("DiffOutlineOpacitySlider"));

    m_snapThresholdSlider = addSliderRow(
        sliderGrid, 3, QStringLiteral("Magnetic Snap Threshold"), 4, 32, QStringLiteral("px"), sliderBox);
    m_snapThresholdSlider->setObjectName(QStringLiteral("SnapThresholdSlider"));

    m_nudgeStepSlider = addSliderRow(
        sliderGrid, 4, QStringLiteral("Nudge Step"), 1, 32, QStringLiteral("px"), sliderBox);
    m_nudgeStepSlider->setObjectName(QStringLiteral("NudgeStepSlider"));

    layout->addWidget(sliderBox);

    // Wiggle & Spring Physics Preview
    auto* motionBox = makeGroupCard(QStringLiteral("Wiggle & Spring Physics"), page);
    auto* motionVLayout = new QVBoxLayout(motionBox);
    motionVLayout->setSpacing(10);

    auto* motionGrid = new QGridLayout();
    motionGrid->setSpacing(8);
    motionGrid->setColumnStretch(1, 1);
    m_motionIntensitySlider = addSliderRow(
        motionGrid, 0, QStringLiteral("Spring Wiggle Intensity"), 0, 100, QStringLiteral("%"), motionBox);
    m_motionIntensitySlider->setObjectName(QStringLiteral("MotionIntensitySlider"));
    motionVLayout->addLayout(motionGrid);

    auto* previewRow = new QHBoxLayout();
    previewRow->setSpacing(10);

    m_wigglePreview = new WigglePreviewWidget(motionBox);
    m_testWiggleBtn = new QPushButton(QStringLiteral("Test Wiggle"), motionBox);
    m_testWiggleBtn->setObjectName(QStringLiteral("TestWiggleBtn"));
    m_testWiggleBtn->setAutoDefault(false);
    m_testWiggleBtn->setMinimumHeight(34);
    m_testWiggleBtn->setCursor(Qt::PointingHandCursor);

    connect(m_motionIntensitySlider, &QSlider::valueChanged, this, [this](int val) {
        if (m_wigglePreview) {
            m_wigglePreview->setIntensity(val);
        }
    });
    connect(m_testWiggleBtn, &QPushButton::clicked, this, [this]() {
        if (m_wigglePreview) {
            m_wigglePreview->setIntensity(m_motionIntensitySlider->value());
            m_wigglePreview->triggerWiggle();
        }
    });

    previewRow->addWidget(m_wigglePreview, 1);
    previewRow->addWidget(m_testWiggleBtn, 0, Qt::AlignVCenter);
    motionVLayout->addLayout(previewRow);
    motionVLayout->addWidget(makeHintLabel(
        QStringLiteral("Set to 0% for instant snap without spring overshoot or tilt."), motionBox));

    layout->addWidget(motionBox);
    layout->addStretch(1);
    return wrapInScrollTab(page, this);
}

QWidget* SettingsDialog::buildAiTab()
{
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(12);

    // Discovered Omarchy Agents & Local Models
    auto* listBox = makeGroupCard(QStringLiteral("Discovered Omarchy Agents & Local Models"), page);
    auto* listLayout = new QVBoxLayout(listBox);
    listLayout->setSpacing(8);

    auto* toolbar = new QHBoxLayout();
    toolbar->setSpacing(8);
    m_refreshProvidersBtn = new QPushButton(QStringLiteral("Refresh"), listBox);
    m_refreshProvidersBtn->setObjectName(QStringLiteral("RefreshProvidersBtn"));
    m_refreshProvidersBtn->setAutoDefault(false);

    m_testProviderBtn = new QPushButton(QStringLiteral("Test Provider"), listBox);
    m_testProviderBtn->setObjectName(QStringLiteral("TestProviderBtn"));
    m_testProviderBtn->setAutoDefault(false);

    toolbar->addWidget(m_refreshProvidersBtn);
    toolbar->addWidget(m_testProviderBtn);
    toolbar->addStretch(1);
    listLayout->addLayout(toolbar);

    m_providersTable = new QTableWidget(0, 3, listBox);
    m_providersTable->setObjectName(QStringLiteral("ProvidersTable"));
    m_providersTable->setHorizontalHeaderLabels(
        {QStringLiteral("Provider"), QStringLiteral("Status"), QStringLiteral("Capabilities")});
    m_providersTable->verticalHeader()->setVisible(false);
    m_providersTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_providersTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_providersTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_providersTable->setAlternatingRowColors(false);
    m_providersTable->setMinimumHeight(150);
    m_providersTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_providersTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_providersTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    listLayout->addWidget(m_providersTable);

    m_providerTestLabel = new QLabel(
        QStringLiteral("Select a provider above and click Test Provider to verify connectivity."), listBox);
    m_providerTestLabel->setObjectName(QStringLiteral("ProviderTestStatusLabel"));
    m_providerTestLabel->setWordWrap(true);
    listLayout->addWidget(m_providerTestLabel);

    connect(m_refreshProvidersBtn, &QPushButton::clicked, this, [this]() {
        syncDraftFromUi();
        if (m_providerTestLabel) {
            m_providerTestLabel->setStyleSheet(QString());
            m_providerTestLabel->setText(QStringLiteral("Scanning Omarchy agents & local models…"));
        }
        m_providers.refreshAsync(m_draftConfig);
    });
    connect(m_testProviderBtn, &QPushButton::clicked, this, [this]() {
        syncDraftFromUi();
        QString targetId;
        const int row = m_providersTable ? m_providersTable->currentRow() : -1;
        if (row >= 0 && m_providersTable->item(row, 0)) {
            targetId = m_providersTable->item(row, 0)->data(Qt::UserRole).toString();
        }
        if (targetId.isEmpty() && m_chunkFillCombo) {
            const QString fillId = m_chunkFillCombo->currentData().toString();
            if (fillId != QLatin1String("auto")) {
                targetId = fillId;
            }
        }
        if (targetId.isEmpty() && !m_cachedProviders.isEmpty()) {
            targetId = m_cachedProviders.first().id;
        }
        for (const AiProviderInfo& p : m_cachedProviders) {
            if (p.id == targetId) {
                if (m_providerTestLabel) {
                    m_providerTestLabel->setStyleSheet(QString());
                    m_providerTestLabel->setText(
                        QStringLiteral("Testing %1…").arg(p.displayName));
                }
                m_providers.testProviderAsync(p, m_draftConfig);
                return;
            }
        }
        if (m_providerTestLabel) {
            m_providerTestLabel->setText(QStringLiteral("No provider available to test."));
        }
    });

    layout->addWidget(listBox);

    // Routing Dropdowns
    auto* routingBox = makeGroupCard(QStringLiteral("Default Provider Routing"), page);
    auto* routingForm = new QFormLayout(routingBox);
    routingForm->setSpacing(8);

    m_autoSlicerCombo = new QComboBox(routingBox);
    m_autoSlicerCombo->setObjectName(QStringLiteral("AutoSlicerCombo"));
    routingForm->addRow(QStringLiteral("Auto-Slicer Provider"), m_autoSlicerCombo);

    m_chunkFillCombo = new QComboBox(routingBox);
    m_chunkFillCombo->setObjectName(QStringLiteral("ChunkFillCombo"));
    routingForm->addRow(QStringLiteral("Chunk Fill Provider"), m_chunkFillCombo);
    routingForm->addRow(QString(), makeHintLabel(
        QStringLiteral("[Raster] providers generate pixel textures directly; [UI-SVG] providers render crisp resolution-independent SVG graphics."),
        routingBox));
    layout->addWidget(routingBox);

    // API Keys (Stored exclusively in secrets.json 0600)
    auto* keysBox = makeGroupCard(QStringLiteral("Optional Direct API Keys"), page);
    auto* keysForm = new QFormLayout(keysBox);
    keysForm->setSpacing(8);

    m_geminiKeyEdit = addSecretRow(
        keysForm,
        QStringLiteral("GEMINI_API_KEY"),
        qEnvironmentVariableIsEmpty("GEMINI_API_KEY")
            ? QStringLiteral("Optional — overrides env var")
            : QStringLiteral("Env var detected (enter key to override)"),
        keysBox);
    m_geminiKeyEdit->setObjectName(QStringLiteral("GeminiKeyEdit"));

    m_openaiKeyEdit = addSecretRow(
        keysForm,
        QStringLiteral("OPENAI_API_KEY"),
        qEnvironmentVariableIsEmpty("OPENAI_API_KEY")
            ? QStringLiteral("Optional — overrides env var")
            : QStringLiteral("Env var detected (enter key to override)"),
        keysBox);
    m_openaiKeyEdit->setObjectName(QStringLiteral("OpenAiKeyEdit"));

    m_openrouterKeyEdit = addSecretRow(
        keysForm,
        QStringLiteral("OPENROUTER_API_KEY"),
        qEnvironmentVariableIsEmpty("OPENROUTER_API_KEY")
            ? QStringLiteral("Optional — overrides env var")
            : QStringLiteral("Env var detected (enter key to override)"),
        keysBox);
    m_openrouterKeyEdit->setObjectName(QStringLiteral("OpenRouterKeyEdit"));

    keysForm->addRow(QString(), makeHintLabel(
        QStringLiteral("Keys are stored exclusively in secrets.json (mode 0600) and are never written to config.json or logs."),
        keysBox));
    layout->addWidget(keysBox);

    // Model Overrides
    auto* modelsBox = makeGroupCard(QStringLiteral("Model Overrides"), page);
    auto* modelsForm = new QFormLayout(modelsBox);
    modelsForm->setSpacing(8);

    m_geminiImageModelEdit = new QLineEdit(modelsBox);
    m_geminiImageModelEdit->setObjectName(QStringLiteral("GeminiImageModelEdit"));
    m_geminiImageModelEdit->setPlaceholderText(QStringLiteral("gemini-nano-banana-3"));
    modelsForm->addRow(QStringLiteral("Gemini Image Model"), m_geminiImageModelEdit);

    m_geminiVisionModelEdit = new QLineEdit(modelsBox);
    m_geminiVisionModelEdit->setObjectName(QStringLiteral("GeminiVisionModelEdit"));
    m_geminiVisionModelEdit->setPlaceholderText(QStringLiteral("gemini-4-hydrogen"));
    modelsForm->addRow(QStringLiteral("Gemini Vision Model"), m_geminiVisionModelEdit);

    m_openaiImageModelEdit = new QLineEdit(modelsBox);
    m_openaiImageModelEdit->setObjectName(QStringLiteral("OpenAiImageModelEdit"));
    m_openaiImageModelEdit->setPlaceholderText(QStringLiteral("gpt-image-1"));
    modelsForm->addRow(QStringLiteral("OpenAI Image Model"), m_openaiImageModelEdit);

    layout->addWidget(modelsBox);
    layout->addStretch(1);
    return wrapInScrollTab(page, this);
}

QWidget* SettingsDialog::buildKeybindingsTab()
{
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(10);

    // Live Omarchy Conflict Guard Banner
    m_conflictBanner = new QFrame(page);
    m_conflictBanner->setObjectName(QStringLiteral("SettingsConflictBanner"));
    m_conflictBanner->setVisible(false);
    auto* bannerLayout = new QHBoxLayout(m_conflictBanner);
    bannerLayout->setContentsMargins(10, 8, 10, 8);
    bannerLayout->setSpacing(8);

    m_conflictBannerLabel = new QLabel(m_conflictBanner);
    m_conflictBannerLabel->setObjectName(QStringLiteral("SettingsConflictBannerLabel"));
    m_conflictBannerLabel->setWordWrap(true);

    m_swapReassignBtn = new QPushButton(QStringLiteral("Swap / Reassign"), m_conflictBanner);
    m_swapReassignBtn->setObjectName(QStringLiteral("SwapReassignBtn"));
    m_swapReassignBtn->setAutoDefault(false);
    m_swapReassignBtn->setVisible(false);
    connect(m_swapReassignBtn, &QPushButton::clicked, this, &SettingsDialog::resolvePendingSwap);

    m_dismissConflictBtn = new QPushButton(QStringLiteral("Dismiss"), m_conflictBanner);
    m_dismissConflictBtn->setAutoDefault(false);
    connect(m_dismissConflictBtn, &QPushButton::clicked, this, &SettingsDialog::hideConflictBanner);

    bannerLayout->addWidget(m_conflictBannerLabel, 1);
    bannerLayout->addWidget(m_swapReassignBtn);
    bannerLayout->addWidget(m_dismissConflictBtn);
    layout->addWidget(m_conflictBanner);

    // Search + Reset bar
    auto* filterRow = new QHBoxLayout();
    filterRow->setSpacing(8);

    m_keySearchEdit = new QLineEdit(page);
    m_keySearchEdit->setObjectName(QStringLiteral("KeybindSearchEdit"));
    m_keySearchEdit->setClearButtonEnabled(true);
    m_keySearchEdit->setPlaceholderText(QStringLiteral("Filter actions, categories, or shortcuts…"));
    connect(m_keySearchEdit, &QLineEdit::textChanged, this, &SettingsDialog::applyKeybindFilter);

    m_resetKeybindsBtn = new QPushButton(QStringLiteral("Reset to Defaults"), page);
    m_resetKeybindsBtn->setObjectName(QStringLiteral("ResetKeybindsBtn"));
    m_resetKeybindsBtn->setAutoDefault(false);
    connect(m_resetKeybindsBtn, &QPushButton::clicked, this, [this]() {
        if (m_activeRecorder) {
            m_activeRecorder->cancelRecording();
        }
        m_draftKeybinds.resetToDefaults();
        hideConflictBanner();
        refreshKeybindTableButtons();
        applyKeybindFilter(m_keySearchEdit ? m_keySearchEdit->text() : QString());
    });

    filterRow->addWidget(m_keySearchEdit, 1);
    filterRow->addWidget(m_resetKeybindsBtn);
    layout->addLayout(filterRow);

    // Grouped Actions Table
    const QList<ActionMeta> actions = KeybindManager::allActions();
    m_keybindsTable = new QTableWidget(actions.size(), 4, page);
    m_keybindsTable->setObjectName(QStringLiteral("KeybindsTable"));
    m_keybindsTable->setHorizontalHeaderLabels(
        {QStringLiteral("Category"), QStringLiteral("Action"), QStringLiteral("Shortcut"), QString()});
    m_keybindsTable->verticalHeader()->setVisible(false);
    m_keybindsTable->setSelectionMode(QAbstractItemView::NoSelection);
    m_keybindsTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_keybindsTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_keybindsTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_keybindsTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    m_keybindsTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Fixed);
    m_keybindsTable->setColumnWidth(2, 215);
    m_keybindsTable->setColumnWidth(3, 68);

    for (int row = 0; row < actions.size(); ++row) {
        const ActionMeta& meta = actions[row];
        m_actionRows.insert(meta.id, row);

        auto* catItem = new QTableWidgetItem(meta.category);
        catItem->setFlags(Qt::ItemIsEnabled);
        m_keybindsTable->setItem(row, 0, catItem);

        auto* labelItem = new QTableWidgetItem(meta.label);
        labelItem->setFlags(Qt::ItemIsEnabled);
        labelItem->setData(Qt::UserRole, meta.key);
        m_keybindsTable->setItem(row, 1, labelItem);

        auto* recorder = new KeyRecorderButton(m_keybindsTable);
        recorder->setSequence(m_draftKeybinds.binding(meta.id));
        m_recorderButtons.insert(meta.id, recorder);

        connect(recorder, &KeyRecorderButton::recordingChanged, this,
                [this, recorder](bool recording) {
                    if (recording) {
                        if (m_activeRecorder && m_activeRecorder != recorder) {
                            m_activeRecorder->cancelRecording();
                        }
                        m_activeRecorder = recorder;
                    } else if (m_activeRecorder == recorder) {
                        m_activeRecorder = nullptr;
                    }
                });
        connect(recorder, &KeyRecorderButton::sequenceCaptured, this,
                [this, id = meta.id](const QKeySequence& seq) { attemptBindKeySequence(id, seq); });

        m_keybindsTable->setCellWidget(row, 2, recorder);

        auto* clearBtn = new QPushButton(QStringLiteral("Clear"), m_keybindsTable);
        clearBtn->setAutoDefault(false);
        clearBtn->setFocusPolicy(Qt::NoFocus);
        clearBtn->setCursor(Qt::PointingHandCursor);
        connect(clearBtn, &QPushButton::clicked, this, [this, id = meta.id]() {
            if (m_activeRecorder) {
                m_activeRecorder->cancelRecording();
            }
            attemptBindKeySequence(id, QKeySequence{});
        });
        m_keybindsTable->setCellWidget(row, 3, clearBtn);
        m_keybindsTable->setRowHeight(row, 34);
    }

    layout->addWidget(m_keybindsTable, 1);

    // Global Hyprland Launch Binding
    auto* hyprBox = makeGroupCard(QStringLiteral("Global Hyprland Launch Binding"), page);
    auto* hyprForm = new QFormLayout(hyprBox);
    hyprForm->setSpacing(8);

    m_hyprShortcutEdit = new QLineEdit(hyprBox);
    m_hyprShortcutEdit->setObjectName(QStringLiteral("HyprShortcutEdit"));
    m_hyprShortcutEdit->setPlaceholderText(QStringLiteral("SUPER SHIFT, X"));
    connect(m_hyprShortcutEdit, &QLineEdit::textChanged, this,
            [this](const QString&) { updateHyprlandPreview(); });
    hyprForm->addRow(QStringLiteral("Hyprland Keys"), m_hyprShortcutEdit);

    auto* previewRow = new QWidget(hyprBox);
    auto* previewLayout = new QHBoxLayout(previewRow);
    previewLayout->setContentsMargins(0, 0, 0, 0);
    previewLayout->setSpacing(6);

    m_hyprPreviewEdit = new QLineEdit(previewRow);
    m_hyprPreviewEdit->setObjectName(QStringLiteral("HyprPreviewEdit"));
    m_hyprPreviewEdit->setReadOnly(true);

    m_copyHyprBindBtn = new QPushButton(QStringLiteral("Copy Hyprland Binding"), previewRow);
    m_copyHyprBindBtn->setObjectName(QStringLiteral("CopyHyprBindBtn"));
    m_copyHyprBindBtn->setAutoDefault(false);
    connect(m_copyHyprBindBtn, &QPushButton::clicked, this, [this]() {
        if (m_hyprPreviewEdit) {
            if (QClipboard* cb = QGuiApplication::clipboard()) {
                cb->setText(m_hyprPreviewEdit->text());
            }
            m_copyHyprBindBtn->setText(QStringLiteral("Copied!"));
            QTimer::singleShot(1500, m_copyHyprBindBtn, [btn = m_copyHyprBindBtn]() {
                btn->setText(QStringLiteral("Copy Hyprland Binding"));
            });
        }
    });

    previewLayout->addWidget(m_hyprPreviewEdit, 1);
    previewLayout->addWidget(m_copyHyprBindBtn);
    hyprForm->addRow(QStringLiteral("Config Line"), previewRow);

    layout->addWidget(hyprBox);
    return page;
}

void SettingsDialog::loadUiFromDraft()
{
    m_exportDirEdit->setText(m_draftConfig.defaultExportDir);
    m_filenameTemplateEdit->setText(m_draftConfig.filenameTemplate);
    selectComboByData(m_backdropCombo, static_cast<int>(m_draftConfig.backdropMode));
    selectComboByData(m_boundsCombo, static_cast<int>(m_draftConfig.boundsMode));
    m_strictCropCheck->setChecked(m_draftConfig.strictOriginalCrop);
    m_exportMarginSpin->setValue(std::clamp(m_draftConfig.exportMarginPx, 0, 256));
    m_includeMarkupCheck->setChecked(m_draftConfig.includeMarkupOnExport);
    m_includeGhostsCheck->setChecked(m_draftConfig.includeGhostsOnExport);
    m_includeDiffOutlinesCheck->setChecked(m_draftConfig.includeDiffOutlinesOnExport);
    m_autoCopyCheck->setChecked(m_draftConfig.autoCopyOnExport);
    selectComboByData(m_captureModeCombo, static_cast<int>(m_draftConfig.defaultCaptureMode));
    selectComboByData(m_globalActionCombo, static_cast<int>(m_draftConfig.globalShortcutAction));
    m_maxSessionsSpin->setValue(std::clamp(m_draftConfig.maxAutoSavedSessions, 5, 200));

    m_followThemeCheck->setChecked(m_draftConfig.followOmarchyTheme);
    m_customAccentEdit->setText(m_draftConfig.customAccentHex);
    m_chromeOpacitySlider->setValue(
        std::clamp(qRound(m_draftConfig.chromeOpacity * 100.0), 50, 100));
    m_ghostOpacitySlider->setValue(
        std::clamp(qRound(m_draftConfig.ghostOpacity * 100.0), 15, 90));
    m_diffOutlineOpacitySlider->setValue(
        std::clamp(qRound(m_draftConfig.diffOutlineOpacity * 100.0), 10, 100));
    m_snapThresholdSlider->setValue(std::clamp(m_draftConfig.snapThresholdPx, 4, 32));
    m_nudgeStepSlider->setValue(std::clamp(m_draftConfig.nudgeStepPx, 1, 32));
    m_motionIntensitySlider->setValue(std::clamp(m_draftConfig.motionIntensity, 0, 100));
    if (m_wigglePreview) {
        m_wigglePreview->setIntensity(m_motionIntensitySlider->value());
    }
    updateDetectedThemeBadge();
    updateAccentSwatch();

    m_geminiKeyEdit->setText(m_draftConfig.secrets.geminiApiKey);
    m_openaiKeyEdit->setText(m_draftConfig.secrets.openaiApiKey);
    m_openrouterKeyEdit->setText(m_draftConfig.secrets.openrouterApiKey);
    m_geminiImageModelEdit->setText(m_draftConfig.geminiImageModel);
    m_geminiVisionModelEdit->setText(m_draftConfig.geminiVisionModel);
    m_openaiImageModelEdit->setText(m_draftConfig.openaiImageModel);

    refreshKeybindTableButtons();
    m_hyprShortcutEdit->setText(m_draftConfig.globalHyprShortcut);
    updateHyprlandPreview();
}

void SettingsDialog::syncDraftFromUi()
{
    const QString exportDir = m_exportDirEdit->text().trimmed();
    m_draftConfig.defaultExportDir = exportDir.isEmpty()
        ? QStringLiteral("~/Pictures/OmarchyDecoupage")
        : exportDir;

    const QString tmpl = m_filenameTemplateEdit->text().trimmed();
    m_draftConfig.filenameTemplate = tmpl.isEmpty()
        ? QStringLiteral("decoupage_{date}_{time}")
        : tmpl;

    m_draftConfig.backdropMode =
        static_cast<ExportBackdropMode>(m_backdropCombo->currentData().toInt());
    m_draftConfig.boundsMode =
        static_cast<ExportBoundsMode>(m_boundsCombo->currentData().toInt());
    m_draftConfig.strictOriginalCrop = m_strictCropCheck->isChecked();
    m_draftConfig.exportMarginPx = m_exportMarginSpin->value();
    m_draftConfig.includeMarkupOnExport = m_includeMarkupCheck->isChecked();
    m_draftConfig.includeGhostsOnExport = m_includeGhostsCheck->isChecked();
    m_draftConfig.includeDiffOutlinesOnExport = m_includeDiffOutlinesCheck->isChecked();
    m_draftConfig.autoCopyOnExport = m_autoCopyCheck->isChecked();
    m_draftConfig.defaultCaptureMode =
        static_cast<CaptureMode>(m_captureModeCombo->currentData().toInt());
    m_draftConfig.globalShortcutAction =
        static_cast<GlobalShortcutAction>(m_globalActionCombo->currentData().toInt());
    m_draftConfig.maxAutoSavedSessions = m_maxSessionsSpin->value();

    m_draftConfig.followOmarchyTheme = m_followThemeCheck->isChecked();
    const QString accentRaw = m_customAccentEdit->text().trimmed();
    if (accentRaw.isEmpty()) {
        m_draftConfig.customAccentHex.clear();
    } else {
        const QColor parsed(accentRaw);
        if (parsed.isValid()) {
            m_draftConfig.customAccentHex = parsed.name(QColor::HexRgb);
        }
    }
    m_draftConfig.chromeOpacity = static_cast<double>(m_chromeOpacitySlider->value()) / 100.0;
    m_draftConfig.ghostOpacity = static_cast<double>(m_ghostOpacitySlider->value()) / 100.0;
    m_draftConfig.diffOutlineOpacity =
        static_cast<double>(m_diffOutlineOpacitySlider->value()) / 100.0;
    m_draftConfig.snapThresholdPx = m_snapThresholdSlider->value();
    m_draftConfig.nudgeStepPx = m_nudgeStepSlider->value();
    m_draftConfig.motionIntensity = m_motionIntensitySlider->value();

    if (m_autoSlicerCombo && m_autoSlicerCombo->count() > 0) {
        const QString slicerId = m_autoSlicerCombo->currentData().toString();
        m_draftConfig.autoSlicerProviderId =
            slicerId.isEmpty() ? QStringLiteral("auto") : slicerId;
    }
    if (m_chunkFillCombo && m_chunkFillCombo->count() > 0) {
        const QString fillId = m_chunkFillCombo->currentData().toString();
        m_draftConfig.chunkFillProviderId = fillId.isEmpty() ? QStringLiteral("auto") : fillId;
    }

    m_draftConfig.secrets.geminiApiKey = m_geminiKeyEdit->text().trimmed();
    m_draftConfig.secrets.openaiApiKey = m_openaiKeyEdit->text().trimmed();
    m_draftConfig.secrets.openrouterApiKey = m_openrouterKeyEdit->text().trimmed();

    const QString gemImg = m_geminiImageModelEdit->text().trimmed();
    m_draftConfig.geminiImageModel =
        gemImg.isEmpty() ? QStringLiteral("gemini-nano-banana-3") : gemImg;
    const QString gemVis = m_geminiVisionModelEdit->text().trimmed();
    m_draftConfig.geminiVisionModel =
        gemVis.isEmpty() ? QStringLiteral("gemini-4-hydrogen") : gemVis;
    const QString oaiImg = m_openaiImageModelEdit->text().trimmed();
    m_draftConfig.openaiImageModel =
        oaiImg.isEmpty() ? QStringLiteral("gpt-image-1") : oaiImg;

    const QString hyprShortcut = m_hyprShortcutEdit->text().trimmed();
    m_draftConfig.globalHyprShortcut =
        hyprShortcut.isEmpty() ? QStringLiteral("SUPER SHIFT, X") : hyprShortcut;

    m_draftKeybinds.saveToConfig(m_draftConfig);
}

void SettingsDialog::applyChanges()
{
    if (m_activeRecorder) {
        m_activeRecorder->cancelRecording();
    }
    syncDraftFromUi();
    m_liveConfig = m_draftConfig;
    m_liveKeybinds.loadFromConfig(m_liveConfig);
    emit configApplied();
}

void SettingsDialog::populateProviders(const QVector<AiProviderInfo>& providers)
{
    m_cachedProviders = providers;
    const ThemePalette pal = effectivePreviewPalette();

    const QString prevSlicer = (m_autoSlicerCombo && m_autoSlicerCombo->count() > 0)
        ? m_autoSlicerCombo->currentData().toString()
        : m_draftConfig.autoSlicerProviderId;
    const QString prevFill = (m_chunkFillCombo && m_chunkFillCombo->count() > 0)
        ? m_chunkFillCombo->currentData().toString()
        : m_draftConfig.chunkFillProviderId;

    if (m_providersTable) {
        m_providersTable->setRowCount(providers.size());
        for (int row = 0; row < providers.size(); ++row) {
            const AiProviderInfo& p = providers[row];
            const QString display = p.displayName.isEmpty() ? p.id : p.displayName;
            auto* nameItem = new QTableWidgetItem(display);
            nameItem->setData(Qt::UserRole, p.id);
            m_providersTable->setItem(row, 0, nameItem);

            const QString status = p.statusLabel.isEmpty()
                ? (p.available ? QStringLiteral("Available") : QStringLiteral("Not configured"))
                : p.statusLabel;
            auto* statusItem = new QTableWidgetItem(status);
            statusItem->setForeground(p.available ? pal.success : pal.foregroundMuted);
            m_providersTable->setItem(row, 1, statusItem);

            auto* capsItem = new QTableWidgetItem(formatCapabilitySummary(p));
            capsItem->setForeground(pal.foregroundMuted);
            m_providersTable->setItem(row, 2, capsItem);
            m_providersTable->setRowHeight(row, 28);
        }
        if (providers.size() > 0 && m_providersTable->currentRow() < 0) {
            m_providersTable->selectRow(0);
        }
    }

    if (m_autoSlicerCombo) {
        m_autoSlicerCombo->blockSignals(true);
        m_autoSlicerCombo->clear();
        m_autoSlicerCombo->addItem(QStringLiteral("Auto (Best Available)"),
                                   QStringLiteral("auto"));
        for (const AiProviderInfo& p : providers) {
            if (!p.supportsAutoSlice) {
                continue;
            }
            const QString display = p.displayName.isEmpty() ? p.id : p.displayName;
            const QString label = p.available
                ? QStringLiteral("%1 [Auto-Slice] — %2").arg(display, p.statusLabel)
                : QStringLiteral("%1 [Auto-Slice · Unavailable]").arg(display);
            m_autoSlicerCombo->addItem(label, p.id);
        }
        if (!prevSlicer.isEmpty() && prevSlicer != QLatin1String("auto")
            && indexForComboData(m_autoSlicerCombo, prevSlicer) < 0) {
            m_autoSlicerCombo->addItem(QStringLiteral("%1 (Saved)").arg(prevSlicer), prevSlicer);
        }
        selectComboByData(m_autoSlicerCombo, prevSlicer.isEmpty() ? QStringLiteral("auto") : prevSlicer);
        m_autoSlicerCombo->blockSignals(false);
    }

    if (m_chunkFillCombo) {
        m_chunkFillCombo->blockSignals(true);
        m_chunkFillCombo->clear();
        m_chunkFillCombo->addItem(QStringLiteral("Auto (Raster First, then UI-SVG)"),
                                  QStringLiteral("auto"));
        for (const AiProviderInfo& p : providers) {
            if (!p.supportsRasterFill && !p.supportsSvgFill) {
                continue;
            }
            const QString display = p.displayName.isEmpty() ? p.id : p.displayName;
            const QString tags = formatChunkFillTags(p);
            const QString label = p.available
                ? QStringLiteral("%1 [%2]").arg(display, tags)
                : QStringLiteral("%1 [%2 · Unavailable]").arg(display, tags);
            m_chunkFillCombo->addItem(label, p.id);
        }
        if (!prevFill.isEmpty() && prevFill != QLatin1String("auto")
            && indexForComboData(m_chunkFillCombo, prevFill) < 0) {
            m_chunkFillCombo->addItem(QStringLiteral("%1 (Saved)").arg(prevFill), prevFill);
        }
        selectComboByData(m_chunkFillCombo, prevFill.isEmpty() ? QStringLiteral("auto") : prevFill);
        m_chunkFillCombo->blockSignals(false);
    }
}

ThemePalette SettingsDialog::effectivePreviewPalette() const
{
    const bool follow = m_followThemeCheck ? m_followThemeCheck->isChecked()
                                           : m_draftConfig.followOmarchyTheme;
    ThemePalette pal = follow ? m_theme.palette() : OmarchyTheme::tokyoNightFallback();
    const QColor overrideCol = effectiveAccentColor();
    if (overrideCol.isValid()) {
        pal.accent = overrideCol;
    }
    return pal;
}

QColor SettingsDialog::effectiveAccentColor() const
{
    if (m_customAccentEdit) {
        const QString hex = m_customAccentEdit->text().trimmed();
        if (!hex.isEmpty()) {
            const QColor c(hex);
            if (c.isValid()) {
                return c;
            }
        }
    }
    const bool follow = m_followThemeCheck ? m_followThemeCheck->isChecked()
                                           : m_draftConfig.followOmarchyTheme;
    const ThemePalette base = follow ? m_theme.palette() : OmarchyTheme::tokyoNightFallback();
    return base.accent.isValid() ? base.accent : QColor(0x7a, 0xa2, 0xf7);
}

void SettingsDialog::updateDetectedThemeBadge()
{
    if (!m_detectedThemeBadge) {
        return;
    }
    const ThemePalette& livePal = m_theme.palette();
    const QString name = livePal.name.isEmpty() ? QStringLiteral("Tokyo Night") : livePal.name;
    const QString mode = livePal.isLight ? QStringLiteral("Light") : QStringLiteral("Dark");
    const bool following = m_followThemeCheck && m_followThemeCheck->isChecked();
    m_detectedThemeBadge->setText(
        following ? QStringLiteral("Detected: %1 · %2").arg(name, mode)
                  : QStringLiteral("Fallback: Tokyo Night · Dark (Detected: %1)").arg(name));
}

void SettingsDialog::updateAccentSwatch()
{
    if (!m_accentSwatchBtn) {
        return;
    }
    const QColor col = effectiveAccentColor();
    const ThemePalette pal = effectivePreviewPalette();
    m_accentSwatchBtn->setStyleSheet(
        QStringLiteral("QPushButton { background-color: %1; border: 1.5px solid %2; border-radius: 6px; padding: 0px; }")
            .arg(col.name(QColor::HexRgb), pal.border.name(QColor::HexRgb)));
}

void SettingsDialog::applyThemeStyling()
{
    const ThemePalette pal = effectivePreviewPalette();
    const QColor accentOverride =
        (m_customAccentEdit && QColor(m_customAccentEdit->text().trimmed()).isValid())
        ? QColor(m_customAccentEdit->text().trimmed())
        : QColor();
    const bool follow = !m_followThemeCheck || m_followThemeCheck->isChecked();

    QString qss;
    if (follow) {
        qss = m_theme.buildStyleSheet(1.0, accentOverride);
    } else {
        OmarchyTheme fallbackTheme;
        qss = fallbackTheme.buildStyleSheet(1.0, accentOverride);
    }

    const QColor accent = pal.accent.isValid() ? pal.accent : QColor(0x7a, 0xa2, 0xf7);
    const QColor danger = pal.danger.isValid() ? pal.danger : QColor(0xf7, 0x76, 0x8e);
    const QColor warning = pal.warning.isValid() ? pal.warning : QColor(0xe0, 0xaf, 0x68);
    const QColor dangerBg = QColor(danger.red(), danger.green(), danger.blue(), 42);
    const QColor warningBg = QColor(warning.red(), warning.green(), warning.blue(), 42);

    qss += QStringLiteral(R"(
QGroupBox#SettingsGroupCard {
    background-color: %1;
    border: 1px solid %2;
    border-radius: 8px;
    margin-top: 12px;
    padding: 12px 10px 10px 10px;
    font-weight: 600;
}
QGroupBox#SettingsGroupCard::title {
    subcontrol-origin: margin;
    subcontrol-position: top left;
    left: 10px;
    padding: 0 6px;
    color: %3;
    font-size: 11px;
    font-weight: 700;
}
QLabel#SettingsMutedHint {
    color: %4;
    font-size: 11px;
}
QLabel#SettingsSliderReadout {
    color: %3;
    font-weight: 600;
}
QLabel#SettingsThemeBadge {
    background-color: %5;
    border: 1px solid %2;
    border-radius: 10px;
    padding: 3px 10px;
    color: %6;
    font-size: 11px;
    font-weight: 600;
}
QPushButton#KeyRecorderButton[recording="true"] {
    background-color: %7;
    color: %3;
    border: 1.5px solid %3;
    font-weight: 600;
}
QPushButton#KeyRecorderButton[emptyBinding="true"] {
    color: %4;
}
QFrame#SettingsConflictBanner[severity="danger"] {
    background-color: %8;
    border: 1.5px solid %9;
    border-radius: 8px;
}
QFrame#SettingsConflictBanner[severity="warning"] {
    background-color: %10;
    border: 1.5px solid %11;
    border-radius: 8px;
}
QLabel#SettingsConflictBannerLabel {
    font-weight: 600;
}
)")
               .arg(pal.surface.name(QColor::HexRgb),
                    pal.border.name(QColor::HexRgb),
                    accent.name(QColor::HexRgb),
                    pal.foregroundMuted.name(QColor::HexRgb),
                    pal.surfaceElevated.name(QColor::HexRgb),
                    pal.foreground.name(QColor::HexRgb),
                    pal.accentSoft.name(QColor::HexRgb),
                    dangerBg.name(QColor::HexArgb),
                    danger.name(QColor::HexRgb),
                    warningBg.name(QColor::HexArgb),
                    warning.name(QColor::HexRgb));

    setStyleSheet(qss);
    setWindowIcon(IconLoader::load(QStringLiteral("settings-cog"), accent, 32));
    if (m_wigglePreview) {
        m_wigglePreview->setThemePalette(pal);
    }
    updateAccentSwatch();
}

void SettingsDialog::applyKeybindFilter(const QString& filterText)
{
    if (!m_keybindsTable) {
        return;
    }
    const QString needle = filterText.trimmed().toLower();
    const QList<ActionMeta> actions = KeybindManager::allActions();
    for (int row = 0; row < actions.size(); ++row) {
        if (needle.isEmpty()) {
            m_keybindsTable->setRowHidden(row, false);
            continue;
        }
        const ActionMeta& meta = actions[row];
        const QString shortcutText =
            m_draftKeybinds.binding(meta.id).toString(QKeySequence::NativeText).toLower();
        const bool match = meta.category.toLower().contains(needle)
            || meta.label.toLower().contains(needle)
            || meta.key.toLower().contains(needle)
            || shortcutText.contains(needle);
        m_keybindsTable->setRowHidden(row, !match);
    }
}

void SettingsDialog::refreshKeybindTableButtons()
{
    for (auto it = m_recorderButtons.constBegin(); it != m_recorderButtons.constEnd(); ++it) {
        if (it.value()) {
            it.value()->setSequence(m_draftKeybinds.binding(it.key()));
        }
    }
}

void SettingsDialog::updateHyprlandPreview()
{
    if (!m_hyprPreviewEdit || !m_hyprShortcutEdit) {
        return;
    }
    m_hyprPreviewEdit->setText(m_draftKeybinds.hyprlandBindLine(
        m_hyprShortcutEdit->text(),
        QStringLiteral("~/.local/bin/omarchy-decoupage-capture default")));
}

void SettingsDialog::showConflictBanner(const QString& message,
                                        bool isOmarchyReserved,
                                        const PendingConflict& pending)
{
    if (!m_conflictBanner || !m_conflictBannerLabel || !m_swapReassignBtn) {
        return;
    }
    m_pendingConflict = isOmarchyReserved ? PendingConflict{} : pending;
    m_conflictBanner->setProperty("severity",
                                  isOmarchyReserved ? QStringLiteral("danger")
                                                    : QStringLiteral("warning"));
    m_conflictBannerLabel->setText(message);
    m_swapReassignBtn->setVisible(!isOmarchyReserved && pending.active);
    repolishWidget(m_conflictBanner);
    m_conflictBanner->setVisible(true);
}

void SettingsDialog::hideConflictBanner()
{
    m_pendingConflict = PendingConflict{};
    if (m_swapReassignBtn) {
        m_swapReassignBtn->setVisible(false);
    }
    if (m_conflictBanner) {
        m_conflictBanner->setVisible(false);
    }
}

void SettingsDialog::resolvePendingSwap()
{
    if (!m_pendingConflict.active) {
        hideConflictBanner();
        return;
    }

    const ActionId targetId = m_pendingConflict.targetAction;
    const QKeySequence desiredSeq = m_pendingConflict.desiredSequence;
    const std::optional<ActionId> conflictId =
        KeybindManager::actionFromKey(m_pendingConflict.conflictingActionKey);
    const QKeySequence oldTargetSeq = m_draftKeybinds.binding(targetId);

    if (m_draftKeybinds.setBinding(targetId, desiredSeq, true)) {
        if (conflictId.has_value() && !oldTargetSeq.isEmpty()
            && !m_draftKeybinds.checkConflict(*conflictId, oldTargetSeq).hasConflict) {
            m_draftKeybinds.setBinding(*conflictId, oldTargetSeq, false);
        }
    }

    hideConflictBanner();
    refreshKeybindTableButtons();
    applyKeybindFilter(m_keySearchEdit ? m_keySearchEdit->text() : QString());
}

bool SettingsDialog::attemptBindKeySequence(ActionId id, const QKeySequence& seq)
{
    const QKeySequence normalized = QKeySequence::fromString(
        seq.toString(QKeySequence::PortableText), QKeySequence::PortableText);
    KeyRecorderButton* btn = m_recorderButtons.value(id, nullptr);

    const ConflictInfo conflict = m_draftKeybinds.checkConflict(id, normalized);
    if (conflict.hasConflict) {
        if (btn) {
            btn->setSequence(m_draftKeybinds.binding(id));
        }
        PendingConflict pending;
        if (!conflict.isOmarchyReserved) {
            pending.active = true;
            pending.targetAction = id;
            pending.desiredSequence = normalized;
            pending.conflictingActionKey = conflict.conflictingActionId;
        }
        showConflictBanner(conflict.message, conflict.isOmarchyReserved, pending);
        return false;
    }

    if (!m_draftKeybinds.setBinding(id, normalized, false)) {
        if (btn) {
            btn->setSequence(m_draftKeybinds.binding(id));
        }
        return false;
    }

    if (btn) {
        btn->setSequence(m_draftKeybinds.binding(id));
    }
    hideConflictBanner();
    return true;
}
