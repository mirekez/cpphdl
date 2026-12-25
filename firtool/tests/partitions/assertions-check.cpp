#include "assert-model.h"
#include <cassert>
#include <string>
int main() {
    cpphdl_native::Model model;
    model.r_data[0] = 1;
    model.r_enable[0] = 0;
    model.step();
    assert(model.r_result[0] == 0);
    model.r_enable[0] = 1;
    model.eval(false);
    bool rejected = false;
    try {
        model.step();
    } catch (const std::runtime_error& error) {
        rejected = std::string(error.what()).find("linked assertion") != std::string::npos;
    }
    assert(rejected);
    model.r_enable[0] = 0;
    model.eval(false);
    assert(model.r_result[0] == 0);
    model.r_enable[0] = 1;
    model.r_data[0] = 0;
    model.step();
    model.eval(false);
    assert(model.r_result[0] == 42);
}
