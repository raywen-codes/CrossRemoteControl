#pragma once
#include <string>
#include <functional>
#include <memory>
#include <thread>
#include <atomic>

struct _LIBSSH2_SESSION;
typedef struct _LIBSSH2_SESSION LIBSSH2_SESSION;
struct _LIBSSH2_CHANNEL;
typedef struct _LIBSSH2_CHANNEL LIBSSH2_CHANNEL;

namespace crc {
namespace ssh {

using SshDataCallback = std::function<void(const uint8_t* data, size_t len)>;
using SshStateCallback = std::function<void(int state)>;

class SshClient {
public:
    SshClient();
    ~SshClient();

    bool connect(const std::string& host, int port,
                 const std::string& user, const std::string& credential);
    bool authenticate();
    bool requestPty(const std::string& term, int cols, int rows);
    bool shell();
    int write(const uint8_t* data, size_t len);
    int read(uint8_t* buf, size_t len);
    bool resizePty(int cols, int rows);

    void disconnect();
    bool isConnected() const;

    void setOnData(SshDataCallback cb) { on_data_ = std::move(cb); }
    void setOnState(SshStateCallback cb) { on_state_ = std::move(cb); }

private:
    void ioLoop();

    LIBSSH2_SESSION* session_ = nullptr;
    LIBSSH2_CHANNEL* channel_ = nullptr;
    int sock_fd_ = -1;

    SshDataCallback on_data_;
    SshStateCallback on_state_;
    std::unique_ptr<std::thread> io_thread_;
    std::atomic<bool> running_{false};
};

} // namespace ssh
} // namespace crc
