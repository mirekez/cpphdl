#include <cpphdl_graph_native.h>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string_view>

int main(int argc, char** argv) {
    const std::string_view option = argc > 1 ? argv[argc - 1] : "";
    const bool memoizeDeltas = option != "--no-memoize-deltas";
    if (option == "--memoize-deltas" || !memoizeDeltas) --argc;
    if (argc != 6 && argc != 7) return 2;
    try {
        std::ifstream input(argv[1]);
        if (!input) throw std::runtime_error("cannot read serialized graph");
        std::ostringstream text;
        text << input.rdbuf();
        cpphdl::graph::Graph graph;
        graph.load(text.str().c_str());
        graph.emitNative(argv[2], std::stoul(argv[3]), std::stoul(argv[4]), memoizeDeltas,
                         argc == 7 ? std::stoul(argv[6]) : 0);
        std::ofstream metadata(argv[5]);
        if (!metadata) throw std::runtime_error("cannot write graph memory metadata");
        for (size_t index = 0; index < graph.memories.size(); ++index) {
            const auto& memory = graph.memories[index];
            metadata << index << '\t' << memory.width << '\t' << memory.depth << '\t' << memory.name << '\n';
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
