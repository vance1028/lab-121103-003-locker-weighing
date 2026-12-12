// SPDX-License-Identifier: MIT
#include "loader.hpp"

#include <fstream>
#include <sstream>
#include <stdexcept>

namespace recon {

namespace {

int toInt(const std::string& s, const std::string& what) {
    try {
        size_t pos = 0;
        int v = std::stoi(s, &pos);
        if (pos != s.size()) throw std::runtime_error("trailing chars");
        return v;
    } catch (const std::exception&) {
        throw std::runtime_error("bad integer for " + what + ": '" + s + "'");
    }
}

double toDouble(const std::string& s, const std::string& what) {
    try {
        size_t pos = 0;
        double v = std::stod(s, &pos);
        if (pos != s.size()) throw std::runtime_error("trailing chars");
        return v;
    } catch (const std::exception&) {
        throw std::runtime_error("bad number for " + what + ": '" + s + "'");
    }
}

const std::string& cell(const Row& r, const std::vector<std::string>& header,
                        const std::string& name) {
    for (size_t i = 0; i < header.size(); ++i)
        if (header[i] == name) return r[i];
    throw std::runtime_error("missing column " + name);
}

}  // namespace

std::vector<Observation> loadObservations(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open " + path);
    std::string line;
    if (!std::getline(in, line))
        throw std::runtime_error("observation stream missing header: " + path);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line != "tick packet stage reading")
        throw std::runtime_error("unexpected observation header: " + line);

    std::vector<Observation> out;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        std::stringstream ss(line);
        Observation o;
        int tick;
        if (!(ss >> tick >> o.packet >> o.stage >> o.reading))
            throw std::runtime_error("bad observation row: " + line);
        std::string extra;
        if (ss >> extra)
            throw std::runtime_error("trailing tokens in observation row: " + line);
        if (o.stage <= 0 || o.stage > 7)
            throw std::runtime_error("stage out of [1,7]: " + line);
        o.tick = static_cast<long long>(tick) * 100;
        out.push_back(o);
    }
    return out;
}

