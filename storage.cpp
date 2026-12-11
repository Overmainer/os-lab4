#include "storage.hpp"
#include <fstream>
#include <sstream>
#include <iomanip>
#include <locale>
#include <cstdio>
#include <ctime>
#include <vector>
#include <cmath>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

static bool atomic_replace(const std::string& tmp_name, const std::string& target_name) {
#ifdef _WIN32
    return MoveFileExA(tmp_name.c_str(), target_name.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
#else
    return std::rename(tmp_name.c_str(), target_name.c_str()) == 0;
#endif
}

static bool parse_raw_line(const std::string& line, long long& t, double& val) {
    std::istringstream ss(line);
    ss.imbue(std::locale::classic());
    char comma = 0;
    if (!(ss >> t >> comma >> val) || comma != ',' || !std::isfinite(val)) return false;
    ss >> std::ws;
    return ss.eof();
}

static bool parse_agg_line(const std::string& line, long long& key, long long& count, double& mean) {
    std::istringstream ss(line);
    ss.imbue(std::locale::classic());
    char c1 = 0, c2 = 0;
    if (!(ss >> key >> c1 >> count >> c2 >> mean) || c1 != ',' || c2 != ',' || count <= 0 || !std::isfinite(mean)) {
        return false;
    }
    ss >> std::ws;
    return ss.eof();
}

static void cross_gmtime(time_t t, std::tm& out) {
#ifdef _WIN32
    gmtime_s(&out, &t);
#else
    gmtime_r(&t, &out);
#endif
}

static time_t cross_timegm(std::tm& tm_in) {
#ifdef _WIN32
    return _mkgmtime(&tm_in);
#else
    return timegm(&tm_in);
#endif
}

long long Storage::calc_month_ago_hour(long long now) {
    long long cur_hour = (now / 3600) * 3600;
    std::tm tm{};
    cross_gmtime(static_cast<time_t>(cur_hour), tm);

    int year = tm.tm_year + 1900;
    int mon = tm.tm_mon;
    int day = tm.tm_mday;
    int hour = tm.tm_hour;

    if (mon == 0) {
        year -= 1;
        mon = 11;
    } else {
        mon -= 1;
    }

    static const int days_in_month[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int max_day = days_in_month[mon];
    if (mon == 1 && ((year % 4 == 0 && year % 100 != 0) || (year % 400 == 0))) {
        max_day = 29;
    }
    if (day > max_day) day = max_day;

    std::tm res{};
    res.tm_year = year - 1900;
    res.tm_mon = mon;
    res.tm_mday = day;
    res.tm_hour = hour;
    return static_cast<long long>(cross_timegm(res));
}

long long Storage::calc_year_start_day(long long now) {
    std::tm tm{};
    cross_gmtime(static_cast<time_t>(now), tm);
    std::tm res{};
    res.tm_year = tm.tm_year;
    res.tm_mon = 0;
    res.tm_mday = 1;
    return static_cast<long long>(cross_timegm(res));
}

bool Storage::upsert_period(const std::string& filename, long long key, const Aggregate& agg) {
    std::map<long long, std::pair<long long, double>> rows;

    std::ifstream in(filename);
    if (in.is_open()) {
        std::string line;
        bool first = true;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            if (first && line == "start,count,mean") {
                first = false;
                continue;
            }
            first = false;
            long long k = 0, c = 0;
            double m = 0.0;
            if (parse_agg_line(line, k, c, m)) {
                rows[k] = {c, m};
            }
        }
        in.close();
    }

    rows[key] = {agg.count, agg.mean()};

    std::string tmp_name = filename + ".tmp";
    std::ofstream out(tmp_name, std::ios::trunc);
    if (!out.is_open()) return false;
    out.imbue(std::locale::classic());
    out << "start,count,mean\n";
    for (const auto& [k, val] : rows) {
        out << k << "," << val.first << "," << std::fixed << std::setprecision(4) << val.second << "\n";
    }
    out.flush();
    bool ok = out.good();
    out.close();
    if (!ok) return false;

    return atomic_replace(tmp_name, filename);
}

bool Storage::rewrite_filtered(const std::string& filename, const std::string& header, long long min_key) {
    std::ifstream in(filename);
    if (!in.is_open()) return true;

    std::vector<std::string> kept;
    std::string line;
    bool first = true;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        if (first && line == header) {
            first = false;
            continue;
        }
        first = false;

        long long key = 0;
        std::istringstream ss(line);
        if (ss >> key && key >= min_key) {
            kept.push_back(line);
        }
    }
    in.close();

    std::string tmp_name = filename + ".tmp";
    std::ofstream out(tmp_name, std::ios::trunc);
    if (!out.is_open()) return false;
    out << header << "\n";
    for (const auto& l : kept) {
        out << l << "\n";
    }
    out.flush();
    bool ok = out.good();
    out.close();
    if (!ok) return false;

    return atomic_replace(tmp_name, filename);
}

