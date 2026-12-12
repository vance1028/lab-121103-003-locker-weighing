// SPDX-License-Identifier: MIT
// Self-built ELF supervision.
//
// Two firmware builds consume the same TSV observation stream.  Their
// behaviour, reconstructed from the shipped binaries (ticket_reader.cpp):
//
//   * exit 2 when argc != 2;
//   * exit 3 when the first line is not exactly "tick packet stage reading";
//   * exit 4 on a row whose tick does not strictly increase, whose stage is
//     outside [1,7], or whose four integers do not parse;
//   * print "accepted packet=<p> tick=<t>" on the first stage-1 row of each
//     packet (rows stay in file order, only the leading tick per packet);
//   * print "cut_count=<n>" where n counts stage-4 rows whose datum is > 0;
//   * datum_v1 = reading - 100 - 5*stage, observation(..., build=1);
//   * datum_v2 = reading - 111 - 5*stage, observation(..., build=2).
//
// observation() returns the datum unchanged for every input occurring in the
// bench data (the +1 branch needs packet==stage==build==0, impossible for the
// stage values in the stream).
#pragma once

#include <string>
#include <vector>

#include "model.hpp"

namespace recon {

struct ReceiptLine {
    std::string text;           // exact stdout line without newline
};

struct FirmwareRun {
    int build = 0;              // 1 or 2
    std::string elfPath;
    int exitCode = -1;
    std::vector<std::string> lines;
    bool launched = false;
    std::string error;
};

struct FirmwareCheck {
    FirmwareRun v1;
    FirmwareRun v2;
    bool sameOutput = false;
    bool sameExit = false;
    // Re-derived receipts from the in-process model.
    std::vector<std::string> modelLines;
    int modelExit = -1;
    bool modelMatchesV1 = false;
    bool modelMatchesV2 = false;
};

// Run one ELF against the observation file, capturing stdout and exit code.
FirmwareRun runFirmware(const std::string& elf, const std::string& tsvPath,
                        int build);

// Run both builds and compare with the in-process reimplementation.
FirmwareCheck crossCheckFirmware(const std::string& elf1,
                                 const std::string& elf2,
                                 const std::string& tsvPath,
                                 const std::vector<Observation>& obs);

// Pure reimplementation of the firmware parsing/printing rules.  The exit
// code follows the same convention as the ELFs.
struct ModelReceipt {
    int exitCode = 0;
    std::vector<std::string> lines;
};
ModelReceipt modelFirmware(const std::vector<Observation>& obs);

// Datum formula of each build (exported for evidence reporting).
int datumFor(int build, int stage, int reading);

}  // namespace recon