Fixture loadFixture(const LoadOptions& opts) {
    Fixture f;
    f.scenario = opts.scenario;

    const std::string d = opts.sampleDir;
    const std::string sep = "/";
    auto p = [&](const std::string& name) { return d + sep + name; };

    // geometry
    {
        Table t = loadTable(p("geometry.csv"));
        for (const auto& r : t.rows) {
            Geometry g;
            g.grid = cell(r, t.header, "grid");
            std::string ls = cell(r, t.header, "left_support");
            std::string rs = cell(r, t.header, "right_support");
            g.usesLeft = ls == "L";
            g.usesRight = rs == "R";
            g.overlapLeft = toDouble(cell(r, t.header, "overlap"), "overlap");
            g.realCapacity = toInt(cell(r, t.header, "real_capacity"), "capacity");
            f.geometry.push_back(std::move(g));
        }
    }

    // calibration
    {
        Table t = loadTable(p("calibration.csv"));
        for (const auto& r : t.rows) {
            if (cell(r, t.header, "scenario") != opts.scenario) continue;
            CalibPoint c;
            c.scenario = cell(r, t.header, "scenario");
            c.phase = toInt(cell(r, t.header, "phase"), "phase");
            c.scale = cell(r, t.header, "scale");
            c.zero = {toDouble(cell(r, t.header, "zero_lower"), "zero_lower"),
                      toDouble(cell(r, t.header, "zero_upper"), "zero_upper")};
            c.gain = {toDouble(cell(r, t.header, "gain_lower"), "gain_lower"),
                      toDouble(cell(r, t.header, "gain_upper"), "gain_upper")};
            c.start = toInt(cell(r, t.header, "start"), "start");
            c.end = toInt(cell(r, t.header, "end"), "end");
            f.calib.push_back(std::move(c));
        }
    }

    // settling
    {
        Table t = loadTable(p("settling.csv"));
        for (const auto& r : t.rows) {
            if (cell(r, t.header, "scenario") != opts.scenario) continue;
            Settling s;
            s.scenario = cell(r, t.header, "scenario");
            s.device = cell(r, t.header, "device");
            s.phase = toInt(cell(r, t.header, "phase"), "phase");
            s.shiftTick = toInt(cell(r, t.header, "shift_tick"), "shift_tick");
            s.initial = {toDouble(cell(r, t.header, "initial_lo"), "initial_lo"),
                         toDouble(cell(r, t.header, "initial_hi"), "initial_hi")};
            s.endTick = toInt(cell(r, t.header, "end_tick"), "end_tick");
            s.finalResidual = {toDouble(cell(r, t.header, "end_lo"), "end_lo"),
                               toDouble(cell(r, t.header, "end_hi"), "end_hi")};
            s.reportedAt = toInt(cell(r, t.header, "reported_at"), "reported_at");
            f.settling.push_back(std::move(s));
        }
    }

    // mantles
    {
        Table t = loadTable(p("mantles.csv"));
        for (const auto& r : t.rows) {
            if (cell(r, t.header, "scenario") != opts.scenario) continue;
            Mantle m;
            m.scenario = cell(r, t.header, "scenario");
            m.serial = cell(r, t.header, "serial");
            m.localBarcode = toInt(cell(r, t.header, "local_barcode"), "barcode");
            m.mass = {toDouble(cell(r, t.header, "mass_lo"), "mass_lo"),
                      toDouble(cell(r, t.header, "mass_hi"), "mass_hi")};
            m.handling = cell(r, t.header, "handling");
            f.mantles.push_back(std::move(m));
        }
    }

    // tag-witness
    {
        Table t = loadTable(p("tag-witness.csv"));
        for (const auto& r : t.rows) {
            if (cell(r, t.header, "scenario") != opts.scenario) continue;
            TagWitness w;
            w.scenario = cell(r, t.header, "scenario");
            w.id = cell(r, t.header, "id");
            w.revision = toInt(cell(r, t.header, "revision"), "revision");
            w.arrival = parseTick(cell(r, t.header, "arrival"));
            w.packet = toInt(cell(r, t.header, "packet"), "packet");
            w.tagKind = cell(r, t.header, "tag_kind");
            w.physical = {toDouble(cell(r, t.header, "physical_lo"), "physical_lo"),
                          toDouble(cell(r, t.header, "physical_hi"), "physical_hi")};
            w.possibleSerials = splitPlus(cell(r, t.header, "possible_serials"));
            f.tags.push_back(std::move(w));
        }
    }

    // old-claims
    {
        Table t = loadTable(p("old-claims.csv"));
        for (const auto& r : t.rows) {
            if (cell(r, t.header, "scenario") != opts.scenario) continue;
            OldClaim c;
            c.scenario = cell(r, t.header, "scenario");
            c.id = cell(r, t.header, "id");
            c.grid = cell(r, t.header, "grid");
            c.box = cell(r, t.header, "box");
            c.begin = parseTick(cell(r, t.header, "begin"));
            c.end = parseTick(cell(r, t.header, "end"));
            c.status = cell(r, t.header, "status");
            f.oldClaims.push_back(std::move(c));
        }
    }

    // old-weights
    {
        Table t = loadTable(p("old-weights.csv"));
        for (const auto& r : t.rows) {
            if (cell(r, t.header, "scenario") != opts.scenario) continue;
            OldWeight w;
            w.scenario = cell(r, t.header, "scenario");
            w.receipt = cell(r, t.header, "receipt");
            w.revision = toInt(cell(r, t.header, "revision"), "revision");
            w.box = cell(r, t.header, "box");
            w.grid = cell(r, t.header, "grid");
            w.kind = cell(r, t.header, "kind");
            w.validAt = parseTick(cell(r, t.header, "valid_at"));
            w.net = {toDouble(cell(r, t.header, "lower"), "lower"),
                     toDouble(cell(r, t.header, "upper"), "upper")};
            w.actualArrival = parseTick(cell(r, t.header, "actual_arrival"));
            f.oldWeights.push_back(std::move(w));
        }
    }

    // alternatives
    {
        Table t = loadTable(p("alternatives.csv"));
        for (const auto& r : t.rows) {
            if (cell(r, t.header, "scenario") != opts.scenario) continue;
            Alternative a;
            a.scenario = cell(r, t.header, "scenario");
            a.arrival = parseTick(cell(r, t.header, "arrival"));
            a.kind = cell(r, t.header, "kind");
            a.id = cell(r, t.header, "id");
            a.acceptedGrids = splitPlus(cell(r, t.header, "accepted_grids"));
            a.units = toInt(cell(r, t.header, "units"), "units");
            a.lockUntil = parseTick(cell(r, t.header, "lock_until"));
            f.alternatives.push_back(std::move(a));
        }
    }

    // capacity-promises
    {
        Table t = loadTable(p("capacity-promises.csv"));
        for (const auto& r : t.rows) {
            if (cell(r, t.header, "scenario") != opts.scenario) continue;
            CapacityPromise c;
            c.scenario = cell(r, t.header, "scenario");
            c.reservation = cell(r, t.header, "reservation");
            c.area = cell(r, t.header, "area");
            c.capacity = toInt(cell(r, t.header, "capacity"), "capacity");
            c.start = parseTick(cell(r, t.header, "start"));
            c.end = parseTick(cell(r, t.header, "end"));
            c.effect = cell(r, t.header, "effect");
            f.promises.push_back(std::move(c));
        }
    }

    // continuity
    {
        Table t = loadTable(p("continuity.csv"));
        for (const auto& r : t.rows) {
            if (cell(r, t.header, "scenario") != opts.scenario) continue;
            Continuity c;
            c.scenario = cell(r, t.header, "scenario");
            c.run = cell(r, t.header, "run");
            c.checkpointTime = parseTick(cell(r, t.header, "checkpoint_time"));
            c.arrival = parseTick(cell(r, t.header, "arrival"));
            c.kind = cell(r, t.header, "kind");
            c.id = cell(r, t.header, "id");
            c.reference = cell(r, t.header, "reference");
            c.run = cell(r, t.header, "run");
            f.continuity.push_back(std::move(c));
        }
    }

    // tray-fit
    {
        Table t = loadTable(p("tray-fit.csv"));
        for (const auto& r : t.rows) {
            TrayFit tf;
            tf.orientation = cell(r, t.header, "orientation");
            tf.trayFamily = cell(r, t.header, "tray_family");
            tf.placement = cell(r, t.header, "placement");
            tf.minLoad = toDouble(cell(r, t.header, "min_load"), "min_load");
            tf.maxLoad = toDouble(cell(r, t.header, "max_load"), "max_load");
            f.trayFit.push_back(std::move(tf));
        }
    }

    // public
    {
        Table t = loadTable(p("public.csv"));
        for (const auto& r : t.rows) {
            if (cell(r, t.header, "trial") != opts.scenario) continue;
            PublicEvent e;
            e.trial = cell(r, t.header, "trial");
            e.operation = cell(r, t.header, "operation");
            e.device = cell(r, t.header, "device");
            e.subject = cell(r, t.header, "subject");
            e.value = cell(r, t.header, "value");
            e.time = parseTick(cell(r, t.header, "time"));
            f.publicEvents.push_back(std::move(e));
        }
    }

    f.observations = loadObservations(opts.observationFile);
    return f;
}

}  // namespace recon
