module NativeNarrow(input logic signed [7:0] wide, output logic signed [3:0] narrow);
    assign narrow = wide;
endmodule

module NativeArrayOutput(input logic [7:0] low, high, output logic [7:0] words [0:1]);
    assign words = '{low, high};
endmodule

module NativeGraph (
    input logic clk, clk_b, reset_n, enable,
    input logic [2:0] index,
    input logic [1:0] mode,
    input logic [6:0] shift,
    input logic [4:0][31:0] inputs,
    output logic [4:0][31:0] bank_out,
    output logic [31:0] count_out, selected_out, mixed_out,
    output logic signed [8:0] shifted,
    output logic [4:0] equal_flags,
    output logic [11:0] extended,
    output logic [3:0] reversed,
    output logic [7:0] unpacked_select,
    output logic [7:0] nested_word, held_word,
    output logic included,
    output logic [7:0] indexed_up, indexed_down, partial_word,
    output logic [3:0] trailing_zeroes,
    output logic [31:0] stream_bytes,
    output logic [15:0] stream_padded,
    output logic [11:0] stream_nested,
    output logic [1:0] case_z, case_x,
    output logic [79:0] dual_word, dual_old
);
    typedef struct packed {
        logic [6:0] tag;
        logic signed [8:0] amount;
        logic [15:0] payload;
    } word_t;
    word_t [4:0] words;
    word_t selected;
    logic [4:0][31:0] bank;
    logic [31:0] count;
    logic [0:7] ascending;
    logic [7:0] unpacked_values [2:6];
    logic [7:0] nested_bank [0:1][0:1];
    logic [7:0] held;
    logic [7:0] nested_low, nested_high;
    logic unused_initializer = ^index;
    logic signed [4:0] part_base;
    logic [0:15] ascending_part;
    logic [7:0] partial;
    logic [79:0] dual_mem [0:2];
    assign words = inputs;
    assign selected = words[index];
    assign selected_out = selected;
    assign shifted = selected.amount >>> shift;
    assign bank_out = bank;
    assign count_out = count;
    assign ascending = selected[7:0];
    assign reversed = {ascending[7],ascending[6],ascending[5],ascending[4]};
    assign unpacked_select = unpacked_values[index];
    NativeArrayOutput array_output(.low(nested_bank[index[1]][0]), .high(nested_bank[index[1]][1]),
                                   .words('{nested_low, nested_high}));
    assign nested_word = index[0] ? nested_high : nested_low;
    assign held_word = held;
    assign included = index inside {3'b0?1, 3'b110};
    assign part_base = shift[4:0];
    assign ascending_part = selected[15:0];
    assign indexed_up = selected[part_base +: 8];
    assign indexed_down = ascending_part[part_base -: 8];
    assign partial[6:3] = selected[3:0];
    assign partial_word = partial;
    assign stream_bytes = {<<8{selected}};
    assign stream_padded = {<<4{selected[9:0]}};
    assign stream_nested = {>>{{<<4{selected[7:0]}}, selected[11:8]}};
    assign dual_word = dual_mem[index[1:0]];
    initial begin
        if (1'b0) $readmemh("unused.hex", dual_mem);
    end
    always @(posedge clk) begin
        dual_old <= dual_mem[index[1:0]];
        for (int lane = 0; lane < 2; lane++) begin
            if (inputs[4][lane]) dual_mem[index[1:0]][lane*32 +: 16] <= inputs[lane][15:0];
        end
    end
    always @(posedge clk_b) begin
        for (int lane = 0; lane < 2; lane++) begin
            if (inputs[4][lane+2]) dual_mem[index[1:0]][lane*32+16 +: 16] <= inputs[lane][31:16];
        end
        if (inputs[4][4]) dual_mem[index[1:0]][79:64] <= inputs[2][15:0];
    end
    always_comb begin
        casez (index)
            3'b1x?: case_z = 3;
            3'b?01, 3'b?10: case_z = 1;
            3'b1?0: case_z = 2;
            default: case_z = 0;
        endcase
        casex (index)
            3'b1x?: case_x = 3;
            3'b?01, 3'b?10: case_x = 1;
            default: case_x = 0;
        endcase
    end
    NativeNarrow narrow_instance (.wide(selected[7:0]), .narrow(extended));

    function automatic logic [31:0] transform(input logic [31:0] value);
        transform = {value[7:0], value[31:8]};
        transform[15:8] ^= 8'h5a;
    endfunction

    always_comb begin
        case (mode)
            0: mixed_out = transform(selected);
            1: mixed_out = selected ^ 32'h01234567;
            2: begin
                if (enable) mixed_out = selected + 32'd9;
                else mixed_out = selected - 32'd11;
            end
            3: mixed_out = '0;
        endcase
        for (int offset = 0; offset < 4; offset++) begin
            mixed_out[offset * 8 +: 3] = selected.payload[offset * 3 +: 3];
        end
    end

    always_comb begin
        logic found;
        found = 1'b0;
        trailing_zeroes = '0;
        for (int bit_index = 0; bit_index < 8 && !found; ++bit_index) begin
            if (selected[bit_index]) found = 1'b1;
            else trailing_zeroes = trailing_zeroes + 1'b1;
        end
    end

    for (genvar lane = 0; lane < 5; lane++) begin
        assign unpacked_values[lane+2] = inputs[lane][7:0];
        assign equal_flags[lane] = bank[lane] == inputs[lane];
        always_ff @(posedge clk or negedge reset_n) begin
            if (!reset_n) bank[lane] <= 32'h89abcdef + lane;
            else if (enable && index == lane) begin
                bank[lane] <= transform(inputs[lane]);
                bank[lane][7:0] <= bank[lane][31:24];
                bank[lane][15:8] <= inputs[lane][7:0];
            end
        end
    end
    always_ff @(posedge clk or negedge reset_n) begin
        if (!reset_n) count <= 32'hfffffff0;
        else if (enable) count <= count + 32'd1;
    end
    always_ff @(posedge clk or negedge reset_n) begin
        if (!reset_n) nested_bank[0] <= '{8'h12, 8'h34};
        else if (enable) nested_bank[0][index[0]] <= inputs[0][7:0];
    end
    always_ff @(posedge clk or negedge reset_n) begin
        if (!reset_n) nested_bank[1] <= '{8'h56, 8'h78};
        else if (enable) nested_bank[1][index[0]] <= inputs[1][7:0];
    end
    always_ff @(posedge clk) begin
        if (1'b0) held <= inputs[0][7:0];
    end
endmodule
