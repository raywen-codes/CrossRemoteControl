#include "term_emulator.h"

extern "C" {
#include <vterm.h>
}

#include <QByteArray>
#include <cstring>
#include <algorithm>
#include <vector>
#include <spdlog/spdlog.h>

// Convert any VTermColor to RGB using libvterm's built-in xterm palette
static void vtermColorToRGB(VTermScreen* vts, const VTermColor& vc,
                            uint8_t& r, uint8_t& g, uint8_t& b) {
    VTermColor tmp = vc;  // copy — vterm_screen_convert_color_to_rgb mutates
    vterm_screen_convert_color_to_rgb(vts, &tmp);
    if (tmp.type == VTERM_COLOR_RGB) {
        r = tmp.rgb.red;
        g = tmp.rgb.green;
        b = tmp.rgb.blue;
    } else {
        // Fallback for default colors (libvterm may keep them as DEFAULT_FG/BG)
        r = g = b = (vc.type == VTERM_COLOR_DEFAULT_BG) ? 0 : 255;
    }
}

// ===================================================================
//  Static C callbacks → instance dispatch
// ===================================================================
int TermEmulator::_damage(VTermRect rect, void* user) {
    auto* self = static_cast<TermEmulator*>(user);
    if (self->on_damage_)
        self->on_damage_(rect.start_row, rect.start_col, rect.end_row, rect.end_col);
    return 1; // handled
}

int TermEmulator::_moverect(VTermRect dest, VTermRect /*src*/, void* user) {
    // Moverect happens on scroll — treat as full-area damage for the dest rows
    auto* self = static_cast<TermEmulator*>(user);
    if (self->on_damage_)
        self->on_damage_(dest.start_row, dest.start_col, dest.end_row, dest.end_col);
    return 1;
}

int TermEmulator::_movecursor(VTermPos pos, VTermPos /*oldpos*/, int visible, void* user) {
    auto* self = static_cast<TermEmulator*>(user);
    self->cursor_row_     = pos.row;
    self->cursor_col_     = pos.col;
    self->cursor_visible_ = (visible != 0);
    return 1;
}

int TermEmulator::_settermprop(VTermProp prop, VTermValue* val, void* user) {
    auto* self = static_cast<TermEmulator*>(user);
    switch (prop) {
    case VTERM_PROP_TITLE:
        if (val->string.str) {
            self->title_.assign(val->string.str, val->string.len);
            if (self->on_title_) self->on_title_(self->title_);
        }
        break;
    case VTERM_PROP_ALTSCREEN: {
        // Alternate screen changed (e.g. vim/tmux/htop)
        bool entering = (val->boolean != 0);
        if (entering) {
            // Snapshot scrollback so we can restore after full‑screen app exits
            self->alt_screen_active_   = true;
            self->scrollback_snapshot_ = static_cast<int>(self->scrollback_.size());
            spdlog::debug("[TermEmulator] Alt screen enter, scrollback snapshot = {}",
                          self->scrollback_snapshot_);
        } else {
            self->alt_screen_active_ = false;
            // Discard any scrollback lines that leaked in from alt‑screen scrolling
            int dropped = 0;
            if (static_cast<int>(self->scrollback_.size()) > self->scrollback_snapshot_) {
                dropped = static_cast<int>(self->scrollback_.size()) - self->scrollback_snapshot_;
                self->scrollback_.resize(self->scrollback_snapshot_);
            }
            spdlog::debug("[TermEmulator] Alt screen exit, dropped {} scrollback lines", dropped);
        }
        // Full redraw — both entering and leaving alt screen
        if (self->on_damage_)
            self->on_damage_(0, 0, self->cfg_.rows - 1, self->cfg_.cols - 1);
        break;
    }
    case VTERM_PROP_CURSORVISIBLE:
        self->cursor_visible_ = (val->boolean != 0);
        break;
    case VTERM_PROP_MOUSE:
        // Remote app enabled/disabled mouse protocol
        if (self->on_mouse_mode_)
            self->on_mouse_mode_(val->boolean != 0);
        break;
    default:
        break;
    }
    return 1;
}

int TermEmulator::_bell(void* user) {
    auto* self = static_cast<TermEmulator*>(user);
    if (self->on_bell_) self->on_bell_();
    return 1;
}

int TermEmulator::_resize(int /*rows*/, int /*cols*/, void* /*user*/) {
    // libvterm handles resizing internally; this callback is informational.
    return 1;
}

