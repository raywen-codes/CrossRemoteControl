#include "remote_session_panel.h"
#include "theme.h"
#include <QApplication>
#include <QScreen>
#include <QMouseEvent>
#include <QHBoxLayout>
#include <QGraphicsDropShadowEffect>
#include <QIcon>
#include <algorithm>
#include <spdlog/spdlog.h>

RemoteSessionPanel::RemoteSessionPanel(QWidget* parent)
    : QWidget(parent)
{
    setWindowFlags(Qt::WindowStaysOnTopHint | Qt::FramelessWindowHint | Qt::Tool);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_DeleteOnClose, false);

    setupUi();

    // 阴影效果
    shadowEffect_ = new QGraphicsDropShadowEffect(this);
    shadowEffect_->setBlurRadius(16);
    shadowEffect_->setOffset(0, 4);
    setGraphicsEffect(shadowEffect_);

    applyTheme();

    durationTimer_ = new QTimer(this);
    durationTimer_->setInterval(1000);
    connect(durationTimer_, &QTimer::timeout, this, &RemoteSessionPanel::updateDurations);

    // 监听主题切换
    connect(ThemeManager::instance(), &ThemeManager::modeChanged, this, [this](ThemeMode) {
        applyTheme();
    });
}

RemoteSessionPanel::~RemoteSessionPanel() = default;

void RemoteSessionPanel::setupUi() {
    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    // ====== 展开状态 ======
    expandedWidget_ = new QWidget(this);
    expandedWidget_->setObjectName("expandedPanel");
    auto* expLayout = new QVBoxLayout(expandedWidget_);
    expLayout->setContentsMargins(0, 0, 0, 0);
    expLayout->setSpacing(0);

    // 标题栏
    auto* header = new QWidget();
    header->setObjectName("panelHeader");
    header->setFixedHeight(48);
    auto* headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(14, 0, 10, 0);

    auto* headerText = new QVBoxLayout();
    headerText->setSpacing(0);
    titleLabel_ = new QLabel(QStringLiteral("远程控制中"));
    titleLabel_->setStyleSheet("color: #FFFFFF; font-size: 14px; font-weight: bold; background: transparent;");
    auto* subtitleLabel = new QLabel();
    subtitleLabel->setObjectName("subtitleLabel");
    subtitleLabel->setStyleSheet("color: rgba(255,255,255,0.8); font-size: 11px; background: transparent;");
    headerText->addWidget(titleLabel_);
    headerText->addWidget(subtitleLabel);

    // 折叠按钮 — 使用 chevron-up SVG 图标
    collapseBtn_ = new QPushButton();
    collapseBtn_->setIcon(QIcon(":/icons/chevron-up.svg"));
    collapseBtn_->setIconSize(QSize(16, 16));
    collapseBtn_->setFixedSize(32, 28);
    collapseBtn_->setStyleSheet(
        "QPushButton { background: rgba(255,255,255,0.2); color: #FFFFFF; border: none; "
        "border-radius: 4px; }"
        "QPushButton:hover { background: rgba(255,255,255,0.35); }");
    connect(collapseBtn_, &QPushButton::clicked, this, &RemoteSessionPanel::toggleCollapse);

    headerLayout->addLayout(headerText, 1);
    headerLayout->addWidget(collapseBtn_);
    expLayout->addWidget(header);

    // 用户列表容器
    auto* listContainer = new QWidget();
    listContainer->setObjectName("listContainer");
    userListLayout_ = new QVBoxLayout(listContainer);
    userListLayout_->setContentsMargins(14, 8, 14, 8);
    userListLayout_->setSpacing(2);
    expLayout->addWidget(listContainer);

    // ====== 折叠状态 ======
    collapsedWidget_ = new QWidget(this);
    collapsedWidget_->setObjectName("collapsedPanel");
    collapsedWidget_->setFixedSize(44, 44);
    auto* colLayout = new QVBoxLayout(collapsedWidget_);
    colLayout->setContentsMargins(0, 0, 0, 0);
    colLayout->setSpacing(0);

    // 折叠状态：带数字角标的展开按钮
    expandBtn_ = new QPushButton();
    expandBtn_->setIcon(QIcon(":/icons/chevron-left.svg"));
    expandBtn_->setIconSize(QSize(18, 18));
    expandBtn_->setFixedSize(44, 44);
    expandBtn_->setCursor(Qt::PointingHandCursor);
    expandBtn_->setToolTip(QString::fromUtf8("展开远程会话"));
    connect(expandBtn_, &QPushButton::clicked, this, &RemoteSessionPanel::toggleCollapse);

    collapsedBadge_ = new QLabel(expandBtn_);
    collapsedBadge_->setAlignment(Qt::AlignCenter);
    collapsedBadge_->setFixedSize(18, 18);
    collapsedBadge_->move(24, 2);  // 右上角角标位置

    colLayout->addWidget(expandBtn_);

    rootLayout->addWidget(expandedWidget_);
    rootLayout->addWidget(collapsedWidget_);

    collapsedWidget_->hide();
    setFixedWidth(280);
}

