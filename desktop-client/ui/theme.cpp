#include "theme.h"
#include <QWidget>
#include <QStyle>

// ============================================================================
// ColorPalette — 双调色板定义
// ============================================================================

ColorPalette ColorPalette::light() {
    return {
        /* primary        */ QStringLiteral("#7C5CBF"),
        /* primaryDark    */ QStringLiteral("#6B4FAE"),
        /* primaryLight   */ QStringLiteral("#9B7FD4"),
        /* bgPage         */ QStringLiteral("#F5F0FF"),
        /* bgCard         */ QStringLiteral("#FFFFFF"),
        /* bgTitleBar     */ QStringLiteral("#5A3F9C"),
        /* bgButtonHover  */ QStringLiteral("#F0EBF8"),
        /* textPrimary    */ QStringLiteral("#2D2040"),
        /* textSecondary  */ QStringLiteral("#7A7290"),
        /* textWhite      */ QStringLiteral("#FFFFFF"),
        /* border         */ QStringLiteral("#D4C5F0"),
        /* danger         */ QStringLiteral("#E0556A"),
        /* hoverDanger    */ QStringLiteral("#C94055"),
        /* success        */ QStringLiteral("#4CAF82"),
        /* warning        */ QStringLiteral("#F0A030"),
        /* bgDisabled     */ QStringLiteral("#C0B8D4"),
        /* textDisabled   */ QStringLiteral("#9A92B0"),
        /* traceColor     */ QStringLiteral("#9E9E9E"),
        /* debugColor     */ QStringLiteral("#42A5F5"),
        /* infoColor      */ QStringLiteral("#4CAF82"),
        /* warnColor      */ QStringLiteral("#F0A030"),
        /* errorColor     */ QStringLiteral("#E0556A"),
        /* headerBg       */ QStringLiteral("#6B4FAE"),
    };
}

ColorPalette ColorPalette::dark() {
    return {
        /* primary        */ QStringLiteral("#9B7FD4"),
        /* primaryDark    */ QStringLiteral("#7C5CBF"),
        /* primaryLight   */ QStringLiteral("#B8A0E8"),
        /* bgPage         */ QStringLiteral("#1A1525"),
        /* bgCard         */ QStringLiteral("#2D2440"),
        /* bgTitleBar     */ QStringLiteral("#1E1635"),
        /* bgButtonHover  */ QStringLiteral("#3A2E50"),
        /* textPrimary    */ QStringLiteral("#E8E0F0"),
        /* textSecondary  */ QStringLiteral("#A098B8"),
        /* textWhite      */ QStringLiteral("#FFFFFF"),
        /* border         */ QStringLiteral("#3D3060"),
        /* danger         */ QStringLiteral("#E0556A"),
        /* hoverDanger    */ QStringLiteral("#C94055"),
        /* success        */ QStringLiteral("#4CAF82"),
        /* warning        */ QStringLiteral("#F0A030"),
        /* bgDisabled     */ QStringLiteral("#4A3E60"),
        /* textDisabled   */ QStringLiteral("#6A6290"),
        /* traceColor     */ QStringLiteral("#9E9E9E"),
        /* debugColor     */ QStringLiteral("#42A5F5"),
        /* infoColor      */ QStringLiteral("#4CAF82"),
        /* warnColor      */ QStringLiteral("#F0A030"),
        /* errorColor     */ QStringLiteral("#E0556A"),
        /* headerBg       */ QStringLiteral("#2D1F4E"),
    };
}

// ============================================================================
// ThemeManager 单例
// ============================================================================

ThemeManager* ThemeManager::instance() {
    static ThemeManager inst;
    return &inst;
}

ThemeManager::ThemeManager(QObject* parent)
    : QObject(parent)
    , palette_(ColorPalette::light())
{}

ThemeMode ThemeManager::mode() const { return mode_; }

const ColorPalette& ThemeManager::palette() const { return palette_; }

void ThemeManager::setMode(ThemeMode mode) {
    if (mode_ == mode) return;
    mode_ = mode;
    palette_ = (mode == ThemeMode::Dark) ? ColorPalette::dark() : ColorPalette::light();
    qApp->setStyleSheet(buildStyleSheet());
    emit modeChanged(mode);
}

