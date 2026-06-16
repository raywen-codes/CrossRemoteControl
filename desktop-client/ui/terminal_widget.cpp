#include "terminal_widget.h"
#include "../terminal/term_emulator.h"
#include "../terminal/shell_frame.h"
#include <QResizeEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QPainter>
#include <QFont>
#include <QFontMetrics>
#include <QJsonDocument>
#include <QJsonObject>
#include <QClipboard>
#include <QApplication>
#include <QScrollBar>
#include <QInputMethodEvent>
#include <spdlog/spdlog.h>
#include <vterm.h>

using namespace crc::shell;

// ---- Qt -> VTermModifier ----
// Note: VTERM_MOD_SUPER (Windows key) is not defined in libvterm v0.3.x,
// so we map Meta to ALT (closest equivalent)
static int qtModsToVTerm(Qt::KeyboardModifiers qm) {
    int m = VTERM_MOD_NONE;
    if (qm & Qt::ShiftModifier)   m |= VTERM_MOD_SHIFT;
    if (qm & Qt::ControlModifier) m |= VTERM_MOD_CTRL;
    if (qm & Qt::AltModifier)     m |= VTERM_MOD_ALT;
    if (qm & Qt::MetaModifier)    m |= VTERM_MOD_ALT;
    return m;
}

// ---- Qt::Key -> VTermKey ----
static int qtKeyToVTerm(int qk) {
    switch (qk) {
    case Qt::Key_Up:        return VTERM_KEY_UP;
    case Qt::Key_Down:      return VTERM_KEY_DOWN;
    case Qt::Key_Left:      return VTERM_KEY_LEFT;
    case Qt::Key_Right:     return VTERM_KEY_RIGHT;
    case Qt::Key_Home:      return VTERM_KEY_HOME;
    case Qt::Key_End:       return VTERM_KEY_END;
    case Qt::Key_PageUp:    return VTERM_KEY_PAGEUP;
    case Qt::Key_PageDown:  return VTERM_KEY_PAGEDOWN;
    case Qt::Key_Insert:    return VTERM_KEY_INS;
    case Qt::Key_Delete:    return VTERM_KEY_DEL;
    case Qt::Key_Backspace: return VTERM_KEY_BACKSPACE;
    case Qt::Key_Return:
    case Qt::Key_Enter:     return VTERM_KEY_ENTER;
    case Qt::Key_Tab:       return VTERM_KEY_TAB;
    case Qt::Key_Escape:    return VTERM_KEY_ESCAPE;
    default: break;
    }
    if (qk >= Qt::Key_F1 && qk <= Qt::Key_F12)
        return VTERM_KEY_FUNCTION(qk - Qt::Key_F1 + 1);
    return -1; // not a special key
}

// ---- Cursor blink interval ----
static constexpr int kCursorBlinkMs = 530;

// ===================================================================
//  Construction
// ===================================================================
TerminalWidget::TerminalWidget(const QString& sessionId, QWidget* parent)
    : QWidget(parent), session_id_(sessionId) {

    setProperty("class", "terminal");
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled, true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMouseTracking(true);        // needed for selection

    // Font — Consolas or system fixed-width with CJK fallback
    mono_font_ = QFont("Consolas", 12);
    mono_font_.setStyleHint(QFont::Monospace);
    mono_font_.setFamilies({"Consolas", "Microsoft YaHei Mono", "SimSun", "Courier New", "monospace"});
    QFontMetrics fm(mono_font_);
    char_width_  = fm.horizontalAdvance('M');
    char_height_ = fm.height();
    font_ascent_ = fm.ascent();

    // Emulator
    TermEmuConfig cfg;
    cfg.cols       = 80;
    cfg.rows       = 24;
    cfg.scrollback = 2000;
    emulator_ = std::make_unique<TermEmulator>(cfg);

    // Damage → request repaint
    emulator_->setDamageCallback([this](int sr, int sc, int er, int ec) {
        onDamage(sr, sc, er, ec);
    });

    // Title change
    emulator_->setTitleCallback([this](const std::string& title) {
        setWindowTitle(QString::fromStdString(title));
    });

    // Bell → visual flash
    emulator_->setBellCallback([this]() {
        // Could add a brief visual flash; for now no-op
        SPDLOG_DEBUG("[Term] Bell");
    });

    // Mouse protocol negotiation
    emulator_->setMouseModeCallback([this](bool enabled) {
        remote_mouse_enabled_ = enabled;
        // Clear any in-progress selection when remote takes over mouse
        if (enabled) {
            selecting_     = false;
            has_selection_ = false;
            update();
        }
    });

    setMinimumSize(320, 200);

    // Cursor blink timer
    cursor_timer_.setInterval(kCursorBlinkMs);
    connect(&cursor_timer_, &QTimer::timeout, this, [this]() {
        cursor_blink_on_ = !cursor_blink_on_;
        // Repaint cursor cell only
        if (emulator_) {
            int r = emulator_->cursorRow();
            int c = emulator_->cursorCol();
            update(QRect(c * char_width_, r * char_height_, char_width_, char_height_));
        }
    });
    cursor_timer_.start();

    // Scrollbar — 仅用于内部状态管理, 始终隐藏
    scrollbar_ = new QScrollBar(Qt::Vertical, this);
    scrollbar_->setRange(0, 0);
    scrollbar_->setValue(0);
    scrollbar_->setSingleStep(1);
    scrollbar_->setPageStep(emulator_->rows());
    scrollbar_->hide();
    // 设置 scrollbar 策略为 AlwaysOff, 防止意外显示
    scrollbar_->setVisible(false);
}

