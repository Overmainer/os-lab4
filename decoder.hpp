#pragma once
#include <string>
#include <sstream>
#include <locale>
#include <cmath>
#include <functional>

class StreamDecoder {
public:
    using Callback = std::function<void(double)>;

    explicit StreamDecoder(Callback cb) : on_measurement_(std::move(cb)) {}

    void feed(const char* buf, int n) {
        for (int i = 0; i < n; ++i) {
            char c = buf[i];
            if (c == '\n') {
                if (!dropping_) {
                    if (!tail_.empty() && tail_.back() == '\r') {
                        tail_.pop_back();
                    }
                    double value = 0.0;
                    if (parse_number(tail_, value) && on_measurement_) {
                        on_measurement_(value);
                    }
                }
                tail_.clear();
                dropping_ = false;
            } else if (!dropping_) {
                if (tail_.size() < 64) {
                    tail_ += c;
                } else {
                    tail_.clear();
                    dropping_ = true;
                }
            }
        }
    }

private:
    static bool parse_number(const std::string& line, double& value) {
        std::istringstream in(line);
        in.imbue(std::locale::classic());
        if (!(in >> value) || !std::isfinite(value)) return false;
        in >> std::ws;
        return in.eof();
    }

    std::string tail_;
    bool dropping_ = false;
    Callback on_measurement_;
};
