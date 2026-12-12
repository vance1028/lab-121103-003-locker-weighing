// SPDX-License-Identifier: MIT
// Offline bench reconciliation tool — shared data model.
//
// All benchmark tables are parsed into the structures declared here.  Time is
// carried as hundredths of a bench tick (long long) so arrival times such as
// 19.5 are exact; weights are carried as doubles inside inclusive intervals.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace recon {

// ---------------------------------------------------------------------------
// Small value types
// ---------------------------------------------------------------------------

// Inclusive interval [lo, hi].  Empty intervals are represented with lo > hi.
struct Interval {
    double lo = 0.0;
    double hi = 0.0;
    static Interval empty() { return Interval{1.0, -1.0}; }
    bool valid() const { return lo <= hi; }
    bool contains(double v) const { return v >= lo && v <= hi; }
};

Interval intersect(const Interval& a, const Interval& b);
Interval hull(const Interval& a, const Interval& b);
Interval shift(Interval a, double d);
Interval scale(Interval a, double k);
Interval widen(const Interval& a, double eps);
bool nearly_equal(double a, double b, double eps = 1e-9);

// Hundredths-of-tick time arithmetic.
long long parseTick(const std::string& s);   // "19.5" -> 1950
double tickSeconds(long long t);              // back to bench ticks for display
std::string tickText(long long t);

// ---------------------------------------------------------------------------
// Generic table helpers
// ---------------------------------------------------------------------------

using Row = std::vector<std::string>;

struct Table {
    std::vector<std::string> header;
    std::vector<Row> rows;
};

Table loadTable(const std::string& path, char delim = ',');
// Split a delimited token such as "L+R+M" / "boxed-J+boxed-K" / "301+302".
std::vector<std::string> splitPlus(const std::string& s);
std::string trim(const std::string& s);

// ---------------------------------------------------------------------------
// Bench configuration (geometry.csv)
// ---------------------------------------------------------------------------

struct Geometry {
    std::string grid;
    bool usesLeft = false;
    bool usesRight = false;
    double overlapLeft = 0.0;   // fraction carried by the left scale
    int realCapacity = 0;       // tray units
};

// ---------------------------------------------------------------------------
// Scale calibration (calibration.csv)
// ---------------------------------------------------------------------------

struct CalibPoint {
    std::string scenario;
    int phase = 0;
    std::string scale;         // "L" or "R"
    Interval zero;
    Interval gain;
    long long start = 0;
    long long end = 0;
};

// ---------------------------------------------------------------------------
// Settling residuals after tray swaps (settling.csv)
// ---------------------------------------------------------------------------

struct Settling {
    std::string scenario;
    std::string device;        // L / R
    int phase = 0;
    long long shiftTick = 0;
    Interval initial;
    long long endTick = 0;
    Interval finalResidual;
    long long reportedAt = 0;
};

// ---------------------------------------------------------------------------
// Public mantle mass envelopes (mantles.csv)
// ---------------------------------------------------------------------------

struct Mantle {
    std::string scenario;
    std::string serial;        // boxed-J / boxed-K / boxed-C
    int localBarcode = 0;      // shared short barcodes are expected
    Interval mass;
    std::string handling;
};

// ---------------------------------------------------------------------------
// Tag / door-witness frames (tag-witness.csv)
// ---------------------------------------------------------------------------

struct TagWitness {
    std::string scenario;
    std::string id;            // packet-level witness id, e.g. F11, T13
    int revision = 0;
    long long arrival = 0;
    int packet = 0;
    std::string tagKind;       // arrival-frame / temporary-lift / old-claim / new-claim
    Interval physical;
    std::vector<std::string> possibleSerials;
};

// ---------------------------------------------------------------------------
// Pre-existing valid tickets (old-claims.csv)
// ---------------------------------------------------------------------------

struct OldClaim {
    std::string scenario;
    std::string id;
    std::string grid;
    std::string box;
    long long begin = 0;
    long long end = 0;
    std::string status;        // issued / awaiting / collected
};

// ---------------------------------------------------------------------------
// Front-desk weight evidence (old-weights.csv)
// ---------------------------------------------------------------------------

struct OldWeight {
    std::string scenario;
    std::string receipt;
    int revision = 0;
    std::string box;
    std::string grid;          // inspect-only for front-desk external loads
    std::string kind;          // tared-net / claimed-net
    long long validAt = 0;
    Interval net;
    long long actualArrival = 0;
};

