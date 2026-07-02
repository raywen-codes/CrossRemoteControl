#pragma once
// -*- Mode: C++; -*-
// layout_utils.h — 布局工厂 + 控件工厂
// 消除硬编码 margin/spacing/setStyleSheet，统一使用 Theme token。
// Header-only，无 .cpp 文件，无 moc 依赖。

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QPushButton>
#include <QLineEdit>
#include <QLabel>
#include <QGroupBox>
#include <QCheckBox>
#include <QIcon>
#include <QSpacerItem>
#include "theme.h"

namespace Layout {

// ============================================================================
// 布局工厂 — 默认使用 Theme 语义间距
// ============================================================================

/// 垂直布局（带外边距）
inline QVBoxLayout* vBox(QWidget* parent = nullptr,
                          int spacing = Theme::SpacingRelaxed,
                          int margin  = Theme::PaddingDefault)
{
    auto* l = new QVBoxLayout(parent);
    l->setSpacing(spacing);
    l->setContentsMargins(margin, margin, margin, margin);
    return l;
}

/// 水平布局（带外边距）
inline QHBoxLayout* hBox(QWidget* parent = nullptr,
                          int spacing = Theme::SpacingRelaxed,
                          int margin  = Theme::PaddingDefault)
{
    auto* l = new QHBoxLayout(parent);
    l->setSpacing(spacing);
    l->setContentsMargins(margin, margin, margin, margin);
    return l;
}

/// 零外边距垂直布局（用于嵌套）
inline QVBoxLayout* vBoxTight(QWidget* parent = nullptr,
                               int spacing = Theme::SpacingTight)
{
    auto* l = new QVBoxLayout(parent);
    l->setSpacing(spacing);
    l->setContentsMargins(0, 0, 0, 0);
    return l;
}

/// 零外边距水平布局（用于嵌套）
inline QHBoxLayout* hBoxTight(QWidget* parent = nullptr,
                               int spacing = Theme::SpacingTight)
{
    auto* l = new QHBoxLayout(parent);
    l->setSpacing(spacing);
    l->setContentsMargins(0, 0, 0, 0);
    return l;
}

/// 表单布局（key-value 对）
inline QFormLayout* form(QWidget* parent = nullptr)
{
    auto* l = new QFormLayout(parent);
    l->setSpacing(Theme::SpacingRelaxed);
    l->setContentsMargins(0, 0, 0, 0);
    l->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    return l;
}

// ============================================================================
// 控件工厂 — 自动设置 property 供 QSS 选择器匹配
// ============================================================================

/// 主按钮（填充色）
inline QPushButton* primaryButton(const QString& text, QWidget* parent = nullptr)
{
    auto* btn = new QPushButton(text, parent);
    btn->setProperty("class", "primary");
    btn->setFixedHeight(Theme::BtnHeight);
    btn->setCursor(Qt::PointingHandCursor);
    return btn;
}

/// 主按钮（带图标）
inline QPushButton* primaryButton(const QIcon& icon, const QString& text,
                                   QWidget* parent = nullptr)
{
    auto* btn = primaryButton(text, parent);
    btn->setIcon(icon);
    btn->setIconSize(QSize(Theme::IconMd, Theme::IconMd));
    return btn;
}

/// 扁平按钮（仅边框）
inline QPushButton* flatButton(const QString& text, QWidget* parent = nullptr)
{
    auto* btn = new QPushButton(text, parent);
    btn->setProperty("flat", "true");
    btn->setFixedHeight(Theme::BtnHeight);
    btn->setCursor(Qt::PointingHandCursor);
    return btn;
}

/// 危险按钮（红色）
inline QPushButton* dangerButton(const QString& text, QWidget* parent = nullptr)
{
    auto* btn = new QPushButton(text, parent);
    btn->setProperty("class", "danger");
    btn->setFixedHeight(Theme::BtnHeight);
    btn->setCursor(Qt::PointingHandCursor);
    return btn;
}

/// 图标按钮（无边框、紧凑）
inline QPushButton* iconButton(QWidget* parent = nullptr)
{
    auto* btn = new QPushButton(parent);
    btn->setProperty("class", "icon");
    btn->setFixedSize(Theme::IconLg + 8, Theme::IconLg + 8);
    btn->setIconSize(QSize(Theme::IconMd, Theme::IconMd));
    btn->setFlat(true);
    btn->setCursor(Qt::PointingHandCursor);
    return btn;
}

/// 标题栏按钮
inline QPushButton* titleBarButton(QWidget* parent = nullptr)
{
    auto* btn = new QPushButton(parent);
    btn->setProperty("class", "title-btn");
    btn->setFixedSize(Theme::TitleBarHeight, Theme::TitleBarHeight);
    btn->setCursor(Qt::PointingHandCursor);
    return btn;
}

/// 输入框（带默认高度和占位符）
inline QLineEdit* lineEdit(const QString& placeholder = QString(),
                            QWidget* parent = nullptr)
{
    auto* le = new QLineEdit(parent);
    if (!placeholder.isEmpty()) {
        le->setPlaceholderText(placeholder);
    }
    le->setFixedHeight(Theme::InputHeight);
    return le;
}

/// 标题标签
inline QLabel* heading(const QString& text, QWidget* parent = nullptr)
{
    auto* lbl = new QLabel(text, parent);
    lbl->setProperty("heading", "true");
    return lbl;
}

/// 副标题标签
inline QLabel* subtitle(const QString& text, QWidget* parent = nullptr)
{
    auto* lbl = new QLabel(text, parent);
    lbl->setProperty("subtitle", "true");
    lbl->setWordWrap(true);
    return lbl;
}

/// 分组框
inline QGroupBox* section(const QString& title, QWidget* parent = nullptr)
{
    return new QGroupBox(title, parent);
}

/// Checkbox（带文本）
inline QCheckBox* checkBox(const QString& text, bool checked = false,
                            QWidget* parent = nullptr)
{
    auto* cb = new QCheckBox(text, parent);
    cb->setChecked(checked);
    return cb;
}

} // namespace Layout
