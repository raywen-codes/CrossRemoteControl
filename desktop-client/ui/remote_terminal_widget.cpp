#include "remote_terminal_widget.h"
#include "terminal_widget.h"
#include "../terminal/shell_frame.h"
#include <QHBoxLayout>
#include <spdlog/spdlog.h>

using namespace crc::shell;

RemoteTerminalWidget::RemoteTerminalWidget(const QString& sessionId, QWidget* parent)
    : QWidget(parent), session_id_(sessionId) {

    setWindowTitle(QString::fromUtf8("远程终端 - %1").arg(sessionId));
    setWindowIcon(QIcon(":/icons/terminal.svg"));
    setWindowFlags(Qt::Window | Qt::WindowMinMaxButtonsHint |
                   Qt::WindowCloseButtonHint | Qt::CustomizeWindowHint |
                   Qt::WindowTitleHint | Qt::WindowSystemMenuHint);
    resize(800, 500);
    setMinimumSize(400, 250);
    setAttribute(Qt::WA_DeleteOnClose, false);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    tab_widget_ = new QTabWidget(this);
    tab_widget_->setTabsClosable(true);
    tab_widget_->setMovable(true);
    tab_widget_->setDocumentMode(true);
    // 紧凑标签页样式（仅作用于本 QTabWidget，不使用全局样式）
    tab_widget_->setStyleSheet(
        "QTabBar::tab {"
        "  padding: 2px 8px;"
        "  font-size: 11px;"
        "  min-width: 60px;"
        "  max-width: 130px;"
        "}"
        "QTabBar::close-button {"
        "  width: 14px; height: 14px;"
        "}");

    // 右上角工具栏：水平 layout 承载操作按钮（当前仅 + 按钮）
    auto* corner = new QWidget(this);
    auto* cornerLayout = new QHBoxLayout(corner);
    cornerLayout->setContentsMargins(0, 0, 4, 0);
    cornerLayout->setSpacing(2);

    add_btn_ = new QToolButton(corner);
    add_btn_->setIcon(QIcon(":/icons/plus.svg"));
    add_btn_->setIconSize(QSize(16, 16));
    add_btn_->setAutoRaise(true);
    add_btn_->setToolTip(QString::fromUtf8("新建终端"));
    add_btn_->setCursor(Qt::PointingHandCursor);
    cornerLayout->addWidget(add_btn_);

    tab_widget_->setCornerWidget(corner, Qt::TopRightCorner);

    layout->addWidget(tab_widget_);

    connect(add_btn_, &QToolButton::clicked, this, &RemoteTerminalWidget::onAddTerminal);
    connect(tab_widget_, &QTabWidget::tabCloseRequested,
            this, &RemoteTerminalWidget::onTabCloseRequested);
}

RemoteTerminalWidget::~RemoteTerminalWidget() {
    // 先断开所有 QObject::destroyed 信号连接，防止基类析构期间
    // QTabWidget 销毁子 TerminalWidget 时，destroyed 信号触发 lambda
    // 再次修改 term_map_（此时正在析构链中，map 访问可能崩溃）
    for (auto& [termId, term] : term_map_) {
        if (term) {
            QObject::disconnect(term, &QObject::destroyed, this, nullptr);
        }
    }

    // 对所有活跃终端发送 TERM_CLOSE，通知远端关闭 PTY
    for (auto& [termId, _] : term_map_) {
        sendTermClose(termId);
    }
}

void RemoteTerminalWidget::bringToFront() {
    showNormal();
    activateWindow();
    raise();
}

// ── 窗口关闭（X 按钮）→ 关闭所有标签页，触发 MainWindow 会话清理 ──

void RemoteTerminalWidget::closeEvent(QCloseEvent* event) {
    // 逐个关闭所有标签页（发送 TERM_CLOSE 通知远端关闭 PTY）
    while (tab_widget_->count() > 0) {
        onTabCloseRequested(0);
    }
    // 发射 lastTabClosed 信号 → MainWindow 清除 sessions_ 并调用 rc_disconnect
    emit lastTabClosed(session_id_);
    event->accept();
}

// ── 创建新标签页 ─────────────────────────────────────────────

