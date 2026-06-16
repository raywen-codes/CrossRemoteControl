#include "main_window.h"
#include "remote_view_widget.h"
#include "terminal_widget.h"
#include "remote_terminal_widget.h"
#include "remote_session_panel.h"
#include "ssh_creds_dialog.h"
#include <spdlog/spdlog.h>
#include "../common/logger.h"
#include "../controlled/signaling_client.h"
#include "rtc_core_api.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QPushButton>
#include <QMetaObject>
#include <QWidget>
#include <mutex>
#include <unordered_map>
#include <vector>

using namespace crc::shell;

// ── 输入事件协议（控制通道 role=1）─────────────────────
// x, y 使用归一化坐标 [0.0, 1.0]
#pragma pack(push, 1)
struct RCMouseEvent {
    uint8_t type;      // 0=down, 1=up, 2=move, 3=wheel
    uint8_t button;    // 0=left, 1=middle, 2=right
    float norm_x;      // 归一化 [0.0, 1.0]
    float norm_y;      // 归一化 [0.0, 1.0]
    int32_t wheel_delta;
};

struct RCKeyEvent {
    uint8_t action;    // 0=down, 1=up
    uint32_t key_code;
    uint8_t modifiers; // bit0=ctrl, bit1=alt, bit2=shift, bit3=meta
};
#pragma pack(pop)

// External references (defined in main_window.cpp)
extern MainWindow* g_mainWindowInstance;
void registerSessionBridge(const std::string& sid, SignalingClient* client);
void unregisterSessionBridge(const std::string& sid);
SignalingClient* findSignalingClient(const std::string& sid);

// ---- Callbacks invoked from rtc_core worker threads ----
// (non-static: referenced from main_window_signaling.cpp)

void onSessionSdpCallback(const char* sid, const char* sdp, int is_offer) {
    SPDLOG_INFO("[SDP-CB] Local SDP generated: sid={} is_offer={} sdpLen={}", sid, is_offer, sdp ? strlen(sdp) : 0);
    auto* client = findSignalingClient(sid);
    if (!client) {
        SPDLOG_WARN("[SDP-CB] No signaling client for sid={}, SDP DROPPED", sid);
        return;
    }
    std::string sidStr(sid), sdpStr(sdp);
    bool offer = is_offer != 0;
    QMetaObject::invokeMethod(client, [client, sidStr, sdpStr, offer]() {
        QString roomId = client->currentRoomId();
        SPDLOG_INFO("[SDP-CB] Sending SDP: sid={} roomId='{}' is_offer={} sdpLen={}",
                    sidStr, roomId.toStdString(), offer, sdpStr.size());
        if (!roomId.isEmpty()) {
            client->sendSdp(offer ? "sdp_offer" : "sdp_answer",
                            QString::fromStdString(sdpStr), roomId);
        } else {
            SPDLOG_ERROR("[SDP-CB] roomId is EMPTY, SDP DROPPED: sid={}", sidStr);
        }
    }, Qt::QueuedConnection);
}
void onSessionIceCallback(const char* sid, const char* candidate, const char* mid) {
    auto* client = findSignalingClient(sid);
    if (client) {
        std::string candStr(candidate), midStr(mid ? mid : "");
        SPDLOG_DEBUG("[ICE-CB] Local ICE: sid={} mid='{}'", sid, midStr);
        QMetaObject::invokeMethod(client, [client, candStr, midStr]() {
            QString roomId = client->currentRoomId();
            if (!roomId.isEmpty()) {
                client->sendIce(QString::fromStdString(candStr),
                                QString::fromStdString(midStr), roomId);
            } else {
                SPDLOG_WARN("[ICE-CB] roomId is EMPTY, ICE DROPPED: sid={}", candStr.substr(0, 40));
            }
        }, Qt::QueuedConnection);
    } else {
        SPDLOG_WARN("[ICE-CB] No signaling client for sid={}, ICE DROPPED", sid);
    }
}

