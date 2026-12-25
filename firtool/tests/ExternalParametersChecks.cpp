#include "ParameterReader.h"
#include <string_view>
static_assert(std::string_view(ParameterReader::cpphdl_external_name) == "parameter_reader");
static_assert(uint64_t(ParameterReader::cpphdl_parameter_DEFAULT) == 7);
static_assert(uint64_t(ParameterReader::cpphdl_parameter_NEGATIVE) == 0xffffffffULL);
static_assert(std::string_view(ParameterReader::cpphdl_parameter_FORMAT) == "reader=%d");
static_assert(ParameterReader::cpphdl_parameter_PERIOD == -2.125);
int main() {}
