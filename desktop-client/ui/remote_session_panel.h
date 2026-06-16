#pragma once
#include <QWidget>
#include <QVBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QDateTime>
#include <QVector>
#include <QHash>
#include <QGraphicsDropShadowEffect>

class RemoteSessionPanel : public QWidget {
    Q_OBJECT
public:
    explicit RemoteSessionPanel(QWidget* parent = nullptr);
    ~RemoteSessionPanel() override;

    void addConnection(const QString& sessionId, const QString& peerDeviceId,
                       const QString& username);
    void removeConnection(const QString& sessionId);
    int connectionCount() const { return connections_.size(); }
    void clearConnections();

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;

private slots:
    void toggleCollapse();
    void updateDurations();

private:
    void setupUi();
    void updatePanelPosition();
    void rebuildUserList();
    void applyTheme();

    struct ConnectionEntry {
        QString sessionId;
        QString deviceId;
        QString username;
        QDateTime startTime;
    };
    QVector<ConnectionEntry> connections_;

    QTimer* durationTimer_ = nullptr;
    bool collapsed_ = false;

    // 阴影效果
    QGraphicsDropShadowEffect* shadowEffect_ = nullptr;

    // 持久化 duration label 映射
    QHash<QString, QLabel*> durationLabels_;

    // UI
    QWidget* expandedWidget_ = nullptr;
    QWidget* collapsedWidget_ = nullptr;
    QLabel* titleLabel_ = nullptr;
    QPushButton* collapseBtn_ = nullptr;
    QPushButton* expandBtn_ = nullptr;  // 折叠状态的展开按钮
    QVBoxLayout* userListLayout_ = nullptr;
    QLabel* collapsedBadge_ = nullptr;

    // 拖拽
    QPoint dragStartPos_;
};