bool Storage::recover(long long now) {
    std::map<long long, std::pair<long long, double>> saved_hours;
    std::map<long long, std::pair<long long, double>> saved_days;

    {
        std::ifstream in("hourly.csv");
        if (in.is_open()) {
            std::string line;
            bool first = true;
            while (std::getline(in, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.empty()) continue;
                if (first && line == "start,count,mean") { first = false; continue; }
                first = false;
                long long k = 0, c = 0;
                double m = 0.0;
                if (!parse_agg_line(line, k, c, m)) {
                    fprintf(stderr, "Corrupted line in hourly.csv: %s\n", line.c_str());
                    return false;
                }
                saved_hours[k] = {c, m};
            }
        }
    }

    {
        std::ifstream in("daily.csv");
        if (in.is_open()) {
            std::string line;
            bool first = true;
            while (std::getline(in, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.empty()) continue;
                if (first && line == "start,count,mean") { first = false; continue; }
                first = false;
                long long k = 0, c = 0;
                double m = 0.0;
                if (!parse_agg_line(line, k, c, m)) {
                    fprintf(stderr, "Corrupted line in daily.csv: %s\n", line.c_str());
                    return false;
                }
                saved_days[k] = {c, m};
            }
        }
    }

    std::map<long long, Aggregate> raw_hours;
    {
        std::ifstream in("raw.csv");
        if (in.is_open()) {
            std::string line;
            bool first = true;
            while (std::getline(in, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.empty()) continue;
                if (first && line == "timestamp,temp") { first = false; continue; }
                first = false;
                long long t = 0;
                double val = 0.0;
                if (parse_raw_line(line, t, val)) {
                    long long h = (t / 3600) * 3600;
                    raw_hours[h].add(val);
                    if (t > last_t_) last_t_ = t;
                }
            }
        }
    }

    for (const auto& [h, agg] : raw_hours) {
        if (saved_hours.find(h) == saved_hours.end()) {
            hours_[h] = agg;
        }
    }

    std::map<long long, Aggregate> all_hours;
    for (const auto& [h, pair_cm] : saved_hours) {
        Aggregate a;
        a.count = pair_cm.first;
        a.sum = pair_cm.second * static_cast<double>(pair_cm.first);
        all_hours[h] = a;
    }
    for (const auto& [h, agg] : hours_) {
        all_hours[h] = agg;
    }

    for (const auto& [h, agg] : all_hours) {
        long long d = (h / 86400) * 86400;
        if (saved_days.find(d) == saved_days.end()) {
            days_[d].sum += agg.sum;
            days_[d].count += agg.count;
        }
    }

    if (!service(now)) return false;
    return cleanup(now);
}

bool Storage::on_measurement(long long t, double value) {
    if (last_t_ >= 0 && t < last_t_) {
        fprintf(stderr, "Error: system clock moved backwards (%lld < %lld)\n", t, last_t_);
        return false;
    }
    last_t_ = t;

    bool write_header = false;
    {
        std::ifstream check("raw.csv", std::ios::binary | std::ios::ate);
        if (!check.is_open() || check.tellg() == 0) {
            write_header = true;
        }
    }

    std::ofstream out("raw.csv", std::ios::app);
    if (!out.is_open()) return false;
    out.imbue(std::locale::classic());
    if (write_header) {
        out << "timestamp,temp\n";
    }
    out << t << "," << std::fixed << std::setprecision(4) << value << "\n";
    out.flush();
    if (!out.good()) return false;

    long long hour = (t / 3600) * 3600;
    long long day = (t / 86400) * 86400;
    hours_[hour].add(value);
    days_[day].add(value);
    return true;
}

bool Storage::service(long long now) {
    for (auto it = hours_.begin(); it != hours_.end(); ) {
        if (it->first + 3600 <= now) {
            if (!upsert_period("hourly.csv", it->first, it->second)) return false;
            it = hours_.erase(it);
        } else {
            ++it;
        }
    }

    for (auto it = days_.begin(); it != days_.end(); ) {
        if (it->first + 86400 <= now) {
            if (!upsert_period("daily.csv", it->first, it->second)) return false;
            it = days_.erase(it);
        } else {
            ++it;
        }
    }

    return true;
}

bool Storage::cleanup(long long now) {
    if (!rewrite_filtered("raw.csv", "timestamp,temp", now - 86400)) return false;
    if (!rewrite_filtered("hourly.csv", "start,count,mean", calc_month_ago_hour(now))) return false;
    if (!rewrite_filtered("daily.csv", "start,count,mean", calc_year_start_day(now))) return false;
    return true;
}