// ============================================================================
// RTCCallbacks registration
// ============================================================================

void MainWindow::setupRTCCallbacks() {
    g_mainWindowInstance = this;

    static RTCCallbacks cbs = {};
    cbs.on_connected = [](const char* sid, TargetType type, const ConnectionInfo* /*info*/) {
        SPDLOG_INFO("RTC session connected: sid={} type={}", sid, static_cast<int>(type));
        if (g_mainWindowInstance) {
            QString sidStr(sid);
            QMetaObject::invokeMethod(g_mainWindowInstance, [sidStr, type]() {
                if (g_mainWindowInstance)
                    g_mainWindowInstance->onRTCConnected(sidStr, type);
            }, Qt::QueuedConnection);
        }
    };
    cbs.on_disconnected = [](const char* sid, int reason) {
        SPDLOG_WARN("RTC session disconnected: sid={} reason={}", sid, reason);
        if (g_mainWindowInstance) {
            std::string sidStr(sid);
            QMetaObject::invokeMethod(g_mainWindowInstance, [sidStr, reason]() {
                if (!g_mainWindowInstance) return;
                auto it = g_mainWindowInstance->user_initiated_disconnects_.find(sidStr);
                if (it != g_mainWindowInstance->user_initiated_disconnects_.end()) {
                    g_mainWindowInstance->user_initiated_disconnects_.erase(it);
                    return;
                }
                // 被控端（Host）断连不弹窗，仅更新 RemoteSessionPanel
                // 对端退出会先收到 peer_left 信令，这里只做静默清理
                bool isHost = false;
                for (auto& s : g_mainWindowInstance->sessions_) {
                    if (s.sessionId.toStdString() == sidStr) {
                        isHost = s.isHost;
                        break;
                    }
                }
                if (isHost) {
                    SPDLOG_INFO("[Host] RTC 会话断开 (静默清理): sid={}", sidStr);
                } else {
                    // Guest 侧：弹窗提示后，从 sessions_ 中清理残留条目
                    // 防止下次连接时因去重逻辑（onSignalingPeerJoined）而跳过创建新会话
                    for (auto it = g_mainWindowInstance->sessions_.begin();
                         it != g_mainWindowInstance->sessions_.end(); ++it) {
                        if (it->sessionId.toStdString() == sidStr) {
                            SPDLOG_INFO("[Guest] 清理断连会话: sid={}", sidStr);
                            if (it->widget) {
                                it->widget->deleteLater();
                                it->widget = nullptr;
                            }
                            unregisterSessionBridge(sidStr);
                            g_mainWindowInstance->sessions_.erase(it);
                            break;
                        }
                    }
                    g_mainWindowInstance->showConnectionError(
                        QStringLiteral("远程连接已断开\n会话: %1\n原因码: %2")
                            .arg(QString::fromStdString(sidStr))
                            .arg(reason));
                }
            }, Qt::QueuedConnection);
        }
    };
    cbs.on_data = [](const char* sid, int channel_role, const uint8_t* data, size_t len) {
        if (g_mainWindowInstance) {
            std::vector<uint8_t> buf(data, data + len);
            QString sidStr(sid);
            QMetaObject::invokeMethod(g_mainWindowInstance, [sidStr, channel_role, buf = std::move(buf)]() {
                if (g_mainWindowInstance)
                    g_mainWindowInstance->onRTCData(sidStr, channel_role, buf.data(), buf.size());
            }, Qt::QueuedConnection);
        }
    };
    cbs.on_error = [](int code, const char* msg) {
        SPDLOG_ERROR("RTC error [{}]: {}", code, msg ? msg : "");
        if (g_mainWindowInstance) {
            QString errMsg = QString::fromUtf8(msg ? msg : "");
            QMetaObject::invokeMethod(g_mainWindowInstance, [code, errMsg]() {
                if (g_mainWindowInstance)
                    g_mainWindowInstance->showConnectionError(
                        QStringLiteral("RTC 错误 [%1]: %2").arg(code).arg(errMsg));
            }, Qt::QueuedConnection);
        }
    };
    rc_register_callbacks(&cbs);
}

