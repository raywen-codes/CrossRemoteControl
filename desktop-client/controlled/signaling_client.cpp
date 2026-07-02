#include "signaling_client.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QUrl>
#include <spdlog/spdlog.h>

// ---- Minimal WebSocket over QTcpSocket ----

SignalingClient::SignalingClient(QObject* parent) : QObject(parent) {
    connect(&socket_, &QTcpSocket::connected, this, &SignalingClient::onConnected);
    connect(&socket_, &QTcpSocket::disconnected, this, &SignalingClient::onDisconnected);
    connect(&socket_, &QTcpSocket::readyRead, this, &SignalingClient::onReadyRead);
    connect(&socket_, &QTcpSocket::errorOccurred, this, &SignalingClient::onError);

    pingTimer_.setInterval(25000);
    connect(&pingTimer_, &QTimer::timeout, this, &SignalingClient::onPingTimer);
}

SignalingClient::~SignalingClient() {
    disconnect();
}

void SignalingClient::connectToServer(const QString& url, const QString& deviceId) {
    resetState(true);

    url_ = url;
    deviceId_ = deviceId;

    QUrl parsed(url);
    host_ = parsed.host();
    port_ = parsed.port(3000);
    QString path = parsed.path().isEmpty() ? "/ws" : parsed.path();

    QByteArray key;
    key.resize(16);
    for (int i = 0; i < 16; i++) {
        key[i] = static_cast<char>(QRandomGenerator::global()->bounded(256));
    }
    QString wsKey = QString::fromLatin1(key.toBase64());

    socket_.connectToHost(host_, port_);

    // We'll send the handshake after the socket connects
    // Store the handshake data for onConnected
    QByteArray handshake = QString(
        "GET %1 HTTP/1.1\r\n"
        "Host: %2:%3\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: %4\r\n"
        "Sec-WebSocket-Version: 13\r\n"
        "\r\n"
    ).arg(path).arg(host_).arg(port_).arg(wsKey).toUtf8();

    // Write it immediately — QTcpSocket buffers
    socket_.write(handshake);
}

void SignalingClient::disconnect() {
    resetState(false);
    socket_.disconnectFromHost();
}

void SignalingClient::resetState(bool abortSocket) {
    if (abortSocket && socket_.state() != QAbstractSocket::UnconnectedState) {
        socket_.abort();
    }
    pingTimer_.stop();
    connected_ = false;
    registered_ = false;
    currentRoomId_.clear();
    wsBuffer_.clear();
    wsPayload_.clear();
    wsState_ = WsHeader;
}

void SignalingClient::onConnected() {
    // Handshake already written in connectToServer
}

void SignalingClient::onDisconnected() {
    SPDLOG_WARN("[WS] Socket disconnected, error='{}', wasConnected={}, wasRegistered={}",
                socket_.errorString().toStdString(), connected_, registered_);
    connected_ = false;
    registered_ = false;
    pingTimer_.stop();
    emit disconnected();
}

void SignalingClient::onError(QAbstractSocket::SocketError err) {
    SPDLOG_ERROR("[WS] Socket error code={}, msg='{}'",
                 static_cast<int>(err), socket_.errorString().toStdString());
    connected_ = false;
    emit errorOccurred(-1, socket_.errorString());
}

void SignalingClient::onReadyRead() {
    QByteArray data = socket_.readAll();

    // If not yet upgraded, check for HTTP 101 response
    if (!connected_) {
        if (data.contains("101 Switching Protocols")) {
            connected_ = true;

            // 找到 HTTP 头结束位置 \r\n\r\n，之后的数据（若有）属于 WebSocket 帧
            int headerEnd = data.indexOf("\r\n\r\n");
            QByteArray remaining;
            if (headerEnd >= 0) {
                remaining = data.mid(headerEnd + 4); // 跳过 \r\n\r\n
                SPDLOG_DEBUG("[WS] HTTP upgrade OK, {} bytes after headers", remaining.size());
            } else {
                SPDLOG_WARN("[WS] HTTP 101 found but no header terminator, data may be truncated");
            }

            wsBuffer_ = remaining;
            wsPayload_.clear();
            wsState_ = WsHeader;
            pingTimer_.start();

            // Register device（携带 JWT token + PIN 用于服务端认证和自动创建 room）
            QJsonObject msg;
            msg["type"] = "register";
            QJsonObject payload;
            payload["device_id"] = deviceId_;
            if (!token_.isEmpty()) {
                payload["token"] = token_;
            }
            if (!devicePin_.isEmpty()) {
                payload["pin"] = devicePin_;
            }
            msg["payload"] = payload;
            sendJson(msg);
            emit connected();

            // 如果 HTTP 响应后紧跟 WebSocket 帧，立即解析
            if (!wsBuffer_.isEmpty()) {
                parseWsFrame();
            }
        } else if (data.contains("HTTP/")) {
            SPDLOG_ERROR("[WS] HTTP handshake failed: {}",
                         QString::fromUtf8(data.left(200)).toStdString());
            emit errorOccurred(-2, "WebSocket handshake failed");
            socket_.disconnectFromHost();
        } else {
            // 还没收到完整的 HTTP 响应行，缓存等待
            SPDLOG_DEBUG("[WS] Waiting for HTTP response, got {} bytes: {}",
                         data.size(),
                         QString::fromUtf8(data.left(100)).toStdString());
        }
        return;
    }

    // Parse WebSocket frames
    wsBuffer_.append(data);
    parseWsFrame();
}

