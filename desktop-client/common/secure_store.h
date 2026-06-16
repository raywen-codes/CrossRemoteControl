#pragma once
#include <QString>
#include <QByteArray>

/// Windows Credential Manager 封装
/// 存储 Key: "CRC:<name>" → 加密存储在用户凭据保险库
class SecureStore {
public:
    /// 写入凭据
    static bool write(const QString& key, const QByteArray& data);
    /// 写入凭据 (QString 便捷重载)
    static bool writeString(const QString& key, const QString& value);

    /// 读取凭据（不存在返回空）
    static QByteArray read(const QString& key);
    /// 读取凭据为 QString（不存在返回空字符串）
    static QString readString(const QString& key);

    /// 删除凭据
    static bool remove(const QString& key);

    // ---- 业务便捷方法 ----
    static bool writeJwt(const QString& token);
    static QString readJwt();
    static void deleteJwt();

    // Refresh token（用于自动刷新过期的 access_token）
    static bool writeRefreshToken(const QString& token);
    static QString readRefreshToken();
    static void deleteRefreshToken();
    static void deleteAllTokens();

    static bool writeDevicePass(const QString& pass);
    static QString readDevicePass();

    // 设备 PIN 缓存（用于最近连接免PIN快速重连）
    static bool writeDevicePin(const QString& deviceId, const QString& pin);
    static QString readDevicePin(const QString& deviceId);
    static void deleteDevicePin(const QString& deviceId);

    // 最近连接设备 ID 列表持久化（用于应用重启后恢复连接历史）
    static bool writeRecentDevices(const QStringList& deviceIds);
    static QStringList readRecentDevices();

private:
    static constexpr const char* Prefix = "CRC:";
};
