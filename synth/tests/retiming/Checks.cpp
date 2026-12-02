#include "retiming.h"
#include "../Evaluate.h"
#include <cstdio>

using namespace cpphdl::graph;
using namespace cpphdl::synth;

#define CHECK(condition) do { if (!(condition)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #condition); return 1; } } while (false)

static Graph chain() {
    Graph g; g.clockContract = ClockContract::RisingEdgeStep;
    g.currentScope = "top.stage";
    auto input = g.wire(8, "data", "input");
    auto state = g.wire(8, "top.stage.result", "state");
    auto data = input;
    for (unsigned i = 0; i < 4; ++i) {
        data = g.binary("add", data, constant(13, 8), 8);
        data = g.binary("xor", data, constant(0x59, 8), 8);
    }
    g.states.push_back({state, data, {1}});
    g.ports = {{"data", input, true}, {"result", state, false}};
    return g;
}
static bool sameCycles(Graph before, Graph after) {
    auto initial = [](const Graph& g) {
        std::vector<uint64_t> values;
        for (const auto& s : g.states) values.push_back(number(g.nodes[Graph::owner(s.bits[0])].left).value_or(0));
        return values;
    };
    auto sample = [](Graph g, const std::vector<uint64_t>& values, unsigned input) {
        for (const auto& port : g.ports) if (port.input) g.connect(port.bits, constant(input, port.bits.size()));
        for (size_t i = 0; i < g.states.size(); ++i) g.connect(g.states[i].bits, constant(values[i], g.states[i].bits.size()));
        g.optimize();
        std::vector<uint64_t> next;
        for (const auto& state : g.states) next.push_back(number(g.resolved(state.next)).value());
        return std::make_pair(number(g.resolved(g.ports.back().bits)).value(), next);
    };
    auto oldState = initial(before), newState = initial(after);
    for (unsigned cycle = 0; cycle < 256; ++cycle) {
        auto a = sample(before, oldState, cycle * 37);
        auto b = sample(after, newState, cycle * 37);
        if (a.first != b.first) return false;
        oldState = a.second; newState = b.second;
    }
    return true;
}
static bool feedbackPair() {
    Graph g; g.clockContract = ClockContract::RisingEdgeStep; g.currentScope = "pair";
    auto a = g.wire(8, "pair.a", "state"), b = g.wire(8, "pair.b", "state");
    auto input = g.wire(8, "input", "input"), reset = g.wire(1, "reset", "input");
    auto next = g.binary("add", b, input, 8);
    next = g.binary("xor", next, constant(0x59, 8), 8);
    next = g.binary("add", next, constant(31, 8), 8);
    g.states = {{a, g.mux(reset, constant(0, 8), next), {1}},
                {b, g.mux(reset, constant(0, 8), a), {1}}};
    g.ports = {{"input", input, true}, {"work_reset", reset, true}, {"a", a, false}, {"b", b, false}};
    auto report = retime(g, {"floating_pipeline_retiming", 0.95, ""});
    if (!report.feedbackScheduled || !report.addedLatency) return false;
    std::vector<uint64_t> values(g.states.size(), 0);
    unsigned expectedA = 0, expectedB = 0, pendingA = 0, pendingB = 0, commits = 0;
    for (unsigned cycle = 0; cycle < 200; ++cycle) {
        auto current = g;
        bool resetting = cycle == 0 || cycle == 53;
        unsigned data = (cycle * 37) & 255;
        for (const auto& port : current.ports) if (port.input)
            current.connect(port.bits, constant(port.name == "work_reset" ? resetting : data, port.bits.size()));
        for (size_t i = 0; i < values.size(); ++i)
            current.connect(current.states[i].bits, constant(values[i], current.states[i].bits.size()));
        current.optimize();
        std::map<std::string, uint64_t> outputs;
        for (const auto& port : current.ports) if (!port.input) outputs[port.name] = number(current.resolved(port.bits)).value();
        if (outputs["a"] != expectedA || outputs["b"] != expectedB) return false;
        if (resetting) expectedA = expectedB = pendingA = pendingB = 0;
        else {
            if (outputs["retiming_ready_out"]) {
                pendingA = ((((expectedB + data) & 255) ^ 0x59) + 31) & 255;
                pendingB = expectedA;
            }
            if (outputs["retiming_commit_out"]) { expectedA = pendingA; expectedB = pendingB; ++commits; }
        }
        for (size_t i = 0; i < values.size(); ++i) values[i] = number(current.resolved(current.states[i].next)).value();
    }
    return commits > 20;
}
static bool arithmeticFeedback() {
    for (const std::string op : {"mul", "div"}) {
        unsigned width = op == "mul" ? 16 : 8;
        Graph g; g.clockContract = ClockContract::RisingEdgeStep;
        auto state = g.wire(width, "result", "state");
        auto a = g.wire(width, "a", "input"), b = g.wire(width, "b", "input");
        auto reset = g.wire(1, "reset", "input");
        auto next = g.binary("xor", state, g.binary(op, a, b, width), width);
        g.states = {{state, g.mux(reset, constant(0, width), next), {1}}};
        g.ports = {{"a", a, true}, {"b", b, true}, {"work_reset", reset, true}, {"result", state, false}};
        auto report = retime(g, {"floating_pipeline_retiming", 0.95, ""});
        if (!report.met || !report.feedbackScheduled || !report.addedLatency) return false;
        Evaluate sim(g);
        uint64_t expected = 0;
        for (unsigned i = 0; i < 24; ++i) {
            uint64_t av = (0x87654321u + i * 73u) & mask(width), bv = i & mask(width);
            uint64_t pending = (expected ^ (op == "mul" ? av * bv : (bv ? av / bv : 0))) & mask(width);
            sim.input("a", av); sim.input("b", bv); sim.input("work_reset", 0); sim.eval();
            if (!sim.output("retiming_ready_out")) return false;
            sim.tick();
            // Later input changes must not alter the admitted calculation.
            sim.input("a", 91); sim.input("b", 17);
            for (unsigned wait = 0;; ++wait) {
                sim.eval();
                if (sim.output("result") != expected || wait > report.initiationInterval) return false;
                if (sim.output("retiming_commit_out")) break;
                sim.tick();
            }
            sim.tick(); expected = pending;
            if (sim.output("result") != expected) return false;
            if (i == 12) {
                sim.tick(); sim.input("work_reset", 1); sim.tick();
                expected = 0;
                if (sim.output("result")) return false;
            }
        }
    }
    return true;
}
static bool reconvergentFeedback() {
    Graph g; g.clockContract = ClockContract::RisingEdgeStep;
    auto state = g.wire(32, "result", "state"), input = g.wire(32, "input", "input");
    auto early = g.binary("add", input, constant(17, 32), 32);
    auto next = state;
    for (unsigned i = 0; i < 12; ++i)
        next = g.binary("xor", g.binary("shl", next, constant(1, 32), 32), early, 32);
    g.states = {{state, next, {1}}};
    g.ports = {{"input", input, true}, {"result", state, false}};
    auto report = retime(g, {"floating_pipeline_retiming", 2.5, ""});
    // Register the reused early sum once, not at every late use.
    if (!report.met || !report.feedbackScheduled || report.addedLatency > 3 || report.insertedBits > 200) {
        std::fprintf(stderr, "reconvergent schedule: %u stages, %u register bits\n", report.addedLatency, report.insertedBits);
        return false;
    }
    Evaluate sim(g);
    uint32_t expected = 0;
    for (unsigned i = 0; i < 32; ++i) {
        uint32_t data = 0xf1234567u + i * 79u, pending = expected;
        for (unsigned j = 0; j < 12; ++j) pending = (pending << 1) ^ (data + 17);
        sim.input("input", data); sim.eval();
        if (!sim.output("retiming_ready_out")) return false;
        for (unsigned wait = 0; !sim.output("retiming_commit_out"); ++wait) {
            if (wait > report.initiationInterval) return false;
            if (sim.output("result") != expected) return false;
            sim.tick(); sim.input("input", 0); sim.eval();
        }
        sim.tick(); expected = pending;
        if (sim.output("result") != expected) return false;
    }
    return true;
}
static int scopedTimingChecks() {
    Graph g; g.currentScope = "parent";
    auto input = g.wire(16, "data", "input");
    auto upstream = g.binary("add", input, constant(17, 16), 16);
    g.currentScope = "parent.worker";
    auto pin = g.wire(16, "parent.worker.pin");
    g.connect(pin, upstream);
    auto result = g.wire(16, "parent.worker.result", "state");
    auto next = g.binary("xor", pin, constant(0x1959, 16), 16);
    g.states.push_back({result, next, {1}});
    // State launches cut the backward cone, including a state in a child scope.
    auto queued = g.wire(16, "parent.worker.request.memory.reply", "state");
    g.states.push_back({queued, result, {1}});
    g.ports = {{"data", input, true}, {"result", queued, false}};
    g.memories.push_back({"parent.worker.ram", 16, 16});
    g.memoryWrites.push_back({0, constant(0, 4), next, {1}});
    g.currentScope = "parent.other";
    auto unrelated = input;
    for (unsigned i = 0; i < 128; ++i)
        unrelated = g.binary("add", unrelated, constant(i + 1, 16), 16);
    auto other = g.wire(16, "parent.other.result", "state");
    g.states.push_back({other, unrelated, {1}});
    g.ports.push_back({"other", other, false});
    estimateTiming(g); // Prepare once, as retime does before its region loop.
    std::map<std::string, Value> pins = {{"input", pin}, {"registered", result}};
    auto compare = [&](Graph& graph) {
        const auto local = estimateScopedTiming(graph, {}, "parent.worker", pins);
        auto copy = graph;
        const auto full = estimateTiming(copy, {}, "parent.worker");
        if (std::abs(local.worst - full.worst) > 1e-9 || local.endpoint != full.endpoint) return false;
        for (const auto& [name, bits] : pins) for (auto bit : copy.resolved(bits)) if (bit > 1) {
            auto n = Graph::owner(bit);
            if (!local.arrival.count(n) || std::abs(local.arrival.at(n) - full.arrival.at(n)) > 1e-9) return false;
        }
        return true;
    };
    CHECK(compare(g));
    auto local = estimateScopedTiming(g, {}, "parent.worker", pins);
    CHECK(local.arrival.size() < 12);
    CHECK(!local.arrival.count(Graph::owner(g.resolved(unrelated).front())));
    CHECK(local.arrival.at(Graph::owner(result.front())) == DelayModel{}.clockToQ);
    // Replacing an upstream region must invalidate every old arrival, even
    // when the queried region and its stored pin values have not changed.
    g.currentScope = "parent.replacement";
    auto replacement = g.binary("mul", input, constant(19, 16), 16);
    g.connect(upstream, replacement);
    CHECK(compare(g));
    CHECK(estimateScopedTiming(g, {}, "parent.worker", pins).worst > local.worst);
    // Memory writes and combinational outputs are endpoints without registers.
    g.states.clear(); g.ports = {{"data", input, true}};
    pins.erase("registered");
    CHECK(compare(g));
    CHECK(estimateScopedTiming(g, {}, "parent.worker", pins).endpoint == "memory write data");
    g.memoryWrites.clear();
    g.ports.push_back({"result", next, false});
    CHECK(compare(g));
    CHECK(estimateScopedTiming(g, {}, "parent.worker", pins).endpoint == "output result");
    // Atomic annotations require aggregate timing, so use the full estimator.
    for (const auto* kind : {"keep_box", "one_clock"}) {
        auto annotated = g;
        annotated.attributes.push_back({"parent.replacement", kind, "0.7"});
        CHECK(compare(annotated));
    }
    // A word-level cycle may be acyclic at bit level; preparation refines it.
    Graph fields; fields.currentScope = "worker";
    auto data = fields.wire(4, "data", "input");
    auto a = fields.wire(2, "a"), b = fields.wire(2, "b");
    auto av = fields.add("and", 2, {data[0], b[0]}, {data[1], 1});
    auto bv = fields.add("and", 2, {data[2], a[0]}, {data[3], 1});
    fields.connect(a, av); fields.connect(b, bv);
    fields.ports = {{"data", data, true}, {"result", av, false}};
    auto fullFields = fields;
    const auto fieldTiming = estimateTiming(fullFields, {}, "worker");
    const auto localFields = estimateScopedTiming(fields, {}, "worker", {});
    CHECK(std::abs(fieldTiming.worst - localFields.worst) < 1e-9);
    // True cycles and undriven values must retain the full diagnostic path.
    for (bool cycle : {false, true}) {
        Graph bad; bad.currentScope = "worker";
        auto wire = bad.wire(1, "wire");
        if (cycle) bad.connect(wire, bad.add("xor", 1, wire, {1}));
        bad.ports = {{"result", wire, false}};
        bool rejected = false;
        try { estimateScopedTiming(bad, {}, "worker", {}); }
        catch (const std::runtime_error&) { rejected = true; }
        CHECK(rejected);
    }
    return 0;
}
int main() {
    for (unsigned latency : {1u, 2u, 20u}) for (bool enabled : {false, true}) {
        auto source = chain();
        source.ports.back().bits = source.states.front().next;
        source.states.clear();
        source.ports.push_back({"bypass", source.ports.front().bits, false});
        auto en = source.wire(1, "en", "input");
        source.ports.push_back({"en", en, true});
        auto piped = source;
        auto result = pipelineLatency(piped, latency, {}, enabled ? "en" : "");
        CHECK(result.addedLatency == latency && result.insertedBits >= 8 * latency);
        Evaluate reference(source), dut(piped);
        std::vector<uint64_t> expected;
        uint64_t held = 0, heldBypass = 0;
        for (unsigned cycle = 0; cycle < 256; ++cycle) {
            reference.input("data", cycle * 37); reference.eval();
            expected.push_back(reference.output("result"));
            dut.input("data", cycle * 37); dut.input("en", cycle % 3 != 0); dut.tick();
            if (cycle + 1 >= latency) {
                auto launched = cycle + 1 - latency;
                if (!enabled || launched % 3 != 0) {
                    held = expected[launched]; heldBypass = (launched * 37) & 255;
                }
                CHECK(dut.output("result") == held);
                CHECK(dut.output("bypass") == heldBypass);
            }
        }
        if (latency == 2) CHECK(result.after < result.before);
    }
    try { auto stateful = chain(); pipelineLatency(stateful, 2); CHECK(false); }
    catch (const std::runtime_error&) {}
    CHECK(scopedTimingChecks() == 0);
    CHECK(arithmeticFeedback());
    CHECK(reconvergentFeedback());
    CHECK(feedbackPair());
    auto rejects = [](Graph g, RetimingRule rule, const char* message) {
        auto originalStates = g.states.size(), originalNodes = g.nodes.size();
        try { retime(g, rule); }
        catch (const std::exception& error) {
            if (std::string(error.what()).find(message) != std::string::npos &&
                g.states.size() == originalStates && g.nodes.size() == originalNodes) return true;
            std::fprintf(stderr, "unexpected rejection: %s\n", error.what());
        }
        return false;
    };
    auto floatingRule = RetimingRule{"floating_pipeline_retiming", 0.9, "top.stage"};
    auto g = chain();
    auto baseline = estimateTiming(g).worst;
    auto report = retime(g, floatingRule);
    CHECK(report.met && report.addedLatency && report.after < baseline);
    auto slow = DelayModel{}; slow.carry *= 2;
    auto original = chain();
    CHECK(estimateTiming(original, slow).worst > baseline);
    CHECK(rejects(chain(), {"floating_pipeline_retiming", 0.2, ""}, "indivisible cell"));
    CHECK(rejects(chain(), {"unknown", 1, ""}, "unknown retiming"));
    CHECK(rejects(chain(), {"floating_pipeline_retiming", 1, "missing"}, "no registers"));
    g = chain();
    auto reset = g.wire(1, "reset", "input");
    g.ports.insert(g.ports.begin(), {"work_reset", reset, true});
    auto unusedReset = g;
    CHECK(retime(unusedReset, floatingRule).met);
    g.states[0].next = g.mux(reset, g.ports[1].bits, g.states[0].next);
    CHECK(rejects(g, floatingRule, "constant synchronous reset"));
    g = chain(); g.states[0].next = g.binary("add", g.states[0].bits, constant(1, 8), 8);
    report = retime(g, floatingRule);
    CHECK(report.met && report.feedbackScheduled && report.initiationInterval == report.addedLatency + 1);
    CHECK(!report.addedLatency && !report.insertedBits);
    g = chain(); g.states[0].next = g.binary("add", g.states[0].bits, g.ports[0].bits, 8);
    report = retime(g, floatingRule);
    CHECK(report.met && report.feedbackScheduled && report.initiationInterval == 1 && !report.insertedBits);
    g = chain(); g.states[0].next = g.binary("add", g.states[0].bits, constant(1, 8), 8);
    g.memories.push_back({"ram", 8, 4});
    CHECK(rejects(g, floatingRule, "cannot yet move memory transactions"));
    g = chain(); g.memories.push_back({"top.ram", 8, 4});
    g.memoryWrites.push_back({0, constant(0, 2), g.states[0].bits, {1}});
    CHECK(rejects(g, floatingRule, "memory write"));
    g = chain();
    auto outside = g.wire(8, "top.other", "state");
    g.states.push_back({outside, g.states[0].bits, {1}});
    CHECK(rejects(g, floatingRule, "unselected register"));
    g = chain(); g.clockContract = ClockContract::NamedEdges; g.clocks = {{"a", 100}, {"b", 50}};
    g.states[0].clock = 0;
    auto other = g.wire(8, "top.stage.other", "state");
    g.states.push_back({other, constant(0, 8), {1}, 1});
    CHECK(rejects(g, floatingRule, "one clock"));
    g = chain();
    auto keep = retime(g, {"keep_behaviour_retiming", 0.9, ""});
    CHECK(keep.moved && !keep.addedLatency && keep.after < keep.before);
    CHECK(sameCycles(chain(), g));
    // Constant-folded retiming operations do not allocate a node. In
    // particular they must not overwrite the scope of an unrelated last node.
    auto scoped = chain();
    scoped.currentScope = "top.unrelated";
    auto sentinel = scoped.wire(8, "sentinel", "input");
    auto sentinelOwner = Graph::owner(sentinel.front());
    CHECK(retime(scoped, {"keep_behaviour_retiming", 0.9, "top.stage"}).moved);
    CHECK(scoped.nodes.at(sentinelOwner).scope == "top.unrelated");
    CHECK(scoped.currentScope == "top.unrelated");
    CHECK(sameCycles(chain(), scoped));
    auto initialized = chain();
    initialized.nodes[Graph::owner(initialized.states[0].bits[0])].left = constant(0x83, 8);
    g = initialized;
    keep = retime(g, {"keep_behaviour_retiming", 0.9, ""});
    CHECK(keep.moved && sameCycles(initialized, g));
    g = chain(); g.memories.push_back({"ram", 8, 1024});
    auto small = Node{"memory_read", 8, constant(0, 10), constant(0, 64), constant(0, 64), "", ""};
    double deep = cellDelay(g, small, {}); g.memories[0].depth = 4;
    CHECK(cellDelay(g, small, {}) < deep);
    Graph fields;
    auto data = fields.wire(4, "data", "input");
    auto a = fields.wire(2, "a"), b = fields.wire(2, "b");
    auto aValue = fields.add("and", 2, {data[0], b[0]}, {data[1], 1});
    auto bValue = fields.add("and", 2, {data[2], a[0]}, {data[3], 1});
    fields.connect(a, aValue); fields.connect(b, bValue);
    fields.ports = {{"data", data, true}, {"result", aValue, false}};
    auto oldSize = fields.nodes.size();
    auto fieldTiming = estimateTiming(fields);
    CHECK(fields.nodes.size() > oldSize && fieldTiming.arrival.size() == fields.nodes.size());
    CHECK(fieldTiming.worst > 0);
    auto boxed = chain();
    for (auto& n : boxed.nodes) if (n.op != "state" && n.op != "input") n.scope = "top.stage.math";
    boxed.attributes.push_back({"top.stage.math", "keep_box", "0.7"});
    CHECK(std::abs(estimateTiming(boxed).worst - 0.75) < 1e-9);
    auto unchanged = boxed;
    auto boxKeep = retime(unchanged, {"keep_behaviour_retiming", 0.2, ""});
    CHECK(!boxKeep.moved && !boxKeep.met && sameCycles(boxed, unchanged));
    CHECK(retime(unchanged, floatingRule).met);
    boxed.attributes[0].value = "1.0";
    CHECK(rejects(boxed, floatingRule, "indivisible keep box"));
    boxed.attributes[0].value = "nan";
    CHECK(rejects(boxed, floatingRule, "positive delay"));
    boxed.attributes[0].value = "0.7";
    boxed.attributes.push_back({"top.stage.math.inner", "keep_box", "0.1"});
    CHECK(rejects(boxed, floatingRule, "overlapping keep boxes"));
    boxed.attributes = {{"top.stage", "keep_box", "0.7"}};
    CHECK(rejects(boxed, floatingRule, "contains register"));
    auto constrained = chain();
    for (auto& n : constrained.nodes) if (n.op != "state" && n.op != "input") n.scope = "top.stage.function";
    constrained.attributes = {{"top.stage.function", "one_clock", "0"}};
    CHECK(estimateTiming(constrained).worst > floatingRule.period);
    CHECK(rejects(constrained, floatingRule, "one-clock function"));
    CHECK(rejects(constrained, {"keep_behaviour_retiming", floatingRule.period, floatingRule.scope}, "one-clock function"));
    double functionDelay = estimateTiming(constrained).worst;
    CHECK(estimateTiming(constrained, slow).worst > functionDelay);
    auto pair = chain();
    for (size_t i = 2; i < pair.nodes.size(); ++i) pair.nodes[i].scope = i < 6 ? "top.stage.first" : "top.stage.second";
    pair.attributes = {{"top.stage.first", "keep_box", "0.3"}, {"top.stage.second", "keep_box", "0.3"}};
    auto pairReport = retime(pair, {"floating_pipeline_retiming", 0.5, "top.stage"});
    CHECK(pairReport.met && pairReport.addedLatency == 1);
    std::puts("timing and retiming: estimates, scope, feedback, domains, RAM barriers and atomic failure passed");
}
