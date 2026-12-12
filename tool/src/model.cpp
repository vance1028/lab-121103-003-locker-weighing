// SPDX-License-Identifier: MIT
#include "model.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace recon {

// ---------------------------------------------------------------------------
// Interval arithmetic (inclusive, outward-rounded conservatively)
// ---------------------------------------------------------------------------

Interval intersect(const Interval& a, const Interval& b) {
    return {std::max(a.lo, b.lo), std::min(a.hi, b.hi)};
}

Interval hull(const Interval& a, const Interval& b) {
    if (!a.valid()) return b;
    if (!b.valid()) return a;
    return {std::min(a.lo, b.lo), std::max(a.hi, b.hi)};
}

Interval shift(Interval a, double d) {
    if (!a.valid()) return a;
    return {a.lo + d, a.hi + d};
}

Interval scale(Interval a, double k) {
    if (!a.valid()) return a;
    if (k >= 0.0) return {a.lo * k, a.hi * k};
    return {a.hi * k, a.lo * k};
}

Interval widen(const Interval& a, double eps) {
    if (!a.valid()) return a;
    return {a.lo - eps, a.hi + eps};
}

bool nearly_equal(double a, double b, double eps) {
    double d = a - b;
    if (d < 0) d = -d;
    return d <= eps;
}

// ---------------------------------------------------------------------------
// Tick parsing: exact hundredths handling for the values used by the bench.
// ---------------------------------------------------------------------------

long long parseTick(const std::string& sIn) {
    std::string s = trim(sIn);
    if (s.empty()) throw std::runtime_error("empty tick value");
    bool neg = false;
    size_t i = 0;
    if (s[0] == '-') { neg = true; i = 1; }
    long long whole = 0;
    while (i < s.size() && s[i] != '.') {
        if (s[i] < '0' || s[i] > '9')
            throw std::runtime_error("bad tick value: " + sIn);
        whole = whole * 10 + (s[i] - '0');
        ++i;
    }
    long long frac = 0;
    int digits = 0;
    if (i < s.size() && s[i] == '.') {
        ++i;
        while (i < s.size()) {
            if (s[i] < '0' || s[i] > '9')
                throw std::runtime_error("bad tick value: " + sIn);
            if (digits < 2) {
                frac = frac * 10 + (s[i] - '0');
                ++digits;
            } else if (digits == 2) {
                // Further precision is not used by the bench; reject to stay
                // explicit rather than silently rounding.
                throw std::runtime_error("tick precision finer than 0.01: " + sIn);
            }
            ++i;
        }
    }
    while (digits < 2) { frac *= 10; ++digits; }
    long long v = whole * 100 + frac;
    return neg ? -v : v;
}

double tickSeconds(long long t) { return static_cast<double>(t) / 100.0; }

std::string tickText(long long t) {
    char buf[32];
    if (t % 100 == 0) {
        std::snprintf(buf, sizeof(buf), "%lld", t / 100);
    } else {
        std::snprintf(buf, sizeof(buf), "%.2f", tickSeconds(t));
    }
    return buf;
}

// ---------------------------------------------------------------------------
// Table loading and token helpers
// ---------------------------------------------------------------------------

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r'))
        --b;
    return s.substr(a, b - a);
}

static std::vector<std::string> splitLine(const std::string& line, char delim) {
    std::vector<std::string> out;
    std::string cell;
    std::stringstream ss(line);
    while (std::getline(ss, cell, delim)) out.push_back(trim(cell));
    // Keep trailing empty cells meaningful.
    if (!line.empty() && line.back() == delim) out.emplace_back();
    return out;
}

Table loadTable(const std::string& path, char delim) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open " + path);
    Table t;
    std::string line;
    bool first = true;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        auto cells = splitLine(line, delim);
        if (first) {
            t.header = std::move(cells);
            first = false;
        } else {
            // Guard against ragged rows rather than silently misaligning.
            if (cells.size() != t.header.size())
                throw std::runtime_error("ragged row in " + path + ": " + line);
            t.rows.push_back(std::move(cells));
        }
    }
    if (first) throw std::runtime_error("empty table: " + path);
    return t;
}

std::vector<std::string> splitPlus(const std::string& s) {
    std::vector<std::string> out;
    std::string cell;
    std::stringstream ss(s);
    while (std::getline(ss, cell, '+')) {
        std::string v = trim(cell);
        if (!v.empty()) out.push_back(v);
    }
    return out;
}

// ---------------------------------------------------------------------------
// Fixture lookups
// ---------------------------------------------------------------------------

const Geometry* Fixture::geometryOf(const std::string& grid) const {
    for (const auto& g : geometry)
        if (g.grid == grid) return &g;
    return nullptr;
}

std::vector<const CalibPoint*> Fixture::calibAt(const std::string& scale,
                                                long long t) const {
    std::vector<const CalibPoint*> out;
    for (const auto& c : calib) {
        if (c.scale == scale && c.start * 100 <= t && t <= c.end * 100)
            out.push_back(&c);
    }
    return out;
}

std::vector<const Settling*> Fixture::settlingAt(const std::string& device,
                                                 long long t) const {
    std::vector<const Settling*> out;
    for (const auto& s : settling) {
        if (s.device == device &&
            t >= s.shiftTick * 100 && t <= s.endTick * 100)
            out.push_back(&s);
    }
    return out;
}

const Mantle* Fixture::mantleOf(const std::string& scenarioName,
                                const std::string& serial) const {
    for (const auto& m : mantles)
        if (m.scenario == scenarioName && m.serial == serial) return &m;
    return nullptr;
}

std::vector<PacketGroup> Fixture::packets() const {
    std::map<int, PacketGroup> groups;
    for (const auto& o : observations) {
        auto& g = groups[o.packet];
        g.packet = o.packet;
        if (g.rows.empty() || o.tick < g.firstTick) g.firstTick = o.tick;
        g.rows.push_back(o);
    }
    std::vector<PacketGroup> out;
    out.reserve(groups.size());
    for (auto& kv : groups) {
        auto& g = kv.second;
        std::sort(g.rows.begin(), g.rows.end(),
                  [](const Observation& a, const Observation& b) {
                      if (a.tick != b.tick) return a.tick < b.tick;
                      return a.stage < b.stage;
                  });
        out.push_back(std::move(g));
    }
    std::sort(out.begin(), out.end(),
              [](const PacketGroup& a, const PacketGroup& b) {
                  if (a.firstTick != b.firstTick)
                      return a.firstTick < b.firstTick;
                  return a.packet < b.packet;
              });
    return out;
}

const char* stateName(ClaimState s) {
    switch (s) {
        case ClaimState::Requested: return "requested";
        case ClaimState::Attempted: return "attempted";
        case ClaimState::Issued: return "issued";
        case ClaimState::Redeemed: return "redeemed";
        case ClaimState::Expired: return "expired";
        case ClaimState::Rejected: return "rejected";
    }
    return "?";
}

}  // namespace recon
