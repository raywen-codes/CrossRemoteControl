#include "login_dialog.h"
#include "layout_utils.h"
#include "theme.h"
#include "../common/config.h"
#include "../common/http_client.h"
#include "../common/secure_store.h"
#include <QVBoxLayout>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QApplication>
#include <QStyle>
#include <QIcon>
#include <QUrl>

LoginDialog::~LoginDialog() = default;

LoginDialog::LoginDialog(QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle("登录 - CrossRemoteControl");
    setMinimumWidth(Theme::DialogMinWidth);
    setFixedHeight(380);

    auto* root = Layout::vBox(this, Theme::SpacingWide, Theme::PaddingWide);

    auto& cfg = Config::instance();

    // ---- 服务器 IP + 端口 ----
    auto* serverRow = Layout::hBoxTight(nullptr, Theme::SpacingRelaxed);

    auto* ipLabel = new QLabel("服务器:");
    serverRow->addWidget(ipLabel);

    server_ip_input_ = Layout::lineEdit("127.0.0.1");
    server_ip_input_->setText(
        cfg.serverUrl().isEmpty() ? "127.0.0.1"
        : QUrl(cfg.serverUrl()).host());
    serverRow->addWidget(server_ip_input_, 2);

    auto* colonLabel = new QLabel(":");
    serverRow->addWidget(colonLabel);

    server_port_input_ = Layout::lineEdit("3000");
    server_port_input_->setFixedWidth(70);
    int savedPort = QUrl(cfg.serverUrl()).port();
    server_port_input_->setText(QString::number(savedPort > 0 ? savedPort : 3000));
    serverRow->addWidget(server_port_input_);

    root->addLayout(serverRow);

    // ---- 用户名 ----
    auto* userRow = Layout::hBoxTight(nullptr, Theme::SpacingRelaxed);

    auto* userIcon = new QLabel;
    userIcon->setPixmap(QIcon(":/icons/user.svg").pixmap(Theme::IconMd, Theme::IconMd));
    userRow->addWidget(userIcon);

    username_input_ = Layout::lineEdit("用户名");
    username_input_->setText(cfg.username());
    userRow->addWidget(username_input_);
    root->addLayout(userRow);

    // ---- 密码 ----
    auto* passRow = Layout::hBoxTight(nullptr, Theme::SpacingRelaxed);

    auto* lockIcon = new QLabel;
    lockIcon->setPixmap(QIcon(":/icons/lock.svg").pixmap(Theme::IconMd, Theme::IconMd));
    passRow->addWidget(lockIcon);

    password_input_ = Layout::lineEdit("密码");
    password_input_->setEchoMode(QLineEdit::Password);
    passRow->addWidget(password_input_);

    eye_btn_ = Layout::iconButton();
    eye_btn_->setIcon(QIcon(":/icons/eye-off.svg"));
    eye_btn_->setToolTip("显示/隐藏密码");
    connect(eye_btn_, &QPushButton::clicked, this, &LoginDialog::onTogglePassword);
    passRow->addWidget(eye_btn_);

    root->addLayout(passRow);

    // ---- 记住密码 ----
    remember_check_ = Layout::checkBox("记住密码", false);
    root->addWidget(remember_check_);

    root->addSpacing(Theme::Sp8);

    // ---- 状态提示 ----
    status_label_ = new QLabel(this);
    status_label_->setWordWrap(true);
    root->addWidget(status_label_);

    root->addSpacing(Theme::Sp8);

    // ---- 按钮行 ----
    auto* btnRow = Layout::hBoxTight();
    btnRow->addStretch();

    login_btn_ = Layout::primaryButton("登录");
    login_btn_->setFixedWidth(120);
    connect(login_btn_, &QPushButton::clicked, this, &LoginDialog::onLogin);
    btnRow->addWidget(login_btn_);
    root->addLayout(btnRow);

    // HttpClient
    http_ = std::make_unique<HttpClient>();

    connect(password_input_, &QLineEdit::returnPressed,
            this, &LoginDialog::onLogin);
}

QString LoginDialog::serverUrl() const {
    QString ip = server_ip_input_->text().trimmed();
    QString port = server_port_input_->text().trimmed();
    if (ip.isEmpty()) ip = "127.0.0.1";
    if (port.isEmpty()) port = "3000";
    return QStringLiteral("ws://%1:%2/ws").arg(ip, port);
}

QString LoginDialog::jwtToken() const {
    return jwt_token_;
}

bool LoginDialog::isRemembered() const {
    return remember_check_->isChecked();
}

void LoginDialog::onTogglePassword() {
    bool hidden = (password_input_->echoMode() == QLineEdit::Password);
    password_input_->setEchoMode(hidden ? QLineEdit::Normal : QLineEdit::Password);
    eye_btn_->setIcon(QIcon(hidden ? ":/icons/eye.svg" : ":/icons/eye-off.svg"));
}

void LoginDialog::onLogin() {
    QString ip = server_ip_input_->text().trimmed();
    QString port = server_port_input_->text().trimmed();
    QString username = username_input_->text().trimmed();
    QString password = password_input_->text();

    if (ip.isEmpty() || port.isEmpty() || username.isEmpty() || password.isEmpty()) {
        status_label_->setProperty("status", "danger");
        status_label_->style()->unpolish(status_label_);
        status_label_->style()->polish(status_label_);
        status_label_->setText("请填写所有字段");
        return;
    }

    login_btn_->setEnabled(false);
    login_btn_->setText("登录中...");
    status_label_->setProperty("status", QVariant());
    status_label_->style()->unpolish(status_label_);
    status_label_->style()->polish(status_label_);
    status_label_->setText("正在连接服务器...");

    QString url = serverUrl();
    http_->setServerUrl(url);

    QJsonObject body;
    body["username"] = username;
    body["password"] = password;

    http_->postJson("/api/auth/login", body,
        [this, ip, port, username](const QJsonObject& data) {
            QString token = data["access_token"].toString();
            if (token.isEmpty()) token = data["token"].toString(); // 兼容旧 API
            jwt_token_ = token;

            QString refreshToken = data["refresh_token"].toString();

            // 保存配置
            QString url = serverUrl();
            auto& cfg = Config::instance();
            cfg.setServerUrl(url);
            cfg.setUsername(username);
            cfg.save(Config::defaultConfigPath());

            // 记住密码 → 存 JWT + refresh_token 到 Windows Credential Manager
            if (remember_check_->isChecked()) {
                SecureStore::writeJwt(token);
                if (!refreshToken.isEmpty()) {
                    SecureStore::writeRefreshToken(refreshToken);
                }
            } else {
                // 未勾选也存 refresh_token（会话期间刷新用，退出时清除）
                if (!refreshToken.isEmpty()) {
                    SecureStore::writeRefreshToken(refreshToken);
                }
            }

            onLoginSuccess(token, data);
        },
        [this](const QString& error) {
            login_btn_->setEnabled(true);
            login_btn_->setText("登录");
            onLoginFailed(error);
        });
}

void LoginDialog::onLoginSuccess(const QString&, const QJsonObject&) {
    status_label_->setProperty("status", "success");
    status_label_->style()->unpolish(status_label_);
    status_label_->style()->polish(status_label_);
    status_label_->setText("登录成功！");
    accept();
}

void LoginDialog::onLoginFailed(const QString& error) {
    status_label_->setProperty("status", "danger");
    status_label_->style()->unpolish(status_label_);
    status_label_->style()->polish(status_label_);
    status_label_->setText("登录失败: " + error);
}
