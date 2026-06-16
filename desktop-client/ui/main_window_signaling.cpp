#include "main_window.h"
#include "remote_session_panel.h"
#include "remote_view_widget.h"
#include "ssh_creds_dialog.h"
#include <spdlog/spdlog.h>
#include "../common/logger.h"
#include "../common/codec_capability.h"
#include "theme.h"
#include "../controlled/signaling_client.h"
#include "../common/config.h"
#include "../common/http_client.h"
#include "../common/secure_store.h"
#include "rtc_core_api.h"
#include <QMessageBox>
#include <QHostInfo>
#include <QApplication>

// Forward declarations: SDP/ICE callbacks (defined in main_window_rtc.cpp)
void onSessionSdpCallback(const char* sid, const char* sdp, int is_offer);
void onSessionIceCallback(const char* sid, const char* candidate, const char* mid);

// External references (defined in main_window.cpp)
void registerSessionBridge(const std::string& sid, SignalingClient* client);
void unregisterSessionBridge(const std::string& sid);

// ============================================================================
// Signaling Setup
// ============================================================================

void MainWindow::setupSignaling() {
    signaling_ = std::make_unique<SignalingClient>();

    connect(signaling_.get(), &SignalingClient::connected,
            this, &MainWindow::onSignalingConnected);
    connect(signaling_.get(), &SignalingClient::disconnected,
            this, &MainWindow::onSignalingDisconnected);
    connect(signaling_.get(), &SignalingClient::registered,
            this, &MainWindow::onSignalingRegistered);
    connect(signaling_.get(), &SignalingClient::roomCreated,
            this, &MainWindow::onSignalingRoomCreated);
    connect(signaling_.get(), &SignalingClient::peerJoined,
            this, &MainWindow::onSignalingPeerJoined);
    connect(signaling_.get(), &SignalingClient::peerLeft,
            this, &MainWindow::onSignalingPeerLeft);
    connect(signaling_.get(), &SignalingClient::sdpReceived,
            this, &MainWindow::onSignalingSdpReceived);
    connect(signaling_.get(), &SignalingClient::iceReceived,
            this, &MainWindow::onSignalingIceReceived);
    connect(signaling_.get(), &SignalingClient::codecCapabilityReceived,
            this, &MainWindow::onCodecCapabilityReceived);
    connect(signaling_.get(), &SignalingClient::errorOccurred,
            this, &MainWindow::onSignalingError);

    // TURN/STUN 凭据：从服务器动态获取 ICE 服务器配置
    connect(signaling_.get(), &SignalingClient::turnCredentialsReceived, this,
            [](const QString& username, const QString& password,
               const QStringList& turnUrls, const QStringList& stunUrls, int ttl) {
        Q_UNUSED(username)
        Q_UNUSED(password)
        Q_UNUSED(ttl)

        QString stunUrl = stunUrls.isEmpty() ? QString() : stunUrls.first();
        QString turnUrl = turnUrls.isEmpty() ? QString() : turnUrls.first();

        SPDLOG_INFO("收到 ICE 服务器配置: stun='{}' turn='{}'",
                    stunUrl.toStdString(), turnUrl.toStdString());

        rc_set_ice_servers(
            stunUrl.isEmpty() ? nullptr : stunUrl.toUtf8().constData(),
            turnUrl.isEmpty() ? nullptr : turnUrl.toUtf8().constData(),
            username.isEmpty() ? nullptr : username.toUtf8().constData(),
            password.isEmpty() ? nullptr : password.toUtf8().constData());
    });

    // 设备ID — 调试模式下会使用不同的 salt 以区分本机多实例
    localDeviceId_ = Config::generateDeviceId(Config::instance().debugInstance());
    Config::instance().setDeviceId(localDeviceId_);
    device_id_label_->setText(localDeviceId_);

    // 设备密码 — 优先从 Windows Credential Manager 读取，否则随机生成
    devicePassword_ = SecureStore::readDevicePass();
    if (devicePassword_.isEmpty() || devicePassword_.length() < 6) {
        devicePassword_ = generateRandomPassword();
        SecureStore::writeDevicePass(devicePassword_);
    }
    device_pass_input_->setText(devicePassword_);

    // HttpClient
    http_ = std::make_unique<HttpClient>();
    http_->setServerUrl(serverUrl());
    http_->setToken(jwtToken_);

    // 恢复最近连接历史
    loadRecentDevices();

    // 初始化设备列表
    refreshDeviceList();

    // 默认启动被控端
    is_hosting_ = true;
}

