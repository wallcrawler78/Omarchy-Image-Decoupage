#pragma once

#include "ai/ProviderRegistry.h"
#include "theme/OmarchyTheme.h"

#include <QFrame>
#include <QPoint>
#include <QRect>
#include <QString>
#include <QVector>

class QComboBox;
class QEvent;
class QKeyEvent;
class QLabel;
class QLineEdit;
class QPushButton;

class AiPromptPopup : public QFrame {
    Q_OBJECT

public:
    explicit AiPromptPopup(QWidget* parent = nullptr);

    void setTheme(const ThemePalette& palette);
    void setProviders(const QVector<AiProviderInfo>& providers, const QString& defaultProviderId);
    void openForTarget(int targetChunkId,
                       const QRect& canvasRect,
                       const QRect& localSubRect,
                       const QPoint& anchorWidgetPos,
                       const QRect& boundsWidgetRect);

    int targetChunkId() const { return m_targetChunkId; }
    QRect targetCanvasRect() const { return m_canvasRect; }
    QRect targetLocalSubRect() const { return m_localSubRect; }
    QString selectedProviderId() const;

    QLineEdit* promptInput() const { return m_promptEdit; }
    QComboBox* providerCombo() const { return m_providerCombo; }
    QPushButton* autoFillButton() const { return m_autoFillButton; }
    QPushButton* runButton() const { return m_runButton; }
    QPushButton* cancelButton() const { return m_cancelButton; }

signals:
    void submitted(QString prompt, QString providerId);
    void cancelled();

protected:
    void keyPressEvent(QKeyEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void handleSubmit(const QString& promptText);
    void handleCancel();
    void updateActionStates();

    ThemePalette m_palette;
    int m_targetChunkId = -1;
    QRect m_canvasRect;
    QRect m_localSubRect;

    QLabel* m_iconLabel = nullptr;
    QLabel* m_targetLabel = nullptr;
    QPushButton* m_cancelButton = nullptr;
    QLineEdit* m_promptEdit = nullptr;
    QComboBox* m_providerCombo = nullptr;
    QPushButton* m_autoFillButton = nullptr;
    QPushButton* m_runButton = nullptr;
};
