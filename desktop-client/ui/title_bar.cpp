#include "title_bar.h"
#include "layout_utils.h"
#include "theme.h"
#include <QIcon>
#include <QMouseEvent>
#include <QHBoxLayout>
#include <QApplication>
#include <QStyle>

TitleBar::TitleBar(QWidget* parent, const QString&)
    : QWidget(parent)
{
    setProperty("class", "header-banner");
    setFixedHeight(52);

    auto* layout = Layout::hBoxTight(this, 0);
    layout->setContentsMargins(Theme::Sp12, 0, 0, 0);

    // 应用图标 — 透明背景，适应任何主题
    icon_label_ = new QLabel(this);
    icon_label_->setFixedSize(32, 32);
    QPixmap iconPm = QIcon(":/icons/app_icon.svg").pixmap(32, 32);
    icon_label_->setPixmap(iconPm);
    icon_label_->setStyleSheet("background: transparent;");
    layout->addWidget(icon_label_);
    layout->addSpacing(Theme::Sp8);

    // 应用名称 — 鲜明紫色，深/浅模式下均清晰可见
    title_label_ = new QLabel("CrossRemoteControl", this);
    title_label_->setStyleSheet(QStringLiteral(
        "color: %1; font-size: 16px; font-weight: bold; background: transparent;"
    ).arg(Theme::color().primaryLight));
    layout->addWidget(title_label_);

    layout->addStretch();

    // 窗口控制按钮
    minimize_btn_ = Layout::titleBarButton(this);
    minimize_btn_->setIcon(QIcon(":/icons/minus.svg"));
    minimize_btn_->setIconSize(QSize(14, 14));
    connect(minimize_btn_, &QPushButton::clicked,
            this, &TitleBar::minimizeRequested);

    close_btn_ = Layout::titleBarButton(this);
    close_btn_->setIcon(QIcon(":/icons/x.svg"));
    close_btn_->setIconSize(QSize(14, 14));
    close_btn_->setProperty("state", "close");
    close_btn_->style()->unpolish(close_btn_);
    close_btn_->style()->polish(close_btn_);
    connect(close_btn_, &QPushButton::clicked,
            this, &TitleBar::closeRequested);

    layout->addWidget(minimize_btn_);
    layout->addWidget(close_btn_);

    // 主题热切换时刷新标题文字颜色
    connect(ThemeManager::instance(), &ThemeManager::modeChanged, this, [this](ThemeMode) {
        title_label_->setStyleSheet(QStringLiteral(
            "color: %1; font-size: 16px; font-weight: bold; background: transparent;"
        ).arg(Theme::color().primaryLight));
    });
}

void TitleBar::setTitle(const QString& title) {
    title_label_->setText(title);
}

void TitleBar::mousePressEvent(QMouseEvent* ev) {
    if (ev->button() == Qt::LeftButton) {
        drag_start_ = ev->globalPosition().toPoint();
    }
    QWidget::mousePressEvent(ev);
}

void TitleBar::mouseMoveEvent(QMouseEvent* ev) {
    if (ev->buttons() & Qt::LeftButton) {
        QPoint delta = ev->globalPosition().toPoint() - drag_start_;
        if (delta.manhattanLength() > 5) {
            QWidget* w = window();
            if (w) w->move(w->pos() + delta);
            drag_start_ = ev->globalPosition().toPoint();
        }
    }
    QWidget::mouseMoveEvent(ev);
}
