#include "main_window.h"
#include <spdlog/spdlog.h>
#include "../common/logger.h"
#include "../common/codec_capability.h"
#include "title_bar.h"
#include "layout_utils.h"
#include "theme.h"
#include "../controlled/signaling_client.h"
#include "../common/config.h"
#include "../common/http_client.h"
#include "rtc_core_api.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QApplication>
#include <QCloseEvent>
#include <QMenu>
#include <QClipboard>
#include <QRandomGenerator>
#include <QStyle>
#include <mutex>
#include <unordered_map>

// ============================================================================
// Thread-safe bridge: session_id -> SignalingClient for SDP/ICE relay
// ============================================================================
static std::mutex g_bridge_mutex;
static std::unordered_map<std::string, SignalingClient*> g_session_signaling;

void registerSessionBridge(const std::string& sid, SignalingClient* client) {
    std::lock_guard lk(g_bridge_mutex);
    g_session_signaling[sid] = client;
}
void unregisterSessionBridge(const std::string& sid) {
    std::lock_guard lk(g_bridge_mutex);
    g_session_signaling.erase(sid);
}
SignalingClient* findSignalingClient(const std::string& sid) {
    std::lock_guard lk(g_bridge_mutex);
    auto it = g_session_signaling.find(sid);
    return it != g_session_signaling.end() ? it->second : nullptr;
}

MainWindow* g_mainWindowInstance = nullptr;

// ============================================================================
// MainWindow
// ============================================================================

QString MainWindow::generateRandomPassword() {
    static const char charset[] =
        "ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnpqrstuvwxyz23456789";
    constexpr int len = 8;
    QString result;
    result.reserve(len);
    for (int i = 0; i < len; ++i) {
        int idx = QRandomGenerator::global()->bounded(
            static_cast<int>(sizeof(charset) - 1));
        result.append(QLatin1Char(charset[idx]));
    }
    return result;
}

MainWindow::MainWindow(const QString& jwtToken, QWidget* parent)
    : QMainWindow(parent), jwtToken_(jwtToken)
{
    setWindowFlags(Qt::FramelessWindowHint | Qt::MSWindowsFixedSizeDialogHint);
    setWindowTitle("CrossRemoteControl");
    setFixedSize(800, 540);
    setStyleSheet(ThemeManager::instance()->buildStyleSheet());

    setupTitleBar();
    setupUi();
    setupSignaling();
    setupTray();
    setupRTCCallbacks();

    // 启动时主动探测编解码能力并缓存，避免每次连接时重复探测
    CodecCapabilityDetector::detectAndCache();

    // 主题热切换 — 监听 modeChanged 刷新所有内联样式
    connect(ThemeManager::instance(), &ThemeManager::modeChanged, this, [this](ThemeMode) {
        refreshThemeStyles();
    });

    // 设置服务器断线自动重连定时器
    reconnect_timer_ = new QTimer(this);
    reconnect_timer_->setInterval(5000);  // 每 5 秒尝试重连
    connect(reconnect_timer_, &QTimer::timeout, this, [this]() {
        SPDLOG_INFO("尝试重连信令服务器...");
        connectSignaling();
    });
}

MainWindow::~MainWindow() {
    // 必须最先执行：防止后台回调访问已销毁的 MainWindow
    g_mainWindowInstance = nullptr;

    // 通知服务器离开房间（Host: 通知所有 guest + 删除房间; Guest: 通知 host）
    signaling_->leaveRoom();

    // 停止所有会话管线（先停 capture 线程，再释放 encoder，最后断 RTC）
    for (auto& s : sessions_) {
        user_initiated_disconnects_.insert(s.sessionId.toStdString());
        if (s.capture) { s.capture->stop(); s.capture.reset(); }
        if (s.encoder) { s.encoder.reset(); }
        unregisterSessionBridge(s.sessionId.toStdString());
        rc_disconnect(s.sessionId.toUtf8().constData());
    }
    sessions_.clear();

    delete remote_panel_;
}

// ============================================================================
// Title Bar
// ============================================================================

void MainWindow::setupTitleBar() {
    title_bar_ = new TitleBar(this, "CrossRemoteControl");
    connect(title_bar_, &TitleBar::minimizeRequested, this, &MainWindow::onMinimize);
    connect(title_bar_, &TitleBar::closeRequested, this, &MainWindow::onClose);
}

void MainWindow::onMinimize() { showMinimized(); }
void MainWindow::onClose() {
    hide();
    tray_icon_->showMessage("CRC Agent",
                            "程序已最小化到系统托盘",
                            QSystemTrayIcon::Information);
}

void MainWindow::closeEvent(QCloseEvent* event) {
    // 拦截关闭事件（包括任务栏右键"关闭窗口"），统一最小化到托盘
    event->ignore();
    onClose();
}

// ============================================================================
// UI Setup
// ============================================================================

