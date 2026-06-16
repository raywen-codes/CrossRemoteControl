#include "change_password_dialog.h"
#include "layout_utils.h"
#include "theme.h"
#include "../common/http_client.h"
#include <QVBoxLayout>
#include <QFormLayout>
#include <QStyle>
#include <QTimer>

ChangePasswordDialog::ChangePasswordDialog(HttpClient* http, QWidget* parent)
    : QDialog(parent), http_(http)
{
    setWindowTitle("修改密码");
    setMinimumWidth(Theme::DialogMinWidth);
    setFixedHeight(320);

    auto* root = Layout::vBox(this, Theme::SpacingWide, Theme::PaddingWide);

    auto* title = Layout::heading("修改密码");
    root->addWidget(title);
    root->addSpacing(Theme::Sp12);

    auto* f = Layout::form();

    old_pass_input_ = new QLineEdit;
    old_pass_input_->setEchoMode(QLineEdit::Password);
    old_pass_input_->setPlaceholderText("当前密码");
    old_pass_input_->setFixedHeight(Theme::InputHeight);
    f->addRow("当前密码:", old_pass_input_);

    new_pass_input_ = new QLineEdit;
    new_pass_input_->setEchoMode(QLineEdit::Password);
    new_pass_input_->setPlaceholderText("新密码（至少6位）");
    new_pass_input_->setFixedHeight(Theme::InputHeight);
    f->addRow("新密码:", new_pass_input_);

    confirm_input_ = new QLineEdit;
    confirm_input_->setEchoMode(QLineEdit::Password);
    confirm_input_->setPlaceholderText("再次输入新密码");
    confirm_input_->setFixedHeight(Theme::InputHeight);
    f->addRow("确认密码:", confirm_input_);

    root->addLayout(f);
    root->addSpacing(Theme::Sp8);

    status_label_ = new QLabel(this);
    status_label_->setWordWrap(true);
    root->addWidget(status_label_);

    root->addSpacing(Theme::Sp8);

    auto* btnRow = Layout::hBoxTight();
    btnRow->addStretch();
    submit_btn_ = Layout::primaryButton("确认修改");
    submit_btn_->setFixedWidth(100);
    connect(submit_btn_, &QPushButton::clicked, this, &ChangePasswordDialog::onSubmit);
    btnRow->addWidget(submit_btn_);
    root->addLayout(btnRow);
}

void ChangePasswordDialog::onSubmit() {
    QString oldPass = old_pass_input_->text();
    QString newPass = new_pass_input_->text();
    QString confirm = confirm_input_->text();

    if (oldPass.isEmpty() || newPass.isEmpty()) {
        status_label_->setProperty("status", "danger");
        status_label_->style()->unpolish(status_label_);
        status_label_->style()->polish(status_label_);
        status_label_->setText("请填写所有密码字段");
        return;
    }
    if (newPass.length() < 6) {
        status_label_->setProperty("status", "danger");
        status_label_->style()->unpolish(status_label_);
        status_label_->style()->polish(status_label_);
        status_label_->setText("新密码至少需要6位");
        return;
    }
    if (newPass != confirm) {
        status_label_->setProperty("status", "danger");
        status_label_->style()->unpolish(status_label_);
        status_label_->style()->polish(status_label_);
        status_label_->setText("两次输入的新密码不一致");
        return;
    }

    submit_btn_->setEnabled(false);
    submit_btn_->setText("修改中...");
    status_label_->setProperty("status", QVariant());
    status_label_->style()->unpolish(status_label_);
    status_label_->style()->polish(status_label_);
    status_label_->setText("正在修改密码...");

    QJsonObject body;
    body["old_password"] = oldPass;
    body["new_password"] = newPass;

    http_->postJson("/api/auth/change-password", body,
        [this, newPass](const QJsonObject&) {
            status_label_->setProperty("status", "success");
            status_label_->style()->unpolish(status_label_);
            status_label_->style()->polish(status_label_);
            status_label_->setText("密码修改成功！");
            QTimer::singleShot(800, this, &QDialog::accept);
        },
        [this](const QString& err) {
            submit_btn_->setEnabled(true);
            submit_btn_->setText("确认修改");
            status_label_->setProperty("status", "danger");
            status_label_->style()->unpolish(status_label_);
            status_label_->style()->polish(status_label_);
            status_label_->setText("修改失败: " + err);
        });
}
