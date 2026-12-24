module WideConcatSlice #(
    parameter int Width = 64
) (
    input logic [Width-1:0] high_i,
    input logic [Width-1:0] low_i,
    output logic [63:0] middle_o,
    output logic [63:0] swapped_o
);
    logic [2*Width-1:0] joined;
    assign joined = {high_i, low_i};
    assign middle_o = joined[100:37];
    assign swapped_o = {joined[31:0], joined[127:96]};
endmodule