void MainWindow::onRTCConnected(const QString& sessionId, TargetType type) {
    for (auto& s : sessions_) {
        if (s.sessionId != sessionId) continue;

        // Linux Shell 控制端：DataChannel 就绪后发送 SSH 凭据
        if (!s.isHost && s.sshCredsReady) {
            auto frame = encodeAuthCreds(s.sshUser.toStdString(), s.sshPassword.toStdString());
            auto sidUtf8 = sessionId.toUtf8();
            rc_session_send(sidUtf8.constData(), 3, frame.data(), frame.size());
            s.sshCredsReady = false; // 只发一次
            SPDLOG_INFO("SSH 凭据已发送 (RTC connected): user={}", s.sshUser.toStdString());
        }

        if (s.isHost) {
            SPDLOG_INFO("被控端 RTC 已连接，启动画面捕获+编码管线...");

            // 创建管线组件
            s.injector = std::make_unique<InputInjector>();
            s.capture  = std::make_unique<ScreenCapture>();
            s.encoder  = std::make_unique<VideoEncoder>();

            // 启动屏幕捕获（DXGI Desktop Duplication, 30fps）
            if (!s.capture->start(0, 30)) {
                SPDLOG_ERROR("屏幕捕获启动失败");
                return;
            }

            // 记录屏幕分辨率（用于归一化坐标反算）
            auto capSize = s.capture->getSize();
            s.screenWidth = capSize.first;
            s.screenHeight = capSize.second;
            SPDLOG_INFO("被控端屏幕分辨率: {}x{}", s.screenWidth, s.screenHeight);

            // 捕获原始指针（生命周期由 ActiveSession 保证）
            auto* cap = s.capture.get();
            auto* enc = s.encoder.get();
            auto* encInited = &s.encoderInited;  // per-session 初始化标志
            auto negotiatedCodec = s.negotiatedCodec;  // 协商后的编解码格式
            auto sid  = sessionId.toStdString();

            // 编码回调：编码数据 → RTC 视频通道 (role=0) 发送
            enc->setOnEncoded([sid](const uint8_t* data, size_t len,
                                     bool is_keyframe, int64_t pts) {
                if (is_keyframe) {
                    SPDLOG_DEBUG("[Host] Sending KEYFRAME: sid={} len={} pts={}",
                                 sid, len, pts);
                } else {
                    SPDLOG_TRACE("[Host] Sending video frame: sid={} len={} pts={}",
                                 sid, len, pts);
                }
                int ret = rc_session_send(sid.c_str(), 0, data, len);
                if (ret != 0) {
                    SPDLOG_WARN("[Host] rc_session_send returned {}: sid={} len={}",
                                ret, sid, len);
                }
            });

            // 帧回调：捕获帧 → 编码（在 capture 线程中调用）
            cap->setOnFrame([cap, enc, encInited, negotiatedCodec](const CapturedFrame& frame) {
                if (!frame.texture) return;

                // 首帧到达时根据实际分辨率初始化编码器
                if (!*encInited) {
                    *encInited = true;
                    // Cap resolution to 1080p for manageable frame sizes
                    int encW = frame.width, encH = frame.height;
                    const int kMaxDim = 1920;
                    if (encW > kMaxDim) {
                        encH = encH * kMaxDim / encW;
                        encW = kMaxDim;
                    }
                    // 将抓屏的 D3D11 设备传给编码器，确保 FFmpeg 与抓屏共用
                    // 同一设备，避免 D3D11 纹理跨设备访问失败 (EINVAL)
                    ComPtr<ID3D11Device> captureDevice;
                    frame.texture->GetDevice(&captureDevice);
                    if (!enc->init(encW, encH, 30, 2000, negotiatedCodec, captureDevice.Get())) {
                        SPDLOG_ERROR("编码器初始化失败，停止编码管线");
                        QMetaObject::invokeMethod(g_mainWindowInstance, []() {
                            QMessageBox::warning(g_mainWindowInstance,
                                QStringLiteral("编码错误"),
                                QStringLiteral("视频编码器初始化失败。\n\n"
                                    "硬件编码不可用，且软件回退方案也未能启动。\n"
                                    "请检查显卡驱动是否正常，或尝试重启应用。"));
                        }, Qt::QueuedConnection);
                        return;
                    }
                    SPDLOG_INFO("编码器已初始化: {}x{} @30fps 2Mbps (capture={}x{})",
                                encW, encH, frame.width, frame.height);
                }
                enc->encodeFrame(frame.texture.Get(), frame.timestamp_us);
            });

            SPDLOG_INFO("被控端管线已启动: 抓屏→编码→RTC发送");
        } else {
            // 控制端：RTC 已连接，通知 RemoteViewWidget 可以发送控制数据
            auto* view = qobject_cast<RemoteViewWidget*>(s.widget);
            if (view) {
                view->setSessionReady(true);
                SPDLOG_INFO("控制端会话就绪, 输入事件已启用: sid={}",
                            sessionId.toStdString());
            }
        }
        return;
    }
}