// ---------------------------------------------------------------------------
// Alternative requests and holds (alternatives.csv)
// ---------------------------------------------------------------------------

struct Alternative {
    std::string scenario;
    long long arrival = 0;
    std::string kind;          // hold/request/attempt-issue/issue/expire/revision/query/redeem
    std::string id;
    std::vector<std::string> acceptedGrids;
    int units = 0;
    long long lockUntil = 0;
};

// ---------------------------------------------------------------------------
// Capacity promises for side counters (capacity-promises.csv)
// ---------------------------------------------------------------------------

struct CapacityPromise {
    std::string scenario;
    std::string reservation;
    std::string area;
    int capacity = 0;
    long long start = 0;
    long long end = 0;
    std::string effect;        // empty-certified / assist-once / needs-both / compare-reservation
};

// ---------------------------------------------------------------------------
// Continuity across W1/W2 runs (continuity.csv)
// ---------------------------------------------------------------------------

struct Continuity {
    std::string scenario;
    std::string run;           // W1 / W2
    long long checkpointTime = 0;
    long long arrival = 0;
    std::string kind;          // checkpoint / resume / claim / correct / release / grant / query
    std::string id;
    std::string reference;
};

// ---------------------------------------------------------------------------
// Cradle / tray compatibility (tray-fit.csv)
// ---------------------------------------------------------------------------

struct TrayFit {
    std::string orientation;   // J / K
    std::string trayFamily;    // return-cradle / assist-cradle
    std::string placement;     // L / R / upper-shelf / lower-shelf / M
    double minLoad = 0.0;
    double maxLoad = 0.0;
};

// ---------------------------------------------------------------------------
// Public operator timeline (public.csv)
// ---------------------------------------------------------------------------

struct PublicEvent {
    std::string trial;
    std::string operation;
    std::string device;
    std::string subject;
    std::string value;
    long long time = 0;
};

// ---------------------------------------------------------------------------
// Raw observation rows emitted by the two self-built ELFs
// ---------------------------------------------------------------------------

struct Observation {
    long long tick = 0;
    int packet = 0;
    int stage = 0;              // 1/5 door, 2 barcode, 3/4 scales, 6/7 retare
    int reading = 0;
};

// A packet is the set of rows sharing one local packet number.
struct PacketGroup {
    int packet = 0;
    long long firstTick = 0;
    std::vector<Observation> rows;
};

// ---------------------------------------------------------------------------
// Whole loaded fixture for one scenario (normal / boundary)
// ---------------------------------------------------------------------------

struct Fixture {
    std::string scenario;
    std::vector<Geometry> geometry;
    std::vector<CalibPoint> calib;
    std::vector<Settling> settling;
    std::vector<Mantle> mantles;
    std::vector<TagWitness> tags;
    std::vector<OldClaim> oldClaims;
    std::vector<OldWeight> oldWeights;
    std::vector<Alternative> alternatives;
    std::vector<CapacityPromise> promises;
    std::vector<Continuity> continuity;
    std::vector<TrayFit> trayFit;
    std::vector<PublicEvent> publicEvents;
    std::vector<Observation> observations;

    const Geometry* geometryOf(const std::string& grid) const;
    std::vector<const CalibPoint*> calibAt(const std::string& scale,
                                           long long t) const;
    std::vector<const Settling*> settlingAt(const std::string& device,
                                            long long t) const;
    const Mantle* mantleOf(const std::string& scenarioName,
                           const std::string& serial) const;
    // Ordered, unique list of packet groups in first-tick order.
    std::vector<PacketGroup> packets() const;
};

// ---------------------------------------------------------------------------
// Reservation ledger used by the booking engine
// ---------------------------------------------------------------------------

enum class ClaimState {
    Requested,      // request seen, nothing issued
    Attempted,      // attempt-issue seen but could not be granted
    Issued,         // formal ticket issued, occupies grid(s)
    Redeemed,       // holder completed pickup
    Expired,        // expired uncollected
    Rejected        // proven infeasible in every compatible assignment
};

const char* stateName(ClaimState s);

struct Claim {
    std::string id;
    long long arrival = 0;
    std::string kind;
    std::vector<std::string> requestedGrids;
    int units = 0;
    long long lockUntil = 0;
    ClaimState state = ClaimState::Requested;
    std::vector<std::string> assignedGrids;   // empty until issued
    std::string serialHint;                   // boxed-J / boxed-K when known
    std::string evidence;                     // human-readable evidence trail
    bool duplicate = false;                   // repeated receipt of same request
};

}  // namespace recon
