#pragma once
#include <QObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QJsonDocument>
#include <QJsonObject>
#include <functional>

// REST API 客户端，用于 Agent 登录和设备自注册
class HttpClient : public QObject {
    Q_OBJECT
public:
    explicit HttpClient(QObject* parent = nullptr);

    // 从 serverUrl (ws://host:port/ws) 推导 REST API 基址 (http://host:port)
    void setServerUrl(const QString& wsUrl);
    QString restBaseUrl() const { return rest_base_url_; }

    // 登录：POST /api/auth/login → { user, token }
    void login(const QString& username, const QString& password);

    // 设备注册：POST /api/devices/register
    void registerDevice(const QString& deviceId, const QString& name,
                        const QString& platform, const QString& hostname,
                        const QString& agentVersion);

    // 当前 JWT token（可外部设置，用于恢复已登录状态）
    QString token() const { return token_; }
    void setToken(const QString& token) { token_ = token; }

    // 登录状态
    bool isLoggedIn() const { return !token_.isEmpty(); }

    // 通用 POST（带 auth header）
    void postJson(const QString& path, const QJsonObject& body,
                  std::function<void(const QJsonObject&)> onSuccess,
                  std::function<void(const QString&)> onError);

    // 通用 GET（带 auth header，用于查询接口）
    void getJson(const QString& path,
                 std::function<void(const QJsonObject&)> onSuccess,
                 std::function<void(const QString&)> onError);

    // Token 刷新（access_token 过期时自动用 refresh_token 刷新）
    void refreshAccessToken();

signals:
    void loginSuccess(const QString& token, const QJsonObject& user);
    void loginFailed(const QString& error);
    void registerSuccess(const QJsonObject& result);
    void registerFailed(const QString& error);
    void networkError(const QString& error);
    void requestFinished(const QJsonObject& result);  // 通用响应
    void tokenRefreshSuccess(const QString& newAccessToken, const QString& newRefreshToken);
    void tokenRefreshFailed(const QString& error);
    void authExpired();  // refresh也失败，需重新登录

private:
    // 带 token 的通用 POST 请求
    void postWithAuth(const QString& path, const QJsonObject& body,
                      std::function<void(const QJsonObject&)> onSuccess,
                      std::function<void(const QString&)> onError);

    // Token refresh internal helpers
    void doRefreshRequest();
    void enqueuePendingRequest(bool isGet, const QString& path, const QJsonObject& body,
                               std::function<void(const QJsonObject&)> onSuccess,
                               std::function<void(const QString&)> onError);
    void replayPendingRequests();
    void rejectPendingRequests(const QString& error);

    QNetworkAccessManager* nam_;
    QString rest_base_url_;
    QString token_;

    bool is_refreshing_ = false;
    struct PendingRequest {
        bool isGet;
        QString path;
        QJsonObject body;
        std::function<void(const QJsonObject&)> onSuccess;
        std::function<void(const QString&)> onError;
    };
    QList<PendingRequest> pending_requests_;
};
