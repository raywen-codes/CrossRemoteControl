#pragma once
#include <QWidget>
#include "../terminal/shell_frame.h"
#include <QString>
#include <QTimer>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <vector>

class TermEmulator;
class QScrollBar;
class QInputMethodEvent;

class TerminalWidget : public QWidget {
    Q_OBJECT
public:
    explicit TerminalWidget(const QString& sessionId, QWidget* parent = nullptr);
    ~TerminalWidget();

    void onShellFrame(const crc::shell::Frame& frame);
    QString sessionId() const { return session_id_; }

    // Multi-terminal multiplexing support
    void setTermId(uint16_t id) { term_id_ = id; }
    uint16_t termId() const { return term_id_; }

    // Set callback for sending frames to DataChannel
    void setFrameSender(std::function<void(const uint8_t*, size_t)> sender) {
        frame_sender_ = std::move(sender);
    }

protected:
    void resizeEvent(QResizeEvent* ev) override;
    void keyPressEvent(QKeyEvent* ev) override;
    void paintEvent(QPaintEvent* ev) override;
    void mousePressEvent(QMouseEvent* ev) override;
    void mouseMoveEvent(QMouseEvent* ev) override;
    void mouseReleaseEvent(QMouseEvent* ev) override;
    void mouseDoubleClickEvent(QMouseEvent* ev) override;
    void wheelEvent(QWheelEvent* ev) override;
    bool event(QEvent* ev) override;
    void inputMethodEvent(QInputMethodEvent* ev) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;

private:
    void drawContent(QPainter& p);
    void drawCursor(QPainter& p);
    void drawSelection(QPainter& p);
    void onDamage(int sr, int sc, int er, int ec);

    // Convert pixel position → terminal cell coordinates (screen-space)
    QPoint pixelToCell(QPoint pixel) const;
    // Virtual row → screen row (subtract scrollback offset)
    int virtualToScreenRow(int virtualRow) const;

    // Keyboard helpers
    void sendKeyToEmulator(QKeyEvent* ev);
    void sendPaste(const QString& text);
    void copySelection();

    // Output drain (called after emulator generates keyboard responses)
    void drainEmulatorOutput();

    // Update scrollbar range (called after emulator state changes)
    void updateScrollbar();

    QString session_id_;
    std::unique_ptr<TermEmulator> emulator_;

    // Font metrics
    QFont mono_font_;
    int char_width_  = 9;
    int char_height_ = 18;
    int font_ascent_ = 14;

    // Cursor blink
    QTimer cursor_timer_;
    bool   cursor_blink_on_ = true;

    // Selection
    bool    selecting_     = false;
    QPoint  sel_start_;    // cell coordinates (virtual rows)
    QPoint  sel_end_;
    QPoint  sel_anchor_;   // where mouse was pressed (for shift-click extend)
    bool    has_selection_ = false;

    // Supported mouse protocol by remote app
    bool remote_mouse_enabled_ = false;

    // Multi-terminal multiplexing
    uint16_t term_id_ = 0;  // terminal identifier for multiplexing
    std::function<void(const uint8_t*, size_t)> frame_sender_;  // callback to send frames via DataChannel

    // Scrollback
    QScrollBar* scrollbar_ = nullptr;
    int scroll_offset_ = 0;       // 0 = at bottom; >0 = scrolled up by N rows
    static constexpr int kScrollbarWidth = 12;
};
