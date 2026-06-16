#pragma once
#include <QWidget>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <QCloseEvent>
#include <functional>
#include <unordered_map>
#include <cstdint>
#include <cstddef>

namespace crc::shell { struct Frame; }

class TerminalWidget;

class RemoteTerminalWidget : public QWidget {
    Q_OBJECT
public:
    explicit RemoteTerminalWidget(const QString& sessionId, QWidget* parent = nullptr);
    ~RemoteTerminalWidget();

    /// 远端分配 term_id 后调用，创建新标签页并将 TerminalWidget 加入 QTabWidget
    TerminalWidget* addTerminal(uint16_t termId, uint16_t cols, uint16_t rows);

    /// 按 frame.term_id 路由到对应的 TerminalWidget
    void onShellFrame(const crc::shell::Frame& frame);

    /// 共享帧发送回调（所有 TerminalWidget 复用同一 DataChannel）
    void setFrameSender(std::function<void(const uint8_t*, size_t)> sender);

    QString sessionId() const { return session_id_; }

    /// 将窗口置于最前并激活
    void bringToFront();

signals:
    /// 最后一个标签页关闭时发射，MainWindow 据此断开 RTC
    void lastTabClosed(const QString& sessionId);

protected:
    /// 窗口关闭（点击 X 按钮）→ 清理所有标签页并通知 MainWindow 断开连接
    void closeEvent(QCloseEvent* event) override;

private slots:
    void onAddTerminal();
    void onTabCloseRequested(int index);

private:
    void sendTermClose(uint16_t termId);

    QString session_id_;
    QTabWidget* tab_widget_ = nullptr;
    QToolButton* add_btn_   = nullptr;

    /// term_id → TerminalWidget 映射，用于 frame 路由
    std::unordered_map<uint16_t, TerminalWidget*> term_map_;
    std::function<void(const uint8_t*, size_t)> frame_sender_;
};
