#pragma once
#include <memory>
#include <functional>
#include <string>
#include <vector>
#include <cstdint>

// libvterm C headers
extern "C" {
#include <vterm.h>
#include <vterm_keycodes.h>
}
#include <QByteArray>

// ---- Qt-compatible cell for rendering ----
struct TermCell {
    uint32_t codepoints[8] = {' '}; // UTF-32, multi-codepoint (combining chars + wide)
    int      width         = 1;     // 1 or 2 (CJK)
    uint8_t  fg_r = 255, fg_g = 255, fg_b = 255;
    uint8_t  bg_r = 0,   bg_g = 0,   bg_b = 0;
    bool bold          = false;
    bool italic        = false;
    bool underline     = false;
    bool strikethrough = false;
    bool blink         = false;
    bool reverse       = false;
    bool conceal       = false;
};

struct TermEmuConfig {
    int cols       = 80;
    int rows       = 24;
    int scrollback = 2000;
};

// ===================================================================
//  TermEmulator  —  thin C++ wrapper over libvterm
// ===================================================================
//  libvterm handles ALL VT parsing (CSI, OSC, DCS, alternate screen,
//  scroll regions, mouse protocol, etc.).  We only keep a minimial
//  bridge between the C callbacks and Qt’s rendering / input pipeline.
class TermEmulator {
public:
    explicit TermEmulator(const TermEmuConfig& cfg);
    ~TermEmulator();

    // ---- data path ----
    void feed(const char* data, size_t len);   // incoming data from remote
    void resize(int cols, int rows);

    // ---- rendering (called from paintEvent) ----
    int  cols() const { return cfg_.cols; }
    int  rows() const { return cfg_.rows; }
    TermCell getCell(int row, int col) const;
    int  cursorRow() const { return cursor_row_; }
    int  cursorCol() const { return cursor_col_; }
    bool cursorVisible() const { return cursor_visible_; }
    const std::string& title() const { return title_; }

    // ---- keyboard / mouse input → encoded sequences ----
    void keyboardUnichar(uint32_t codepoint, int mods);
    void keyboardKey(int vtermKey, int mods);
    void mouseMove(int row, int col, int mods);
    void mouseButton(int button, bool pressed, int mods);

    // Read encoded output back (to send over DataChannel)
    QByteArray flushOutput();

    // ---- selection helpers ----
    // Extract UTF-8 text from a rectangular region (inclusive)
    std::string getText(int startRow, int startCol, int endRow, int endCol) const;

    // ---- scrollback ----
    int  scrollbackLines() const { return static_cast<int>(scrollback_.size()); }
    int  totalRows() const { return scrollbackLines() + rows(); }
    TermCell getCellAbsolute(int absRow, int col) const;

    // ---- callbacks (C++ side) ----
    using DamageCallback    = std::function<void(int sr, int sc, int er, int ec)>;
    using TitleCallback     = std::function<void(const std::string&)>;
    using BellCallback      = std::function<void()>;
    using MouseModeCallback = std::function<void(bool enabled)>;

    void setDamageCallback   (DamageCallback    cb) { on_damage_      = std::move(cb); }
    void setTitleCallback    (TitleCallback     cb) { on_title_       = std::move(cb); }
    void setBellCallback     (BellCallback      cb) { on_bell_        = std::move(cb); }
    void setMouseModeCallback(MouseModeCallback cb) { on_mouse_mode_  = std::move(cb); }

private:
    // ---- static C callbacks → forward to TermEmulator* ----
    static int  _damage     (VTermRect rect, void* user);
    static int  _moverect   (VTermRect dest, VTermRect src, void* user);
    static int  _movecursor (VTermPos pos, VTermPos oldpos, int visible, void* user);
    static int  _settermprop(VTermProp prop, VTermValue* val, void* user);
    static int  _bell       (void* user);
    static int  _resize     (int rows, int cols, void* user);
    static int  _sb_pushline(int cols, const VTermScreenCell* cells, void* user);
    static int  _sb_popline (int cols, VTermScreenCell* cells, void* user);

    void initLibvterm();
    void drainOutput();

    VTerm*       vt_  = nullptr;
    VTermScreen* vts_ = nullptr;
    TermEmuConfig cfg_;
    std::string   title_;
    int           cursor_row_ = 0, cursor_col_ = 0;
    bool          cursor_visible_ = true;

    // Encoded keyboard/mouse output pending flush
    std::string   pending_output_;

    // Scrollback buffer: oldest row at [0], newest at [N-1]
    std::vector<std::vector<TermCell>> scrollback_;

    // Alternate screen isolation (protects main‑screen scrollback from
    // full‑screen apps like top / nload / vim)
    bool alt_screen_active_     = false;
    int  scrollback_snapshot_   = 0;

    DamageCallback    on_damage_;
    TitleCallback     on_title_;
    BellCallback      on_bell_;
    MouseModeCallback on_mouse_mode_;
};
