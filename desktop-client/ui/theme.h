#pragma once
#include <QString>
#include <QFont>
#include <QApplication>
#include <QObject>

// ============================================================================
// 主题模式枚举
// ============================================================================
enum class ThemeMode { Light, Dark };

// ============================================================================
// 颜色调色板 — 所有颜色值集中管理
// ============================================================================
struct ColorPalette {
    QString primary;
    QString primaryDark;
    QString primaryLight;
    QString bgPage;
    QString bgCard;
    QString bgTitleBar;
    QString bgButtonHover;
    QString textPrimary;
    QString textSecondary;
    QString textWhite;
    QString border;
    QString danger;
    QString hoverDanger;
    QString success;
    QString warning;
    QString bgDisabled;
    QString textDisabled;
    QString traceColor;
    QString debugColor;
    QString infoColor;
    QString warnColor;
    QString errorColor;
    QString headerBg;

    static ColorPalette light();
    static ColorPalette dark();
};

// ============================================================================
// ThemeManager 单例 — QObject，发射 modeChanged 信号
// ============================================================================
class ThemeManager : public QObject {
    Q_OBJECT
public:
    static ThemeManager* instance();

    ThemeMode mode() const;
    const ColorPalette& palette() const;

    void setMode(ThemeMode mode);
    QString buildStyleSheet() const;

signals:
    void modeChanged(ThemeMode mode);

private:
    ThemeManager(QObject* parent = nullptr);
    ThemeMode mode_ = ThemeMode::Light;
    ColorPalette palette_;
};

// ============================================================================
// Theme 命名空间 — 静态 token（间距/字号/圆角/控件尺寸，不随主题变化）
// ============================================================================
namespace Theme {

// ---- 便捷颜色访问 ----
inline const ColorPalette& color() { return ThemeManager::instance()->palette(); }

// ---- 字体排版 ----
inline constexpr const char* FontFamily  = "\"Microsoft YaHei\", \"Segoe UI\", sans-serif";
inline constexpr int FontSizeH1      = 20;
inline constexpr int FontSizeH2      = 16;
inline constexpr int FontSizeBody    = 14;
inline constexpr int FontSizeSmall   = 12;
inline constexpr int FontSizeCaption = 11;

// ---- 间距体系（4px 基准） ----
inline constexpr int Sp2  = 2;
inline constexpr int Sp4  = 4;
inline constexpr int Sp8  = 8;
inline constexpr int Sp12 = 12;
inline constexpr int Sp16 = 16;
inline constexpr int Sp24 = 24;
inline constexpr int Sp32 = 32;
inline constexpr int Sp40 = 40;
inline constexpr int Sp64 = 64;

inline constexpr int SpacingTight   = Sp4;
inline constexpr int SpacingDefault = Sp8;
inline constexpr int SpacingRelaxed = Sp12;
inline constexpr int SpacingWide    = Sp16;
inline constexpr int PaddingTight   = Sp8;
inline constexpr int PaddingDefault = Sp12;
inline constexpr int PaddingWide    = Sp16;
inline constexpr int SectionGap     = Sp24;

// ---- 圆角 ----
inline constexpr int RadiusSm   = 4;
inline constexpr int RadiusMd   = 8;
inline constexpr int Radius     = RadiusMd;

// ---- 控件尺寸 ----
inline constexpr int TitleBarHeight = 38;
inline constexpr int BtnHeight      = 36;
inline constexpr int InputHeight    = 36;
inline constexpr int IconSm  = 16;
inline constexpr int IconMd  = 20;
inline constexpr int IconLg  = 24;
inline constexpr int DialogMinWidth = 360;
inline constexpr int BorderWidth    = 1;
inline constexpr int BorderWFocus   = 2;
inline constexpr int ScrollBarWidth = 8;

} // namespace Theme
