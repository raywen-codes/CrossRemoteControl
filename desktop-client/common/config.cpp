#include "config.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QSettings>
#include <QCryptographicHash>
#include <QSysInfo>

Config& Config::instance() {
    static Config inst;
    return inst;
}

QString Config::generateDeviceId(int debugInstance) {
    // 从 Windows 注册表读取 MachineGuid（系统安装时生成，每台机器唯一）
    // 位于 HKLM\SOFTWARE\Microsoft\Cryptography\MachineGuid
    QString hardwareId;
    {
        QSettings reg("HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Cryptography",
                      QSettings::NativeFormat);
        hardwareId = reg.value("MachineGuid").toString();
    }

    // 备用：如果 MachineGuid 不可用，组合机器名 + CPU 信息
    if (hardwareId.isEmpty()) {
        hardwareId = QSysInfo::machineHostName() + "@" + QSysInfo::buildCpuArchitecture();
    }

    // 调试模式：追加实例号作为 salt，使同一台机器上的多个 Agent 实例
    // 产生不同的设备 ID，便于本机回环调试
    QString hashInput = hardwareId;
    if (debugInstance > 0) {
        hashInput += QString(":debug:%1").arg(debugInstance);
    }

    // SHA-256 哈希 → 取前 8 字节 → 映射到 9 位数字范围
    QByteArray hash = QCryptographicHash::hash(
        hashInput.toUtf8(), QCryptographicHash::Sha256);

    quint64 num = 0;
    for (int i = 0; i < 8 && i < hash.size(); i++) {
        num = (num << 8) | static_cast<quint8>(hash[i]);
    }

    // 映射到 [100000000, 999999999]
    quint64 deviceNum = 100000000 + (num % 900000000);
    return QString::number(deviceNum);
}

void Config::load(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return;

    QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
    server_url_  = obj["server_url"].toString(server_url_);
    username_    = obj["username"].toString(username_);
    password_    = obj["password"].toString(password_);
    log_level_   = obj["log_level"].toInt(log_level_);
    theme_mode_  = obj["theme_mode"].toInt(theme_mode_);
    enable_hw_decode_ = obj["enable_hw_decode"].toBool(enable_hw_decode_);
}

void Config::save(const QString& path) const {
    QJsonObject obj;
    obj["server_url"]  = server_url_;
    obj["username"]    = username_;
    obj["password"]    = password_;
    obj["log_level"]   = log_level_;
    obj["theme_mode"]  = theme_mode_;
    obj["enable_hw_decode"] = enable_hw_decode_;

    QFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    }
}

QString Config::defaultConfigPath() {
    return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/config.json";
}
