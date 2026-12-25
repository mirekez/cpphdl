#include <cpphdl_graph_native.h>
#include <fstream>
#include <sstream>
int main(int argc, char** argv) {
    cpphdl::graph::Graph graph;
    std::ifstream input(argv[1]);
    std::ostringstream text;
    text << input.rdbuf();
    graph.load(text.str().c_str());
    graph.emit(argv[2], 256, 1);
}
