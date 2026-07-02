#pragma once
#include <QDialog>
#include <QString>

class QComboBox;
class QLineEdit;
class QCheckBox;
class QLabel;

class SshCredsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SshCredsDialog(const QString& peerDeviceId,
                            const QString& errorMessage = QString(),
                            QWidget* parent = nullptr);

    /// 弹出对话框。errorMessage 非空时显示在对话框顶部（用于认证失败重试）
    static bool getCreds(QWidget* parent, const QString& peerDeviceId,
                         QString& outUser, QString& outPass,
                         const QString& errorMessage = QString());

    QString username() const;
    QString password() const;
    bool rememberPassword() const;

private:
    void loadSavedCredentials(const QString& deviceId);
    void saveCredentials(const QString& deviceId);

    QComboBox* user_combo_ = nullptr;
    QLineEdit* pass_edit_ = nullptr;
    QCheckBox* remember_check_ = nullptr;
    QLabel* error_label_ = nullptr;
    QString peer_device_id_;
};