static void convertCell(VTermScreen* vts, const VTermScreenCell& src, TermCell& dst) {
    int n = 0;
    for (int i = 0; i < VTERM_MAX_CHARS_PER_CELL && src.chars[i]; ++i) {
        dst.codepoints[i] = src.chars[i];
        n = i + 1;
    }
    if (n == 0) dst.codepoints[0] = ' ';
    dst.width = src.width;
    vtermColorToRGB(vts, src.fg, dst.fg_r, dst.fg_g, dst.fg_b);
    vtermColorToRGB(vts, src.bg, dst.bg_r, dst.bg_g, dst.bg_b);
    dst.bold          = src.attrs.bold;
    dst.italic        = src.attrs.italic;
    dst.underline     = (src.attrs.underline != VTERM_UNDERLINE_OFF);
    dst.strikethrough = src.attrs.strike;
    dst.blink         = src.attrs.blink;
    dst.reverse       = src.attrs.reverse;
    dst.conceal       = src.attrs.conceal;
}

int TermEmulator::_sb_pushline(int cols, const VTermScreenCell* cells, void* user) {
    auto* self = static_cast<TermEmulator*>(user);
    if (!self->vts_) return 0;

    // Reject scrollback writes while alt screen is active —
    // full‑screen apps (top/vim/nload) should not pollute the main‑screen history
    if (self->alt_screen_active_) return 0;

    std::vector<TermCell> row;
    row.reserve(cols);
    for (int c = 0; c < cols; ++c) {
        TermCell cell;
        convertCell(self->vts_, cells[c], cell);
        row.push_back(std::move(cell));
    }
    self->scrollback_.push_back(std::move(row));

    // 限制滚动缓冲区大小
    int maxLines = self->cfg_.scrollback > 0 ? self->cfg_.scrollback : 2000;
    while (static_cast<int>(self->scrollback_.size()) > maxLines) {
        self->scrollback_.erase(self->scrollback_.begin());
    }
    return 1;
}

int TermEmulator::_sb_popline(int /*cols*/, VTermScreenCell* /*cells*/, void* /*user*/) {
    return 0; // No scrollback to restore — return failure so libvterm won't read uninitialized sb_buffer
}

// ===================================================================
//  Constructor / Destructor
// ===================================================================
TermEmulator::TermEmulator(const TermEmuConfig& cfg) : cfg_(cfg) {
    initLibvterm();
}

TermEmulator::~TermEmulator() {
    if (vt_) {
        vterm_free(vt_);
        vt_ = nullptr;
    }
    // vts_ is owned by vt_, don't free separately
}

void TermEmulator::initLibvterm() {
    vt_ = vterm_new(cfg_.rows, cfg_.cols);
    if (!vt_) return;

    vterm_set_utf8(vt_, 1);

    vts_ = vterm_obtain_screen(vt_);

    // libvterm: vterm_state_new() 只初始化了 encoding_utf8，未初始化 encoding[0..3]
    // 首个 ASCII 字符到达时 on_text 会选择 encoding[0]，其 enc 为 NULL → 崩溃
    // vterm_screen_reset() 内部调用 vterm_state_reset() 完成全部 encoding 初始化
    vterm_screen_reset(vts_, 1);

    // Register callbacks — static VTermScreenCallbacks fills zero for unset members
    static VTermScreenCallbacks cbs = {};
    cbs.damage      = _damage;
    cbs.moverect    = _moverect;
    cbs.movecursor  = _movecursor;
    cbs.settermprop = _settermprop;
    cbs.bell        = _bell;
    cbs.resize      = _resize;
    cbs.sb_pushline = _sb_pushline;
    cbs.sb_popline  = _sb_popline;
    vterm_screen_set_callbacks(vts_, &cbs, this);
}

// ===================================================================
//  Data feed (incoming from remote SSH)
// ===================================================================
void TermEmulator::feed(const char* data, size_t len) {
    if (!vt_ || len == 0) return;
    vterm_input_write(vt_, data, len);
    // Some sequences (e.g. DSR) generate keyboard replies → drain them
    drainOutput();
}

// ---- Resize ----
void TermEmulator::resize(int cols, int rows) {
    if (!vt_) return;
    cfg_.cols = cols;
    cfg_.rows = rows;
    vterm_set_size(vt_, rows, cols);
    vterm_screen_flush_damage(vts_);
    if (on_damage_) on_damage_(0, 0, rows - 1, cols - 1);
}

// ---- Rendering: read one cell ----
extern "C" {
// vterm_screen_get_cell declared with non-const screen pointer
}