void MainWindow::onRTCData(const QString& sessionId, int channelRole, const uint8_t* data, size_t len) {
    // trace for high-frequency video, debug for others
    if (channelRole == 0) {
        SPDLOG_TRACE("[App] onRTCData video: sid={} len={}", sessionId.toStdString(), len);
    } else {
        SPDLOG_TRACE("[App] onRTCData: sid={} channel={} len={}", sessionId.toStdString(), channelRole, len);
    }

    for (auto& s : sessions_) {
        if (s.sessionId == sessionId) {
            switch (channelRole) {
                case 0: { // Video → RemoteViewWidget (guest 端解码显示)
                    auto* view = qobject_cast<RemoteViewWidget*>(s.widget);
                    if (view) {
                        view->onVideoData(data, len);
                    } else {
                        SPDLOG_WARN("[App] onRTCData video: no RemoteViewWidget for sid={}",
                                    sessionId.toStdString());
                    }
                    return;
                }
                case 1: { // Control → InputInjector (host 端注入输入事件)
                    if (s.isHost && s.injector) {
                        if (len == sizeof(RCMouseEvent)) {
                            auto* me = reinterpret_cast<const RCMouseEvent*>(data);
                            // 将归一化坐标 [0,1] 反算为屏幕像素坐标
                            int sx = static_cast<int>(std::round(me->norm_x * s.screenWidth));
                            int sy = static_cast<int>(std::round(me->norm_y * s.screenHeight));
                            // 钳制到屏幕范围内
                            sx = (std::max)(0, (std::min)(sx, s.screenWidth - 1));
                            sy = (std::max)(0, (std::min)(sy, s.screenHeight - 1));

                            switch (me->type) {
                                case 0: s.injector->injectMouseButton(me->button, true); break;
                                case 1: s.injector->injectMouseButton(me->button, false); break;
                                case 2: s.injector->injectMouseMove(sx, sy); break;
                                case 3: s.injector->injectMouseWheel(me->wheel_delta); break;
                            }
                        } else if (len == sizeof(RCKeyEvent)) {
                            auto* ke = reinterpret_cast<const RCKeyEvent*>(data);
                            if (ke->action == 0)
                                s.injector->injectKeyDown(static_cast<int>(ke->key_code));
                            else
                                s.injector->injectKeyUp(static_cast<int>(ke->key_code));
                        }
                    }
                    return;
                }
                case 2: // File (TODO: route to FileTransfer)
                    return;
                case 3: { // Shell → 解析 v2 Frame 并路由
                    auto frame = crc::shell::parse(data, len);
                    if (!frame) return;

                    // ── AUTH_RESULT（session 级，term_id=0xFFFF）──
                    if (frame->type == kTypeAuthResult) {
                        auto r = parseAuthResult(*frame);
                        if (r.ok) {
                            SPDLOG_INFO("SSH auth passed for sid={}",
                                        sessionId.toStdString());
                            s.sshAuthPassed = true;

                            // 创建 RemoteTerminalWidget 容器弹窗
                            auto* remoteTerm = new RemoteTerminalWidget(s.sessionId, nullptr);
                            remoteTerm->setWindowTitle(
                                QString::fromUtf8("远程终端 - %1").arg(s.peerDeviceId));
                            remoteTerm->setWindowIcon(QIcon(":/icons/terminal.svg"));
                            remoteTerm->setWindowFlags(
                                Qt::Window | Qt::WindowMinMaxButtonsHint |
                                Qt::WindowCloseButtonHint | Qt::CustomizeWindowHint |
                                Qt::WindowTitleHint | Qt::WindowSystemMenuHint);
                            remoteTerm->resize(800, 500);
                            remoteTerm->setMinimumSize(400, 250);
                            remoteTerm->setAttribute(Qt::WA_DeleteOnClose, false);

                            // 设置 frame_sender → 所有 TerminalWidget 共享
                            remoteTerm->setFrameSender(
                                [sid = s.sessionId](const uint8_t* f, size_t fLen) {
                                    rc_session_send(sid.toUtf8().constData(), 3, f, fLen);
                                });

                            // 所有标签页关闭后断开 RTC 连接
                            connect(remoteTerm, &RemoteTerminalWidget::lastTabClosed,
                                    this, [this, remoteTerm, sid = s.sessionId]() {
                                SPDLOG_INFO("所有终端标签页已关闭: sid={}",
                                            sid.toStdString());
                                for (auto iter = sessions_.begin();
                                     iter != sessions_.end(); ++iter) {
                                    if (iter->sessionId == sid) {
                                        signaling_->leaveRoom();
                                        user_initiated_disconnects_.insert(
                                            sid.toStdString());
                                        unregisterSessionBridge(sid.toStdString());
                                        rc_disconnect(sid.toUtf8().constData());
                                        sessions_.erase(iter);
                                        break;
                                    }
                                }
                                // 延迟删除窗口本体（当前正在 closeEvent 中，不能直接 delete）
                                remoteTerm->deleteLater();
                            });

                            remoteTerm->show();
                            s.widget = remoteTerm;
                            s.tabIndex = -1;

                            // 发送 TERM_OPEN 创建第一个终端
                            auto frm = encodeTermOpen(80, 24);
                            rc_session_send(sessionId.toUtf8().constData(), 3, frm.data(), frm.size());
                            SPDLOG_INFO("已发送 TERM_OPEN: cols=80 rows=24");
                        } else {
                            // 认证失败 → 弹出重试对话框
                            QString err = QString::fromStdString(r.error);
                            if (err.isEmpty()) err = QString::fromUtf8("SSH 认证失败");
                            SPDLOG_WARN("SSH auth failed for sid={}: {}",
                                         sessionId.toStdString(), err.toStdString());

                            QString newUser, newPass;
                            if (SshCredsDialog::getCreds(this, s.peerDeviceId,
                                                          newUser, newPass, err)) {
                                s.sshUser = newUser;
                                s.sshPassword = newPass;

                                auto reFrm = encodeAuthCreds(newUser.toStdString(), newPass.toStdString());
                                rc_session_send(sessionId.toUtf8().constData(), 3, reFrm.data(), reFrm.size());
                                SPDLOG_INFO("SSH 凭据已重新发送: user={}", newUser.toStdString());
                            } else {
                                SPDLOG_INFO("SSH 重试取消, 断开: sid={}", sessionId.toStdString());
                                signaling_->leaveRoom();
                                user_initiated_disconnects_.insert(sessionId.toStdString());
                                unregisterSessionBridge(sessionId.toStdString());
                                rc_disconnect(sessionId.toUtf8().constData());
                            }
                        }
                        return;
                    }

                    // ── PING → PONG ──
                    if (frame->type == kTypePing) {
                        auto pong = encodePong();
                        rc_session_send(sessionId.toUtf8().constData(), 3, pong.data(), pong.size());
                        return;
                    }

                    // ── TERM_OPENED → 添加到 RemoteTerminalWidget 容器 ──
                    if (frame->type == kTypeTermOpened) {
                        auto opened = parseTermOpened(*frame);
                        SPDLOG_INFO("TERM_OPENED: term_id={} cols={} rows={}",
                                    opened.term_id, opened.cols, opened.rows);

                        auto* remoteTerm = qobject_cast<RemoteTerminalWidget*>(s.widget);
                        if (remoteTerm) {
                            remoteTerm->addTerminal(opened.term_id, opened.cols, opened.rows);
                        } else {
                            SPDLOG_WARN("TERM_OPENED but widget is not RemoteTerminalWidget");
                        }
                        return;
                    }

                    // ── TERM_CLOSED → 路由到 RemoteTerminalWidget 处理 ──
                    if (frame->type == kTypeTermClosed) {
                        SPDLOG_INFO("TERM_CLOSED: term_id={}", frame->term_id);
                        // 交由 RemoteTerminalWidget::onShellFrame 移除对应标签页
                    }

                    // 非以上帧 → 认证通过后才路由到终端 Widget
                    if (!s.sshAuthPassed) return;

                    // 优先路由到 RemoteTerminalWidget（多终端容器），其次 TerminalWidget
                    auto* remoteTerm = qobject_cast<RemoteTerminalWidget*>(s.widget);
                    if (remoteTerm) {
                        remoteTerm->onShellFrame(*frame);
                    } else {
                        auto* term = qobject_cast<TerminalWidget*>(s.widget);
                        if (term) term->onShellFrame(*frame);
                    }
                    return;
                }
            }
            return;
        }
    }
    static bool warned = false;
    if (!warned) {
        SPDLOG_WARN("[App] onRTCData: no session found for sid={} (will suppress future warnings)",
                    sessionId.toStdString());
        warned = true;
    }
}

