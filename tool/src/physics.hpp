// SPDX-License-Identifier: MIT
// Physical evidence engine.
//
// The bench has two weighing devices L and R.  Grids 301/302 straddle both;
// L/R/upper-shelf/lower-shelf touch one device each; M touches neither.
// A device reading is modelled as
//
//   reading = round( zero + gain * force(device) + residual(device, t) )
//
// with every quantity except the rounding carrying an inclusive calibration
// interval.  The bench rounds each electronic reading to an integer and the
// compatible simulation error is at most 0.6, so a reading r is compatible
// with any pre-round value in [r-0.6, r+0.6].
//
// Important evidence-handling rules enforced here:
//   * The active tare epoch is the calibration phase actually covering the
//     tick; a stage 3/4 row observed inside phase 2 is a *late* reading, not
//     a phase-1 one.
//   * Two readings from different tare phases of the same channel are never
//     subtracted to manufacture a net weight.
//   * Scale forces are natively in device counts.  The J/K mantle envelopes
//     are deliberately too close (and the conversion basis is tared away), so
//     absolute weight never picks between them; identity is carried by the
//     serial candidates in the tag-witness frames and every compatible
//     assignment is retained.
//   * One physical object occupies at most one grid at a time; a
//     temporary-lift keeps the occupancy until an actual pickup.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "model.hpp"

namespace recon {

// A single scale observation resolved against the calibration of its epoch.
struct ScaleSample {
    long long tick = 0;
    int packet = 0;
    int stage = 0;              // 3/4 phase-1 channels, 6/7 phase-2 channels
    std::string device;         // L / R
    int epoch = 0;              // calibration phase actually covering the tick
    bool lateChannel = false;   // stage 3/4 seen while phase 2 is active
    bool taredBasis = false;    // phase-2 retare reading
    int rawReading = 0;
    Interval preRound;          // [r-0.6, r+0.6]
    Interval zero;
    Interval gain;
    Interval residual;          // settling residual at this tick
    Interval totalForce;        // inverted force on the whole device (counts)
    bool valid = false;
    std::string note;
};

enum class CycleVerdict { Entry, Exit, Indeterminate };
const char* verdictName(CycleVerdict v);

struct DoorCycle {
    int packet = 0;
    long long openTick = 0;     // stage 1 (all of them, in order)
    long long closeTick = 0;    // latest stage 5
    std::vector<long long> openContacts;
    long long barcodeTick = 0;
    int signedBarcode = 0;      // direction-signed; opaque to storage keys
    std::vector<ScaleSample> samples;
    bool hasOpenContact = false;
    bool hasCloseContact = false;
    bool hasBarcode = false;
    bool sameClock = false;     // all qualified readings share one clock/epoch
    CycleVerdict verdict = CycleVerdict::Indeterminate;
    Interval netLeftForce{0, 0};
    Interval netRightForce{0, 0};
    bool netUsable = false;     // false when endpoints span tare epochs
    std::vector<std::string> evidence;
    std::vector<const TagWitness*> tags;
};

// A concrete occupancy hypothesis over the straddling grids.
struct OccupancyHypothesis {
    std::map<std::string, std::string> gridToSerial;
    std::string basis;          // why this assignment is still compatible
    bool feasible = true;
    std::string reason;
};

struct PhysicalReport {
    std::vector<ScaleSample> samples;
    std::vector<DoorCycle> cycles;
    std::vector<OccupancyHypothesis> hypotheses;
    std::vector<std::string> provenEmpty;
    std::vector<std::string> provenOccupied;
    std::vector<std::string> notProvableEmpty;
    // Per-grid inferred actual weight-change interval (device counts).
    std::map<std::string, Interval> gridChangeRange;
    std::vector<ScaleSample> forceTrace;
};

class PhysicsEngine {
public:
    explicit PhysicsEngine(const Fixture& f) : fx_(f) {}

    PhysicalReport reconcile();
    ScaleSample invert(const Observation& o) const;
    Interval residualAt(const std::string& device, long long tick) const;

private:
    const Fixture& fx_;

    Interval invertForce(int reading, const CalibPoint& c,
                         const Interval& residual) const;
    std::vector<DoorCycle> buildCycles() const;
    void evaluateCycle(DoorCycle& cyc) const;
    std::vector<OccupancyHypothesis> enumerateHypotheses(
        const std::vector<DoorCycle>& cycles) const;
};

}  // namespace recon
