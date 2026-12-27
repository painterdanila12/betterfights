#include "net.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>

namespace {
constexpr size_t kMaxBuffered = 1 << 20;  // кто не успевает читать мегабайт, отключается
constexpr int kDialTimeoutMs = 2500;

void prepare(int fd) {
    static const bool once = [] { return std::signal(SIGPIPE, SIG_IGN), true; }();
    (void)once;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    const int on = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
}
}  // namespace

Connection::Connection(int fd) : fd_(fd) { prepare(fd); }
Connection::~Connection() { close(); }

void Connection::close() {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
}

std::unique_ptr<Connection> Connection::dial(const std::string& host, uint16_t port, std::string& error) {
    addrinfo hints{}, *list = nullptr;
    hints.ai_socktype = SOCK_STREAM;
    if (const int e = getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &list)) {
        error = std::string("Адрес не найден: ") + gai_strerror(e);
        return nullptr;
    }
    std::unique_ptr<Connection> result;
    for (addrinfo* a = list; a && !result; a = a->ai_next) {
        const int fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        auto c = std::make_unique<Connection>(fd);
        int failure = 0;
        if (connect(fd, a->ai_addr, a->ai_addrlen) != 0) {
            failure = errno;
            if (failure == EINPROGRESS) {
                pollfd p{fd, POLLOUT, 0};
                socklen_t n = sizeof failure;
                if (poll(&p, 1, kDialTimeoutMs) <= 0) failure = ETIMEDOUT;
                else getsockopt(fd, SOL_SOCKET, SO_ERROR, &failure, &n);
            }
        }
        if (failure) error = std::string("Сервер не отвечает: ") + std::strerror(failure);
        else result = std::move(c);
    }
    freeaddrinfo(list);
    return result;
}

void Connection::send(const Writer& w) {
    if (fd_ < 0 || w.data.size() > 65535) return;
    if (out_.size() + w.data.size() > kMaxBuffered) return close();
    out_.push_back(uint8_t(w.data.size()));
    out_.push_back(uint8_t(w.data.size() >> 8));
    out_.insert(out_.end(), w.data.begin(), w.data.end());
}

void Connection::pump() {
    size_t sent = 0;
    while (fd_ >= 0 && sent < out_.size()) {
        const ssize_t n = ::send(fd_, out_.data() + sent, out_.size() - sent, 0);
        if (n > 0) sent += size_t(n);
        else if (n < 0 && errno == EINTR) continue;
        else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
        else close();
    }
    out_.erase(out_.begin(), out_.begin() + long(sent));

    if (inHead_) in_.erase(in_.begin(), in_.begin() + long(inHead_)), inHead_ = 0;
    uint8_t chunk[16384];
    while (fd_ >= 0 && in_.size() < kMaxBuffered) {
        const ssize_t n = recv(fd_, chunk, sizeof chunk, 0);
        if (n > 0) in_.insert(in_.end(), chunk, chunk + n);
        else if (n < 0 && errno == EINTR) continue;
        else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
        else close();
    }
}

bool Connection::next(std::vector<uint8_t>& message, size_t maxSize) {
    const size_t have = in_.size() - inHead_;
    if (have < 2) return false;
    const uint8_t* p = in_.data() + inHead_;
    const size_t size = p[0] | size_t(p[1]) << 8;
    if (size == 0 || size > maxSize) {  // чужой протокол или попытка навредить
        inHead_ = in_.size();
        close();
        return false;
    }
    if (have < 2 + size) return false;
    message.assign(p + 2, p + 2 + size);
    inHead_ += 2 + size;
    return true;
}

bool Listener::start(uint16_t port, bool localOnly, std::string& error) {
    fd_ = socket(AF_INET, SOCK_STREAM, 0);
    if (fd_ < 0) return error = std::strerror(errno), false;
    const int on = 1;
    setsockopt(fd_, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    prepare(fd_);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(localOnly ? INADDR_LOOPBACK : INADDR_ANY);
    socklen_t n = sizeof a;
    if (bind(fd_, reinterpret_cast<sockaddr*>(&a), n) != 0 || listen(fd_, 16) != 0) {
        error = std::string("Порт ") + std::to_string(port) + " недоступен: " + std::strerror(errno);
        return false;
    }
    getsockname(fd_, reinterpret_cast<sockaddr*>(&a), &n);
    port_ = ntohs(a.sin_port);
    return true;
}

Listener::~Listener() {
    if (fd_ >= 0) ::close(fd_);
}

std::unique_ptr<Connection> Listener::accept() {
    const int fd = ::accept(fd_, nullptr, nullptr);
    return fd < 0 ? nullptr : std::make_unique<Connection>(fd);
}