// ============================================================================
// Session Management
// ============================================================================

void MainWindow::createTerminalTab(const QString& sessionId) {
    auto* term = new TerminalWidget(sessionId);
    addSessionSidebarTab(sessionId, QIcon(":/icons/terminal.svg"), "远程终端", term);
    int idx = tab_stack_->count() - 1;
    tab_stack_->setCurrentIndex(idx);

    for (auto& s : sessions_) {
        if (s.sessionId == sessionId) {
            s.widget = term;
            s.tabIndex = idx;
            break;
        }
    }
}

void MainWindow::removeSession(const QString& peerDeviceId) {
    for (auto it = sessions_.begin(); it != sessions_.end(); ++it) {
        if (it->peerDeviceId == peerDeviceId) {
            QString sid = it->sessionId;

            // 停止被控端管线（先停捕获，再释放编码器，最后断开 RTC）
            if (it->isHost) {
                if (it->capture) {
                    it->capture->stop();   // 停止抓屏线程
                    it->capture.reset();   // 销毁 ScreenCapture
                }
                if (it->encoder) {
                    it->encoder.reset();   // 销毁 VideoEncoder（刷新编码器缓冲）
                }
                SPDLOG_INFO("被控端管线已关闭: sid={}", sid.toStdString());

                // 从远程会话浮窗移除
                if (remote_panel_) {
                    remote_panel_->removeConnection(sid);
                }
            } else {
                // 控制端：关闭弹窗（RemoteViewWidget 或 RemoteTerminalWidget）
                if (it->tabIndex == -1 && it->widget) {
                    auto* view = qobject_cast<RemoteViewWidget*>(it->widget);
                    auto* term = qobject_cast<RemoteTerminalWidget*>(it->widget);
                    if (view) {
                        view->deleteLater();
                    } else if (term) {
                        term->deleteLater();
                    } else {
                        // 兜底：其他独立弹窗控件
                        it->widget->deleteLater();
                    }
                }
            }

            unregisterSessionBridge(sid.toStdString());
            user_initiated_disconnects_.insert(sid.toStdString());
            rc_disconnect(sid.toUtf8().constData());

            // 如果是在 sidebar 中的会话（terminal），移除 sidebar 行
            if (it->tabIndex >= 0) {
                for (int i = 0; i < sidebar_layout_->count(); ++i) {
                    auto* item = sidebar_layout_->itemAt(i);
                    if (item && item->widget()) {
                        auto* w = item->widget();
                        if (w->property("sessionId").toString() == sid) {
                            int stackIdx = w->property("stackIndex").toInt();
                            QWidget* page = tab_stack_->widget(stackIdx);
                            tab_stack_->removeWidget(page);
                            if (page) page->deleteLater();
                            sidebar_layout_->removeWidget(w);
                            w->deleteLater();
                            break;
                        }
                    }
                }
            }

            sessions_.erase(it);

            // 切回导航页
            tab_stack_->setCurrentIndex(0);
            if (nav_group_->button(0)) nav_group_->button(0)->setChecked(true);
            return;
        }
    }
}