void MainWindow::initAndConnect() {
    SPDLOG_INFO("正在注册设备...");
    doRegisterDevice();
}

void MainWindow::connectSignaling() {
    auto& cfg = Config::instance();
    signaling_->setToken(jwtToken_);
    signaling_->setDevicePin(devicePassword_);
    signaling_->connectToServer(cfg.serverUrl(), localDeviceId_);
}

void MainWindow::doRegisterDevice() {
    auto& cfg = Config::instance();
    http_->setServerUrl(cfg.serverUrl());
    http_->setToken(jwtToken_);

    http_->registerDevice(localDeviceId_, QHostInfo::localHostName(),
                          "windows", QHostInfo::localHostName(), "1.0.0");
    connect(http_.get(), &HttpClient::registerSuccess, this,
            [this](const QJsonObject&) {
                SPDLOG_INFO("设备已注册: {}", localDeviceId_.toStdString());
            });
    connect(http_.get(), &HttpClient::registerFailed, this,
            [this](const QString& err) {
                SPDLOG_ERROR("设备注册失败: {}", err.toStdString());
            });

    connectSignaling();
}

// ============================================================================
// Signaling Events
// ============================================================================

void MainWindow::onSignalingConnected() {
    SPDLOG_INFO("已连接到信令服务器");
    stopReconnect();

    // 启动 stats 定时上报 (每 5 秒)
    if (!stats_timer_) {
        stats_timer_ = new QTimer(this);
        stats_timer_->setInterval(5000);
        connect(stats_timer_, &QTimer::timeout, this, &MainWindow::onStatsTimer);
    }
    stats_timer_->start();
}

void MainWindow::onSignalingDisconnected() {
    SPDLOG_WARN("信令连接断开");
    // 停止 stats 定时器
    if (stats_timer_) stats_timer_->stop();
    // 标记所有会话为预期断开，防止后续 on_disconnected 弹窗
    for (auto& s : sessions_) {
        user_initiated_disconnects_.insert(s.sessionId.toStdString());
    }
    // 先停止所有被控端管线（必须先停 capture 再释放 encoder）
    for (auto& s : sessions_) {
        if (s.isHost && s.capture) {
            s.capture->stop();
            s.capture.reset();
            s.encoder.reset();
        }
    }
    sessions_.clear();

    // 隐藏远程会话浮窗
    if (remote_panel_) {
        remote_panel_->clearConnections();
        remote_panel_->hide();
    }

    // 更新状态标签并启动自动重连
    startReconnect();
}

void MainWindow::onSignalingRegistered(int) {
    SPDLOG_INFO("设备已在线: {}", localDeviceId_.toStdString());

    // 从服务器获取 ICE 服务器配置 (STUN/TURN)
    signaling_->requestTurnCredentials();

    QVariant pendingJoinId = recent_combo_->property("pending_join_id");
    if (pendingJoinId.isValid() && !pendingJoinId.toString().isEmpty()) {
        QString joinId = pendingJoinId.toString();
        QVariant pendingJoinPin = recent_combo_->property("pending_join_pin");
        signaling_->joinRoom(joinId,
                             pendingJoinPin.isValid() ? pendingJoinPin.toString()
                                                      : QString());
        recent_combo_->setProperty("pending_join_id", QVariant());
        recent_combo_->setProperty("pending_join_pin", QVariant());
    }

    // room 由服务端在 register 时自动创建，客户端无需显式调用 create_room
}

