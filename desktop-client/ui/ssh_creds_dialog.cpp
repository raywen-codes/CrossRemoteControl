#include "ssh_creds_dialog.h"
#include "layout_utils.h"
#include "theme.h"
#include "../common/secure_store.h"
#include <QComboBox>
#include <QLineEdit>
#include <QLabel>
#include <QCheckBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonArray>
#include <spdlog/spdlog.h>

// SecureStore keys per device
static QString userKey(const QString& deviceId) {
    return QStringLiteral("ssh_user:") + deviceId;
}
static QString passKey(const QString& deviceId) {
    return QStringLiteral("ssh_pass:") + deviceId;
}
static QString historyKey(const QString& deviceId) {
    return QStringLiteral("ssh_users:") + deviceId;
}

SshCredsDialog::SshCredsDialog(const QString& peerDeviceId,
                                 const QString& errorMessage,
                                 QWidget* parent)
    : QDialog(parent), peer_device_id_(peerDeviceId)
{
    setWindowTitle(QString::fromUtf8("SSH 登录"));
    setWindowFlags(Qt::Dialog | Qt::WindowCloseButtonHint | Qt::WindowTitleHint);
    setMinimumWidth(400);
    setModal(true);

    auto* root = Layout::vBox(this, Theme::SpacingRelaxed, Theme::PaddingWide);

    // 错误信息（认证失败重试时显示）
    if (!errorMessage.isEmpty()) {
        error_label_ = new QLabel(
            QString::fromUtf8("<span style='color:%1;'>⚠ %2</span>")
                .arg(Theme::color().danger, errorMessage), this);
        error_label_->setWordWrap(true);
        error_label_->setVisible(true);
        root->addWidget(error_label_);
    }

    // 设备信息
    auto* deviceLabel = new QLabel(
        QString::fromUtf8("目标设备: %1").arg(peerDeviceId), this);
    deviceLabel->setProperty("subtitle", "true");
    root->addWidget(deviceLabel);

    root->addSpacing(Theme::SpacingDefault);

    // 表单
    auto* form = Layout::form();

    // 用户名 — 可编辑下拉框（支持历史记录）
    user_combo_ = new QComboBox(this);
    user_combo_->setEditable(true);
    user_combo_->setMinimumWidth(200);
    user_combo_->setFixedHeight(Theme::InputHeight);
    user_combo_->lineEdit()->setPlaceholderText(QString::fromUtf8("root"));

    // 密码
    pass_edit_ = Layout::lineEdit(QString(), this);
    pass_edit_->setEchoMode(QLineEdit::Password);
    pass_edit_->setPlaceholderText(QString::fromUtf8("输入密码"));

    // 记住密码
    remember_check_ = Layout::checkBox(QString::fromUtf8("记住密码"), false, this);

    form->addRow(QString::fromUtf8("用户名:"), user_combo_);
    form->addRow(QString::fromUtf8("密码:"),   pass_edit_);
    form->addRow(QString(), remember_check_);
    root->addLayout(form);

    root->addSpacing(Theme::SpacingRelaxed);

    // 按钮
    auto* btnRow = Layout::hBoxTight();
    btnRow->addStretch();
    auto* cancelBtn = Layout::flatButton(QString::fromUtf8("取消"), this);
    auto* connectBtn = Layout::primaryButton(QString::fromUtf8("连接"), this);
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(connectBtn);
    root->addLayout(btnRow);

    connect(cancelBtn, &QPushButton::clicked, this, &QDialog::reject);
    connect(connectBtn, &QPushButton::clicked, this, [this]() {
        if (user_combo_->currentText().trimmed().isEmpty()) {
            user_combo_->setFocus();
            return;
        }
        accept();
    });
    connect(pass_edit_, &QLineEdit::returnPressed, connectBtn, &QPushButton::click);

    // 加载已保存凭据
    loadSavedCredentials(peerDeviceId);

    if (user_combo_->currentText().isEmpty()) {
        user_combo_->setFocus();
    } else if (pass_edit_->text().isEmpty()) {
        pass_edit_->setFocus();
    } else {
        connectBtn->setFocus();
    }
}

QString SshCredsDialog::username() const {
    return user_combo_->currentText().trimmed();
}

QString SshCredsDialog::password() const {
    return pass_edit_->text();
}

bool SshCredsDialog::rememberPassword() const {
    return remember_check_->isChecked();
}

void SshCredsDialog::loadSavedCredentials(const QString& deviceId)
{
    // 加载历史用户名列表
    QString histJson = SecureStore::readString(historyKey(deviceId));
    if (!histJson.isEmpty()) {
        QJsonDocument doc = QJsonDocument::fromJson(histJson.toUtf8());
        if (doc.isArray()) {
            const QJsonArray arr = doc.array();
            for (const auto& v : arr) {
                user_combo_->addItem(v.toString());
            }
        }
    }

    // 加载上次保存的用户名
    QString savedUser = SecureStore::readString(userKey(deviceId));
    if (!savedUser.isEmpty()) {
        int idx = user_combo_->findText(savedUser);
        if (idx >= 0) {
            user_combo_->setCurrentIndex(idx);
        } else {
            user_combo_->setCurrentText(savedUser);
        }
    }

    // 加载已保存密码
    QString savedPass = SecureStore::readString(passKey(deviceId));
    if (!savedPass.isEmpty()) {
        pass_edit_->setText(savedPass);
        remember_check_->setChecked(true);
    }
}

void SshCredsDialog::saveCredentials(const QString& deviceId)
{
    QString user = username();
    if (user.isEmpty()) return;

    // 保存用户名
    SecureStore::writeString(userKey(deviceId), user);

    // 更新历史用户名列表
    QStringList users;
    users.append(user);
    // 保留已有历史（去重）
    QString histJson = SecureStore::readString(historyKey(deviceId));
    if (!histJson.isEmpty()) {
        QJsonDocument doc = QJsonDocument::fromJson(histJson.toUtf8());
        if (doc.isArray()) {
            for (const auto& v : doc.array()) {
                QString u = v.toString();
                if (u != user && users.size() < 10) {
                    users.append(u);
                }
            }
        }
    }
    QJsonArray arr;
    for (const auto& u : users) {
        arr.append(u);
    }
    SecureStore::writeString(historyKey(deviceId),
                              QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)));

    // 保存或删除密码
    if (remember_check_->isChecked()) {
        SecureStore::writeString(passKey(deviceId), password());
    } else {
        SecureStore::remove(passKey(deviceId));
    }

    SPDLOG_INFO("SSH creds saved/updated for device={} user={}", deviceId.toStdString(), user.toStdString());
}

bool SshCredsDialog::getCreds(QWidget* parent, const QString& peerDeviceId,
                               QString& outUser, QString& outPass,
                               const QString& errorMessage)
{
    SshCredsDialog dlg(peerDeviceId, errorMessage, parent);
    if (dlg.exec() == QDialog::Accepted) {
        outUser = dlg.username();
        outPass = dlg.password();
        if (outUser.isEmpty()) return false;
        // 自动保存凭据
        dlg.saveCredentials(peerDeviceId);
        return true;
    }
    return false;
}
