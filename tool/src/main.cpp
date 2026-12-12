// SPDX-License-Identifier: MIT
// Offline bench reconciliation tool — command line entry point.
//
// Usage:
//   offline-recon reconcile --samples DIR --scenario normal|boundary \
//                           --elf1 PATH --elf2 PATH [--out REPORT]
//   offline-recon stress [--contacts N]
//   offline-recon all --samples DIR --elf1 PATH --elf2 PATH [--out DIR]
//
// Exit codes follow the self-built endpoint convention where applicable:
//   0 success, 2 bad arguments, 3 bad observation header, 4 bad stream row,
//   5 firmware cross-check disagreement, 6 resource budget violation.
#include <cstring>
#include <fstream>
#include <iostream>

#include "booking.hpp"
#include "firmware.hpp"
#include "loader.hpp"
#include "physics.hpp"
#include "report.hpp"
#include "stress.hpp"

using namespace recon;

namespace {

struct Args {
    std::string cmd;
    std::string samples;
    std::string scenario;
    std::string elf1;
    std::string elf2;
    std::string out;
    int contacts = 6000;
};

void usage() {
    std::cerr << "usage:\n"
              << "  offline-recon reconcile --samples DIR --scenario normal|boundary\n"
              << "                           --elf1 PATH --elf2 PATH [--out FILE]\n"
              << "  offline-recon stress [--contacts N]\n"
              << "  offline-recon all --samples DIR --elf1 PATH --elf2 PATH [--out DIR]\n";
}

bool parseArgs(int argc, char** argv, Args& a) {
    if (argc < 2) return false;
    a.cmd = argv[1];
    for (int i = 2; i < argc; ++i) {
        std::string k = argv[i];
        auto need = [&](std::string& dst) {
            if (i + 1 >= argc) return false;
            dst = argv[++i];
            return true;
        };
        if (k == "--samples") { if (!need(a.samples)) return false; }
        else if (k == "--scenario") { if (!need(a.scenario)) return false; }
        else if (k == "--elf1") { if (!need(a.elf1)) return false; }
        else if (k == "--elf2") { if (!need(a.elf2)) return false; }
        else if (k == "--out") { if (!need(a.out)) return false; }
        else if (k == "--contacts") {
            if (i + 1 >= argc) return false;
            a.contacts = std::atoi(argv[++i]);
        } else return false;
    }
    return true;
}

int doReconcile(const Args& a) {
    if (a.samples.empty() || a.scenario.empty() || a.elf1.empty() ||
        a.elf2.empty()) {
        usage();
        return 2;
    }
    const std::string tsv = a.samples + "/" + a.scenario + ".tsv";
    LoadOptions opts;
    opts.sampleDir = a.samples;
    opts.observationFile = tsv;
    opts.scenario = a.scenario;

    Fixture fx;
    try {
        fx = loadFixture(opts);
    } catch (const std::exception& e) {
        std::cerr << "load error: " << e.what() << "\n";
        // Mirror the endpoint's header/row exit codes for stream failures.
        std::string msg = e.what();
        if (msg.find("header") != std::string::npos) return 3;
        if (msg.find("row") != std::string::npos ||
            msg.find("stage") != std::string::npos)
            return 4;
        return 1;
    }

    FirmwareCheck fc = crossCheckFirmware(a.elf1, a.elf2, tsv, fx.observations);

    PhysicsEngine pe(fx);
    PhysicalReport pr = pe.reconcile();
    BookingEngine be(fx, pr);
    LedgerReport lr = be.run();

    ReportInputs ri;
    ri.scenario = a.scenario;
    ri.observationPath = tsv;
    ri.fixture = &fx;
    ri.firmware = &fc;
    ri.physical = &pr;
    ri.ledger = &lr;

    std::ofstream file;
    std::ostream* sink = &std::cout;
    if (!a.out.empty()) {
        file.open(a.out);
        if (!file) {
            std::cerr << "cannot open output " << a.out << "\n";
            return 1;
        }
        sink = &file;
    }
    writeReport(*sink, ri);
    writeSummary(*sink, ri);

    if (!fc.sameOutput || !fc.sameExit || !fc.modelMatchesV1 ||
        !fc.modelMatchesV2) {
        std::cerr << "firmware cross-check failed\n";
        return 5;
    }
    return 0;
}

int doStress(const Args& a) {
    StressConfig cfg;
    cfg.contactCount = a.contacts;
    StressResult r = runStress(cfg);
    std::cout << "STRESS contacts=" << r.contacts
              << " packets=" << r.packets
              << " corrections=" << r.corrections
              << " elapsed_ms=" << r.elapsedMs
              << " peak_rss_kib=" << r.peakRssKiB
              << " within_50s=" << (r.withinTime ? "yes" : "NO")
              << " within_128mib=" << (r.withinMemory ? "yes" : "NO")
              << " " << r.digest << "\n";
    if (!r.withinTime || !r.withinMemory) return 6;
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    Args a;
    if (!parseArgs(argc, argv, a)) {
        usage();
        return 2;
    }
    try {
        if (a.cmd == "reconcile") return doReconcile(a);
        if (a.cmd == "stress") return doStress(a);
        if (a.cmd == "all") {
            int rc = 0;
            for (const char* sc : {"normal", "boundary"}) {
                Args b = a;
                b.scenario = sc;
                if (!a.out.empty())
                    b.out = a.out + "/" + std::string(sc) + ".report";
                int r = doReconcile(b);
                if (r != 0) rc = r;
            }
            int sr = doStress(a);
            if (sr != 0 && rc == 0) rc = sr;
            return rc;
        }
        usage();
        return 2;
    } catch (const std::exception& e) {
        std::cerr << "fatal: " << e.what() << "\n";
        return 1;
    }
}