void MainWindow::onSignalingRoomCreated(const QString& roomId, const QString& pin) {
    Q_UNUSED(pin)
    currentRoomId_ = roomId;
    SPDLOG_INFO("房间已创建，等待对方连接... 密码: {}", devicePassword_.toStdString());
}

void MainWindow::onSignalingPeerJoined(const QString& peerDeviceId,
                                       const QString& roomId,
                                       const QString& username,
                                       const QString& deviceType) {
    SPDLOG_INFO("对等设备已加入: {} type={}", peerDeviceId.toStdString(), deviceType.toStdString());

    // 判断角色：roomId 匹配 currentRoomId_ → 我们是 host（被控端）
    //           否则 → 我们是 guest（控制端）
    bool isHost = (roomId == currentRoomId_ && !currentRoomId_.isEmpty());
    SPDLOG_INFO("角色判定: room={} currentRoom={} → isHost={}",
                roomId.toStdString(), currentRoomId_.toStdString(), isHost);

    // ===== 去重检查 =====
    for (const auto& s : sessions_) {
        if (s.peerDeviceId == peerDeviceId && s.isHost == isHost) {
            SPDLOG_INFO("已有同 peer 同角色的活跃会话, session={}, 跳过创建",
                        s.sessionId.toStdString());
            return;
        }
    }
    // ====================

    TargetType target = TARGET_WINDOWS_DESKTOP;
    char sid[64] = {};
    int ret = rc_connect(serverUrl().toUtf8().constData(),
                         peerDeviceId.toUtf8().constData(),
                         "", &target, sid);
    if (ret == 0) {
        // 根据信令下发的 device_type 覆盖自动检测的目标类型
        if (deviceType == "linux") target = TARGET_LINUX_SHELL;

        ActiveSession s;
        s.sessionId = QString::fromLatin1(sid);
        s.targetType = static_cast<int>(target);
        s.peerDeviceId = peerDeviceId;
        s.isHost = isHost;

        std::string sidStr(sid);
        registerSessionBridge(sidStr, signaling_.get());
        rc_session_set_signaling_callbacks(sid,
                                           onSessionSdpCallback,
                                           onSessionIceCallback);

        // ── Codec negotiation: detect and send local capabilities ──
        {
            std::vector<CapabilityEntry> localCaps;
            if (s.isHost) {
                localCaps = CodecCapabilityDetector::detectEncodingCapabilities();
            } else if (target == TARGET_WINDOWS_DESKTOP) {
                localCaps = CodecCapabilityDetector::detectDecodingCapabilities();
            }
            if (!localCaps.empty()) {
                signaling_->sendCodecCapability(roomId,
                    CodecCapabilityDetector::toJson(localCaps));
            }
        }

        if (s.isHost) {
            // 被控端：不创建 RemoteViewTab，
            // 等 RTC 连接成功后由 onRTCConnected 启动 capture→encode→send 管线
            SPDLOG_INFO("作为被控端，等待 RTC 连接后启动画面捕获...");

            // 显示远程会话浮窗
            if (!remote_panel_) {
                remote_panel_ = new RemoteSessionPanel();
            }
            remote_panel_->addConnection(s.sessionId, peerDeviceId, username);
            remote_panel_->show();
        } else {
            // 控制端：创建 RemoteViewWidget 作为独立弹窗
            if (target == TARGET_WINDOWS_DESKTOP) {
                auto* view = new RemoteViewWidget(s.sessionId, nullptr);
                view->setWindowTitle(QString::fromUtf8("远程桌面 - %1").arg(peerDeviceId));
                view->setWindowIcon(QIcon(":/icons/monitor.svg"));
                view->setWindowFlags(Qt::Window | Qt::WindowMinMaxButtonsHint |
                                     Qt::WindowCloseButtonHint | Qt::CustomizeWindowHint |
                                     Qt::WindowTitleHint | Qt::WindowSystemMenuHint);
                view->resize(1280, 720);
                view->setMinimumSize(320, 240);
                view->setAttribute(Qt::WA_DeleteOnClose, false);
                view->show();
                s.widget = view;
                s.tabIndex = -1;  // 不在 sidebar 中

                // 弹窗关闭时断开会话
                connect(view, &RemoteViewWidget::closed, this, [this, sid = s.sessionId]() {
                    SPDLOG_INFO("远程桌面弹窗已关闭: sid={}", sid.toStdString());
                    // 查找并清理对应 session
                    for (auto it = sessions_.begin(); it != sessions_.end(); ++it) {
                        if (it->sessionId == sid) {
                            signaling_->leaveRoom();
                            user_initiated_disconnects_.insert(sid.toStdString());
                            unregisterSessionBridge(sid.toStdString());
                            rc_disconnect(sid.toUtf8().constData());
                            sessions_.erase(it);
                            break;
                        }
                    }
                });
            } else {
                // Linux Shell — 弹出凭据对话框（自动加载已保存凭据）
                QString sshUser, sshPass;
                if (!SshCredsDialog::getCreds(this, peerDeviceId,
                                               sshUser, sshPass)) {
                    SPDLOG_WARN("SSH 登录取消");
                    signaling_->leaveRoom();
                    user_initiated_disconnects_.insert(sidStr);
                    unregisterSessionBridge(sidStr);
                    rc_disconnect(sid);
                    return;
                }
                s.sshUser = sshUser;
                s.sshPassword = sshPass;
                s.sshCredsReady = true;
                SPDLOG_INFO("SSH 凭据已缓存 (等 WebRTC 连接后发送): user={}",
                            sshUser.toStdString());

                // 不在此处创建 TerminalWidget — 等 FrameAuthResult ok 后再创建
            }

            // 控制端：Windows Desktop 延迟 SDP offer 到编解码协商完成后
            // Linux Shell 无需视频协商，立即启动 SDP offer
            if (target == TARGET_LINUX_SHELL) {
                rc_session_start_offer(sid);
                SPDLOG_INFO("作为 Linux 控制端，已发起 SDP offer: sid={}", sidStr);
            } else {
                SPDLOG_INFO("作为 Windows 控制端，等待编解码协商完成后发起 SDP offer");
            }
        }
        // 连接成功 → 缓存 PIN
        if (!currentConnectPin_.isEmpty() && !s.isHost) {
            SecureStore::writeDevicePin(peerDeviceId, currentConnectPin_);
            SPDLOG_INFO("PIN 已缓存: device={}", peerDeviceId.toStdString());
        }
        currentConnectPin_.clear();

        sessions_.push_back(std::move(s));
    } else {
        SPDLOG_ERROR("创建会话失败: {}", ret);
        showConnectionError(QStringLiteral("创建会话失败，错误码: %1").arg(ret));
    }
}

