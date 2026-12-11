#include "serial.hpp"
#include "decoder.hpp"
#include "storage.hpp"
#include <cstdio>
#include <chrono>
#include <csignal>
#include <atomic>

static std::atomic<bool> g_stop{false};

static void on_signal(int) {
    g_stop = true;
}

static long long now_utc_sec() {
    auto now = std::chrono::system_clock::now();
    return std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
}

int main(int argc, char* argv[]) {
    if (argc != 2) {
        fprintf(stderr, "Usage: %s <port_name>\n", argv[0]);
        return 1;
    }

    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);

    Storage storage;
    long long start_now = now_utc_sec();
    if (!storage.recover(start_now)) {
        fprintf(stderr, "Failed to recover storage state\n");
        return 1;
    }

    if (!open_port(argv[1])) {
        fprintf(stderr, "Failed to open port: %s\n", argv[1]);
        return 1;
    }

    bool io_error = false;
    StreamDecoder decoder([&](double val) {
        if (io_error) return;
        long long t = now_utc_sec();
        if (!storage.on_measurement(t, val)) {
            fprintf(stderr, "Storage write error\n");
            io_error = true;
            g_stop = true;
        }
    });

    auto last_cleanup = std::chrono::steady_clock::now();
    char buf[256];

    while (!g_stop) {
        int n = read_port(buf, sizeof(buf));
        if (n < 0) {
            fprintf(stderr, "Serial port read error\n");
            break;
        }
        if (n > 0) {
            decoder.feed(buf, n);
            if (io_error) break;
        }

        long long cur_now = now_utc_sec();
        if (!storage.service(cur_now)) {
            fprintf(stderr, "Failed to save completed periods\n");
            break;
        }

        auto steady_now = std::chrono::steady_clock::now();
        if (steady_now - last_cleanup >= std::chrono::minutes(1)) {
            last_cleanup = steady_now;
            if (!storage.cleanup(cur_now)) {
                fprintf(stderr, "Cleanup failed\n");
            }
        }
    }

    storage.service(now_utc_sec());
    close_port();
    return io_error ? 1 : 0;
}