void RemoteSessionPanel::applyTheme() {
    const auto& c = Theme::color();
    bool isDark = (ThemeManager::instance()->mode() == ThemeMode::Dark);

    // 展开面板背景
    expandedWidget_->setStyleSheet(QString(
        "#expandedPanel { background: %1; border-radius: 8px; }"
        "#panelHeader { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, "
        "stop:0 #667eea, stop:1 #764ba2); border-radius: 8px 8px 0 0; }"
        "#listContainer { background: %1; border-radius: 0 0 8px 8px; }"
    ).arg(c.bgCard));

    // 折叠面板背景
    collapsedWidget_->setStyleSheet(QString(
        "#collapsedPanel { background: transparent; border-radius: 8px; }"
    ));
    expandBtn_->setStyleSheet(QString(
        "QPushButton { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, "
        "stop:0 #667eea, stop:1 #764ba2); border: none; border-radius: 8px; }"
        "QPushButton:hover { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, "
        "stop:0 #7B8BF0, stop:1 #8B60C0); }"
    ));

    // 角标样式
    collapsedBadge_->setStyleSheet(QString(
        "background: %1; color: #FFFFFF; font-size: 10px; font-weight: bold; "
        "border-radius: 9px; border: 2px solid %2;"
    ).arg(c.danger, c.bgCard));

    // 阴影颜色
    shadowEffect_->setColor(isDark ? QColor(0, 0, 0, 120) : QColor(0, 0, 0, 60));
}

void RemoteSessionPanel::updatePanelPosition() {
    QScreen* screen = QApplication::primaryScreen();
    if (!screen) return;
    QRect screenGeo = screen->availableGeometry();

    if (collapsed_) {
        // 折叠状态：紧贴屏幕最右侧
        int x = screenGeo.right() - width();
        int y = screenGeo.bottom() - height() - 10;
        move(x, y);
    } else {
        // 展开状态：距离右边缘 10px
        int x = screenGeo.right() - width() - 10;
        int y = screenGeo.bottom() - height() - 10;
        move(x, y);
    }
}

void RemoteSessionPanel::rebuildUserList() {
    // 清除旧条目
    QLayoutItem* item;
    while ((item = userListLayout_->takeAt(0)) != nullptr) {
        if (item->widget()) item->widget()->deleteLater();
        delete item;
    }
    durationLabels_.clear();

    const auto& c = Theme::color();

    for (const auto& conn : connections_) {
        auto* row = new QWidget();
        row->setFixedHeight(50);
        auto* rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(0, 4, 0, 4);
        rowLayout->setSpacing(10);

        // 头像圆圈
        auto* avatar = new QLabel(conn.deviceId.left(1).toUpper());
        avatar->setFixedSize(32, 32);
        avatar->setAlignment(Qt::AlignCenter);
        avatar->setStyleSheet(QString(
            "background: %1; color: %2; border-radius: 16px; font-size: 14px; font-weight: bold;"
        ).arg(c.primary, c.textWhite));

        // 信息列
        auto* infoLayout = new QVBoxLayout();
        infoLayout->setSpacing(0);
        auto* deviceLabel = new QLabel(conn.deviceId);
        deviceLabel->setStyleSheet(QString("color: %1; font-size: 13px; font-weight: 500; background: transparent;")
                                   .arg(c.textPrimary));
        auto* userLabel = new QLabel(QString("%1 · %2").arg(conn.username, "00:00:00"));
        userLabel->setObjectName(QString("duration_%1").arg(conn.sessionId));
        userLabel->setStyleSheet(QString("color: %1; font-size: 11px; background: transparent;")
                                 .arg(c.textSecondary));
        durationLabels_[conn.sessionId] = userLabel;
        infoLayout->addWidget(deviceLabel);
        infoLayout->addWidget(userLabel);

        rowLayout->addWidget(avatar);
        rowLayout->addLayout(infoLayout, 1);
        userListLayout_->addWidget(row);
    }

    // 更新标题栏计数
    auto* subtitleLabel = expandedWidget_->findChild<QLabel*>("subtitleLabel");
    if (subtitleLabel) {
        int count = connections_.size();
        subtitleLabel->setText(count == 1
            ? QStringLiteral("1 个活跃连接")
            : QStringLiteral("%1 个活跃连接").arg(count));
    }

    // 更新折叠角标
    collapsedBadge_->setText(QString::number(connections_.size()));

    // 如果没有连接，自动隐藏
    if (connections_.isEmpty()) {
        hide();
        durationTimer_->stop();
    }

    updatePanelPosition();
}

