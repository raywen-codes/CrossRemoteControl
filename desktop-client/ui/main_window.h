#pragma once
#include <QMainWindow>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QListWidget>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QCheckBox>
#include <QSystemTrayIcon>
#include <QSpinBox>
#include <QButtonGroup>
#include <QJsonObject>
#include <cstdint>
#include <atomic>
#include <memory>
#include <vector>
#include <unordered_set>

#include "rtc_core_types.h"
#include "../common/codec_capability.h"
#include "../controlled/screen_capture.h"
#include "../controlled/video_encoder.h"
#include "../controlled/input_injector.h"

class RemoteViewWidget;
class TerminalWidget;
class SignalingClient;
class HttpClient;
class TitleBar;
class RemoteSessionPanel;

struct ActiveSession {
    QString sessionId;
    int targetType = 0;
    QString peerDeviceId;
    QWidget* widget = nullptr;
    int tabIndex = -1;
    bool isHost = false;  // true = 本端是被控端（需要抓屏+编码+发送）

    // 被控端管线
    std::unique_ptr<ScreenCapture> capture;
    std::unique_ptr<VideoEncoder> encoder;
    std::unique_ptr<InputInjector> injector;
    bool encoderInited = false;  // 首帧已初始化（仅 capture 线程访问）

    // 被控端屏幕分辨率（用于归一化坐标反算）
    int screenWidth = 1920;
    int screenHeight = 1080;

    // SSH 凭据 (Linux Shell 场景，等 WebRTC 连接建立后发送)
    QString sshUser;
    QString sshPassword;
    bool sshCredsReady = false;

    // FrameAuthResult ok=true 后置位（Linux Shell 认证先行）
    bool sshAuthPassed = false;

    // 编解码协商
    CodecFormat negotiatedCodec = CodecFormat::H264_HW; // 默认硬件编码
    bool codecNegotiated = false;  // 协商完成标志
};

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(const QString& jwtToken, QWidget* parent = nullptr);
    ~MainWindow();

    void initAndConnect();

private slots:
    // Title bar
    void onMinimize();
    void onClose();

    // Connection tab
    void onConnect();
    void onTogglePassword();

    // My tab
    void onChangePasswordClicked();
    void onRefreshDevices();
    void onLogout();
    void onGeneratePassword();
    void onDevicePassEdited();
    void onCopyDeviceId();

    // Signaling
    void onSignalingConnected();
    void onSignalingDisconnected();
    void onSignalingRegistered(int deviceCount);
    void onSignalingRoomCreated(const QString& roomId, const QString& pin);
    void onSignalingPeerJoined(const QString& peerDeviceId, const QString& roomId, const QString& username, const QString& deviceType);
    void onSignalingPeerLeft(const QString& peerDeviceId, const QString& roomId);
    void onSignalingSdpReceived(const QString& type, const QString& sdp, const QString& fromDevice);
    void onSignalingIceReceived(const QString& candidate, const QString& mid, const QString& fromDevice);
    void onSignalingError(int code, const QString& message);
    void onSessionSidebarClose(const QString& sessionId);
    void onThemeChanged(int id);
    void onLogLevelChanged(int id);

