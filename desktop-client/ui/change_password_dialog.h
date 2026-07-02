#pragma once
#include <QDialog>
#include <QLineEdit>
#include <QPushButton>
#include <QLabel>
#include <memory>

class HttpClient;

class ChangePasswordDialog : public QDialog {
    Q_OBJECT
public:
    explicit ChangePasswordDialog(HttpClient* http, QWidget* parent = nullptr);

private slots:
    void onSubmit();

private:
    QLineEdit*   old_pass_input_  = nullptr;
    QLineEdit*   new_pass_input_  = nullptr;
    QLineEdit*   confirm_input_   = nullptr;
    QPushButton* submit_btn_      = nullptr;
    QLabel*      status_label_    = nullptr;
    HttpClient*  http_; // 非拥有
};
