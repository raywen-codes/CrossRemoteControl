#pragma once
#include <QObject>
#include <QTcpSocket>
#include <QJsonObject>
#include <QJsonArray>
#include <QStringList>
#include <QTimer>
#include <memory>

class SignalingClient : public QObject {
    Q_OBJECT
public:
    explicit SignalingClient(QObject* parent = nullptr);
    ~SignalingClient();

    void connectToServer(const QString& url, const QString& deviceId);
    void disconnect();
    bool isConnected() const { return connected_; }
    QString currentRoomId() const { return currentRoomId_; }

    // 设置 JWT token 用于 WebSocket register 认证
    void setToken(const QString& token) { token_ = token; }
    QString token() const { return token_; }

    // 设置设备 PIN（在 register 时发送给服务端，用于自动创建 room）
    void setDevicePin(const QString& pin) { devicePin_ = pin; }
    QString devicePin() const { return devicePin_; }

    void joinRoom(const QString& roomId, const QString& pin = {});
    void leaveRoom();
    void updatePin(const QString& newPin);
    void sendSdp(const QString& type, const QString& sdp, const QString& roomId);
    void sendIce(const QString& candidate, const QString& mid, const QString& roomId);
    void requestTurnCredentials();
    void sendStats(const QString& deviceId, const QString& peerDeviceId,
                   bool viaRelay, quint64 bytesSent, quint64 bytesRecv);
    void sendCodecCapability(const QString& roomId, const QJsonArray& capabilities);

signals:
    void connected();
    void disconnected();
    void registered(int deviceCount);
    void roomCreated(const QString& roomId, const QString& pin);
    void pinUpdated(const QString& roomId);
    void peerJoined(const QString& peerDeviceId, const QString& roomId, const QString& username, const QString& deviceType);
    void peerLeft(const QString& peerDeviceId, const QString& roomId);
    void sdpReceived(const QString& type, const QString& sdp, const QString& fromDevice);
    void iceReceived(const QString& candidate, const QString& mid, const QString& fromDevice);
    void turnCredentialsReceived(const QString& username, const QString& password,
                                  const QStringList& turnUrls, const QStringList& stunUrls,
                                  int ttl);
    void codecCapabilityReceived(const QJsonArray& capabilities,
                                  const QString& fromDevice);
    void errorOccurred(int code, const QString& message);

private slots:
    void onConnected();
    void onDisconnected();
    void onReadyRead();
    void onError(QAbstractSocket::SocketError err);
    void onPingTimer();

private:
    void sendJson(const QJsonObject& msg);
    void handleMessage(const QJsonObject& msg);
    void sendWsFrame(const QByteArray& data);
    void parseWsFrame();
    void resetState(bool abortSocket);

    QTcpSocket socket_;
    QTimer pingTimer_;
    QString url_;
    QString host_;
    int port_ = 0;
    QString deviceId_;
    QString token_;
    QString devicePin_;
    QString currentRoomId_;
    int seq_ = 0;
    bool connected_ = false;
    bool registered_ = false;

    // WS frame parsing buffer
    QByteArray wsBuffer_;
    enum WsState { WsHeader, WsPayload };
    WsState wsState_ = WsHeader;
    int wsPayloadLen_ = 0;
    int wsMaskIndex_ = 0;
    uint8_t wsMask_[4] = {};
    QByteArray wsPayload_;
};
