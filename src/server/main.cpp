#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <thread>

#include "server.h"

static std::atomic<bool> stopping{false};

int main(int argc, char** argv) {
    ServerConfig config;
    for (int i = 1; i < argc; ++i) {
        const bool more = i + 1 < argc;
        if (!std::strcmp(argv[i], "--port") && more) config.port = uint16_t(std::atoi(argv[++i]));
        else if (!std::strcmp(argv[i], "--min-players") && more) config.minPlayers = std::max(1, std::atoi(argv[++i]));
        else if (!std::strcmp(argv[i], "--bots") && more) config.bots = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--password-file") && more) {
            // Не аргументом: список процессов видят все пользователи компьютера.
            std::ifstream file(argv[++i]);
            if (!std::getline(file, config.password)) return std::fprintf(stderr, "Не читается файл с паролем\n"), 1;
        }
        else return std::printf("betterfights-server [--port 4517] [--min-players 2] [--bots 0] [--password-file файл]\n"), 1;
    }
    std::signal(SIGINT, [](int) { stopping = true; });
    std::signal(SIGTERM, [](int) { stopping = true; });

    Server server(config);
    std::string error;
    if (!server.start(error)) return std::fprintf(stderr, "%s\n", error.c_str()), 1;
    std::printf("Сервер «Маяки» слушает порт %d\n", server.port());
    std::fflush(stdout);
    auto next = std::chrono::steady_clock::now();
    while (!stopping) {
        server.tick();
        next += std::chrono::milliseconds(50);
        const auto now = std::chrono::steady_clock::now();
        if (next < now - std::chrono::seconds(1)) next = now;  // после долгой паузы не навёрстываем
        std::this_thread::sleep_until(next);
    }
}
