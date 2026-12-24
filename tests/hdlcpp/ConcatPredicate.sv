module ConcatPredicate #(
    parameter int Width = 4
) (
    input logic [Width-1:0] a_i,
    input logic [Width-1:0] b_i,
    output logic [7:0] flags_o
);
    assign flags_o = {a_i == b_i, a_i < b_i, !a_i, &b_i, a_i ^ b_i};
endmodule