QString ThemeManager::buildStyleSheet() const {
    const auto& c = palette_;
    return QStringLiteral(R"(
        /* ---- 全局默认 ---- */
        * {
            font-family: %1;
            font-size: %2px;
            color: %3;
        }
        QMainWindow, QDialog, QWidget {
            background-color: %4;
        }

        /* ---- 对话框 ---- */
        QDialog {
            background-color: %5;
            border-radius: %6px;
        }

        /* ---- 输入框 ---- */
        QLineEdit {
            background: %5;
            border: %7px solid %8;
            border-radius: %6px;
            padding: %9px %10px;
            min-height: %11px;
            color: %3;
        }
        QLineEdit:focus {
            border-color: %12;
            border-width: %13px;
        }
        QLineEdit[state="error"] {
            border-color: %14;
        }

        /* ---- 按钮基础 ---- */
        QPushButton {
            background: %12;
            color: %15;
            border: none;
            border-radius: %6px;
            padding: 6px 20px;
            min-height: %11px;
            font-weight: bold;
        }
        QPushButton:hover {
            background: %16;
        }
        QPushButton:pressed {
            background: %17;
        }
        QPushButton:disabled {
            background: %18;
            color: %19;
        }

        /* ---- 扁平按钮 ---- */
        QPushButton[flat="true"] {
            background: transparent;
            color: %12;
            border: %7px solid %8;
        }
        QPushButton[flat="true"]:hover {
            background: %4;
            border-color: %12;
        }

        /* ---- 图标按钮 ---- */
        QPushButton[class="icon"] {
            background: transparent;
            border: none;
            border-radius: %20px;
            padding: 2px;
            min-height: 0;
        }
        QPushButton[class="icon"]:hover {
            background: %21;
        }

        /* ---- 危险按钮 ---- */
        QPushButton[class="danger"] {
            background: %14;
            color: %15;
        }
        QPushButton[class="danger"]:hover {
            background: %22;
        }
        QPushButton[class="danger"]:pressed {
            background: #B8404A;
        }

        /* ---- 标题栏按钮 ---- */
        QPushButton[class="title-btn"] {
            background: transparent;
            color: %15;
            border: none;
            border-radius: 0;
            padding: 0;
            min-height: 0;
            font-weight: normal;
            font-size: %23px;
        }
        QPushButton[class="title-btn"]:hover {
            background: rgba(255,255,255,0.15);
        }
        QPushButton[class="title-btn"][state="close"]:hover {
            background: #E81123;
        }

        /* ---- 下拉框 ---- */
        QComboBox {
            background: %5;
            border: %7px solid %8;
            border-radius: %6px;
            padding: %9px %10px;
            min-height: %11px;
            color: %3;
        }
        QComboBox:focus {
            border-color: %12;
        }
        QComboBox::drop-down {
            border: none;
            width: %24px;
        }

        /* ---- 标签页 ---- */
        QTabWidget::pane {
            border: %7px solid %8;
            border-radius: %6px;
            background: %5;
        }
        QTabBar {
            background: %21;
        }
        QTabBar::tab {
            background: transparent;
            color: %25;
            padding: %27px %24px;
            font-size: %26px;
        }
        QTabBar::tab:selected {
            background: %5;
            color: %12;
            font-weight: bold;
        }
        QTabBar::tab:hover:!selected {
            background: %21;
            color: %3;
        }

        /* ---- 左侧自定义导航栏 ---- */
        QWidget[class="sidebar"] {
            background: %21;
        }
        QPushButton[class="sidebar-btn"] {
            background: transparent;
            color: %25;
            border: none;
            border-radius: %20px;
            padding: %10px %27px;
            text-align: left;
            font-size: %26px;
            font-weight: normal;
        }
        QPushButton[class="sidebar-btn"]:hover {
            background: %21;
            color: %3;
        }
        QPushButton[class="sidebar-btn"]:checked {
            background: %5;
            color: %12;
            font-weight: bold;
        }
        QPushButton[class="sidebar-close"] {
            background: transparent;
            color: %25;
            border: none;
            border-radius: %20px;
            padding: 0;
            min-height: 0;
            font-weight: normal;
        }
        QPushButton[class="sidebar-close"]:hover {
            background: %14;
            color: %15;
        }
        QWidget[class="sidebar-row"] {
            background: transparent;
        }

        /* ---- 设备列表 ---- */
        QListWidget[class="device-list"] {
            background: transparent;
            border: none;
            outline: none;
        }
        QListWidget[class="device-list"]::item {
            color: %25;
            padding: %9px %10px;
            border-radius: %20px;
        }
        QListWidget[class="device-list"]::item:selected {
            background: %12;
            color: %15;
        }
        QListWidget[class="device-list"]::item:hover:!selected {
            background: %21;
            color: %3;
        }

        /* ---- 分组框 ---- */
        QGroupBox {
            font-weight: bold;
            color: %3;
            border: %7px solid %8;
            border-radius: %6px;
            margin-top: %10px;
            padding: %27px %10px %10px %10px;
        }
        QGroupBox::title {
            subcontrol-origin: margin;
            left: %10px;
            padding: 0 6px;
        }

        /* ---- 标签文本 ---- */
        QLabel[heading="true"] {
            font-size: %28px;
            font-weight: bold;
            color: %3;
        }
        QLabel[subtitle="true"] {
            font-size: %23px;
            color: %25;
        }
        QLabel[status="danger"] {
            color: %14;
        }
        QLabel[status="success"] {
            color: %29;
        }
        QLabel[status="warning"] {
            color: %30;
        }
        QLabel[class="subtle"] {
            color: %25;
            background: transparent;
            font-size: %31px;
        }

        /* ---- 标签 + 复选框背景强制透明 ---- */
        QLabel {
            background: transparent;
        }
        QCheckBox {
            background: transparent;
            color: %3;
        }

        /* ---- 标题栏 ---- */
        QWidget[class="title-bar"] {
            background: %32;
        }

        /* ---- Header Banner ---- */
        QWidget[class="header-banner"] {
            background: %33;
        }

        /* ---- 远程视图 ---- */
        QWidget[class="remote-view"] {
            background: #1A1A2E;
        }

        /* ---- 终端视图 ---- */
        QWidget[class="terminal"] {
            background: #1E1E1E;
        }

        /* ---- 分割器 ---- */
        QSplitter::handle {
            background: %8;
            width: 1px;
            height: 1px;
        }

        /* ---- 状态栏 ---- */
        QStatusBar {
            background: %5;
            color: %25;
            border-top: %7px solid %8;
            padding: 2px %9px;
        }

        /* ---- 滚动条 ---- */
        QScrollBar:vertical {
            width: %34px;
            background: transparent;
        }
        QScrollBar::handle:vertical {
            background: %8;
            border-radius: %20px;
            min-height: 30px;
        }
        QScrollBar::handle:vertical:hover {
            background: %16;
        }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
            height: 0;
        }

        /* ---- 滚动区域 ---- */
        QScrollArea {
            border: none;
            background: transparent;
        }

        /* ---- 日志等级按钮 ---- */
        QPushButton[class="level-btn"] {
            background: transparent;
            color: %25;
            border: %7px solid %8;
            border-radius: %6px;
            padding: 6px 14px;
            min-height: %11px;
            font-weight: normal;
        }
        QPushButton[class="level-btn"]:hover {
            border-color: %12;
            color: %3;
        }
        QPushButton[class="level-btn"]:checked {
            color: %15;
            font-weight: bold;
            border-color: transparent;
        }
        QPushButton[class="level-btn"][level="trace"]:checked {
            background: %35;
        }
        QPushButton[class="level-btn"][level="debug"]:checked {
            background: %36;
        }
        QPushButton[class="level-btn"][level="info"]:checked {
            background: %37;
        }
        QPushButton[class="level-btn"][level="warn"]:checked {
            background: %38;
        }
        QPushButton[class="level-btn"][level="error"]:checked {
            background: %39;
        }

        /* ---- 主题切换按钮 ---- */
        QPushButton[class="theme-btn"] {
            background: transparent;
            color: %25;
            border: %7px solid %8;
            border-radius: %6px;
            padding: 8px 20px;
            min-height: %11px;
            font-weight: normal;
        }
        QPushButton[class="theme-btn"]:hover {
            border-color: %12;
            color: %3;
        }
        QPushButton[class="theme-btn"]:checked {
            background: %12;
            color: %15;
            border-color: %12;
            font-weight: bold;
        }
    )")
    .arg(Theme::FontFamily)          // %1
    .arg(Theme::FontSizeBody)        // %2
    .arg(c.textPrimary)              // %3
    .arg(c.bgPage)                   // %4
    .arg(c.bgCard)                   // %5
    .arg(Theme::RadiusMd)            // %6
    .arg(Theme::BorderWidth)         // %7
    .arg(c.border)                   // %8
    .arg(Theme::SpacingTight)        // %9
    .arg(Theme::SpacingDefault)      // %10
    .arg(Theme::InputHeight)         // %11
    .arg(c.primary)                  // %12
    .arg(Theme::BorderWFocus)        // %13
    .arg(c.danger)                   // %14
    .arg(c.textWhite)                // %15
    .arg(c.primaryLight)             // %16
    .arg(c.primaryDark)              // %17
    .arg(c.bgDisabled)               // %18
    .arg(c.textDisabled)             // %19
    .arg(Theme::RadiusSm)            // %20
    .arg(c.bgButtonHover)            // %21
    .arg(c.hoverDanger)              // %22
    .arg(Theme::FontSizeSmall)       // %23
    .arg(Theme::IconLg)              // %24
    .arg(c.textSecondary)            // %25
    .arg(Theme::FontSizeH2)          // %26
    .arg(Theme::SpacingWide)         // %27
    .arg(Theme::FontSizeH1)          // %28
    .arg(c.success)                  // %29
    .arg(c.warning)                  // %30
    .arg(Theme::FontSizeCaption)     // %31
    .arg(c.bgTitleBar)               // %32
    .arg(c.headerBg)                 // %33
    .arg(Theme::ScrollBarWidth)      // %34
    .arg(c.traceColor)               // %35
    .arg(c.debugColor)               // %36
    .arg(c.infoColor)                // %37
    .arg(c.warnColor)                // %38
    .arg(c.errorColor);              // %39
}