TerminalWidget::~TerminalWidget() = default;

// ===================================================================
//  Incoming shell data (frame protocol)
// ===================================================================
void TerminalWidget::onShellFrame(const crc::shell::Frame& frame) {
    if (!emulator_) return;

    // 记录当前 scrollback 行数以检测变化
    int prevSbLines = emulator_->scrollbackLines();
    bool wasAtBottom = (scroll_offset_ == 0);

    switch (frame.type) {
    case kTypeTermData: {
        // 终端输出 → feed to emulator
        emulator_->feed(reinterpret_cast<const char*>(frame.payload.data()),
                        frame.payload.size());
        drainEmulatorOutput();
        break;
    }
    case kTypeTermResize:
        SPDLOG_DEBUG("[Term] Remote resize frame received, {} bytes", frame.payload.size());
        break;

    default:
        // Unknown frame type — treat payload as raw terminal data
        emulator_->feed(reinterpret_cast<const char*>(frame.payload.data()),
                        frame.payload.size());
        drainEmulatorOutput();
        break;
    }

    // 自动滚动：在底部时自动跟随，在查看历史时保持位置
    int newSbLines = emulator_->scrollbackLines();
    int sbAdded = newSbLines - prevSbLines;
    if (wasAtBottom) {
        scroll_offset_ = 0;
    } else {
        scroll_offset_ += sbAdded;
    }
    scroll_offset_ = qBound(0, scroll_offset_, newSbLines);
    updateScrollbar();
    update();
}

// ===================================================================
//  Frame sending with term_id multiplexing
// ===================================================================
// ---- Drain encoded output from the emulator and send to remote ----
void TerminalWidget::drainEmulatorOutput() {
    QByteArray out = emulator_->flushOutput();
    if (out.isEmpty()) return;

    if (frame_sender_) {
        auto frame = encodeTermData(term_id_,
            reinterpret_cast<const uint8_t*>(out.constData()),
            static_cast<size_t>(out.size()));
        frame_sender_(frame.data(), frame.size());
    }
}

// ===================================================================
//  Keyboard input
// ===================================================================
void TerminalWidget::sendKeyToEmulator(QKeyEvent* ev) {
    if (!emulator_) return;

    int mods = qtModsToVTerm(ev->modifiers());

    // Distinguish pure Ctrl from other modifier combos
    bool isCtrlOnly = (ev->modifiers() == Qt::ControlModifier) ||
                      (ev->modifiers() == (Qt::ControlModifier | Qt::KeypadModifier));

    QString text = ev->text();
    if (!text.isEmpty() && text[0].unicode() != 127) { // DEL (127) is special key
        uint32_t cp = text[0].unicode();
        // Route to keyboardUnichar when:
        //   - Printable chars (>=32, incl. CJK, Latin, digits, symbols)
        //   - Ctrl+letter control chars (<32, sent WITHOUT CTRL mod —
        //     the char already encodes Ctrl, e.g. 0x03 = Ctrl+C)
        // Everything else (Enter \r, Backspace \b, Tab \t, Esc \x1b, etc.)
        //   falls through to the keyboardKey path below.
        if (cp >= 32) {
            for (const QChar& ch : text) {
                emulator_->keyboardUnichar(ch.unicode(), mods);
            }
            drainEmulatorOutput();
            return;
        }
        if (isCtrlOnly && cp > 0 && cp < 32) {
            // Control char (0x01–0x1F) already represents Ctrl+letter;
            // strip CTRL from mods to avoid double-encoding (e.g. CSI u)
            int stripped = mods & ~VTERM_MOD_CTRL;
            for (const QChar& ch : text) {
                emulator_->keyboardUnichar(ch.unicode(), stripped);
            }
            drainEmulatorOutput();
            return;
        }
        // Non-Ctrl control chars (Enter, Tab, Backspace, etc.) fall through
    }

    // Special keys: Enter, Backspace, Tab, Escape, Delete, arrows, F-keys, etc.
    int vk = qtKeyToVTerm(ev->key());
    if (vk >= 0) {
        emulator_->keyboardKey(vk, mods);
    }
    drainEmulatorOutput();
}

