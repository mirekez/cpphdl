package native_packed_layout;
    typedef struct packed { logic [2:0] tag; logic [64:0] data; } First;
    typedef struct packed { logic [2:0] tag; logic [64:0] data; } Second;
    typedef struct packed { logic [64:0] data; logic [2:0] tag; } Reordered;
    typedef struct packed { First entry; logic [4:0] lane; } OuterFirst;
    typedef struct packed { Second entry; logic [4:0] lane; } OuterSecond;
    typedef union packed { logic [67:0] raw; First entry; } Overlay;
    typedef struct packed { int unsigned word; byte unsigned lane; logic flag; } Words;
endpackage

module packed_slice_concat #(
    parameter int W = 65,
    parameter int N = 3
) (
    input logic [W-1:0] word_i,
    input logic [N-1:0][W-1:0] line_i,
    output logic [N-1:0][W-1:0] line_o
);
    always_comb line_o = {word_i, line_i[N-1:1]};
endmodule
