hw.module @Multiply(in %lhs : i128, in %rhs : i128, out result : i128, out odd : i1) {
  %r = comb.mul %lhs, %rhs : i128
  %p = comb.parity %r : i128
  hw.output %r, %p : i128, i1
}

hw.module @Multiply3(in %lhs : i128, in %rhs : i128, in %third : i128, out result : i128, out odd : i1) {
  %r = comb.mul %lhs, %rhs, %third : i128
  %p = comb.parity %r : i128
  hw.output %r, %p : i128, i1
}

hw.module @MixedClock(in %jtag : !seq.clock, in %fabric : i1, in %data : i1,
                     out fabric_q : i1, out jtag_q : i1) {
  %fabric_clock = seq.to_clock %fabric
  %fabric_result = seq.firreg %data clock %fabric_clock : i1
  %jtag_result = seq.firreg %data clock %jtag : i1
  hw.output %fabric_result, %jtag_result : i1, i1
}
hw.module @ClockTop(in %clock : !seq.clock, in %jtag : !seq.clock, in %data : i1,
                    out fabric_q : i1, out jtag_q : i1) {
  %fabric = seq.from_clock %clock
  %fabric_q, %jtag_q = hw.instance "mixed" @MixedClock(jtag: %jtag: !seq.clock,
      fabric: %fabric: i1, data: %data: i1) -> (fabric_q: i1, jtag_q: i1)
  hw.output %fabric_q, %jtag_q : i1, i1
}

hw.module @ResetLeaf(in %clock : !seq.clock, in %reset : i1, in %data : i1,
                    out async_q : i1, out sync_q : i1) {
  %one = hw.constant 1 : i1
  %a = seq.firreg %data clock %clock reset async %reset, %one : i1
  %s = seq.firreg %data clock %clock reset sync %reset, %one : i1
  hw.output %a, %s : i1, i1
}
hw.module @ResetBranch(in %clock : !seq.clock, in %reset : i1, in %data : i1,
                      out async_q : i1, out sync_q : i1) {
  %a, %s = hw.instance "leaf" @ResetLeaf(clock: %clock: !seq.clock,
      reset: %reset: i1, data: %data: i1) -> (async_q: i1, sync_q: i1)
  hw.output %a, %s : i1, i1
}
hw.module @ResetTop(in %clock : !seq.clock, in %enable : i1,
                   in %reset : i1, in %data : i1, out async_q : i1, out sync_q : i1) {
  %clock_bit = seq.from_clock %clock
  %gated_bit = comb.and %clock_bit, %enable : i1
  %gated = seq.to_clock %gated_bit
  %a, %s = hw.instance "branch" @ResetBranch(clock: %gated: !seq.clock,
      reset: %reset: i1, data: %data: i1) -> (async_q: i1, sync_q: i1)
  hw.output %a, %s : i1, i1
}

hw.module.extern @External<CAPACITY: i128, LABEL: none>(in %in : i8, out out : i8) attributes {verilogName = "VendorRam"}
hw.module @Top(in %a : i8, out result : i8) {
  %x = hw.instance "first" @External<CAPACITY: i128 = 123456789012345678901234567890, LABEL: none = "ram\22label">(in: %a: i8) -> (out: i8)
  %y = hw.instance "second" @External<CAPACITY: i128 = 123456789012345678901234567890, LABEL: none = "ram\22label">(in: %x: i8) -> (out: i8)
  hw.output %y : i8
}

hw.module.extern @Defaults<COUNT: i17 = -2, LABEL: none = "default">()