void MainWindow::onSignalingPeerLeft(const QString& peerDeviceId, const QString&) {
    SPDLOG_INFO("对等设备已离开: {}", peerDeviceId.toStdString());
    removeSession(peerDeviceId);
}

void MainWindow::onSignalingSdpReceived(const QString& type, const QString& sdp,
                                        const QString& fromDevice) {
    SPDLOG_INFO("[SDP-RX] Remote SDP received: type={} from={} sdpLen={} sessionCount={}",
                type.toStdString(), fromDevice.toStdString(), sdp.size(), sessions_.size());

    // 当存在多个到同一设备的 session 时, 转发 SDP 给所有匹配的 session。
    // rtc_core 的 setRemoteDescription 包裹在 try-catch 中, 错误 session 会被安全忽略。
    // 优先转发给状态为"等待应答"的 session (最新创建的)。
    bool fed = false;
    for (auto& s : sessions_) {
        if (s.peerDeviceId == fromDevice && !s.sshAuthPassed && type == "sdp_answer") {
            SPDLOG_INFO("[SDP-RX] Feeding SDP to pending session: sid={}", s.sessionId.toStdString());
            rc_session_feed_remote_sdp(s.sessionId.toUtf8().constData(),
                                       sdp.toUtf8().constData(),
                                       type == "sdp_offer" ? 1 : 0);
            fed = true;
        }
    }
    if (fed) return;

    // 回退: 转发给任意匹配的 session
    for (auto& s : sessions_) {
        if (s.peerDeviceId == fromDevice) {
            SPDLOG_INFO("[SDP-RX] Feeding SDP to session: sid={}", s.sessionId.toStdString());
            rc_session_feed_remote_sdp(s.sessionId.toUtf8().constData(),
                                       sdp.toUtf8().constData(),
                                       type == "sdp_offer" ? 1 : 0);
            return;
        }
    }
    SPDLOG_WARN("[SDP-RX] No session found for fromDevice={}, SDP DROPPED", fromDevice.toStdString());
}