TerminalWidget* RemoteTerminalWidget::addTerminal(uint16_t termId,
                                                  uint16_t /*cols*/, uint16_t /*rows*/) {
    // 去重
    if (term_map_.count(termId)) {
        SPDLOG_WARN("[RemoteTerm] term_id={} already exists, skipping", termId);
        return term_map_[termId];
    }

    auto* term = new TerminalWidget(session_id_, this);
    term->setTermId(termId);
    term->setFrameSender(frame_sender_);

    QString label = QString::fromUtf8("终端 %1").arg(termId+1);
    int idx = tab_widget_->addTab(term, label);
    tab_widget_->setCurrentIndex(idx);

    term_map_[termId] = term;

    // 标签页被外部删除时同步清理映射
    connect(term, &QObject::destroyed, this, [this, termId]() {
        term_map_.erase(termId);
    });

    SPDLOG_INFO("[RemoteTerm] Added terminal: term_id={} label={}",
                termId, label.toStdString());

    return term;
}

// ── Frame 路由 ────────────────────────────────────────────────

void RemoteTerminalWidget::onShellFrame(const Frame& frame) {
    auto it = term_map_.find(frame.term_id);
    if (it != term_map_.end() && it->second) {
        // TERM_CLOSED 帧 → 移除标签页（远端主动关闭 PTY）
        if (frame.type == kTypeTermClosed) {
            SPDLOG_INFO("[RemoteTerm] Remote closed PTY: term_id={}", frame.term_id);
            // 先断开 destroyed 信号，防止 deleteLater 时重复 erase
            QObject::disconnect(it->second, &QObject::destroyed, this, nullptr);
            // 找到该 widget 对应的 tab index
            for (int i = 0; i < tab_widget_->count(); ++i) {
                if (tab_widget_->widget(i) == it->second) {
                    // Block signals 防止触发 onTabCloseRequested（远端已关闭，不需再发送 TERM_CLOSE）
                    tab_widget_->blockSignals(true);
                    tab_widget_->removeTab(i);
                    tab_widget_->blockSignals(false);
                    break;
                }
            }
            it->second->deleteLater();
            term_map_.erase(it);

            // 最后一个标签页关闭 → 通知 MainWindow
            if (tab_widget_->count() == 0) {
                emit lastTabClosed(session_id_);
            }
            return;
        }

        // 其他帧 → 转发给对应 TerminalWidget
        it->second->onShellFrame(frame);
    } else {
        SPDLOG_WARN("[RemoteTerm] No terminal widget for term_id={}", frame.term_id);
    }
}

// ── Frame Sender ──────────────────────────────────────────────

void RemoteTerminalWidget::setFrameSender(std::function<void(const uint8_t*, size_t)> sender) {
    frame_sender_ = std::move(sender);
    // 同步到已有终端
    for (auto& [_, term] : term_map_) {
        if (term) term->setFrameSender(frame_sender_);
    }
}

// ── + 按钮 → 请求远端创建新 PTY ──────────────────────────────

void RemoteTerminalWidget::onAddTerminal() {
    if (!frame_sender_) {
        SPDLOG_WARN("[RemoteTerm] No frame_sender set, cannot open new terminal");
        return;
    }

    uint16_t cols = 80, rows = 24;
    auto frm = encodeTermOpen(cols, rows);
    frame_sender_(frm.data(), frm.size());
    SPDLOG_INFO("[RemoteTerm] Sent TERM_OPEN: cols={} rows={}", cols, rows);
}

// ── 标签页 X 关闭按钮 ──────────────────────────────────────────

void RemoteTerminalWidget::onTabCloseRequested(int index) {
    auto* widget = tab_widget_->widget(index);
    auto* term = qobject_cast<TerminalWidget*>(widget);
    if (!term) return;

    uint16_t termId = term->termId();
    SPDLOG_INFO("[RemoteTerm] User closed tab: term_id={} index={}", termId, index);

    // 发送 TERM_CLOSE 通知远端关闭 PTY
    sendTermClose(termId);

    // 先断开 destroyed 信号，防止 deleteLater 时重复 erase
    QObject::disconnect(term, &QObject::destroyed, this, nullptr);

    // 移除标签页和映射
    tab_widget_->removeTab(index);
    term_map_.erase(termId);
    term->deleteLater();

    // 最后一个标签页关闭 → 通知 MainWindow 断开连接
    if (tab_widget_->count() == 0) {
        emit lastTabClosed(session_id_);
    }
}

void RemoteTerminalWidget::sendTermClose(uint16_t termId) {
    if (!frame_sender_) return;
    auto frm = encodeTermClose(termId);
    frame_sender_(frm.data(), frm.size());
}