void TerminalWidget::sendPaste(const QString& text) {
    if (!emulator_ || text.isEmpty()) return;
    // Bracketed paste via raw escape sequences (more portable than VTERM_KEY_PASTE_START/END)
    emulator_->feed("\x1b[200~", 6);
    for (const QChar& ch : text) {
        if (ch == '\n' || ch == '\r') {
            emulator_->keyboardKey(VTERM_KEY_ENTER, VTERM_MOD_NONE);
        } else {
            emulator_->keyboardUnichar(ch.unicode(), VTERM_MOD_NONE);
        }
    }
    emulator_->feed("\x1b[201~", 6);
    drainEmulatorOutput();
}

void TerminalWidget::keyPressEvent(QKeyEvent* ev) {
    if (!emulator_) {
        QWidget::keyPressEvent(ev);
        return;
    }

    // ---- Local shortcuts (not sent to remote) ----
    if (ev->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier)) {
        switch (ev->key()) {
        case Qt::Key_C:
            copySelection();
            return;
        case Qt::Key_V:
            sendPaste(QApplication::clipboard()->text(QClipboard::Clipboard));
            return;
        default: break;
        }
    }
    // Allow plain Ctrl+V as paste too (no shift needed for convenience)
    if (ev->modifiers() == Qt::ControlModifier && ev->key() == Qt::Key_V) {
        sendPaste(QApplication::clipboard()->text(QClipboard::Clipboard));
        return;
    }

    // Any non‑navigation key → jump to bottom so the user sees their input
    // PageUp/PageDown are preserved for scrollback browsing
    if (scroll_offset_ > 0) {
        if (ev->key() != Qt::Key_PageUp && ev->key() != Qt::Key_PageDown) {
            scroll_offset_ = 0;
            updateScrollbar();
            update();
        }
    }

    // Everything else → encode via emulator and send to remote
    sendKeyToEmulator(ev);
}

// ===================================================================
//  Resize
// ===================================================================
void TerminalWidget::resizeEvent(QResizeEvent* ev) {
    QWidget::resizeEvent(ev);

    if (emulator_ && char_width_ > 0 && char_height_ > 0) {
        int cols = qMax(width() / char_width_, 20);
        int rows = qMax(height() / char_height_, 5);
        if (cols != emulator_->cols() || rows != emulator_->rows()) {
            emulator_->resize(cols, rows);
            // 直接通过 frame_sender_ 发送 v2 resize 帧
            if (frame_sender_) {
                auto frm = encodeTermResize(term_id_,
                    static_cast<uint16_t>(cols),
                    static_cast<uint16_t>(rows));
                frame_sender_(frm.data(), frm.size());
            }
            updateScrollbar();
        }
    }
    // Always repaint on resize — fills newly exposed area with background.
    update();
}

// ===================================================================
//  Mouse events
// ===================================================================
QPoint TerminalWidget::pixelToCell(QPoint pixel) const {
    int col = pixel.x() / char_width_;
    int row = pixel.y() / char_height_;
    col = qBound(0, col, emulator_ ? emulator_->cols() - 1 : 0);
    row = qBound(0, row, emulator_ ? emulator_->rows() - 1 : 0);
    // 转换为虚拟行号（含 scrollback）
    if (emulator_) {
        row += emulator_->scrollbackLines() - scroll_offset_;
    }
    return QPoint(col, row);
}

int TerminalWidget::virtualToScreenRow(int virtualRow) const {
    if (!emulator_) return virtualRow;
    return virtualRow - emulator_->scrollbackLines() + scroll_offset_;
}

