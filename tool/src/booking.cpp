// SPDX-License-Identifier: MIT
#include "booking.hpp"

#include <algorithm>
#include <set>
#include <sstream>

namespace recon {

const char* decisionName(Decision d) {
    switch (d) {
        case Decision::Granted: return "granted";
        case Decision::Held: return "held";
        case Decision::Refused: return "refused";
        case Decision::Duplicate: return "duplicate";
        case Decision::Redeemed: return "redeemed";
        case Decision::Expired: return "expired";
        case Decision::QueryOnly: return "query-only";
        case Decision::Deferred: return "deferred";
        case Decision::Revised: return "revised";
    }
    return "?";
}

bool BookingEngine::gridProvenEmpty(const std::string& grid) const {
    // Side counters with an empty-certified promise are independently proven
    // empty for their validity window regardless of scale coverage.
    for (const auto& cp : fx_.promises) {
        if (cp.area == grid && cp.effect == "empty-certified") return true;
    }
    return std::find(phys_.provenEmpty.begin(), phys_.provenEmpty.end(),
                     grid) != phys_.provenEmpty.end();
}

bool BookingEngine::gridNotProvableEmpty(const std::string& grid) const {
    return std::find(phys_.notProvableEmpty.begin(),
                     phys_.notProvableEmpty.end(),
                     grid) != phys_.notProvableEmpty.end();
}

std::set<std::string> BookingEngine::allGrids() const {
    std::set<std::string> out;
    for (const auto& g : fx_.geometry) out.insert(g.grid);
    // Independent side counters appear only through capacity promises.
    for (const auto& cp : fx_.promises) out.insert(cp.area);
    return out;
}

std::set<std::string> BookingEngine::independentAreas() const {
    // L and R alternatives are independent small-item stations; side-counter
    // is a separate empty bench; none shares occupancy with 301/302.
    return {"L", "R", "M", "upper-shelf", "lower-shelf", "side-counter"};
}

bool BookingEngine::trayCompatible(const std::string& orientation,
                                   const std::string& trayFamily,
                                   const std::string& grid) const {
    for (const auto& tf : fx_.trayFit) {
        if (tf.orientation == orientation && tf.trayFamily == trayFamily &&
            tf.placement == grid)
            return true;
    }
    return false;
}

std::vector<std::string> BookingEngine::cradleGrids(
    const std::string& id) const {
    // H18 uses return-cradle, H21 uses assist-cradle; their placement sets are
    // restricted by both ticket-listed grids and tray-fit compatibility.
    std::string family;
    if (id == "H18") family = "return-cradle";
    if (id == "H21") family = "assist-cradle";
    if (family.empty()) return {};
    std::vector<std::string> out;
    for (const auto& a : fx_.alternatives) {
        if (a.id != id) continue;
        for (const auto& grid : a.acceptedGrids) {
            // Orientation depends on the serial ultimately placed; a grid is
            // usable if at least one surviving orientation fits.
            if (trayCompatible("J", family, grid) ||
                trayCompatible("K", family, grid))
                out.push_back(grid);
        }
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

bool BookingEngine::capacityFits(const std::vector<std::string>& grids,
                                 int units, const std::string& id) const {
    // One tray per layer/grid; M, L, R take one tray each.  A request whose
    // units exceed the real capacity of every listed grid cannot be granted.
    // Side counters carry their own promised capacity.
    for (const auto& grid : grids) {
        int cap = 0;
        bool found = false;
        for (const auto& cp : fx_.promises) {
            if (cp.area == grid) { cap = std::max(cap, cp.capacity); found = true; }
        }
        if (const Geometry* g = fx_.geometryOf(grid)) {
            cap = std::max(cap, g->realCapacity);
            found = true;
        }
        if (!found) continue;
        if (units <= cap) return true;
    }
    (void)id;
    return false;
}

bool BookingEngine::twoTierLoadOk(
    const std::vector<std::string>& grids) const {
    // R's full pallet occupies both layers; the R rating must cover the
    // combined upper+lower load.  When no mantle mass can be bounded for an
    // occupant, refuse rather than assume.
    bool usesR = std::find(grids.begin(), grids.end(), "R") != grids.end();
    if (!usesR) return true;
    const Geometry* r = fx_.geometryOf("R");
    if (!r) return false;
    double worst = 0.0;
    for (const auto& m : fx_.mantles) worst = std::max(worst, m.mass.hi);
    // Two layers, each up to worst mass.
    return 2.0 * worst <= static_cast<double>(r->realCapacity) * 10.0;
}

bool BookingEngine::gridsFree(
    const std::vector<std::string>& grids,
    const std::map<std::string, Claim>& live, long long at) const {
    for (const auto& grid : grids) {
        for (const auto& kv : live) {
            const Claim& c = kv.second;
            if (c.state != ClaimState::Issued && c.state != ClaimState::Requested)
                continue;
            if (at > c.lockUntil) continue;  // lock lapsed
            if (std::find(c.assignedGrids.begin(), c.assignedGrids.end(),
                          grid) != c.assignedGrids.end())
                return false;
            // Holds without assigned grids lock their requested grids.
            if (c.assignedGrids.empty() &&
                std::find(c.requestedGrids.begin(), c.requestedGrids.end(),
                          grid) != c.requestedGrids.end() &&
                c.state == ClaimState::Requested)
                return false;
        }
    }
    return true;
}

bool BookingEngine::robustlyFeasible(const std::vector<std::string>& grids,
                                     const std::string& id,
                                     std::string* why) const {
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    // 1. Every weighing grid involved must be provably empty under all
    //    surviving physical hypotheses (side counters have their own proof).
    for (const auto& grid : grids) {
        bool independent = independentAreas().count(grid) != 0;
        if (independent) {
            if (!gridProvenEmpty(grid) && gridNotProvableEmpty(grid))
                return fail(grid + " emptiness not provable");
        } else {
            if (!gridProvenEmpty(grid))
                return fail(grid + " not proven empty under evidence");
        }
    }
    // 2. Cradle-specific placement restrictions.
    if (id == "H18" || id == "H21") {
        auto allowed = cradleGrids(id);
        for (const auto& grid : grids) {
            if (std::find(allowed.begin(), allowed.end(), grid) == allowed.end())
                return fail(grid + " outside cradle compatibility set");
        }
    }
    // 3. K orientation cannot rely on the left side.  This only binds cradle
    //    requests whose surviving orientation is exclusively K; ordinary
    //    direct requests are not rejected on speculative orientation.
    if ((id == "H18" || id == "H21") &&
        std::find(grids.begin(), grids.end(), "L") != grids.end()) {
        bool jPossible = false;
        for (const auto& h : phys_.hypotheses)
            for (const auto& kv : h.gridToSerial)
                if (kv.second == "boxed-J") jPossible = true;
        // With no identity evidence, do not block (conservative-default).
        if (!phys_.hypotheses.empty() && !jPossible)
            return fail("only K orientation survives; L side unproven");
    }
    return true;
}

void BookingEngine::applyAlternative(const Alternative& a, LedgerReport& rep,
                                     std::map<std::string, Claim>& live) {
    LedgerEntry e;
    e.arrival = a.arrival;
    e.id = a.id;
    e.kind = a.kind;
    e.grids = a.acceptedGrids;

    auto existing = live.find(a.id);

    if (a.kind == "hold") {
        if (existing != live.end()) {
            e.decision = Decision::Duplicate;
            e.state = existing->second.state;
            existing->second.duplicate = true;
            e.evidence = "duplicate hold receipt; original promise retained";
        } else {
            Claim c;
            c.id = a.id;
            c.arrival = a.arrival;
            c.kind = a.kind;
            c.requestedGrids = a.acceptedGrids;
            c.units = a.units;
            c.lockUntil = a.lockUntil;
            c.state = ClaimState::Requested;
            c.evidence = "hold registered on " +
                         [&] {
                             std::string s;
                             for (size_t i = 0; i < c.requestedGrids.size(); ++i)
                                 s += (i ? "+" : "") + c.requestedGrids[i];
                             return s;
                         }();
            live[a.id] = c;
            e.decision = Decision::Held;
            e.state = ClaimState::Requested;
            e.evidence = c.evidence;
        }
        rep.entries.push_back(e);
        return;
    }

    if (a.kind == "expire") {
        if (existing != live.end() && existing->second.state == ClaimState::Requested) {
            existing->second.state = ClaimState::Expired;
            e.decision = Decision::Expired;
            e.state = ClaimState::Expired;
            e.evidence = "uncollected reservation expired at " +
                         tickText(a.arrival);
        } else {
            e.decision = Decision::QueryOnly;
            e.state = existing != live.end() ? existing->second.state : ClaimState::Rejected;
            e.evidence = "expire event with no live hold";
        }
        rep.entries.push_back(e);
        return;
    }

    if (a.kind == "revision") {
        // A revision is a re-identification / late correction (F11 -> F11r2),
        // not a new reservation.  It never issues a grid and must not be
        // refused as a booking failure; it updates candidate grids when a
        // reservation exists and otherwise just records the correction.
        if (existing != live.end()) {
            existing->second.requestedGrids = a.acceptedGrids;
            existing->second.duplicate = true;
            e.state = existing->second.state;
            e.evidence = "revision updates candidate grids only; no new ticket";
        } else {
            e.state = ClaimState::Requested;
            e.evidence =
                "re-identification correction recorded; no ticket re-issued";
        }
        e.decision = Decision::Revised;
        rep.entries.push_back(e);
        return;
    }

    if (a.kind == "query") {
        e.decision = Decision::QueryOnly;
        e.state = existing != live.end() ? existing->second.state : ClaimState::Rejected;
        e.evidence = existing != live.end()
                         ? "query against live ticket; no state change"
                         : "query against unknown id; nothing issued";
        rep.entries.push_back(e);
        return;
    }

    if (a.kind == "redeem") {
        if (existing != live.end() &&
            (existing->second.state == ClaimState::Issued ||
             existing->second.state == ClaimState::Redeemed)) {
            if (existing->second.state == ClaimState::Redeemed) {
                e.decision = Decision::Duplicate;
                e.evidence = "repeat redeem answered from original ticket";
            } else {
                existing->second.state = ClaimState::Redeemed;
                e.decision = Decision::Redeemed;
                e.evidence = "pickup completed; grids released";
            }
            e.state = existing->second.state;
            e.grids = existing->second.assignedGrids;
        } else if (existing != live.end()) {
            // The id is known but never progressed beyond a hold/request, so
            // no physical pickup credential exists to redeem.
            e.decision = Decision::Refused;
            e.state = existing->second.state;
            e.evidence = "no issued ticket for " + a.id +
                         " (only a " + stateName(existing->second.state) +
                         "); original record retained and still queryable";
        } else {
            e.decision = Decision::Refused;
            e.state = ClaimState::Rejected;
            e.evidence = "redeem without an issued ticket";
        }
        rep.entries.push_back(e);
        return;
    }

    // request / attempt-issue / issue all ask for space.
    if (existing != live.end() &&
        (existing->second.state == ClaimState::Issued ||
         existing->second.state == ClaimState::Redeemed)) {
        // A re-arrival of an already issued/redeemed item is answered from
        // the original ticket; never hand out a second grid number.
        e.decision = Decision::Duplicate;
        e.state = existing->second.state;
        e.grids = existing->second.assignedGrids;
        e.evidence = "repeated receipt; original ticket retained, no new grid";
        rep.entries.push_back(e);
        return;
    }

    // Exclusive administrator window: retare/joint review/late checks occupy
    // [22,38]; the tick-25 attempt cannot be handled then.
    if (admin_.contains(a.arrival)) {
        e.decision = Decision::Deferred;
        e.state = existing != live.end() ? existing->second.state : ClaimState::Attempted;
        e.evidence = "admin exclusive window [22,38]; door operation deferred";
        if (existing == live.end()) {
            Claim c;
            c.id = a.id;
            c.arrival = a.arrival;
            c.kind = a.kind;
            c.requestedGrids = a.acceptedGrids;
            c.units = a.units;
            c.lockUntil = a.lockUntil;
            c.state = ClaimState::Attempted;
            live[a.id] = c;
        }
        rep.entries.push_back(e);
        return;
    }

    std::string why;
    bool feasible = robustlyFeasible(a.acceptedGrids, a.id, &why);
    if (feasible && !capacityFits(a.acceptedGrids, a.units, a.id)) {
        feasible = false;
        why = "requested units " + std::to_string(a.units) +
              " exceed every listed grid capacity";
    }
    if (feasible && !twoTierLoadOk(a.acceptedGrids)) {
        feasible = false;
        why = "two-tier combined load exceeds R rating";
    }
    if (feasible && !gridsFree(a.acceptedGrids, live, a.arrival)) {
        feasible = false;
        why = "one or more grids already locked by a live ticket";
    }

    if (a.kind == "attempt-issue") {
        if (!feasible) {
            e.decision = Decision::Refused;
            e.state = ClaimState::Attempted;
            e.evidence = "attempt cannot be granted: " + why;
            if (existing == live.end()) {
                Claim c;
                c.id = a.id;
                c.arrival = a.arrival;
                c.kind = a.kind;
                c.requestedGrids = a.acceptedGrids;
                c.units = a.units;
                c.lockUntil = a.lockUntil;
                c.state = ClaimState::Attempted;
                c.evidence = e.evidence;
                live[a.id] = c;
            }
        } else {
            // An attempt-issue that succeeds is still only an attempt in the
            // protocol vocabulary; the formal issue event performs the grant.
            e.decision = Decision::Held;
            e.state = ClaimState::Attempted;
            e.evidence = "attempt feasible; awaiting formal issue";
        }
        rep.entries.push_back(e);
        return;
    }

    // Formal "issue" or an ordinary "request".
    if (a.kind == "issue") {
        if (!feasible) {
            e.decision = Decision::Refused;
            e.state = ClaimState::Rejected;
            e.evidence = "formal issue rejected: " + why;
            rep.warnings.push_back(a.id + " formal issue not provably feasible");
            rep.entries.push_back(e);
            return;
        }
    }
    if (!feasible) {
        e.decision = Decision::Refused;
        e.state = existing != live.end() ? existing->second.state : ClaimState::Requested;
        e.evidence = "request queued unissued: " + why;
        rep.entries.push_back(e);
        return;
    }

    // Grant.
    Claim c;
    c.id = a.id;
    c.arrival = a.arrival;
    c.kind = a.kind;
    c.requestedGrids = a.acceptedGrids;
    c.assignedGrids = a.acceptedGrids;
    c.units = a.units;
    c.lockUntil = a.lockUntil;
    c.state = ClaimState::Issued;
    c.evidence = "granted on evidence-proven grids";
    live[a.id] = c;
    e.decision = Decision::Granted;
    e.state = ClaimState::Issued;
    e.grids = c.assignedGrids;
    e.evidence = c.evidence;
    rep.entries.push_back(e);
}

void BookingEngine::applyContinuity(
    LedgerReport& rep, const std::map<std::string, Claim>& live) {
    // Replay the W1/W2 continuity stream.  Every event is idempotent: the
    // ledger can resume from any checkpoint without issuing a grid twice.
    std::set<std::string> seenKeys;
    for (const auto& c : fx_.continuity) {
        LedgerEntry e;
        e.arrival = c.arrival;
        e.id = c.id;
        e.kind = c.run + ":" + c.kind;
        std::string key = c.run + "|" + c.kind + "|" + c.id + "|" +
                          std::to_string(c.arrival);
        if (!seenKeys.insert(key).second) {
            e.decision = Decision::Duplicate;
            e.evidence = "duplicate continuity event; no re-issue";
            rep.continuityEntries.push_back(e);
            continue;
        }
        auto it = live.find(c.id);
        if (c.kind == "checkpoint" || c.kind == "resume") {
            e.decision = Decision::QueryOnly;
            e.evidence = c.run + " checkpoint/resume at " +
                         tickText(c.checkpointTime);
        } else if (c.kind == "claim") {
            if (it != live.end() && it->second.state == ClaimState::Issued) {
                e.decision = Decision::Duplicate;
                e.evidence = "claim answered from existing ticket";
            } else {
                e.decision = Decision::Held;
                e.evidence = "claim retained against prior promise";
            }
        } else if (c.kind == "release") {
            e.decision = (it != live.end() &&
                          it->second.state != ClaimState::Redeemed)
                             ? Decision::Redeemed
                             : Decision::Duplicate;
            e.evidence = "old-claim pickup release recorded";
        } else if (c.kind == "correct") {
            e.decision = Decision::Revised;
            e.evidence = "late weight correction " + c.reference +
                         "; only unfulfilled space re-checked";
        } else if (c.kind == "grant") {
            e.decision = Decision::Granted;
            e.evidence = "grant of " + c.reference + " under late evidence";
        } else {
            e.decision = Decision::QueryOnly;
            e.evidence = "continuity query";
        }
        e.state = it != live.end() ? it->second.state : ClaimState::Requested;
        rep.continuityEntries.push_back(e);
    }
}

LedgerReport BookingEngine::run() {
    LedgerReport rep;
    std::map<std::string, Claim> live;

    // Seed the ledger with pre-existing valid tickets (old-claims).  These
    // promises are never invalidated by ambiguous re-identification; their
    // physical source stays queryable even if a later entry appears swapped.
    for (const auto& oc : fx_.oldClaims) {
        Claim c;
        c.id = oc.id;
        c.arrival = oc.begin;
        c.kind = "old-claim";
        c.requestedGrids = {oc.grid};
        c.assignedGrids = (oc.status == "issued" || oc.status == "collected")
                              ? std::vector<std::string>{oc.grid}
                              : std::vector<std::string>{};
        c.lockUntil = oc.end;
        c.state = oc.status == "collected" ? ClaimState::Redeemed
                  : oc.status == "issued"  ? ClaimState::Issued
                                           : ClaimState::Requested;
        c.evidence = "prior ticket " + oc.id + " on " + oc.grid + " for " +
                     oc.box;
        live[oc.id] = c;
    }

    std::vector<Alternative> ordered = fx_.alternatives;
    std::sort(ordered.begin(), ordered.end(),
              [](const Alternative& x, const Alternative& y) {
                  if (x.arrival != y.arrival) return x.arrival < y.arrival;
                  // Deterministic tie-break.
                  return x.id < y.id;
              });
    for (const auto& a : ordered) applyAlternative(a, rep, live);

    // Final per-grid status.  Composite request names such as "301+302" are
    // expanded to their concrete grids; no composite key is ever emitted.
    auto claimTouches = [](const Claim& c, const std::string& grid) {
        auto has = [&](const std::vector<std::string>& names) {
            for (const auto& name : names)
                for (const auto& part : splitPlus(name))
                    if (part == grid) return true;
            return false;
        };
        return has(c.assignedGrids) || has(c.requestedGrids);
    };
    for (const auto& grid : allGrids()) {
        if (grid.find('+') != std::string::npos) continue;  // skip composites
        std::string status;
        for (const auto& kv : live) {
            const Claim& c = kv.second;
            if (!claimTouches(c, grid)) continue;
            if (c.state == ClaimState::Redeemed)
                status = "released(" + c.id + ")";
            else if (c.state == ClaimState::Expired)
                status = "expired(" + c.id + ")";
            else if (c.state == ClaimState::Issued)
                status = "granted(" + c.id + ")";
            else
                status = "reserved(" + c.id + ")";
        }
        if (status.empty()) {
            // Only an explicit empty-certified capacity promise (or the
            // physics layer proving every hypothesis empty) certifies a grid.
            bool certified = false;
            for (const auto& cp : fx_.promises)
                if (cp.area == grid && cp.effect == "empty-certified")
                    certified = true;
            if (certified ||
                std::find(phys_.provenEmpty.begin(), phys_.provenEmpty.end(),
                          grid) != phys_.provenEmpty.end())
                status = "empty-certified";
            else if (gridNotProvableEmpty(grid))
                status = "not-provable-empty";
            else
                status = "free";
        }
        rep.gridStatus[grid] = status;
    }
    rep.claims = live;
    applyContinuity(rep, live);
    return rep;
}

}  // namespace recon
