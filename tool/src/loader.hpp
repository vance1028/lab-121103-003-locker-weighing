// SPDX-License-Identifier: MIT
// Fixture loading: every CSV/TSV in samples/ into the typed Fixture model.
#pragma once

#include <string>

#include "model.hpp"

namespace recon {

struct LoadOptions {
    // Directory holding the sample tables.
    std::string sampleDir;
    // Observation stream file (normal.tsv / boundary.tsv).
    std::string observationFile;
    std::string scenario;       // "normal" or "boundary"
};

Fixture loadFixture(const LoadOptions& opts);

// Parse the raw observation stream.  The first line must be the exact header
// the self-built ELFs expect; this mirrors their exit-code-3 behaviour.
std::vector<Observation> loadObservations(const std::string& path);

}  // namespace recon