void TerminalWidget::updateScrollbar() {
    if (!emulator_ || !scrollbar_) return;
    int sbLines = emulator_->scrollbackLines();
    if (sbLines > 0) {
        scrollbar_->setRange(0, sbLines);
        scrollbar_->setPageStep(emulator_->rows());
        if (scroll_offset_ == 0) {
            scrollbar_->setValue(sbLines);
        }
        // scrollbar 始终隐藏, 仅用于内部状态追踪
    } else {
        scrollbar_->setRange(0, 0);
        scroll_offset_ = 0;
    }
}

void TerminalWidget::mousePressEvent(QMouseEvent* ev) {
    if (!emulator_) return;

    QPoint cell = pixelToCell(ev->pos());
    int mods = qtModsToVTerm(ev->modifiers());

    // Forward to remote first if mouse protocol is enabled
    if (remote_mouse_enabled_) {
        int btn = (ev->button() == Qt::LeftButton)  ? 1
                : (ev->button() == Qt::MiddleButton) ? 2
                : (ev->button() == Qt::RightButton)  ? 3 : 0;
        if (btn) {
            emulator_->mouseButton(btn, true, mods);
            drainEmulatorOutput();
        }
        return;
    }

    if (ev->button() == Qt::LeftButton) {
        // Start selection
        selecting_     = true;
        sel_start_     = cell;
        sel_end_       = cell;
        sel_anchor_    = cell;
        has_selection_ = false;
    } else if (ev->button() == Qt::RightButton) {
        if (has_selection_) {
            // Right-click with selection → copy
            copySelection();
        } else {
            // Right-click without selection → paste (like Windows Terminal)
            sendPaste(QApplication::clipboard()->text(QClipboard::Clipboard));
        }
    }
}

void TerminalWidget::mouseMoveEvent(QMouseEvent* ev) {
    if (!emulator_) return;

    if (remote_mouse_enabled_) {
        int mods = qtModsToVTerm(ev->modifiers());
        QPoint cell = pixelToCell(ev->pos());
        emulator_->mouseMove(cell.y(), cell.x(), mods);
        drainEmulatorOutput();
        return;
    }

    if (selecting_) {
        QPoint cell = pixelToCell(ev->pos());
        sel_end_ = cell;
        has_selection_ = (sel_start_ != sel_end_);
        update();
    }
}

void TerminalWidget::mouseReleaseEvent(QMouseEvent* ev) {
    if (!emulator_) return;

    if (remote_mouse_enabled_) {
        int mods = qtModsToVTerm(ev->modifiers());
        int btn = (ev->button() == Qt::LeftButton)  ? 1
                : (ev->button() == Qt::MiddleButton) ? 2
                : (ev->button() == Qt::RightButton)  ? 3 : 0;
        if (btn) {
            emulator_->mouseButton(btn, false, mods);
            drainEmulatorOutput();
        }
        return;
    }

    if (ev->button() == Qt::LeftButton && selecting_) {
        selecting_ = false;
        if (sel_start_ == sel_end_) {
            has_selection_ = false;
        }
        update();
    }
}

void TerminalWidget::mouseDoubleClickEvent(QMouseEvent* ev) {
    if (!emulator_) return;
    if (remote_mouse_enabled_) return; // let it pass through to press/release

    if (ev->button() == Qt::LeftButton) {
        QPoint cell = pixelToCell(ev->pos());
        // Select current row (word-level selection can be refined later)
        sel_start_     = QPoint(0, cell.y());
        sel_end_       = QPoint(emulator_->cols() - 1, cell.y());
        has_selection_ = true;
        selecting_     = false;
        update();
    }
}

void TerminalWidget::wheelEvent(QWheelEvent* ev) {
    if (!emulator_) return;

    if (remote_mouse_enabled_) {
        int mods = qtModsToVTerm(ev->modifiers());
        int btn = ev->angleDelta().y() > 0 ? 4 : 5; // up=4, down=5
        emulator_->mouseButton(btn, true, mods);
        emulator_->mouseButton(btn, false, mods);
        drainEmulatorOutput();
        return;
    }

    // 终端滚动 (反转方向：上滚 → 查看更新的内容, 下滚 → 查看更早的历史)
    int delta = ev->angleDelta().y();
    int lines = delta / 120 * 3;  // 3 lines per wheel step
    scroll_offset_ = qBound(0, scroll_offset_ + lines, emulator_->scrollbackLines());
    updateScrollbar();
    update();
}

