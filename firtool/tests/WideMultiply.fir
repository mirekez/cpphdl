FIRRTL version 2.0.0
circuit WideMultiply:
  module WideMultiply:
    input lhs: UInt<108>
    input rhs: UInt<108>
    output product: UInt<108>
    product <= bits(mul(lhs, rhs), 107, 0)