void MainWindow::setupUi() {
    auto* central = new QWidget;
    central->setObjectName("mainCentral");
    auto* outerLayout = Layout::vBoxTight(central, 0);
    outerLayout->addWidget(title_bar_);

    // ---- 内容区域：左侧 Sidebar + 右侧 QStackedWidget ----
    auto* contentRow = new QHBoxLayout;
    contentRow->setSpacing(0);
    contentRow->setContentsMargins(0, 0, 0, 0);

    // 左侧自定义导航栏（按钮纵向排列，文字完全可控，不旋转）
    tab_sidebar_ = new QWidget;
    tab_sidebar_->setProperty("class", "sidebar");
    tab_sidebar_->setFixedWidth(140);
    sidebar_layout_ = new QVBoxLayout(tab_sidebar_);
    sidebar_layout_->setContentsMargins(0, Theme::Sp8, 0, Theme::Sp8);
    sidebar_layout_->setSpacing(Theme::Sp2);

    // 右侧内容区
    tab_stack_ = new QStackedWidget;

    nav_group_ = new QButtonGroup(this);
    nav_group_->setExclusive(true);

    // stretch 在导航按钮之前添加，后续 insertWidget(count()-1) 才能
    // 始终把新按钮插在 stretch 上方
    sidebar_layout_->addStretch();

    auto* connTab     = createConnectionTab();
    auto* myTab       = createMyTab();
    auto* settingsTab = createSettingsTab();

    addSidebarTab(0, QIcon(":/icons/plug.svg"),       "连接", connTab);
    addSidebarTab(1, QIcon(":/icons/user-round.svg"), "我的", myTab);
    addSidebarTab(2, QIcon(":/icons/settings.svg"),   "设置", settingsTab);

    contentRow->addWidget(tab_sidebar_);
    contentRow->addWidget(tab_stack_, 1);
    outerLayout->addLayout(contentRow, 1);

    // 状态栏
    SPDLOG_INFO("就绪");
    setCentralWidget(central);
}

// ============================================================================
// 自定义 Sidebar Tab 管理（替代 QTabWidget，文字不旋转）
// ============================================================================

QWidget* MainWindow::addSidebarTab(int id, const QIcon& icon, const QString& text,
                                    QWidget* page) {
    auto* btn = new QPushButton(text);
    btn->setIcon(icon);
    btn->setIconSize(QSize(Theme::IconMd, Theme::IconMd));
    btn->setProperty("class", "sidebar-btn");
    btn->setCheckable(true);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setToolTip(text);

    nav_group_->addButton(btn, id);
    // 插入到 stretch 之前
    sidebar_layout_->insertWidget(sidebar_layout_->count() - 1, btn);

    int stackIdx = tab_stack_->addWidget(page);

    connect(btn, &QPushButton::clicked, this, [this, stackIdx]() {
        tab_stack_->setCurrentIndex(stackIdx);
    });

    // 默认选中第一个
    if (id == 0) btn->setChecked(true);

    return btn;
}

QWidget* MainWindow::addSessionSidebarTab(const QString& sessionId,
                                           const QIcon& icon,
                                           const QString& text,
                                           QWidget* page) {
    // 行容器：tab 按钮 + 关闭按钮
    auto* row = new QWidget;
    row->setProperty("class", "sidebar-row");
    auto* rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, Theme::Sp4, 0);
    rowLayout->setSpacing(0);

    auto* btn = new QPushButton(text);
    btn->setIcon(icon);
    btn->setIconSize(QSize(Theme::IconMd, Theme::IconMd));
    btn->setProperty("class", "sidebar-btn");
    btn->setCheckable(true);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setToolTip(text);
    btn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    auto* closeBtn = new QPushButton;
    closeBtn->setIcon(QIcon(":/icons/x.svg"));
    closeBtn->setIconSize(QSize(12, 12));
    closeBtn->setFixedSize(20, 20);
    closeBtn->setProperty("class", "sidebar-close");
    closeBtn->setCursor(Qt::PointingHandCursor);
    closeBtn->setToolTip(QString::fromUtf8("关闭会话"));

    rowLayout->addWidget(btn, 1);
    rowLayout->addWidget(closeBtn);

    // 插入到 stretch 之前
    sidebar_layout_->insertWidget(sidebar_layout_->count() - 1, row);

    int stackIdx = tab_stack_->addWidget(page);

    connect(btn, &QPushButton::clicked, this, [this, stackIdx]() {
        tab_stack_->setCurrentIndex(stackIdx);
    });

    // 关闭按钮：找到对应 session 并关闭
    connect(closeBtn, &QPushButton::clicked, this, [this, sessionId]() {
        onSessionSidebarClose(sessionId);
    });

    // 存储 stackIdx 以便后续查找
    row->setProperty("stackIndex", stackIdx);
    row->setProperty("sessionId", sessionId);

    return btn;
}

