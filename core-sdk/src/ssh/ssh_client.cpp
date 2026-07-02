#include "ssh_client.h"
#include <libssh2.h>
#include <cstring>
#include <chrono>
#include <thread>
#include <mutex>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#define close_socket closesocket
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#define close_socket close
#endif

namespace crc {
namespace ssh {

static void ensureInit() {
    static std::once_flag flag;
    std::call_once(flag, []() {
#ifdef _WIN32
        WSADATA wsa;
        WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
        libssh2_init(0);
    });
}

SshClient::SshClient() { ensureInit(); }

SshClient::~SshClient() { disconnect(); }

bool SshClient::connect(const std::string& host, int port,
                        const std::string& user, const std::string& credential) {
    if (running_) return false;

    // DNS resolution
    struct addrinfo hints = {}, *res = nullptr;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    std::string port_str = std::to_string(port);

    if (getaddrinfo(host.c_str(), port_str.c_str(), &hints, &res) != 0 || !res)
        return false;

    sock_fd_ = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (sock_fd_ < 0) { freeaddrinfo(res); return false; }

    if (::connect(sock_fd_, res->ai_addr, (int)res->ai_addrlen) != 0) {
        close_socket(sock_fd_); sock_fd_ = -1; freeaddrinfo(res); return false;
    }
    freeaddrinfo(res);

    // Create libssh2 session
    session_ = libssh2_session_init();
    if (!session_) { close_socket(sock_fd_); sock_fd_ = -1; return false; }

    // Handshake (blocking for initial connection)
    libssh2_session_set_blocking(session_, 1);
    if (libssh2_session_handshake(session_, sock_fd_) != 0) {
        libssh2_session_free(session_); session_ = nullptr;
        close_socket(sock_fd_); sock_fd_ = -1; return false;
    }

    // Authenticate
    if (libssh2_userauth_password(session_, user.c_str(), credential.c_str()) != 0) {
        libssh2_session_disconnect(session_, "auth failed");
        libssh2_session_free(session_); session_ = nullptr;
        close_socket(sock_fd_); sock_fd_ = -1; return false;
    }

    running_ = true;
    if (on_state_) on_state_(1);
    return true;
}

bool SshClient::authenticate() { return running_.load(); }

bool SshClient::requestPty(const std::string& term, int cols, int rows) {
    if (!running_ || !session_) return false;
    channel_ = libssh2_channel_open_session(session_);
    if (!channel_) return false;
    return libssh2_channel_request_pty_ex(channel_, term.c_str(),
        static_cast<unsigned int>(term.size()), nullptr, 0, cols, rows, 0, 0) == 0;
}

bool SshClient::shell() {
    if (!channel_) return false;
    if (libssh2_channel_shell(channel_) != 0) return false;
    io_thread_ = std::make_unique<std::thread>(&SshClient::ioLoop, this);
    return true;
}

void SshClient::ioLoop() {
    char buf[4096];
    while (running_) {
        if (channel_ && libssh2_channel_eof(channel_)) {
            running_ = false;
            if (on_state_) on_state_(0);
            break;
        }
        ssize_t n = libssh2_channel_read(channel_, buf, sizeof(buf));
        if (n > 0 && on_data_) {
            on_data_(reinterpret_cast<const uint8_t*>(buf), static_cast<size_t>(n));
        } else if (n < 0 && n != LIBSSH2_ERROR_EAGAIN) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

int SshClient::write(const uint8_t* data, size_t len) {
    if (!running_ || !channel_) return 0;
    ssize_t ret = libssh2_channel_write(channel_, reinterpret_cast<const char*>(data), len);
    return ret >= 0 ? static_cast<int>(ret) : 0;
}

int SshClient::read(uint8_t* buf, size_t len) {
    if (!running_ || !channel_) return 0;
    ssize_t ret = libssh2_channel_read(channel_, reinterpret_cast<char*>(buf), len);
    return ret >= 0 ? static_cast<int>(ret) : 0;
}

bool SshClient::resizePty(int cols, int rows) {
    if (!running_ || !channel_) return false;
    return libssh2_channel_request_pty_size(channel_, cols, rows) == 0;
}

void SshClient::disconnect() {
    running_ = false;
    if (io_thread_ && io_thread_->joinable()) io_thread_->join();
    if (channel_) { libssh2_channel_free(channel_); channel_ = nullptr; }
    if (session_) {
        libssh2_session_disconnect(session_, "client disconnect");
        libssh2_session_free(session_); session_ = nullptr;
    }
    if (sock_fd_ >= 0) { close_socket(sock_fd_); sock_fd_ = -1; }
    if (on_state_) on_state_(0);
}

bool SshClient::isConnected() const { return running_.load(); }

} // namespace ssh
} // namespace crc