void SignalingClient::parseWsFrame() {
    while (wsBuffer_.size() >= 2) {
        if (wsState_ == WsHeader) {
            const uint8_t* p = reinterpret_cast<const uint8_t*>(wsBuffer_.constData());
            uint8_t opcode = p[0] & 0x0F;
            bool masked = (p[1] & 0x80) != 0;
            uint64_t len = p[1] & 0x7F;

            int headerSize = 2;
            if (len == 126) {
                if (wsBuffer_.size() < 4) return;
                len = (static_cast<uint16_t>(p[2]) << 8) | p[3];
                headerSize = 4;
            } else if (len == 127) {
                if (wsBuffer_.size() < 10) return;
                len = 0;
                for (int i = 0; i < 8; i++)
                    len = (len << 8) | p[2 + i];
                headerSize = 10;
            }

            if (masked) {
                wsMask_[0] = p[headerSize];
                wsMask_[1] = p[headerSize + 1];
                wsMask_[2] = p[headerSize + 2];
                wsMask_[3] = p[headerSize + 3];
                headerSize += 4;
            } else {
                // 服务端→客户端帧不 mask，重置避免残留污染
                wsMask_[0] = wsMask_[1] = wsMask_[2] = wsMask_[3] = 0;
            }

            wsPayloadLen_ = static_cast<int>(len);
            wsMaskIndex_ = 0;
            wsPayload_.clear();
            wsPayload_.reserve(wsPayloadLen_);

            wsBuffer_.remove(0, headerSize);
            wsState_ = WsPayload;

            if (opcode == 0x08) { // Close
                // RFC 6455: Close 帧前 2 字节为状态码（大端）
                uint16_t closeCode = 0;
                if (wsPayloadLen_ >= 2 && wsBuffer_.size() >= 2) {
                    const uint8_t* cp = reinterpret_cast<const uint8_t*>(wsBuffer_.constData());
                    closeCode = (static_cast<uint16_t>(cp[0]) << 8) | cp[1];
                }
                SPDLOG_WARN("[WS] Server sent close frame, code={}, payloadLen={}",
                            closeCode, wsPayloadLen_);
                socket_.disconnectFromHost();
                return;
            }
            if (opcode == 0x09) { // Ping
                // 构建带 mask 的 pong 帧（RFC 6455: 客户端→服务端必须 mask）
                QByteArray pongPayload;
                if (wsBuffer_.size() >= wsPayloadLen_) {
                    pongPayload = wsBuffer_.left(wsPayloadLen_);
                    wsBuffer_.remove(0, wsPayloadLen_);
                }

                QByteArray pong;
                pong.push_back(static_cast<char>(0x8A)); // FIN + Pong
                // 长度字段 + MASK bit
                int payloadLen = pongPayload.size();
                if (payloadLen < 126) {
                    pong.push_back(static_cast<char>(0x80 | payloadLen));
                } else if (payloadLen <= 0xFFFF) {
                    pong.push_back(static_cast<char>(0x80 | 126));
                    pong.push_back(static_cast<char>((payloadLen >> 8) & 0xFF));
                    pong.push_back(static_cast<char>(payloadLen & 0xFF));
                } else {
                    pong.push_back(static_cast<char>(0x80 | 127));
                    for (int i = 7; i >= 0; i--)
                        pong.push_back(static_cast<char>((payloadLen >> (i * 8)) & 0xFF));
                }

                // Mask key
                uint8_t mask[4];
                for (int i = 0; i < 4; i++)
                    mask[i] = static_cast<uint8_t>(QRandomGenerator::global()->bounded(256));
                pong.append(reinterpret_cast<const char*>(mask), 4);

                // Masked payload
                for (int i = 0; i < payloadLen; i++)
                    pong.append(static_cast<char>(static_cast<uint8_t>(pongPayload[i]) ^ mask[i % 4]));

                socket_.write(pong);
                wsState_ = WsHeader;
                continue;
            }
            if (opcode == 0x0A) { // Pong
                SPDLOG_DEBUG("[WS] Received pong, len={}", wsPayloadLen_);
                // pong payload 已由下面的 WsPayload 分支消费后丢弃，无需特殊处理
            }
            if (opcode != 0x01 && opcode != 0x02 && opcode != 0x0A) {
                // 0x01=Text, 0x02=Binary, 0x0A=Pong — 其他为未预期的帧类型
                SPDLOG_WARN("[WS] Unexpected frame opcode={}, len={}, masked={}",
                            opcode, static_cast<int>(len), masked);
            }
        }

        if (wsState_ == WsPayload) {
            int available = qMin(wsPayloadLen_ - wsPayload_.size(), wsBuffer_.size());

            // Unmask
            for (int i = 0; i < available; i++) {
                uint8_t b = static_cast<uint8_t>(wsBuffer_[i]);
                wsPayload_.append(static_cast<char>(b ^ wsMask_[wsMaskIndex_ % 4]));
                wsMaskIndex_++;
            }
            wsBuffer_.remove(0, available);

            if (wsPayload_.size() >= wsPayloadLen_) {
                // Frame complete
                QJsonDocument doc = QJsonDocument::fromJson(wsPayload_);
                if (!doc.isNull() && doc.isObject()) {
                    handleMessage(doc.object());
                } else if (wsPayloadLen_ > 0) {
                    SPDLOG_DEBUG("[WS] Non-JSON frame payload ({} bytes): {}",
                                 wsPayloadLen_,
                                 QString::fromUtf8(wsPayload_.left(200)).toStdString());
                }
                wsState_ = WsHeader;
            } else {
                return; // Wait for more data
            }
        }
    }
}