void MainWindow::onSessionSidebarClose(const QString& sessionId) {
    user_initiated_disconnects_.insert(sessionId.toStdString());
    // 找到对应 session 并清理
    for (auto it = sessions_.begin(); it != sessions_.end(); ++it) {
        if (it->sessionId == sessionId) {
            // 停止被控端管线
            if (it->isHost) {
                if (it->capture) { it->capture->stop(); it->capture.reset(); }
                if (it->encoder) { it->encoder.reset(); }
            }

            signaling_->leaveRoom();
            unregisterSessionBridge(it->sessionId.toStdString());
            rc_disconnect(it->sessionId.toUtf8().constData());

            // 移除 sidebar 行（遍历找到对应 row）
            for (int i = 0; i < sidebar_layout_->count(); ++i) {
                auto* item = sidebar_layout_->itemAt(i);
                if (item && item->widget()) {
                    auto* w = item->widget();
                    if (w->property("sessionId").toString() == sessionId) {
                        int stackIdx = w->property("stackIndex").toInt();
                        // 移除 stacked widget 页
                        QWidget* page = tab_stack_->widget(stackIdx);
                        tab_stack_->removeWidget(page);
                        if (page) page->deleteLater();
                        // 移除 sidebar 行
                        sidebar_layout_->removeWidget(w);
                        w->deleteLater();
                        break;
                    }
                }
            }

            sessions_.erase(it);
            // 切回第一个导航页
            tab_stack_->setCurrentIndex(0);
            if (nav_group_->button(0)) nav_group_->button(0)->setChecked(true);
            break;
        }
    }
}

int MainWindow::sidebarButtonStackIndex(QPushButton* btn) const {
    return btn->property("stackIndex").toInt();
}

void MainWindow::setupTray() {
    tray_icon_ = new QSystemTrayIcon(this);
    tray_icon_->setIcon(QIcon(":/icons/app_icon.svg"));

    auto* trayMenu = new QMenu(this);
    trayMenu->addAction("显示主窗口", this, &QWidget::showNormal);
    trayMenu->addAction("退出", qApp, []() {
        rc_shutdown();
        Config::instance().save(Config::defaultConfigPath());
        QApplication::quit();
    });
    tray_icon_->setContextMenu(trayMenu);

    // 左键点击托盘图标 → 显示主窗口
    connect(tray_icon_, &QSystemTrayIcon::activated, this,
            [this](QSystemTrayIcon::ActivationReason reason) {
                if (reason == QSystemTrayIcon::Trigger ||
                    reason == QSystemTrayIcon::DoubleClick) {
                    showNormal();
                    activateWindow();
                }
            });

    tray_icon_->show();
}

QString MainWindow::serverUrl() const {
    return Config::instance().serverUrl();
}

// ============================================================================
// Theme & Log Level Slots
// ============================================================================

void MainWindow::onThemeChanged(int id) {
    ThemeMode mode = (id == 1) ? ThemeMode::Dark : ThemeMode::Light;
    ThemeManager::instance()->setMode(mode);
    Config::instance().setThemeMode(static_cast<int>(mode));
    Config::instance().save(Config::defaultConfigPath());
    // 主题即时生效，无需重启 — setMode() 已更新全局 QSS，
    // refreshThemeStyles() 由 modeChanged 信号触发，刷新内联样式
}

void MainWindow::refreshThemeStyles() {
    // 1. 重新应用主窗口样式表（覆盖 qApp 全局样式，使子控件继承新主题）
    setStyleSheet(ThemeManager::instance()->buildStyleSheet());

    const auto& c = Theme::color();

    // 2. 刷新 Connection 标签页中内联了 Theme::color() 的控件
    if (device_id_label_) {
        device_id_label_->setStyleSheet(QStringLiteral(
            "font-size: 18px; font-weight: bold; color: %1; background: transparent;"
        ).arg(c.primary));
    }

    if (device_pass_input_) {
        device_pass_input_->setStyleSheet(QStringLiteral(
            "font-size: %1px; color: %2; background: transparent;"
        ).arg(Theme::FontSizeH2).arg(c.textPrimary));
    }

    // 3. "我的"标签页中的设备详情控件
    if (device_id_in_detail_label_) {
        device_id_in_detail_label_->setStyleSheet(QStringLiteral(
            "font-size: 18px; font-weight: bold; color: %1; background: transparent;"
        ).arg(c.primary));
    }

    if (device_detail_label_) {
        device_detail_label_->setStyleSheet(QStringLiteral(
            "color: %1; font-size: %2px; background: transparent;"
        ).arg(c.textSecondary).arg(Theme::FontSizeBody));
    }

    // 4. 服务器连接状态标签（保留其在线/离线状态颜色，仅更新字体大小）
    if (server_status_label_) {
        server_status_label_->setStyleSheet(QString(
            "color: %1; font-weight: bold; font-size: %2px; background: transparent;"
        ).arg(server_online_ ? QStringLiteral("green") : QStringLiteral("red"))
         .arg(Theme::FontSizeBody));
    }
}

void MainWindow::onLogLevelChanged(int id) {
    Config::instance().setLogLevel(id);
    Config::instance().save(Config::defaultConfigPath());
    Log::setLevel(id);
    static const char* names[] = {"TRACE", "DEBUG", "INFO", "WARN", "ERROR"};
    SPDLOG_INFO("日志等级已设为: {}", names[id]);
}