// ============================================================================
// Stats Reporting Timer — periodic relay/traffic update to server
// ============================================================================

void MainWindow::onStatsTimer() {
    if (!signaling_ || !signaling_->isConnected()) return;
    if (sessions_.empty()) return;

    for (auto& s : sessions_) {
        ConnectionInfo info = {};
        auto sidUtf8 = s.sessionId.toUtf8();
        if (rc_get_connection_info(sidUtf8.constData(), &info) != 0) continue;

        signaling_->sendStats(localDeviceId_, s.peerDeviceId,
                              info.is_p2p == 0,
                              info.bytes_sent, info.bytes_recv);
    }
}

// ============================================================================
// Duplicate connection prevention — activate existing session window
// ============================================================================

bool MainWindow::activateExistingSession(const QString& peerDeviceId) {
    for (auto& s : sessions_) {
        if (s.peerDeviceId != peerDeviceId) continue;
        if (s.isHost) continue;  // 被控端 session 没有可视窗口

        // 情况 1: 独立的 RemoteTerminalWidget 弹窗
        if (s.tabIndex == -1 && s.widget) {
            auto* remoteTerm = qobject_cast<RemoteTerminalWidget*>(s.widget);
            if (remoteTerm) {
                SPDLOG_INFO("已有活跃终端窗口: device={} session={}, 置前",
                            peerDeviceId.toStdString(), s.sessionId.toStdString());
                remoteTerm->bringToFront();
                return true;
            }
            auto* remoteView = qobject_cast<RemoteViewWidget*>(s.widget);
            if (remoteView) {
                SPDLOG_INFO("已有活跃远程桌面窗口: device={} session={}, 置前",
                            peerDeviceId.toStdString(), s.sessionId.toStdString());
                remoteView->showNormal();
                remoteView->activateWindow();
                remoteView->raise();
                return true;
            }
        }

        // 情况 2: Sidebar 标签页中的 TerminalWidget
        if (s.tabIndex >= 0 && s.widget) {
            SPDLOG_INFO("已有活跃终端标签页: device={} session={}, 切换到对应标签",
                        peerDeviceId.toStdString(), s.sessionId.toStdString());
            tab_stack_->setCurrentIndex(s.tabIndex);
            // 更新 sidebar 按钮选中状态
            for (int i = 0; i < sidebar_layout_->count(); ++i) {
                auto* item = sidebar_layout_->itemAt(i);
                if (item && item->widget()) {
                    auto* w = item->widget();
                    if (w->property("sessionId").toString() == s.sessionId) {
                        // 找到 row widget，定位其中的 nav 按钮
                        auto* btn = w->findChild<QPushButton*>();
                        if (btn && btn->isCheckable()) {
                            btn->setChecked(true);
                        }
                        break;
                    }
                }
            }
            return true;
        }
    }
    return false;
}
