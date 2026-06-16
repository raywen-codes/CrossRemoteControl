#pragma once
#include <QWidget>
#include <QPushButton>
#include <QLabel>

class TitleBar : public QWidget {
    Q_OBJECT
public:
    explicit TitleBar(QWidget* parent = nullptr,
                      const QString& title = QString());

    void setTitle(const QString& title);

signals:
    void minimizeRequested();
    void closeRequested();

protected:
    void mousePressEvent(QMouseEvent* ev) override;
    void mouseMoveEvent(QMouseEvent* ev) override;

private:
    QLabel*       icon_label_  = nullptr;
    QLabel*       title_label_ = nullptr;
    QPushButton*  minimize_btn_ = nullptr;
    QPushButton*  close_btn_    = nullptr;
    QPoint        drag_start_;
};
