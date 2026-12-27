#pragma once
#include <memory>
#include <string>
#include <vector>

#include "protocol.h"

// Неблокирующее соединение TCP, которое режет поток на сообщения.
class Connection {
public:
    explicit Connection(int fd);
    ~Connection();
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    // Ждёт не дольше пары секунд. При ошибке вернёт nullptr и причину.
    static std::unique_ptr<Connection> dial(const std::string& host, uint16_t port, std::string& error);

    void send(const Writer& w);
    void pump();  // отправить накопленное и прочитать пришедшее
    bool next(std::vector<uint8_t>& message, size_t maxSize = 65535);
    bool open() const { return fd_ >= 0; }
    void close();

private:
    int fd_;
    std::vector<uint8_t> in_, out_;
    size_t inHead_ = 0;
};

class Listener {
public:
    // Порт 0: система выберет свободный. localOnly: слушать только этот компьютер.
    bool start(uint16_t port, bool localOnly, std::string& error);
    ~Listener();
    std::unique_ptr<Connection> accept();
    uint16_t port() const { return port_; }

private:
    int fd_ = -1;
    uint16_t port_ = 0;
};
