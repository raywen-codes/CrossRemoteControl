#pragma once
#include <QDialog>
#include <QLineEdit>
#include <QCheckBox>
#include <QPushButton>
#include <QLabel>
#include <QJsonObject>
#include <memory>

class HttpClient;

class LoginDialog : public QDialog {
    Q_OBJECT
public:
    explicit LoginDialog(QWidget* parent = nullptr);
    ~LoginDialog();

    /// 拼接服务端地址 (ws://ip:port/ws)
    QString serverUrl() const;
    QString jwtToken() const;
    bool isRemembered() const;

private slots:
    void onLogin();
    void onTogglePassword();
    void onLoginSuccess(const QString& token, const QJsonObject& data);
    void onLoginFailed(const QString& error);

private:
    QLineEdit*   server_ip_input_   = nullptr;
    QLineEdit*   server_port_input_ = nullptr;
    QLineEdit*   username_input_    = nullptr;
    QLineEdit*   password_input_    = nullptr;
    QCheckBox*   remember_check_    = nullptr;
    QPushButton* eye_btn_           = nullptr;
    QPushButton* login_btn_         = nullptr;
    QLabel*      status_label_      = nullptr;
    QString      jwt_token_;

    std::unique_ptr<HttpClient> http_;
};