void MainWindow::onSignalingIceReceived(const QString& candidate,
                                        const QString& mid,
                                        const QString& fromDevice) {
    SPDLOG_DEBUG("[ICE-RX] Remote ICE: from={} mid='{}'", fromDevice.toStdString(), mid.toStdString());

    // 当存在多个到同一设备的 session 时, 转发 ICE 给所有匹配的 session。
    // ICE candidates 包含 UFrag 属性, 错误 PeerConnection 会自动忽略。
    bool fed = false;
    for (auto& s : sessions_) {
        if (s.peerDeviceId == fromDevice && !s.sshAuthPassed) {
            rc_session_feed_remote_ice(s.sessionId.toUtf8().constData(),
                                       candidate.toUtf8().constData(),
                                       mid.toUtf8().constData());
            fed = true;
        }
    }
    if (fed) return;

    // 回退: 任意匹配 session
    for (auto& s : sessions_) {
        if (s.peerDeviceId == fromDevice) {
            rc_session_feed_remote_ice(s.sessionId.toUtf8().constData(),
                                       candidate.toUtf8().constData(),
                                       mid.toUtf8().constData());
            break;
        }
    }
}

void MainWindow::onCodecCapabilityReceived(const QJsonArray& capabilities,
                                            const QString& fromDevice) {
    auto remoteCaps = CodecCapabilityDetector::fromJson(capabilities);
    SPDLOG_INFO("[Codec] Received capabilities from device={}", fromDevice.toStdString());

    for (auto& s : sessions_) {
        if (s.peerDeviceId != fromDevice) continue;
        if (s.codecNegotiated) continue;  // already negotiated

        std::vector<CapabilityEntry> localCaps;
        if (s.isHost) {
            localCaps = CodecCapabilityDetector::detectEncodingCapabilities();
        } else {
            localCaps = CodecCapabilityDetector::detectDecodingCapabilities();
        }

        s.negotiatedCodec = CodecCapabilityDetector::negotiate(localCaps, remoteCaps);
        s.codecNegotiated = true;

        const char* fmtNames[] = {"H265_HW", "H264_HW"};
        SPDLOG_INFO("[Codec] Negotiated codec for session {}: {}",
                    s.sessionId.toStdString(),
                    fmtNames[static_cast<int>(s.negotiatedCodec)]);

        if (!s.isHost && s.targetType == static_cast<int>(TARGET_WINDOWS_DESKTOP)) {
            // Guest: init decoder with negotiated format, then start SDP offer
            auto* view = qobject_cast<RemoteViewWidget*>(s.widget);
            if (view) {
                view->initDecoder(s.negotiatedCodec);
            }
            auto sidUtf8 = s.sessionId.toUtf8();
            rc_session_start_offer(sidUtf8.constData());
            SPDLOG_INFO("作为控制端，协商完成后发起 SDP offer: sid={}",
                        s.sessionId.toStdString());
        }
        // Host: nothing extra — onRTCConnected will use s.negotiatedCodec

        return;
    }
}

void MainWindow::showConnectionError(const QString& message) {
    QMessageBox::warning(this, QStringLiteral("连接失败"), message);
}

