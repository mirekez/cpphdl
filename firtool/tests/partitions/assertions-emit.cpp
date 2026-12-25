#include <cpphdl_graph_native.h>
using namespace cpphdl::graph;
int main(int argc, char** argv) {
    Graph parent;
    parent.clockContract = ClockContract::RisingEdgeStep;
    auto enable = parent.wire(1, "enable", "input");
    auto data = parent.wire(1, "data", "input");
    auto result = parent.wire(8, "result", "input");
    auto capturedEnable = parent.wire(1, "root.sink.__graph_enable", "state");
    auto capturedReset = parent.wire(1, "root.sink.__graph_reset", "state");
    parent.states.push_back({capturedEnable, enable, {1}});
    parent.states.push_back({capturedReset, {0}, {1}});
    parent.ports = {{"r_enable", enable, true},
                    {"r_data", data, true},
                    {"r_result", result, false},
                    {"c_sink_data", data, false},
                    {"c_sink_result", result, true}};
    std::ofstream parentFile(std::string(argv[1]) + "/assert-parent.graph");
    parent.save(parentFile);
    Graph child;
    child.clockContract = ClockContract::RisingEdgeStep;
    auto childData = child.wire(1, "data", "input");
    auto saved = child.wire(8, "saved", "state");
    child.add("assert_failure", 1, childData, {}, {}, "linked assertion");
    child.states.push_back({saved, constant(42, 8), {1}});
    child.ports = {{"r_data", childData, true}, {"r_result", saved, false}};
    std::ofstream childFile(std::string(argv[1]) + "/assert-child.graph");
    child.save(childFile);
}
