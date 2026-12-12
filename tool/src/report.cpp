// SPDX-License-Identifier: MIT
#include "report.hpp"

#include <iomanip>
#include <ostream>
#include <sstream>

namespace recon {

namespace {

std::string f2(double v) {
    std::ostringstream os;
    os << std::fixed << std::setprecision(3) << v;
    return os.str();
}

std::string iv(const Interval& i) {
    if (!i.valid()) return "empty";
    return "[" + f2(i.lo) + "," + f2(i.hi) + "]";
}

}  // namespace

void writeReport(std::ostream& out, const ReportInputs& in) {
    const Fixture& fx = *in.fixture;
    out << "=== offline bench reconciliation: scenario=" << in.scenario
        << " ===\n";
    out << "observation_stream=" << in.observationPath << "\n\n";

    // ---- firmware cross-check ---------------------------------------------
    const FirmwareCheck& fc = *in.firmware;
    out << "[firmware]\n";
    auto printRun = [&](const char* tag, const FirmwareRun& r) {
        out << "  " << tag << " elf=" << r.elfPath
            << " launched=" << (r.launched ? "yes" : "no")
            << " exit=" << r.exitCode << "\n";
        for (const auto& l : r.lines) out << "    " << l << "\n";
        if (!r.error.empty()) out << "    error=" << r.error << "\n";
    };
    printRun("v1", fc.v1);
    printRun("v2", fc.v2);
    out << "  builds_agree_stdout=" << (fc.sameOutput ? "yes" : "NO")
        << " builds_agree_exit=" << (fc.sameExit ? "yes" : "NO") << "\n";
    out << "  model_matches_v1=" << (fc.modelMatchesV1 ? "yes" : "NO")
        << " model_matches_v2=" << (fc.modelMatchesV2 ? "yes" : "NO") << "\n\n";

    // ---- scale force trace ------------------------------------------------
    const PhysicalReport& ph = *in.physical;
    out << "[scale-force-trace]\n";
    for (const auto& s : ph.forceTrace) {
        out << "  tick=" << tickText(s.tick) << " packet=" << s.packet
            << " stage=" << s.stage << " dev=" << s.device
            << " epoch=" << s.epoch << " raw=" << s.rawReading
            << " zero=" << iv(s.zero) << " gain=" << iv(s.gain)
            << " residual=" << iv(s.residual)
            << " total_force=" << iv(s.totalForce)
            << (s.valid ? "" : " INVALID") << "\n";
        if (!s.note.empty()) out << "    note=" << s.note << "\n";
    }
    out << "\n";

    // ---- door cycles ------------------------------------------------------
    out << "[door-cycles]\n";
    for (const auto& c : ph.cycles) {
        out << "  packet=" << c.packet
            << " open=" << tickText(c.openTick)
            << " close=" << tickText(c.closeTick)
            << " barcode_tick=" << (c.hasBarcode ? tickText(c.barcodeTick) : "-")
            << " verdict=" << verdictName(c.verdict)
            << " same_clock=" << (c.sameClock ? "yes" : "NO")
            << " net_L=" << iv(c.netLeftForce)
            << " net_R=" << iv(c.netRightForce) << "\n";
        for (const auto* t : c.tags) {
            out << "    tag id=" << t->id << " rev=" << t->revision
                << " kind=" << t->tagKind << " physical=" << iv(t->physical)
                << " serials=";
            for (size_t i = 0; i < t->possibleSerials.size(); ++i)
                out << (i ? "+" : "") << t->possibleSerials[i];
            out << "\n";
        }
        for (const auto& ev : c.evidence) out << "    evidence=" << ev << "\n";
    }
    out << "\n";

    // ---- occupancy hypotheses --------------------------------------------
    out << "[occupancy-hypotheses] count=" << ph.hypotheses.size() << "\n";
    for (size_t i = 0; i < ph.hypotheses.size(); ++i) {
        const auto& h = ph.hypotheses[i];
        out << "  hypothesis[" << i << "]";
        if (h.gridToSerial.empty()) out << " all-shared-grids-empty";
        for (const auto& kv : h.gridToSerial)
            out << " " << kv.first << "=" << kv.second;
        out << "\n";
    }
    out << "  proven_empty=";
    for (size_t i = 0; i < ph.provenEmpty.size(); ++i)
        out << (i ? "," : "") << ph.provenEmpty[i];
    out << "\n  proven_occupied=";
    for (size_t i = 0; i < ph.provenOccupied.size(); ++i)
        out << (i ? "," : "") << ph.provenOccupied[i];
    out << "\n  not_provable_empty=";
    for (size_t i = 0; i < ph.notProvableEmpty.size(); ++i)
        out << (i ? "," : "") << ph.notProvableEmpty[i];
    out << "\n\n";

    // ---- per-grid weight change ranges -----------------------------------
    out << "[grid-weight-change]\n";
    for (const auto& kv : ph.gridChangeRange)
        out << "  grid=" << kv.first << " actual_change=" << iv(kv.second)
            << "\n";
    out << "\n";

    // ---- front-desk / claimed weight evidence -----------------------------
    // inspect-only tared nets are external front-desk loads and never prove a
    // grid entry; claimed-net is a late receipt tied to a specific grid set.
    if (!fx.oldWeights.empty()) {
        out << "[external-weight-evidence]\n";
        for (const auto& w : fx.oldWeights) {
            out << "  receipt=" << w.receipt << " rev=" << w.revision
                << " box=" << w.box << " grid=" << w.grid
                << " kind=" << w.kind << " valid_at="
                << tickText(w.validAt) << " net=" << iv(w.net)
                << " arrived=" << tickText(w.actualArrival);
            if (w.grid == "inspect-only")
                out << " NOTE=external-load,not-a-grid-proof";
            out << "\n";
        }
        // A correction is genuinely late only when it has a real validity
        // instant (valid_at > 0) yet its reading reached the desk afterwards.
        for (const auto& w : fx.oldWeights) {
            if (w.validAt > 0 && w.actualArrival > w.validAt)
                out << "  late-correction receipt=" << w.receipt
                    << " valid_at=" << tickText(w.validAt)
                    << " arrived=" << tickText(w.actualArrival)
                    << " (only unfulfilled space re-checked)\n";
        }
        out << "\n";
    }

    // ---- reservation ledger ----------------------------------------------
    const LedgerReport& lg = *in.ledger;
    out << "[ledger]\n";
    for (const auto& e : lg.entries) {
        out << "  tick=" << tickText(e.arrival) << " id=" << e.id
            << " kind=" << e.kind << " decision=" << decisionName(e.decision)
            << " state=" << stateName(e.state) << " grids=";
        for (size_t i = 0; i < e.grids.size(); ++i)
            out << (i ? "+" : "") << e.grids[i];
        out << " :: " << e.evidence << "\n";
    }
    out << "\n[continuity]\n";
    for (const auto& e : lg.continuityEntries) {
        out << "  tick=" << tickText(e.arrival) << " id=" << e.id
            << " stream=" << e.kind << " decision=" << decisionName(e.decision)
            << " :: " << e.evidence << "\n";
    }
    out << "\n[final-grid-status]\n";
    for (const auto& kv : lg.gridStatus)
        out << "  " << kv.first << "=" << kv.second << "\n";
    out << "\n";

    // ---- identity audit: shared short barcodes ---------------------------
    out << "[identity-audit]\n";
    std::map<int, std::vector<std::string>> byBarcode;
    for (const auto& m : fx.mantles) byBarcode[m.localBarcode].push_back(m.serial);
    for (const auto& kv : byBarcode) {
        out << "  barcode=" << kv.first << " serials=";
        for (size_t i = 0; i < kv.second.size(); ++i)
            out << (i ? "," : "") << kv.second[i];
        if (kv.second.size() > 1)
            out << " DUP-SHORT-BARCODE (identity tracked by serial/packet)";
        out << "\n";
    }
    for (const auto& oc : fx.oldClaims) {
        out << "  old-claim " << oc.id << " box=" << oc.box
            << " grid=" << oc.grid << " status=" << oc.status
            << " window=[" << tickText(oc.begin) << "," << tickText(oc.end)
            << "] queryable=yes\n";
    }
    out << "\n";

    if (!lg.warnings.empty()) {
        out << "[warnings]\n";
        for (const auto& w : lg.warnings) out << "  " << w << "\n";
        out << "\n";
    }
}

void writeSummary(std::ostream& out, const ReportInputs& in) {
    const FirmwareCheck& fc = *in.firmware;
    const PhysicalReport& ph = *in.physical;
    const LedgerReport& lg = *in.ledger;
    out << "SUMMARY scenario=" << in.scenario
        << " fw_exit_v1=" << fc.v1.exitCode
        << " fw_exit_v2=" << fc.v2.exitCode
        << " fw_agree=" << (fc.sameOutput && fc.sameExit ? 1 : 0)
        << " model_match="
        << ((fc.modelMatchesV1 && fc.modelMatchesV2) ? 1 : 0)
        << " cycles=" << ph.cycles.size()
        << " hypotheses=" << ph.hypotheses.size()
        << " proven_empty=" << ph.provenEmpty.size()
        << " not_provable_empty=" << ph.notProvableEmpty.size()
        << " ledger_entries=" << lg.entries.size()
        << " continuity_entries=" << lg.continuityEntries.size() << "\n";
}

}  // namespace recon
