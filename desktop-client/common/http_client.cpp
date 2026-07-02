#include "http_client.h"
#include "../common/secure_store.h"
#include <QNetworkRequest>
#include <QUrl>
#include <QUrlQuery>

HttpClient::HttpClient(QObject* parent)
    : QObject(parent)
    , nam_(new QNetworkAccessManager(this))
{
}

void HttpClient::setServerUrl(const QString& wsUrl) {
    // ws://host:port/ws → http://host:port
    QUrl url(wsUrl);
    url.setScheme("http");
    url.setPath("");  // 去掉 /ws 路径
    rest_base_url_ = url.toString();
    // 去掉末尾 /
    if (rest_base_url_.endsWith('/')) {
        rest_base_url_.chop(1);
    }
}

void HttpClient::login(const QString& username, const QString& password) {
    QJsonObject body;
    body["username"] = username;
    body["password"] = password;

    QNetworkRequest req(QUrl(rest_base_url_ + "/api/auth/login"));
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    QNetworkReply* reply = nam_->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            QByteArray data = reply->readAll();
            QJsonObject err = QJsonDocument::fromJson(data).object();
            QString msg = err.contains("error") ? err["error"].toString()
                                                : reply->errorString();
            emit loginFailed(msg);
            return;
        }
        QJsonObject resp = QJsonDocument::fromJson(reply->readAll()).object();
        // 兼容新旧 API：新 API 返回 access_token，旧 API 返回 token
        token_ = resp["access_token"].toString();
        if (token_.isEmpty()) token_ = resp["token"].toString();
        emit loginSuccess(token_, resp["user"].toObject());
    });
}

void HttpClient::registerDevice(const QString& deviceId, const QString& name,
                                 const QString& platform, const QString& hostname,
                                 const QString& agentVersion) {
    QJsonObject body;
    body["device_id"]    = deviceId;
    body["name"]         = name;
    body["platform"]     = platform;
    body["hostname"]     = hostname;
    body["agent_version"] = agentVersion;

    postWithAuth("/api/devices/register", body,
        [this](const QJsonObject& result) {
            emit registerSuccess(result);
        },
        [this](const QString& err) {
            emit registerFailed(err);
        });
}

void HttpClient::getJson(const QString& path,
                         std::function<void(const QJsonObject&)> onSuccess,
                         std::function<void(const QString&)> onError) {
    QNetworkRequest req(QUrl(rest_base_url_ + path));
    if (!token_.isEmpty()) {
        req.setRawHeader("Authorization", ("Bearer " + token_).toUtf8());
    }

    QNetworkReply* reply = nam_->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, path, onSuccess, onError]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (statusCode == 401 && !path.contains("/auth/refresh") && !path.contains("/auth/login")) {
                QJsonObject emptyBody;
                enqueuePendingRequest(true, path, emptyBody, onSuccess, onError);
                if (!is_refreshing_) {
                    is_refreshing_ = true;
                    doRefreshRequest();
                }
                return;
            }
            QByteArray data = reply->readAll();
            QJsonObject err = QJsonDocument::fromJson(data).object();
            QString msg = err.contains("error") ? err["error"].toString()
                                                : reply->errorString();
            onError(msg);
            return;
        }
        QJsonObject resp = QJsonDocument::fromJson(reply->readAll()).object();
        onSuccess(resp);
    });
}

void HttpClient::postJson(const QString& path, const QJsonObject& body,
                          std::function<void(const QJsonObject&)> onSuccess,
                          std::function<void(const QString&)> onError) {
    postWithAuth(path, body, onSuccess, onError);
}

void HttpClient::postWithAuth(const QString& path, const QJsonObject& body,
                               std::function<void(const QJsonObject&)> onSuccess,
                               std::function<void(const QString&)> onError) {
    QNetworkRequest req(QUrl(rest_base_url_ + path));
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (!token_.isEmpty()) {
        req.setRawHeader("Authorization", ("Bearer " + token_).toUtf8());
    }

    QNetworkReply* reply = nam_->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, path, body, onSuccess, onError]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            // 401 → 自动尝试 refresh（排除 refresh 和 login 本身避免循环）
            if (statusCode == 401 && !path.contains("/auth/refresh") && !path.contains("/auth/login")) {
                enqueuePendingRequest(false, path, body, onSuccess, onError);
                if (!is_refreshing_) {
                    is_refreshing_ = true;
                    doRefreshRequest();
                }
                return;
            }
            QByteArray data = reply->readAll();
            QJsonObject err = QJsonDocument::fromJson(data).object();
            QString msg = err.contains("error") ? err["error"].toString()
                                                : reply->errorString();
            onError(msg);
            return;
        }
        QJsonObject resp = QJsonDocument::fromJson(reply->readAll()).object();
        onSuccess(resp);
    });
}

// ── Token Refresh ────────────────────────────────────────────

void HttpClient::enqueuePendingRequest(bool isGet, const QString& path, const QJsonObject& body,
                                       std::function<void(const QJsonObject&)> onSuccess,
                                       std::function<void(const QString&)> onError) {
    PendingRequest pr;
    pr.isGet = isGet;
    pr.path = path;
    pr.body = body;
    pr.onSuccess = onSuccess;
    pr.onError = onError;
    pending_requests_.append(pr);
}

void HttpClient::replayPendingRequests() {
    auto requests = pending_requests_;
    pending_requests_.clear();
    is_refreshing_ = false;
    for (const auto& rq : requests) {
        if (rq.isGet) {
            getJson(rq.path, rq.onSuccess, rq.onError);
        } else {
            postJson(rq.path, rq.body, rq.onSuccess, rq.onError);
        }
    }
}

void HttpClient::rejectPendingRequests(const QString& error) {
    auto requests = pending_requests_;
    pending_requests_.clear();
    is_refreshing_ = false;
    for (const auto& rq : requests) {
        rq.onError(error);
    }
}

void HttpClient::doRefreshRequest() {
    QString refreshToken = SecureStore::readRefreshToken();
    if (refreshToken.isEmpty()) {
        rejectPendingRequests(QStringLiteral("No refresh token available"));
        emit tokenRefreshFailed(QStringLiteral("No refresh token"));
        emit authExpired();
        return;
    }

    QJsonObject body;
    body["refresh_token"] = refreshToken;

    // 直接用底层 POST，不走 postWithAuth（避免401循环）
    QNetworkRequest req(QUrl(rest_base_url_ + "/api/auth/refresh"));
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");

    QNetworkReply* reply = nam_->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            SecureStore::deleteAllTokens();
            QString err = QStringLiteral("Token refresh failed");
            rejectPendingRequests(err);
            emit tokenRefreshFailed(err);
            emit authExpired();
            return;
        }
        QJsonObject resp = QJsonDocument::fromJson(reply->readAll()).object();
        QString newAccess = resp["access_token"].toString();
        QString newRefresh = resp["refresh_token"].toString();

        token_ = newAccess;
        SecureStore::writeJwt(newAccess);
        if (!newRefresh.isEmpty()) {
            SecureStore::writeRefreshToken(newRefresh);
        }

        emit tokenRefreshSuccess(newAccess, newRefresh);
        replayPendingRequests();
    });
}

void HttpClient::refreshAccessToken() {
    if (is_refreshing_) {
        return;  // 已有刷新在进行中
    }
    is_refreshing_ = true;
    doRefreshRequest();
}