void SignalingClient::sendJson(const QJsonObject& msg) {
    QJsonDocument doc(msg);
    sendWsFrame(doc.toJson(QJsonDocument::Compact));
}

void SignalingClient::sendWsFrame(const QByteArray& data) {
    QByteArray frame;
    frame.push_back(static_cast<char>(0x81)); // FIN + Text

    int len = data.size();
    if (len < 126) {
        frame.push_back(static_cast<char>(0x80 | len)); // Masked
    } else if (len <= 0xFFFF) {
        frame.push_back(static_cast<char>(0x80 | 126));
        frame.push_back(static_cast<char>((len >> 8) & 0xFF));
        frame.push_back(static_cast<char>(len & 0xFF));
    } else {
        frame.push_back(static_cast<char>(0x80 | 127));
        for (int i = 7; i >= 0; i--)
            frame.push_back(static_cast<char>((len >> (i * 8)) & 0xFF));
    }

    // Mask
    uint8_t mask[4];
    for (int i = 0; i < 4; i++)
        mask[i] = static_cast<uint8_t>(QRandomGenerator::global()->bounded(256));
    frame.append(reinterpret_cast<const char*>(mask), 4);

    for (int i = 0; i < len; i++)
        frame.append(static_cast<char>(static_cast<uint8_t>(data[i]) ^ mask[i % 4]));

    socket_.write(frame);
}

void SignalingClient::onPingTimer() {
    SPDLOG_DEBUG("[WS] Sending ping to keep connection alive");
    QByteArray ping;
    ping.push_back(static_cast<char>(0x89)); // FIN + Ping
    ping.push_back(static_cast<char>(0x80)); // Masked, len=0
    uint8_t mask[4] = {};
    ping.append(reinterpret_cast<const char*>(mask), 4);
    socket_.write(ping);
}

// ---- Signaling protocol ----