void MainWindow::startReconnect() {
    server_online_ = false;
    if (server_status_label_) {
        server_status_label_->setText(QString::fromUtf8("未登录"));
        server_status_label_->setStyleSheet(QStringLiteral(
            "color: red; font-weight: bold; font-size: %1px; background: transparent;"
        ).arg(Theme::FontSizeBody));
    }
    if (reconnect_timer_ && !reconnect_timer_->isActive()) {
        reconnect_timer_->start();
        SPDLOG_INFO("服务器重连定时器已启动 (每5秒)");
    }
}

void MainWindow::stopReconnect() {
    server_online_ = true;
    if (reconnect_timer_) {
        reconnect_timer_->stop();
    }
    if (server_status_label_) {
        server_status_label_->setText(QString::fromUtf8("在线"));
        server_status_label_->setStyleSheet(QStringLiteral(
            "color: green; font-weight: bold; font-size: %1px; background: transparent;"
        ).arg(Theme::FontSizeBody));
    }
}

void MainWindow::onSignalingError(int code, const QString& message) {
    SPDLOG_ERROR("信令错误 [{}]: {}", code, message.toStdString());

    // --- Tier 1: 认证级错误 — 需要断开 WS，重新认证 ---
    if (code == -5001) {
        SPDLOG_WARN("JWT 已过期，尝试使用 Refresh Token 刷新...");

        // 停止重连定时器（refresh 期间不自动重连）
        stopReconnect();

        // 断开当前信令连接
        if (signaling_) {
            signaling_->disconnect();
        }

        // 一次性连接 refresh 结果
        auto connOk = std::make_shared<QMetaObject::Connection>();
        auto connFail = std::make_shared<QMetaObject::Connection>();

        *connOk = connect(http_.get(), &HttpClient::tokenRefreshSuccess, this,
            [this, connOk, connFail](const QString& newToken, const QString&) {
                QObject::disconnect(*connOk);
                QObject::disconnect(*connFail);
                jwtToken_ = newToken;
                signaling_->setToken(jwtToken_);
                SPDLOG_INFO("Token 刷新成功，重新连接信令服务器...");
                connectSignaling();
            });

        *connFail = connect(http_.get(), &HttpClient::authExpired, this,
            [this, connOk, connFail]() {
                QObject::disconnect(*connOk);
                QObject::disconnect(*connFail);
                SPDLOG_WARN("Token 刷新失败，返回登录页");
                SecureStore::deleteAllTokens();
                rc_shutdown();
                close();
                QApplication::exit(42);
            });

        http_->refreshAccessToken();
        return;
    }

    // --- Tier 2: 业务级错误 — 通知用户，WS 保持 ---
    if (code == -2001) {
        SPDLOG_WARN("目标设备不在线或房间已失效 [-2001]: {}", message.toStdString());
        QMessageBox::warning(this, "连接失败",
            QString::fromUtf8("目标设备不在线或房间已失效。\n请确认设备在线后重试。"));
        return;
    }

    if (code == -2003) {
        SPDLOG_WARN("PIN 码错误 [-2003]，清除缓存");
        QString attemptedDevice = recent_combo_->currentText().trimmed();
        if (!attemptedDevice.isEmpty()) {
            SecureStore::deleteDevicePin(attemptedDevice);
        }
        QMessageBox::warning(this, "连接失败",
            QString::fromUtf8("对方设备密码不正确，已清除保存的密码。\n请确认密码后重新输入。"));
        return;
    }

    // --- Tier 3: 网络级错误 — 启动自动重连 ---
    // 注意：连接被拒绝等错误发生在 socket 从未进入 ConnectedState 时，
    // QTcpSocket::disconnected 信号可能不会触发，导致 onSignalingDisconnected
    // 中的 startReconnect() 被跳过。因此在此处显式启动重连定时器。
    if (code == -1) {
        SPDLOG_WARN("网络错误 [-1]: {}", message.toStdString());
        startReconnect();
        return;
    }

    // --- 真实服务器异常（极少）---
    SPDLOG_WARN("信令错误 [{}]: {} (服务器异常，不弹窗，启动自动重连)", code, message.toStdString());
    startReconnect();
}
