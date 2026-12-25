FIRRTL version 2.0.0
circuit ParameterTest:
  extmodule ParameterReader:
    output out: UInt<32>
    defname = parameter_reader
    parameter DEFAULT = 7
    parameter NEGATIVE = -1
    parameter FORMAT = "reader=%d"
    parameter PERIOD = -2.125
  module ParameterTest:
    output out: UInt<32>
    inst reader of ParameterReader
    out <= reader.out