void SignalingClient::handleMessage(const QJsonObject& msg) {
    QString type = msg["type"].toString();
    QJsonObject payload = msg["payload"].toObject();

    if (type == "registered") {
        registered_ = true;
        emit registered(payload["device_count"].toInt());
    } else if (type == "room_created") {
        currentRoomId_ = payload["room_id"].toString();
        emit roomCreated(currentRoomId_, payload["pin"].toString());
    } else if (type == "pin_updated") {
        emit pinUpdated(payload["room_id"].toString());
    } else if (type == "peer_joined") {
        currentRoomId_ = payload["room_id"].toString();
        emit peerJoined(payload["peer_device_id"].toString(),
                        payload["room_id"].toString(),
                        payload["username"].toString(QStringLiteral("未知用户")),
                        payload["device_type"].toString(QStringLiteral("windows")));
    } else if (type == "peer_left") {
        emit peerLeft(payload["device_id"].toString(),
                      payload["room_id"].toString());
    } else if (type == "room_left") {
        currentRoomId_.clear();
    } else if (type == "sdp_offer" || type == "sdp_answer") {
        QString sdp = payload["sdp"].toString();
        QString from = payload["from_device"].toString();
        SPDLOG_INFO("[WS-IN] {} from={} sdpLen={}", type.toStdString(), from.toStdString(), sdp.size());
        emit sdpReceived(type, sdp, from);
    } else if (type == "ice_candidate") {
        QString cand = payload["candidate"].toString();
        QString m = payload["mid"].toString();
        QString from = payload["from_device"].toString();
        SPDLOG_DEBUG("[WS-IN] ice_candidate from={} mid='{}'", from.toStdString(), m.toStdString());
        emit iceReceived(cand, m, from);
    } else if (type == "turn_credentials") {
        QStringList turnUrls;
        for (auto v : payload["urls"].toArray())
            turnUrls << v.toString();
        QStringList stunUrls;
        for (auto v : payload["stun_urls"].toArray())
            stunUrls << v.toString();
        emit turnCredentialsReceived(payload["username"].toString(),
                                     payload["password"].toString(),
                                     turnUrls, stunUrls,
                                     payload["ttl"].toInt());
    } else if (type == "codec_capability") {
        QJsonArray capabilities = payload["capabilities"].toArray();
        QString from = payload["from_device"].toString();
        emit codecCapabilityReceived(capabilities, from);
    } else if (type == "error") {
        emit errorOccurred(payload["code"].toInt(),
                           payload["message"].toString());
    }
}

void SignalingClient::joinRoom(const QString& roomId, const QString& pin) {
    QJsonObject msg;
    msg["type"] = "join_room";
    msg["seq"] = ++seq_;
    QJsonObject p;
    p["room_id"] = roomId;
    if (!pin.isEmpty()) p["pin"] = pin;
    msg["payload"] = p;
    sendJson(msg);
}

void SignalingClient::leaveRoom() {
    QJsonObject msg;
    msg["type"] = "leave_room";
    msg["seq"] = ++seq_;
    msg["payload"] = QJsonObject{};
    sendJson(msg);
}

void SignalingClient::updatePin(const QString& newPin) {
    devicePin_ = newPin;
    QJsonObject msg;
    msg["type"] = "update_pin";
    msg["seq"] = ++seq_;
    QJsonObject p;
    p["pin"] = newPin;
    msg["payload"] = p;
    sendJson(msg);
}

void SignalingClient::sendSdp(const QString& type, const QString& sdp, const QString& roomId) {
    SPDLOG_INFO("[WS-OUT] {} roomId={} sdpLen={}", type.toStdString(), roomId.toStdString(), sdp.size());
    QJsonObject msg;
    msg["type"] = type;
    QJsonObject p;
    p["room_id"] = roomId;
    p["sdp"] = sdp;
    msg["payload"] = p;
    sendJson(msg);
}

void SignalingClient::sendIce(const QString& candidate, const QString& mid, const QString& roomId) {
    SPDLOG_DEBUG("[WS-OUT] ice_candidate roomId={} mid='{}'", roomId.toStdString(), mid.toStdString());
    QJsonObject msg;
    msg["type"] = "ice_candidate";
    QJsonObject p;
    p["room_id"] = roomId;
    p["candidate"] = candidate;
    p["mid"] = mid;
    msg["payload"] = p;
    sendJson(msg);
}

void SignalingClient::requestTurnCredentials() {
    QJsonObject msg;
    msg["type"] = "request_turn";
    msg["seq"] = ++seq_;
    msg["payload"] = QJsonObject{};
    sendJson(msg);
}

void SignalingClient::sendStats(const QString& deviceId, const QString& peerDeviceId,
                                 bool viaRelay, quint64 bytesSent, quint64 bytesRecv) {
    QJsonObject msg;
    msg["type"] = "connection_stats";
    msg["seq"] = ++seq_;
    QJsonObject p;
    p["device_id"] = deviceId;
    p["peer_device_id"] = peerDeviceId;
    p["via_relay"] = viaRelay ? 1 : 0;
    p["bytes_sent"] = static_cast<qint64>(bytesSent);
    p["bytes_recv"] = static_cast<qint64>(bytesRecv);
    msg["payload"] = p;
    sendJson(msg);
}

void SignalingClient::sendCodecCapability(const QString& roomId,
                                           const QJsonArray& capabilities) {
    QJsonObject msg;
    msg["type"] = "codec_capability";
    msg["seq"] = ++seq_;
    QJsonObject p;
    p["room_id"] = roomId;
    p["capabilities"] = capabilities;
    msg["payload"] = p;
    sendJson(msg);
}
