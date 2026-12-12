// SPDX-License-Identifier: MIT
#include "stress.hpp"

#include <sys/resource.h>
#include <sched.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <sstream>

#include "booking.hpp"
#include "firmware.hpp"
#include "physics.hpp"

namespace recon {

namespace {

// Pin the process to a single CPU so the resource measurement honours the
// one-core acceptance condition.  Best effort: a restricted sandbox that
// disallows affinity simply runs on whatever core it is given.
void pinToOneCore() {
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(0, &set);
    (void)sched_setaffinity(0, sizeof(set), &set);
}

// Tiny deterministic LCG so the stress stream is reproducible across runs and
// machines (no <random> engine state surprises).
class Rng {
public:
    explicit Rng(uint64_t seed) : state_(seed) {}
    uint32_t next() {
        state_ = state_ * 6364136223846793005ULL + 1442695040888963407ULL;
        return static_cast<uint32_t>(state_ >> 32);
    }
    int between(int lo, int hi) {  // inclusive
        return lo + static_cast<int>(next() % static_cast<uint32_t>(hi - lo + 1));
    }

private:
    uint64_t state_;
};

uint64_t fnv1a(const std::string& s) {
    uint64_t h = 1469598103934665603ULL;
    const auto* bytes = reinterpret_cast<const uint8_t*>(s.data());
    for (size_t i = 0; i < s.size(); ++i) {
        h ^= bytes[i];
        h *= 1099511628211ULL;
    }
    return h;
}

long long peakRssKiB() {
    rusage ru{};
    getrusage(RUSAGE_SELF, &ru);
    return ru.ru_maxrss;  // KiB on Linux
}

}  // namespace

std::vector<Observation> generateStressStream(const StressConfig& cfg) {
    std::vector<Observation> out;
    out.reserve(static_cast<size_t>(cfg.contactCount) * 2);
    Rng rng(static_cast<uint64_t>(cfg.seed));

    // Each packet contributes two door contacts (open + close), hence the
    // contact count maps to half as many packets.
    int packets = cfg.contactCount / 2;
    long long tick = 1;
    for (int p = 1; p <= packets; ++p) {
        // Open contact (stage 1), one scale reading (stage 4), close (5).
        out.push_back({tick * 100, p, 1, 400 + rng.between(0, 30)});
        out.push_back({(tick + 1) * 100, p, 4, 2300 + rng.between(0, 60)});
        out.push_back({(tick + 2) * 100, p, 5, 430 + rng.between(0, 20)});
        tick += 4;
    }
    // Two classes of weighing correction: epoch-1 and epoch-2 retare rows.
    for (int k = 0; k < 2; ++k) {
        int stage = k == 0 ? 6 : 7;
        out.push_back({tick * 100, packets + 1 + k, stage,
                       1200 + rng.between(0, 40)});
    }
    std::sort(out.begin(), out.end(), [](const Observation& a,
                                         const Observation& b) {
        if (a.tick != b.tick) return a.tick < b.tick;
        return a.stage < b.stage;
    });
    return out;
}

StressResult runStress(const StressConfig& cfg) {
    StressResult res;
    pinToOneCore();
    auto t0 = std::chrono::steady_clock::now();

    std::vector<Observation> stream = generateStressStream(cfg);
    res.contacts = cfg.contactCount;
    res.packets = cfg.contactCount / 2;
    res.corrections = 2;

    // Drive the same firmware reimplementation used in cross-checks.
    ModelReceipt mr = modelFirmware(stream);

    // Build a minimal in-memory fixture so the physical and booking engines
    // exercise the same code paths as the shipped scenarios.
    Fixture fx;
    fx.scenario = cfg.scenario;
    fx.geometry = {
        {"301", true, true, 0.5, 12},
        {"302", true, true, 0.35, 13},
        {"L", true, false, 0.0, 6},
        {"R", false, true, 0.0, 9},
    };
    fx.calib = {
        {cfg.scenario, 1, "L", {1099, 1102}, {0.95, 1.05}, 0, 1000000},
        {cfg.scenario, 1, "R", {2198, 2201}, {0.95, 1.05}, 0, 1000000},
        {cfg.scenario, 2, "L", {1100, 1100}, {0.99, 1.01}, 0, 1000000},
        {cfg.scenario, 2, "R", {2200, 2200}, {0.99, 1.01}, 0, 1000000},
    };
    fx.mantles = {
        {cfg.scenario, "boxed-J", 118, {9.7, 10.4}, "arrivals"},
        {cfg.scenario, "boxed-K", 118, {9.5, 10.5}, "onward"},
    };
    fx.observations = stream;

    PhysicsEngine pe(fx);
    PhysicalReport pr = pe.reconcile();
    BookingEngine be(fx, pr);
    LedgerReport lr = be.run();

    auto t1 = std::chrono::steady_clock::now();
    res.elapsedMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
    res.peakRssKiB = peakRssKiB();
    res.withinTime = res.elapsedMs <= 50000;
    res.withinMemory = res.peakRssKiB <= 128 * 1024;

    std::ostringstream digest;
    digest << mr.exitCode << ":" << mr.lines.size() << ":"
           << pr.cycles.size() << ":" << pr.hypotheses.size() << ":"
           << lr.entries.size() << ":" << stream.size();
    std::string d = digest.str();
    uint64_t h = fnv1a(d);
    std::ostringstream hs;
    hs << "fnv1a=" << std::hex << h;
    res.digest = hs.str();
    return res;
}

}  // namespace recon
