#include "secure_store.h"
#include <windows.h>
#include <wincred.h>
#include <QDebug>
#include <QSet>
#include <QStringList>
#include <string>
#include <vector>

// ---- 内部辅助 ----

static QString fullKey(const QString& key) {
    return QStringLiteral("CRC:") + key;
}

// ---- 公开 API ----

bool SecureStore::write(const QString& key, const QByteArray& data) {
    QString target = fullKey(key);
    std::wstring targetW = target.toStdWString();
    std::vector<BYTE> blob(
        reinterpret_cast<const BYTE*>(data.constData()),
        reinterpret_cast<const BYTE*>(data.constData()) + data.size());

    CREDENTIALW cred = {};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = targetW.data();
    cred.CredentialBlobSize = static_cast<DWORD>(blob.size());
    cred.CredentialBlob = blob.data();
    cred.Persist = CRED_PERSIST_ENTERPRISE;
    cred.UserName = const_cast<LPWSTR>(L"");

    BOOL ok = CredWriteW(&cred, 0);
    if (!ok) {
        qWarning() << "SecureStore::write failed for" << key
                    << "error:" << GetLastError();
    }
    return ok != FALSE;
}

bool SecureStore::writeString(const QString& key, const QString& value) {
    QByteArray utf8 = value.toUtf8();
    return write(key, utf8);
}

QByteArray SecureStore::read(const QString& key) {
    std::wstring targetW = fullKey(key).toStdWString();
    PCREDENTIALW pcred = nullptr;
    BOOL ok = CredReadW(
        targetW.c_str(),
        CRED_TYPE_GENERIC, 0, &pcred);

    if (!ok) {
        DWORD err = GetLastError();
        if (err != ERROR_NOT_FOUND) {
            qWarning() << "SecureStore::read failed for" << key
                        << "error:" << err;
        }
        return {};
    }

    QByteArray result(
        reinterpret_cast<const char*>(pcred->CredentialBlob),
        static_cast<int>(pcred->CredentialBlobSize));
    CredFree(pcred);
    return result;
}

QString SecureStore::readString(const QString& key) {
    return QString::fromUtf8(read(key));
}

bool SecureStore::remove(const QString& key) {
    std::wstring targetW = fullKey(key).toStdWString();
    BOOL ok = CredDeleteW(
        targetW.c_str(),
        CRED_TYPE_GENERIC, 0);
    if (!ok) {
        DWORD err = GetLastError();
        if (err != ERROR_NOT_FOUND) {
            qWarning() << "SecureStore::remove failed for" << key
                        << "error:" << err;
        }
        return false;
    }
    return true;
}

// ---- 业务便捷方法 ----

bool SecureStore::writeJwt(const QString& token) {
    return writeString(QStringLiteral("jwt"), token);
}

QString SecureStore::readJwt() {
    return readString(QStringLiteral("jwt"));
}

void SecureStore::deleteJwt() {
    remove(QStringLiteral("jwt"));
}

bool SecureStore::writeRefreshToken(const QString& token) {
    return writeString(QStringLiteral("refresh-token"), token);
}

QString SecureStore::readRefreshToken() {
    return readString(QStringLiteral("refresh-token"));
}

void SecureStore::deleteRefreshToken() {
    remove(QStringLiteral("refresh-token"));
}

void SecureStore::deleteAllTokens() {
    deleteJwt();
    deleteRefreshToken();
}

bool SecureStore::writeDevicePass(const QString& pass) {
    return writeString(QStringLiteral("device-pass"), pass);
}

QString SecureStore::readDevicePass() {
    return readString(QStringLiteral("device-pass"));
}

bool SecureStore::writeDevicePin(const QString& deviceId, const QString& pin) {
    return writeString(QStringLiteral("pin:") + deviceId, pin);
}

QString SecureStore::readDevicePin(const QString& deviceId) {
    return readString(QStringLiteral("pin:") + deviceId);
}

void SecureStore::deleteDevicePin(const QString& deviceId) {
    remove(QStringLiteral("pin:") + deviceId);
}

bool SecureStore::writeRecentDevices(const QStringList& deviceIds) {
    return writeString(QStringLiteral("recent-devices"), deviceIds.join(QChar(',')));
}

QStringList SecureStore::readRecentDevices() {
    QString raw = readString(QStringLiteral("recent-devices"));
    if (raw.isEmpty()) return {};
    QStringList ids = raw.split(QChar(','), Qt::SkipEmptyParts);
    // 去重并过滤空字符串
    QStringList result;
    QSet<QString> seen;
    for (const QString& id : ids) {
        QString trimmed = id.trimmed();
        if (!trimmed.isEmpty() && !seen.contains(trimmed)) {
            seen.insert(trimmed);
            result.append(trimmed);
        }
    }
    return result;
}
