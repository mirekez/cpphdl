#include <cpphdl_graph_native.h>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

int main(int argc, char** argv) {
    if (argc < 6) return 2;
    try {
        int positional = 6;
        unsigned splitChunks = 0;
        if (positional < argc && !std::string_view(argv[positional]).starts_with("--")) {
            splitChunks = std::stoul(argv[positional++]);
        }
        bool memoizeDeltas = true;
        bool ownedMemories = false;
        bool checkpoints = false;
        constexpr std::string_view coldScopeOption = "--cold-scope=";
        std::vector<std::string> coldScopes;
        for (int index = positional; index < argc; ++index) {
            const std::string_view option = argv[index];
            if (option == "--memoize-deltas") memoizeDeltas = true;
            else if (option == "--no-memoize-deltas") memoizeDeltas = false;
            else if (option == "--owned-memories") ownedMemories = true;
            else if (option == "--checkpoints") checkpoints = true;
            else if (option.starts_with(coldScopeOption) && option.size() > coldScopeOption.size())
                coldScopes.emplace_back(option.substr(coldScopeOption.size()));
            else throw std::runtime_error("unknown option: " + std::string(option));
        }
        if (ownedMemories && !memoizeDeltas) {
            throw std::runtime_error("--owned-memories requires delta memoization");
        }
        std::ifstream input(argv[1]);
        if (!input) throw std::runtime_error("cannot read serialized graph");
        std::ostringstream text;
        text << input.rdbuf();
        cpphdl::graph::Graph graph;
        graph.load(text.str().c_str());
        if (ownedMemories) graph.attributes.push_back({"", "native.owned_memories", "1"});
        if (checkpoints) graph.attributes.push_back({"", "native.checkpoints", "1"});
        for (const auto& scope : coldScopes) graph.attributes.push_back({scope, "native.cold_scope", "1"});
        graph.emitNative(argv[2], std::stoul(argv[3]), std::stoul(argv[4]), memoizeDeltas, splitChunks);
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
