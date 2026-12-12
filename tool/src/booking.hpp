// SPDX-License-Identifier: MIT
// Reservation and re-configuration ledger.
//
// The ledger replays alternatives.csv in arrival order against the physical
// evidence produced by PhysicsEngine.  Every decision records the evidence it
// relied on so a later arrival can distinguish:
//   * reserved  — space kept for a prior promise;
//   * unissued  — request seen but not granted;
//   * granted   — grid(s) formally issued and occupied by a live ticket;
// and later: redeemed / expired / rejected.
//
// Robustness rule from the protocol: a formal issue is only valid if it can
// be honoured under every physical assignment still compatible with the
// evidence, jointly with all other uncollected promises.
#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

#include "model.hpp"
#include "physics.hpp"

namespace recon {

enum class Decision {
    Granted,        // formal issue succeeded
    Held,           // hold / reservation registered
    Refused,        // cannot be granted now
    Duplicate,      // repeated receipt of an already-registered request
    Redeemed,       // pickup completed
    Expired,        // uncollected ticket expired
    QueryOnly,      // query / checkpoint, no state change
    Deferred,       // blocked by an exclusive admin window
    Revised         // revision event, old reservation replaced
};

const char* decisionName(Decision d);

struct LedgerEntry {
    long long arrival = 0;
    std::string id;
    std::string kind;
    Decision decision = Decision::Refused;
    ClaimState state = ClaimState::Requested;
    std::vector<std::string> grids;
    std::string evidence;
};

// Exclusive administrator occupation window for retare / joint review /
// late-receipt checks: ticks [22,38]; the tick-25 door operation cannot be
// handled inside it.
struct AdminWindow {
    long long begin = 2200;
    long long end = 3800;
    bool contains(long long t) const { return t >= begin && t <= end; }
};

struct LedgerReport {
    std::vector<LedgerEntry> entries;
    std::map<std::string, Claim> claims;        // keyed by claim id
    // Per-grid status at final time: reserved / granted / empty-certified /
    // not-provable-empty / independent (side counters).
    std::map<std::string, std::string> gridStatus;
    // Continuity decisions per run W1 / W2.
    std::vector<LedgerEntry> continuityEntries;
    std::vector<std::string> warnings;
};

class BookingEngine {
public:
    BookingEngine(const Fixture& f, const PhysicalReport& phys)
        : fx_(f), phys_(phys) {}

    LedgerReport run();

private:
    const Fixture& fx_;
    const PhysicalReport& phys_;
    AdminWindow admin_;

    // Grid pools from geometry; side counters are independent resources.
    std::set<std::string> allGrids() const;
    std::set<std::string> independentAreas() const;

    bool gridProvenEmpty(const std::string& grid) const;
    bool gridNotProvableEmpty(const std::string& grid) const;
    bool trayCompatible(const std::string& orientation,
                        const std::string& trayFamily,
                        const std::string& grid) const;
    std::vector<std::string> cradleGrids(const std::string& id) const;
    bool capacityFits(const std::vector<std::string>& grids, int units,
                      const std::string& id) const;
    bool twoTierLoadOk(const std::vector<std::string>& grids) const;

    // Is the proposed assignment feasible under every surviving occupancy
    // hypothesis together with all currently uncollected tickets?
    bool robustlyFeasible(const std::vector<std::string>& grids,
                          const std::string& id,
                          std::string* why) const;

    bool gridsFree(const std::vector<std::string>& grids,
                   const std::map<std::string, Claim>& live,
                   long long at) const;

    void applyAlternative(const Alternative& a, LedgerReport& rep,
                          std::map<std::string, Claim>& live);
    void applyContinuity(LedgerReport& rep,
                         const std::map<std::string, Claim>& live);
};

}  // namespace recon
