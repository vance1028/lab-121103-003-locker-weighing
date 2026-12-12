// SPDX-License-Identifier: MIT
// Deterministic evidence report rendering.
#pragma once

#include <iosfwd>
#include <string>

#include "booking.hpp"
#include "firmware.hpp"
#include "physics.hpp"

namespace recon {

struct ReportInputs {
    std::string scenario;
    std::string observationPath;
    const Fixture* fixture = nullptr;
    const FirmwareCheck* firmware = nullptr;
    const PhysicalReport* physical = nullptr;
    const LedgerReport* ledger = nullptr;
};

// Writes the full human/machine-readable report.  Output is deterministic for
// identical evidence: sorted keys, fixed precision, no timestamps.
void writeReport(std::ostream& out, const ReportInputs& in);

// Machine-readable one-line-per-fact section used by the stress harness.
void writeSummary(std::ostream& out, const ReportInputs& in);

}  // namespace recon
