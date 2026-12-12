// SPDX-License-Identifier: MIT
#include "physics.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <sstream>

namespace recon {

namespace {

constexpr double kRoundTol = 0.6;
constexpr double kNumericPad = 1e-9;

Interval pad(Interval i) {
    if (!i.valid()) return i;
    return {i.lo - kNumericPad, i.hi + kNumericPad};
}

bool overlap(const Interval& a, const Interval& b) {
    return intersect(pad(a), pad(b)).valid();
}

// Candidate straddling grids and the physical objects that could occupy them.
const std::vector<std::string> kSharedGrids = {"301", "302"};

}  // namespace

const char* verdictName(CycleVerdict v) {
    switch (v) {
        case CycleVerdict::Entry: return "entry";
        case CycleVerdict::Exit: return "exit";
        case CycleVerdict::Indeterminate: return "indeterminate";
    }
    return "?";
}

Interval PhysicsEngine::residualAt(const std::string& device,
                                   long long tick) const {
    // Union envelope of every documented tray-swap still decaying.  After
    // end_tick the bound stays flat in [0, last upper bound].
    Interval acc = Interval::empty();
    for (const auto& s : fx_.settling) {
        if (s.device != device) continue;
        if (tick < s.shiftTick * 100) continue;
        Interval env;
        if (tick < s.endTick * 100) {
            double a = tickSeconds(s.shiftTick * 100);
            double b = tickSeconds(s.endTick * 100);
            double t = tickSeconds(tick);
            double q = (b > a) ? (t - a) / (b - a) : 1.0;
            if (q < 0) q = 0;
            if (q > 1) q = 1;
            double lo = s.initial.lo * (1.0 - q) + s.finalResidual.lo * q;
            double hi = s.initial.hi * (1.0 - q) + s.finalResidual.hi * q;
            env = {lo, hi};
        } else {
            env = {0.0, s.finalResidual.hi};
        }
        acc = hull(acc, env);
    }
    if (!acc.valid()) return {0.0, 0.0};
    if (acc.lo < 0.0) acc.lo = 0.0;
    return acc;
}

Interval PhysicsEngine::invertForce(int reading, const CalibPoint& c,
                                    const Interval& residual) const {
    Interval pre{static_cast<double>(reading) - kRoundTol,
                 static_cast<double>(reading) + kRoundTol};
    Interval scaled{pre.lo - c.zero.hi - residual.hi,
                    pre.hi - c.zero.lo - residual.lo};
    if (c.gain.lo <= 0.0) return Interval::empty();
    return {scaled.lo / c.gain.hi, scaled.hi / c.gain.lo};
}

ScaleSample PhysicsEngine::invert(const Observation& o) const {
    ScaleSample s;
    s.tick = o.tick;
    s.packet = o.packet;
    s.stage = o.stage;
    s.rawReading = o.reading;
    s.device = (o.stage == 3 || o.stage == 6) ? "L" : "R";
    s.preRound = {static_cast<double>(o.reading) - kRoundTol,
                  static_cast<double>(o.reading) + kRoundTol};

    auto cps = fx_.calibAt(s.device, o.tick);
    if (cps.empty()) {
        s.valid = false;
        s.note = "no calibration covers this tick";
        return s;
    }
    if (cps.size() > 1) {
        s.valid = false;
        s.note = "ambiguous calibration phase";
        return s;
    }
    const CalibPoint* c = cps.front();
    s.epoch = c->phase;  // the phase actually covering the tick
    s.lateChannel = (o.stage == 3 || o.stage == 4) && c->phase == 2;
    s.taredBasis = c->phase == 2;
    s.zero = c->zero;
    s.gain = c->gain;
    s.residual = residualAt(s.device, o.tick);
    s.totalForce = invertForce(o.reading, *c, s.residual);
    s.valid = s.totalForce.valid();
    if (s.lateChannel)
        s.note = "phase-1 channel observed under phase-2 calibration";
    return s;
}

std::vector<DoorCycle> PhysicsEngine::buildCycles() const {
    std::map<int, DoorCycle> raw;
    std::set<int> retareOnly;
    for (const auto& o : fx_.observations) {
        auto& cyc = raw[o.packet];
        cyc.packet = o.packet;
        if (o.stage == 1) {
            cyc.hasOpenContact = true;
            cyc.openContacts.push_back(o.tick);
            cyc.openTick = cyc.openTick == 0 ? o.tick
                                             : std::min(cyc.openTick, o.tick);
        } else if (o.stage == 5) {
            cyc.hasCloseContact = true;
            cyc.closeTick = std::max(cyc.closeTick, o.tick);
        } else if (o.stage == 2) {
            cyc.hasBarcode = true;
            cyc.barcodeTick = o.tick;
            cyc.signedBarcode = o.reading;  // opaque direction-signed token
        } else {
            cyc.samples.push_back(invert(o));
        }
    }
    std::vector<DoorCycle> out;
    out.reserve(raw.size());
    for (auto& kv : raw) {
        DoorCycle& c = kv.second;
        // A packet carrying only phase-2 retare channels (6/7) and no door
        // contacts is a calibration event, not a door cycle.
        if (!c.hasOpenContact && !c.hasCloseContact) {
            retareOnly.insert(c.packet);
            continue;
        }
        out.push_back(std::move(c));
    }
    std::sort(out.begin(), out.end(), [](const DoorCycle& a, const DoorCycle& b) {
        if (a.openTick != b.openTick) return a.openTick < b.openTick;
        return a.packet < b.packet;
    });
    (void)retareOnly;
    return out;
}

void PhysicsEngine::evaluateCycle(DoorCycle& cyc) const {
    // Attach tag-witness frames recorded for this packet.
    for (const auto& w : fx_.tags) {
        if (w.packet == cyc.packet) cyc.tags.push_back(&w);
    }

    std::set<int> epochs;
    bool anyInvalid = false;
    for (const auto& s : cyc.samples) {
        if (!s.valid) { anyInvalid = true; continue; }
        epochs.insert(s.epoch);
    }
    // Same clock window = exactly one calibration epoch across every
    // qualified reading of the cycle.  Mixed epochs forbid subtraction.
    cyc.sameClock = !anyInvalid && epochs.size() == 1;

    // Explicit per-channel guard: two readings from the same weighing channel
    // but different tare phases can never be differenced into a net weight.
    for (const std::string dev : {"L", "R"}) {
        std::set<int> devEpochs;
        for (const auto& s : cyc.samples)
            if (s.valid && s.device == dev) devEpochs.insert(s.epoch);
        if (devEpochs.size() > 1) {
            cyc.evidence.push_back(
                "device " + dev +
                " spans tare phases; same-channel readings not subtracted");
            cyc.netUsable = false;
            cyc.sameClock = false;
        }
    }

    if (cyc.sameClock) {
        for (const std::string dev : {"L", "R"}) {
            std::vector<const ScaleSample*> ds;
            for (const auto& s : cyc.samples)
                if (s.valid && s.device == dev) ds.push_back(&s);
            if (ds.size() < 2) continue;  // need two same-epoch endpoints
            const ScaleSample* first = ds.front();
            const ScaleSample* last = ds.back();
            Interval d{last->totalForce.lo - first->totalForce.hi,
                      last->totalForce.hi - first->totalForce.lo};
            if (dev == "L") cyc.netLeftForce = d;
            else cyc.netRightForce = d;
            cyc.netUsable = true;
        }
        if (cyc.netUsable) {
            bool gained = true, lost = true;
            auto scan = [&](const Interval& d) {
                if (!(d.lo > 0.0)) gained = false;
                if (!(d.hi < 0.0)) lost = false;
            };
            if (cyc.netLeftForce.valid()) scan(cyc.netLeftForce);
            if (cyc.netRightForce.valid()) scan(cyc.netRightForce);
            if (gained) cyc.verdict = CycleVerdict::Entry;
            else if (lost) cyc.verdict = CycleVerdict::Exit;
            else cyc.verdict = CycleVerdict::Indeterminate;
        }
    } else {
        if (epochs.size() > 1)
            cyc.evidence.push_back(
                "cycle spans tare epochs; readings must not be subtracted");
    }

    if (!cyc.hasOpenContact || !cyc.hasCloseContact) {
        cyc.evidence.push_back("missing door contact pair");
        cyc.verdict = CycleVerdict::Indeterminate;
    }
    if (anyInvalid) {
        cyc.evidence.push_back("one or more scale readings unqualified");
        cyc.verdict = CycleVerdict::Indeterminate;
    }
    if (cyc.hasBarcode && cyc.signedBarcode == 0)
        cyc.evidence.push_back("barcode direction is zero");

    // Direction from the physical witness when the scale net cannot resolve
    // it: an arrival/new-claim frame is an entry, an old-claim pickup is an
    // exit.  A temporary-lift is neither and stays indeterminate.  Conflicting
    // witness kinds within one cycle force indeterminate.
    if (cyc.verdict == CycleVerdict::Indeterminate && !cyc.tags.empty()) {
        bool sawEntry = false, sawExit = false;
        for (const auto* t : cyc.tags) {
            if (t->tagKind == "arrival-frame" || t->tagKind == "new-claim")
                sawEntry = true;
            else if (t->tagKind == "old-claim")
                sawExit = true;
        }
        if (sawEntry && !sawExit) {
            cyc.verdict = CycleVerdict::Entry;
            cyc.evidence.push_back("entry evidenced by arrival/claim witness");
        } else if (sawExit && !sawEntry) {
            cyc.verdict = CycleVerdict::Exit;
            cyc.evidence.push_back("exit evidenced by old-claim pickup witness");
        } else if (sawEntry && sawExit) {
            cyc.evidence.push_back(
                "conflicting entry/exit witnesses; direction unresolved");
        }
    }
}

std::vector<OccupancyHypothesis> PhysicsEngine::enumerateHypotheses(
    const std::vector<DoorCycle>& cycles) const {
    // Identity is witness-driven.  Collect, for each physical serial, the
    // tick at which it is last introduced and any pickup/release tick.  A
    // release is an old-claim/new-claim witness whose window has closed by
    // the witness arrival; a temporary-lift never releases occupancy.
    struct Presence {
        long long lastIntroduced = 0;
        long long releasedAt = 0;  // 0 == not released
    };
    std::map<std::string, Presence> presence;
    long long finalTick = 0;
    for (const auto& o : fx_.observations)
        finalTick = std::max(finalTick, o.tick);

    for (const auto& w : fx_.tags) {
        if (w.tagKind == "arrival-frame" || w.tagKind == "new-claim") {
            // An arrival frame or a freshly issued claim introduces the object
            // onto the shared grids.
            for (const auto& ser : w.possibleSerials) {
                auto& p = presence[ser];
                p.lastIntroduced = std::max(p.lastIntroduced, w.arrival);
                p.releasedAt = 0;  // (re)introduction clears an earlier release
            }
        } else if (w.tagKind == "old-claim") {
            // An old-claim witness closes at the witness arrival: that object
            // is collected and leaves the shared grids.
            for (const auto& ser : w.possibleSerials) {
                auto& p = presence[ser];
                p.releasedAt = std::max(p.releasedAt, w.arrival);
            }
        }
        // temporary-lift: the object is off its supports for an external
        // check but occupancy is retained until an actual pickup.
    }

    // Serials still possibly present at the final tick.
    std::vector<std::string> present;
    for (const auto& kv : presence) {
        const auto& p = kv.second;
        if (p.releasedAt == 0 || p.lastIntroduced > p.releasedAt)
            present.push_back(kv.first);
    }
    std::sort(present.begin(), present.end());

    // Every injective placement of the present serials across the two
    // straddling grids, including leaving grids empty, is a candidate.  The
    // same serial can never occupy two grids, and one grid holds one object.
    std::vector<OccupancyHypothesis> out;
    const size_t n = present.size();

    // At most three serials ever appear, so 3^n configurations is a small,
    // bounded enumeration.  Each serial independently takes: absent (-1),
    // grid 301 (0) or grid 302 (1); configurations placing two serials on the
    // same grid are rejected as non-injective.
    size_t total = 1;
    for (size_t i = 0; i < n; ++i) total *= 3;
    for (size_t code = 0; code < total; ++code) {
        std::vector<int> option(n, -1);
        size_t x = code;
        for (size_t i = 0; i < n; ++i) {
            option[i] = static_cast<int>(x % 3) - 1;
            x /= 3;
        }
        OccupancyHypothesis h;
        std::map<int, std::string> used;
        bool injective = true;
        for (size_t i = 0; i < n; ++i) {
            if (option[i] < 0) continue;
            if (used.count(option[i])) { injective = false; break; }
            used[option[i]] = present[i];
        }
        if (!injective) continue;
        for (const auto& kv : used)
            h.gridToSerial[kSharedGrids[static_cast<size_t>(kv.first)]] =
                kv.second;
        std::ostringstream os;
        os << "witness-compatible; present_serials=";
        for (size_t i = 0; i < present.size(); ++i)
            os << (i ? "," : "") << present[i];
        h.basis = os.str();
        out.push_back(std::move(h));
    }

    // If there is no identity evidence at all, emit one all-empty hypothesis
    // but callers will still treat grids as not-provable-empty unless an
    // independent empty certification exists.
    if (out.empty()) {
        OccupancyHypothesis h;
        h.basis = "no tag-witness identity evidence";
        out.push_back(std::move(h));
    }
    (void)cycles;
    (void)overlap;
    return out;
}

PhysicalReport PhysicsEngine::reconcile() {
    PhysicalReport rep;
    rep.cycles = buildCycles();
    for (auto& c : rep.cycles) evaluateCycle(c);

    // The force trace covers every qualified scale reading, including the
    // retare-only packet that is intentionally not a door cycle.
    for (const auto& o : fx_.observations) {
        if (o.stage == 1 || o.stage == 2 || o.stage == 5) continue;
        rep.samples.push_back(invert(o));
    }
    std::sort(rep.samples.begin(), rep.samples.end(),
              [](const ScaleSample& a, const ScaleSample& b) {
                  if (a.tick != b.tick) return a.tick < b.tick;
                  return a.device < b.device;
              });
    rep.forceTrace = rep.samples;

    rep.hypotheses = enumerateHypotheses(rep.cycles);

    // Whether the stream offered any identity/occupancy witness at all.
    // Without it, an all-empty enumeration is a default, not a proof, so
    // grids must be reported as not-provable-empty (the booking layer can
    // still certify independent side counters from capacity promises).
    const bool hasIdentityEvidence =
        std::any_of(fx_.tags.begin(), fx_.tags.end(),
                    [](const TagWitness& w) {
                        return w.tagKind == "arrival-frame" ||
                               w.tagKind == "old-claim" ||
                               w.tagKind == "new-claim";
                    });

    const std::vector<std::string> allGrids = {"301", "302", "L", "R",
                                               "upper-shelf", "lower-shelf", "M"};
    for (const auto& grid : allGrids) {
        const bool shared =
            std::find(kSharedGrids.begin(), kSharedGrids.end(), grid) !=
            kSharedGrids.end();
        // The enumeration only reasons about the two force-sharing grids.
        // Every other grid has no occupancy model here, so its emptiness is
        // not established by this engine; the booking layer may still certify
        // an independent counter from an explicit capacity promise.
        if (!shared) {
            rep.notProvableEmpty.push_back(grid);
            continue;
        }
        size_t occ = 0;
        for (const auto& h : rep.hypotheses)
            if (h.gridToSerial.count(grid)) ++occ;
        // With no identity witness at all, an all-empty result is a default
        // rather than a proof.
        if (rep.hypotheses.empty() || !hasIdentityEvidence) {
            rep.notProvableEmpty.push_back(grid);
            continue;
        }
        if (occ == 0) rep.provenEmpty.push_back(grid);
        else if (occ == rep.hypotheses.size())
            rep.provenOccupied.push_back(grid);
        else rep.notProvableEmpty.push_back(grid);
    }

    // Per-grid actual weight-change ranges.
    //
    // Within a door cycle a usable net requires two same-epoch endpoints on
    // the same device; those are recorded above.  In addition, the phase-2
    // retare packet supplies an explicit same-channel tare baseline, so every
    // later phase-2 reading on that channel may be differenced against it
    // (same calibration phase, same gain — the only subtraction the protocol
    // permits).  The resulting device delta is split across the straddling
    // grids through their documented support fractions, keeping each grid's
    // change independently traceable to the on-the-spot readings.
    std::map<std::string, const ScaleSample*> retareBaseline;  // device -> 6/7
    for (const auto& s : rep.samples) {
        if (s.valid && s.taredBasis && (s.stage == 6 || s.stage == 7))
            retareBaseline[s.device] = &s;
    }
    for (const auto& s : rep.samples) {
        if (!s.valid || !s.taredBasis) continue;
        if (s.stage == 6 || s.stage == 7) continue;
        auto it = retareBaseline.find(s.device);
        if (it == retareBaseline.end()) continue;
        const ScaleSample& base = *it->second;
        Interval delta{s.totalForce.lo - base.totalForce.hi,
                       s.totalForce.hi - base.totalForce.lo};
        for (const auto& gridName : kSharedGrids) {
            const Geometry* g = fx_.geometryOf(gridName);
            if (!g) continue;
            bool onDevice = (s.device == "L" && g->usesLeft) ||
                            (s.device == "R" && g->usesRight);
            if (!onDevice) continue;
            double frac = s.device == "L" ? g->overlapLeft
                                          : 1.0 - g->overlapLeft;
            Interval part = scale(delta, frac);
            auto& slot = rep.gridChangeRange[gridName];
            slot = slot.valid() ? hull(slot, part) : part;
        }
    }
    // Keep the within-cycle same-epoch nets as well.
    for (const auto& c : rep.cycles) {
        if (!c.netUsable) continue;
        for (const auto& gridName : kSharedGrids) {
            const Geometry* g = fx_.geometryOf(gridName);
            if (!g) continue;
            Interval acc = Interval::empty();
            if (g->usesLeft && c.netLeftForce.valid()) {
                Interval part = scale(c.netLeftForce, g->overlapLeft);
                acc = acc.valid() ? Interval{acc.lo + part.lo,
                                             acc.hi + part.hi}
                                  : part;
            }
            if (g->usesRight && c.netRightForce.valid()) {
                Interval part = scale(c.netRightForce,
                                      1.0 - g->overlapLeft);
                acc = acc.valid() ? Interval{acc.lo + part.lo,
                                             acc.hi + part.hi}
                                  : part;
            }
            if (acc.valid())
                rep.gridChangeRange[gridName] =
                    hull(rep.gridChangeRange.count(gridName)
                             ? rep.gridChangeRange[gridName]
                             : Interval::empty(),
                         acc);
        }
    }
    return rep;
}

}  // namespace recon