void RemoteSessionPanel::addConnection(const QString& sessionId,
                                        const QString& peerDeviceId,
                                        const QString& username) {
    for (auto& c : connections_) {
        if (c.sessionId == sessionId) return;
    }

    ConnectionEntry entry;
    entry.sessionId = sessionId;
    entry.deviceId = peerDeviceId;
    entry.username = username.isEmpty() ? QStringLiteral("未知用户") : username;
    entry.startTime = QDateTime::currentDateTime();
    connections_.append(entry);

    rebuildUserList();

    if (!durationTimer_->isActive()) {
        durationTimer_->start();
    }
}

void RemoteSessionPanel::removeConnection(const QString& sessionId) {
    connections_.erase(
        std::remove_if(connections_.begin(), connections_.end(),
                       [&](const ConnectionEntry& e) { return e.sessionId == sessionId; }),
        connections_.end());
    durationLabels_.remove(sessionId);

    rebuildUserList();
}

void RemoteSessionPanel::clearConnections() {
    connections_.clear();
    durationLabels_.clear();
    durationTimer_->stop();
    rebuildUserList();
}

void RemoteSessionPanel::updateDurations() {
    QDateTime now = QDateTime::currentDateTime();
    for (const auto& conn : connections_) {
        auto* label = durationLabels_.value(conn.sessionId);
        if (!label) continue;

        qint64 secs = conn.startTime.secsTo(now);
        int h = static_cast<int>(secs / 3600);
        int m = static_cast<int>((secs % 3600) / 60);
        int s = static_cast<int>(secs % 60);

        QString timeStr = QString("%1:%2:%3")
            .arg(h, 2, 10, QChar('0'))
            .arg(m, 2, 10, QChar('0'))
            .arg(s, 2, 10, QChar('0'));

        label->setText(QString("%1 · %2").arg(conn.username, timeStr));
    }
}

void RemoteSessionPanel::toggleCollapse() {
    collapsed_ = !collapsed_;

    if (collapsed_) {
        expandedWidget_->hide();
        collapsedWidget_->show();
        setFixedSize(44, 44);
        // 更新折叠按钮图标为向下（展开用）
        collapseBtn_->setIcon(QIcon(":/icons/chevron-down.svg"));
    } else {
        // 先重置大小约束，再显示 expandedWidget，避免在 44px 宽度下计算布局
        setMinimumSize(0, 0);
        setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
        setFixedWidth(280);
        collapsedWidget_->hide();
        expandedWidget_->show();
        adjustSize();  // 强制立即重新计算布局，获取正确尺寸
        // 更新折叠按钮图标为向上（折叠用）
        collapseBtn_->setIcon(QIcon(":/icons/chevron-up.svg"));
    }

    updatePanelPosition();
}

void RemoteSessionPanel::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        dragStartPos_ = event->globalPosition().toPoint() - frameGeometry().topLeft();
    }
    QWidget::mousePressEvent(event);
}

void RemoteSessionPanel::mouseMoveEvent(QMouseEvent* event) {
    if (event->buttons() & Qt::LeftButton) {
        move(event->globalPosition().toPoint() - dragStartPos_);
    }
    QWidget::mouseMoveEvent(event);
}