private:
    void setupUi();
    void setupTitleBar();
    void setupSignaling();
    void setupTray();
    void closeEvent(QCloseEvent* event) override;

    // 构建各 Tab
    QWidget* createConnectionTab();
    QWidget* createMyTab();
    QWidget* createSettingsTab();

    void connectSignaling();
    void doRegisterDevice();
    void createTerminalTab(const QString& sessionId);
    void removeSession(const QString& peerDeviceId);

    /// 查找指定设备的活跃会话控件；若存在则置前并返回 true
    bool activateExistingSession(const QString& peerDeviceId);

    /// 主题切换时刷新所有内联样式（非全局 QSS 覆盖的控件）
    void refreshThemeStyles();

    QString serverUrl() const;

    // Title bar
    TitleBar* title_bar_ = nullptr;

    // Connection tab
    QLabel* device_id_label_ = nullptr;
    QLineEdit* device_pass_input_ = nullptr;
    QPushButton* eye_btn_ = nullptr;
    QCheckBox* allow_connect_check_ = nullptr;
    QLabel* server_status_label_ = nullptr;  // 服务器连接状态指示
    QPushButton* random_pass_btn_ = nullptr;
    QPushButton* copy_id_btn_ = nullptr;
    QComboBox* recent_combo_ = nullptr;
    QPushButton* connect_btn_ = nullptr;

    void addRecentConnection(const QString& deviceId);
    void removeRecentConnection(const QString& deviceId);
    void loadRecentDevices();
    void saveRecentDevices();

    // My tab — 设备列表 + 详情 + 账户操作 + 快速连接
    QListWidget* device_list_widget_ = nullptr;
    QPushButton* refresh_devices_btn_ = nullptr;
    QLabel* device_detail_label_ = nullptr;
    QLabel* device_id_in_detail_label_ = nullptr;  // 详情区设备ID（左侧）
    QLabel* device_status_label_ = nullptr;         // 在线/离线状态（右侧）
    QPushButton* change_pass_btn_ = nullptr;
    QPushButton* logout_btn_ = nullptr;
    QLineEdit* quick_pin_input_ = nullptr;
    QPushButton* quick_connect_btn_ = nullptr;
    QWidget* quick_connect_group_ = nullptr;
    int selected_device_row_ = -1;

    void refreshDeviceList();
    void onDeviceSelected(int row);

    // Settings tab
    QButtonGroup* theme_group_ = nullptr;
    QPushButton* light_btn_ = nullptr;
    QPushButton* dark_btn_ = nullptr;
    QButtonGroup* level_group_ = nullptr;
    QPushButton* trace_btn_ = nullptr;
    QPushButton* debug_btn_ = nullptr;
    QPushButton* info_btn_ = nullptr;
    QPushButton* warn_btn_ = nullptr;
    QPushButton* error_btn_ = nullptr;

    // 左侧导航栏 + 右侧页面栈（替代 QTabWidget）
    QWidget* tab_sidebar_ = nullptr;
    QVBoxLayout* sidebar_layout_ = nullptr;
    QStackedWidget* tab_stack_ = nullptr;
    QButtonGroup* nav_group_ = nullptr;
    QWidget* addSidebarTab(int id, const QIcon& icon, const QString& text, QWidget* page);
    QWidget* addSessionSidebarTab(const QString& sessionId, const QIcon& icon, const QString& text, QWidget* page);
    int sidebarButtonStackIndex(QPushButton* btn) const;

    // RTCCallbacks
    void setupRTCCallbacks();
    void onRTCConnected(const QString& sessionId, TargetType type);
    void onRTCData(const QString& sessionId, int channelRole, const uint8_t* data, size_t len);

    // Core
    std::unique_ptr<HttpClient> http_;
    std::unique_ptr<SignalingClient> signaling_;
    QSystemTrayIcon* tray_icon_ = nullptr;

    QString jwtToken_;
    QString localDeviceId_;
    QString current_session_id_;
    QString devicePassword_;
    QString currentRoomId_;
    bool is_hosting_ = false;
    static QString generateRandomPassword();

    // 服务器重连
    QTimer* reconnect_timer_ = nullptr;
    bool server_online_ = false;
    void startReconnect();
    void stopReconnect();
    void showConnectionError(const QString& message);

    // 远程会话浮窗
    RemoteSessionPanel* remote_panel_ = nullptr;

    // Stats reporting timer
    QTimer* stats_timer_ = nullptr;
    void onStatsTimer();
    void onCodecCapabilityReceived(const QJsonArray& capabilities,
                                    const QString& fromDevice);

    std::vector<ActiveSession> sessions_;
    std::unordered_set<std::string> user_initiated_disconnects_;

    QString currentConnectPin_;  // 本次连接使用的PIN（用于缓存）
};
