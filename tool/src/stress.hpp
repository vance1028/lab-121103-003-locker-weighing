// SPDX-License-Identifier: MIT
// Built-in synthetic stress harness.
//
// The acceptance target is one composite run handling 6000 door-frame
// contacts plus two classes of weighing correction on one core within
// 128 MiB RSS and 50 seconds.  Rather than depend on external data, the tool
// can synthesize a deterministic stream of that size and drive the same
// pipeline used for the shipped fixtures.
#pragma once

#include <string>
#include <vector>

#include "model.hpp"

namespace recon {

struct StressConfig {
    int contactCount = 6000;      // total door-frame contacts to generate
    int seed = 20261212;
    std::string scenario = "stress";
};

struct StressResult {
    int contacts = 0;
    int packets = 0;
    int corrections = 0;
    long long elapsedMs = 0;
    long long peakRssKiB = 0;
    bool withinTime = false;
    bool withinMemory = false;
    std::string digest;           // deterministic content hash of the run
};

// Generate a deterministic observation stream of the requested contact count.
std::vector<Observation> generateStressStream(const StressConfig& cfg);

// Run the full pipeline over the generated stream and measure resources.
StressResult runStress(const StressConfig& cfg);

}  // namespace recon