// ===================================================================
//  IME (Input Method) — 中文输入法支持
// ===================================================================
void TerminalWidget::inputMethodEvent(QInputMethodEvent* ev) {
    if (!emulator_) {
        QWidget::inputMethodEvent(ev);
        return;
    }

    // Send committed text (IME final result) to remote via emulator
    QString commit = ev->commitString();
    if (!commit.isEmpty()) {
        for (const QChar& ch : commit) {
            emulator_->keyboardUnichar(ch.unicode(), VTERM_MOD_NONE);
        }
        drainEmulatorOutput();
    }

    // Preedit (composing text) — we don't render it locally;
    // the IME handles its own candidate window via inputMethodQuery below.
}

QVariant TerminalWidget::inputMethodQuery(Qt::InputMethodQuery query) const {
    if (!emulator_)
        return QWidget::inputMethodQuery(query);

    switch (query) {
    case Qt::ImCursorRectangle: {
        // Tell IME where the cursor is so the candidate window opens nearby
        int x = emulator_->cursorCol() * char_width_;
        int y = emulator_->cursorRow() * char_height_;
        return QRect(x, y, char_width_, char_height_);
    }
    case Qt::ImEnabled:
        return true;
    case Qt::ImHints:
        // Do NOT prefer Latin — we want CJK IME to activate
        return QVariant(static_cast<int>(Qt::ImhNone));
    default:
        return QWidget::inputMethodQuery(query);
    }
}

// ===================================================================
//  Copy selection
// ===================================================================
void TerminalWidget::copySelection() {
    if (!emulator_ || !has_selection_) return;

    // 手动提取文本（支持 scrollback 区域）
    int sr = qMin(sel_start_.y(), sel_end_.y());
    int er = qMax(sel_start_.y(), sel_end_.y());
    int sc = qMin(sel_start_.x(), sel_end_.x());
    int ec = qMax(sel_start_.x(), sel_end_.x());

    std::string text;
    for (int r = sr; r <= er; ++r) {
        if (r > sr) text += '\n';
        for (int c = sc; c <= ec; ++c) {
            TermCell cell = emulator_->getCellAbsolute(r, c);
            uint32_t cp = cell.codepoints[0];
            if (cp == 0 || cp == ' ') {
                text += ' ';
            } else if (cp < 0x80) {
                text += static_cast<char>(cp);
            } else if (cp < 0x800) {
                text += static_cast<char>(0xC0 | (cp >> 6));
                text += static_cast<char>(0x80 | (cp & 0x3F));
            } else if (cp < 0x10000) {
                text += static_cast<char>(0xE0 | (cp >> 12));
                text += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                text += static_cast<char>(0x80 | (cp & 0x3F));
            } else {
                text += static_cast<char>(0xF0 | (cp >> 18));
                text += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
                text += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                text += static_cast<char>(0x80 | (cp & 0x3F));
            }
        }
    }

    if (!text.empty()) {
        QApplication::clipboard()->setText(QString::fromUtf8(text.c_str()));
        SPDLOG_DEBUG("[Term] Copied {} chars to clipboard", text.size());

        // 复制后自动取消选中
        has_selection_ = false;
        update();
    }
}

// ===================================================================
//  Focus events → cursor blink
// ===================================================================
bool TerminalWidget::event(QEvent* ev) {
    // 拦截 Tab/Backtab，防止 Qt 将其用于焦点导航而非发送到远程终端
    if (ev->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(ev);
        if (ke->key() == Qt::Key_Tab || ke->key() == Qt::Key_Backtab) {
            keyPressEvent(ke);
            return true;
        }
    }
    if (ev->type() == QEvent::FocusIn) {
        cursor_blink_on_ = true;
        cursor_timer_.start();
        update();
    } else if (ev->type() == QEvent::FocusOut) {
        cursor_timer_.stop();
        cursor_blink_on_ = false;
        update();
    }
    return QWidget::event(ev);
}

// ===================================================================
//  Rendering
// ===================================================================
void TerminalWidget::paintEvent(QPaintEvent* ev) {
    QWidget::paintEvent(ev);
    QPainter painter(this);
    // 内容区占满整个 widget (scrollbar 已永久隐藏)
    painter.fillRect(rect(), QColor(30, 30, 30));
    drawContent(painter);
    drawSelection(painter);
    drawCursor(painter);
}

