#pragma once
#include <map>
#include <string>

struct Aggregate {
    double sum = 0.0;
    long long count = 0;

    void add(double x) {
        sum += x;
        ++count;
    }

    double mean() const {
        return count > 0 ? (sum / static_cast<double>(count)) : 0.0;
    }
};

class Storage {
public:
    bool recover(long long now);
    bool on_measurement(long long t, double value);
    bool service(long long now);
    bool cleanup(long long now);

private:
    std::map<long long, Aggregate> hours_;
    std::map<long long, Aggregate> days_;
    long long last_t_ = -1;

    bool upsert_period(const std::string& filename, long long key, const Aggregate& agg);
    bool rewrite_filtered(const std::string& filename, const std::string& header, long long min_key);
    static long long calc_month_ago_hour(long long now);
    static long long calc_year_start_day(long long now);
};
