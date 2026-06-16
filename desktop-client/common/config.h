#pragma once
#include <QString>

class Config {
public:
    static Config& instance();

    QString serverUrl() const { return server_url_; }
    void setServerUrl(const QString& val) { server_url_ = val; }

    QString username() const { return username_; }
    void setUsername(const QString& val) { username_ = val; }

    QString password() const { return password_; }
    void setPassword(const QString& val) { password_ = val; }

    // 设备识别码：基于硬件信息（MachineGuid）确定性生成 9 位数字
    QString deviceId() const { return device_id_; }
    void setDeviceId(const QString& val) { device_id_ = val; }

    // 从硬件信息（主板/系统标识）生成固定的 9 位设备识别码
    // debugInstance: 0=正常模式, >0=调试模式（用于本机双开区分实例）
    static QString generateDeviceId(int debugInstance = 0);

    // 调试实例号：0=正常模式, 1/2/...=调试实例（由 --debug 参数设置）
    int debugInstance() const { return debug_instance_; }
    void setDebugInstance(int val) { debug_instance_ = val; }

    int logLevel() const { return log_level_; }
    void setLogLevel(int val) { log_level_ = val; }

    bool enableHardwareDecode() const { return enable_hw_decode_; }
    void setEnableHardwareDecode(bool val) { enable_hw_decode_ = val; }

    // 主题模式: 0=Light, 1=Dark
    int themeMode() const { return theme_mode_; }
    void setThemeMode(int val) { theme_mode_ = val; }

    void load(const QString& path);
    void save(const QString& path) const;

    static QString defaultConfigPath();

private:
    Config() = default;

    QString server_url_{"ws://localhost:3000/ws"};
    QString username_;
    QString password_;
    QString device_id_;           // 由硬件信息计算，不持久化
    int log_level_ = 2;
    int theme_mode_ = 0;  // 0=Light, 1=Dark
    bool enable_hw_decode_ = true;
    int debug_instance_ = 0; // 0=正常, >0=调试实例号
};