TermCell TermEmulator::getCell(int row, int col) const {
    TermCell out;
    if (!vts_) return out;

    VTermPos pos;
    pos.row = row;
    pos.col = col;

    VTermScreenCell cell;
    vterm_screen_get_cell(const_cast<VTermScreen*>(vts_), pos, &cell);

    // Copy codepoints
    int n = 0;
    for (int i = 0; i < VTERM_MAX_CHARS_PER_CELL && cell.chars[i]; ++i) {
        out.codepoints[i] = cell.chars[i];
        n = i + 1;
    }
    if (n == 0) {
        out.codepoints[0] = ' ';
    }
    out.width = cell.width;

    // Foreground / background (use libvterm's internal palette)
    vtermColorToRGB(vts_, cell.fg, out.fg_r, out.fg_g, out.fg_b);
    vtermColorToRGB(vts_, cell.bg, out.bg_r, out.bg_g, out.bg_b);

    // Attributes (VTermScreenCellAttrs is a bitfield struct in libvterm >= 0.3)
    out.bold          = cell.attrs.bold;
    out.italic        = cell.attrs.italic;
    out.underline     = (cell.attrs.underline != VTERM_UNDERLINE_OFF);
    out.strikethrough = cell.attrs.strike;
    out.blink         = cell.attrs.blink;
    out.reverse       = cell.attrs.reverse;
    out.conceal       = cell.attrs.conceal;

    return out;
}

// ---- Keyboard ----
void TermEmulator::keyboardUnichar(uint32_t codepoint, int mods) {
    if (!vt_) return;
    vterm_keyboard_unichar(vt_, codepoint, static_cast<VTermModifier>(mods));
    drainOutput();
}

void TermEmulator::keyboardKey(int key, int mods) {
    if (!vt_) return;
    vterm_keyboard_key(vt_, static_cast<VTermKey>(key), static_cast<VTermModifier>(mods));
    drainOutput();
}

// ---- Mouse ----
void TermEmulator::mouseMove(int row, int col, int mods) {
    if (!vt_) return;
    vterm_mouse_move(vt_, row, col, static_cast<VTermModifier>(mods));
    drainOutput();
}

void TermEmulator::mouseButton(int button, bool pressed, int mods) {
    if (!vt_) return;
    vterm_mouse_button(vt_, button, pressed, static_cast<VTermModifier>(mods));
    drainOutput();
}

// ---- Output buffer ----
void TermEmulator::drainOutput() {
    if (!vt_) return;
    char buf[4096];
    size_t n;
    while ((n = vterm_output_read(vt_, buf, sizeof(buf))) > 0) {
        pending_output_.append(buf, n);
    }
}

QByteArray TermEmulator::flushOutput() {
    QByteArray out(pending_output_.data(), static_cast<int>(pending_output_.size()));
    pending_output_.clear();
    return out;
}

TermCell TermEmulator::getCellAbsolute(int absRow, int col) const {
    int sbLines = scrollbackLines();
    if (absRow < sbLines) {
        // 从 scrollback buffer 读取
        const auto& row = scrollback_[absRow];
        if (col >= 0 && col < static_cast<int>(row.size())) {
            return row[col];
        }
        TermCell empty;
        empty.codepoints[0] = ' ';
        empty.fg_r = 255; empty.fg_g = 255; empty.fg_b = 255;
        empty.bg_r = 0;   empty.bg_g = 0;   empty.bg_b = 0;
        return empty;
    }
    return getCell(absRow - sbLines, col);
}

// ---- Selection text extraction ----
std::string TermEmulator::getText(int startRow, int startCol, int endRow, int endCol) const {
    if (!vts_) return {};

    // Normalize: ensure startRow <= endRow
    int sr = std::min(startRow, endRow), er = std::max(startRow, endRow);
    int sc = std::min(startCol, endCol), ec = std::max(startCol, endCol);

    // vterm_screen_get_text: end_row/end_col are exclusive
    VTermRect rect;
    rect.start_row = sr;
    rect.start_col = sc;
    rect.end_row   = er + 1;
    rect.end_col   = ec + 1;

    int cellCount = (er - sr + 1) * (ec - sc + 1);
    int bufSize   = cellCount * 4 + 64;
    std::vector<char> buf(bufSize);
    size_t actual = vterm_screen_get_text(const_cast<VTermScreen*>(vts_),
                                          buf.data(), bufSize, rect);
    if (actual > 0 && actual < static_cast<size_t>(bufSize)) {
        return std::string(buf.data(), actual);
    }

    // Fallback: manual extraction
    std::string result;
    for (int r = sr; r <= er; ++r) {
        if (r > sr) result += '\n';
        for (int c = sc; c <= ec; ++c) {
            TermCell cell = getCell(r, c);
            uint32_t cp = cell.codepoints[0];
            if (cp == 0) {
                result += ' ';
            } else if (cp < 0x80) {
                result += static_cast<char>(cp);
            } else if (cp < 0x800) {
                result += static_cast<char>(0xC0 | (cp >> 6));
                result += static_cast<char>(0x80 | (cp & 0x3F));
            } else if (cp < 0x10000) {
                result += static_cast<char>(0xE0 | (cp >> 12));
                result += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                result += static_cast<char>(0x80 | (cp & 0x3F));
            } else {
                result += static_cast<char>(0xF0 | (cp >> 18));
                result += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
                result += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                result += static_cast<char>(0x80 | (cp & 0x3F));
            }
        }
    }
    return result;
}
