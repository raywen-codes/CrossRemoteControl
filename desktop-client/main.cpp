#include <QApplication>
#include <QIcon>
#include <QDir>
#include <QFileInfo>
#include <QCommandLineParser>
#include <QTranslator>
#include "ui/login_dialog.h"
#include "ui/main_window.h"
#include "ui/theme.h"
#include "common/config.h"
#include "common/logger.h"
#include "common/secure_store.h"
#include "rtc_core_api.h"

// 退出码：42 = 退出登录（重启到登录页）
static constexpr int RESTART_ON_LOGOUT = 42;

static void initRTCCore() {
    // STUN/TURN 不再硬编码，由服务器通过信令动态下发
    // rc_init 使用空配置，后续通过 rc_set_ice_servers 动态更新
    RTCConfig rc = {};
    rc.stun_server = nullptr;
    rc.turn_server = nullptr;
    rc.turn_user   = nullptr;
    rc.turn_pass   = nullptr;

    int ret = rc_init(&rc);
    if (ret != 0) {
        SPDLOG_ERROR("rc_init failed: {}", ret);
    }
}

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName("CrossRemoteControl");
    app.setOrganizationName("CRC");
    app.setWindowIcon(QIcon(":/icons/app_icon.svg"));

    // ── 加载中文翻译 ────────────────────────────────────────────
    // Qt 内置控件（按钮文字、对话框等）将显示为中文
    static QTranslator qtTranslator;
    static QTranslator qtBaseTranslator;
    if (qtTranslator.load(":/translations/qt_zh_CN.qm")) {
        app.installTranslator(&qtTranslator);
    }
    if (qtBaseTranslator.load(":/translations/qtbase_zh_CN.qm")) {
        app.installTranslator(&qtBaseTranslator);
    }

    // ── 命令行参数 ────────────────────────────────────────────
    // --debug        启用调试模式，修改设备 ID 计算规则，
    //                使同一台机器上的两个 Agent 实例产生不同的设备 ID
    QCommandLineParser parser;
    QCommandLineOption debugOption("debug", "Debug mode: use alternative device ID for loopback testing");
    parser.addOption(debugOption);
    parser.process(app);

    if (parser.isSet(debugOption)) {
        Config::instance().setDebugInstance(1);
    }

    // 全局样式
    app.setStyleSheet(ThemeManager::instance()->buildStyleSheet());

    // 加载配置
    QString configPath = Config::defaultConfigPath();
    QDir().mkpath(QFileInfo(configPath).path());
    Config::instance().load(configPath);

    // 初始化日志（spdlog 多线程 sink：控制台 + 文件）
    // 调试模式下使用独立日志文件，避免两个实例写同一个文件
    // 日志默认放在 exe 同级目录的 logs/ 下
    QString logPath = QCoreApplication::applicationDirPath() + "/logs/CrossRemoteControl.log";
    if (Config::instance().debugInstance() > 0) {
        QFileInfo fi(logPath);
        logPath = QString("%1/%2_debug.%3")
            .arg(fi.path(), fi.completeBaseName(), fi.suffix());
    }
    QDir().mkpath(QFileInfo(logPath).path());
    Log::init(logPath.toStdString(), Config::instance().logLevel());

    if (Config::instance().debugInstance() > 0) {
        SPDLOG_INFO("Debug mode enabled — device ID will differ from normal instance");
    }

    initRTCCore();

    int exitCode = 0;

    do {
        // 每次重启都重新应用保存的主题
        int savedThemeMode = Config::instance().themeMode();
        ThemeManager::instance()->setMode(
            savedThemeMode == 1 ? ThemeMode::Dark : ThemeMode::Light);

        // 从 Windows Credential Manager 读取 JWT（静默登录）
        QString jwtToken = SecureStore::readJwt();

        // JWT 无效 → 显示登录页
        if (jwtToken.isEmpty()) {
            LoginDialog loginDlg;
            if (loginDlg.exec() != QDialog::Accepted) {
                rc_shutdown();
                Config::instance().save(configPath);
                return 0;
            }
            jwtToken = loginDlg.jwtToken();
        }

        // 进入主界面
        MainWindow window(jwtToken);
        window.show();
        window.initAndConnect();

        exitCode = app.exec();

        // 42 = 退出登录（JWT 已清除，重新显示登录页）
    } while (exitCode == RESTART_ON_LOGOUT);

    rc_shutdown();
    Config::instance().save(configPath);
    Log::shutdown();
    return exitCode;
}