void TerminalWidget::drawContent(QPainter& p) {
    if (!emulator_) return;

    p.setFont(mono_font_);

    int cols = emulator_->cols();
    int rows = emulator_->rows();
    int sbLines = emulator_->scrollbackLines();
    int absTopRow = sbLines - scroll_offset_;  // first visible absolute row

    for (int r = 0; r < rows; ++r) {
        int absRow = absTopRow + r;
        if (absRow < 0 || absRow >= emulator_->totalRows()) continue;

        for (int c = 0; c < cols; ++c) {
            TermCell cell = emulator_->getCellAbsolute(absRow, c);
            int cellW = cell.width;  // 1 = normal, 2 = CJK wide char

            int x = c * char_width_;
            int y = r * char_height_;

            // Background
            QColor bg(cell.bg_r, cell.bg_g, cell.bg_b);
            if (cell.reverse) {
                QColor tmpFg(cell.fg_r, cell.fg_g, cell.fg_b);
                bg = tmpFg;
            }
            p.fillRect(x, y, char_width_ * cellW, char_height_, bg);

            // Foreground character
            uint32_t cp = cell.codepoints[0];
            if (cp && cp != ' ') {
                QColor fg(cell.fg_r, cell.fg_g, cell.fg_b);
                if (cell.reverse) {
                    fg = QColor(cell.bg_r, cell.bg_g, cell.bg_b);
                }

                QFont f = mono_font_;
                f.setBold(cell.bold);
                f.setItalic(cell.italic);
                f.setUnderline(cell.underline);
                if (cell.strikethrough) f.setStrikeOut(true);
                p.setFont(f);

                p.setPen(fg);
                QString glyph;
                if (cp < 0x10000) {
                    glyph = QChar(static_cast<char16_t>(cp));
                } else {
                    // Surrogate pair for codepoints > U+FFFF
                    cp -= 0x10000;
                    glyph = QChar(static_cast<char16_t>(0xD800 | (cp >> 10)));
                    glyph += QChar(static_cast<char16_t>(0xDC00 | (cp & 0x3FF)));
                }
                // CJK wide chars span 2 cells
                QRect glyphRect(x, y, char_width_ * cellW, char_height_);
                p.drawText(glyphRect, Qt::AlignCenter, glyph);
            }

            // Underline (as a manual line, in case font underline not desired)
            if (cell.underline) {
                p.setPen(QColor(cell.fg_r, cell.fg_g, cell.fg_b));
                int ulineY = y + font_ascent_ + 1;
                p.drawLine(x, ulineY, x + char_width_ * cellW, ulineY);
            }

            // Skip continuation cells of wide characters
            if (cellW > 1) c += (cellW - 1);
        }
    }
}

void TerminalWidget::drawCursor(QPainter& p) {
    if (!emulator_ || !cursor_blink_on_ || !emulator_->cursorVisible()) return;
    if (!hasFocus()) return;
    if (scroll_offset_ > 0) return;  // 滚动查看历史时不显示光标

    int r = emulator_->cursorRow();
    int c = emulator_->cursorCol();
    if (r < 0 || r >= emulator_->rows() || c < 0 || c >= emulator_->cols()) return;

    int x = c * char_width_;
    int y = r * char_height_;

    // Invert the cell at cursor position (like a block cursor)
    p.setCompositionMode(QPainter::RasterOp_SourceXorDestination);
    p.fillRect(x, y, char_width_, char_height_, QColor(255, 255, 255, 180));
    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
}

void TerminalWidget::drawSelection(QPainter& p) {
    if (!emulator_ || !has_selection_) return;
    if (sel_start_ == sel_end_) return;

    int sr = qMin(sel_start_.y(), sel_end_.y());
    int er = qMax(sel_start_.y(), sel_end_.y());
    int sc = qMin(sel_start_.x(), sel_end_.x());
    int ec = qMax(sel_start_.x(), sel_end_.x());

    QColor selColor(255, 255, 255, 60); // semi-transparent white
    for (int r = sr; r <= er; ++r) {
        // 转换为屏幕行号
        int screenR = virtualToScreenRow(r);
        if (screenR < 0 || screenR >= emulator_->rows()) continue;

        int cs = (r == sr) ? sc : 0;
        int ce = (r == er) ? ec : (emulator_->cols() - 1);
        int x  = cs * char_width_;
        int y  = screenR * char_height_;
        int w  = (ce - cs + 1) * char_width_;
        p.fillRect(x, y, w, char_height_, selColor);
    }
}

// ---- Damage callback → smart repaint ----
void TerminalWidget::onDamage(int sr, int sc, int er, int ec) {
    int x      = sc * char_width_;
    int y      = sr * char_height_;
    int width  = (ec - sc + 1) * char_width_;
    int height = (er - sr + 1) * char_height_;
    // Schedule a repaint of the damaged region only
    update(QRect(x, y, width, height));
}
