// A streaming parser for three messages of Nasdaq TotalView-ITCH 5.0: add order (A), order
// executed (E) and order delete (D). It is only ever simulated.
//
// The input is the stream as a file holds it, one byte per clock: each message behind its length in
// 2 bytes, big-endian. in_valid may drop for any number of clocks between any two bytes. The parser
// never makes its input wait.
//
// The clock that takes the last byte of a message raises out_valid for one clock, when the message
// is an A, E or D of the length its type has. The fields stay until the first byte of the next
// message body, at least two clocks later. Every other message is stepped over by its length.
// A field is only meaningful for the types named beside it. A length of 0 ends the stream: after
// it, out_ended stays up and nothing more is read until a reset.

module itch_parser (
    input  logic        clk,
    input  logic        rst,       // synchronous, active high
    input  logic        in_valid,
    input  logic [ 7:0] in_data,

    output logic        out_valid,
    output logic        out_ended,
    output logic [63:0] out_seq,   // the number of the message: 1 for the first one after a reset

    output logic [ 7:0] out_type,                    // A, E or D
    output logic [15:0] out_stock_locate,            // A E D
    output logic [15:0] out_tracking_number,         // A E D
    output logic [47:0] out_timestamp,               // A E D, nanoseconds since midnight
    output logic [63:0] out_order_reference_number,  // A E D
    output logic [ 7:0] out_buy_sell_indicator,      // A
    output logic [31:0] out_shares,                  // A
    output logic [63:0] out_stock,                   // A, the first character in the top byte
    output logic [31:0] out_price,                   // A, four implied decimals
    output logic [31:0] out_executed_shares,         // E
    output logic [63:0] out_match_number             // E
);

  // Whole sizes of the messages, type byte included.
  localparam logic [15:0] AddBytes = 16'd36;
  localparam logic [15:0] ExecutedBytes = 16'd31;
  localparam logic [15:0] DeleteBytes = 16'd19;
  localparam int unsigned Kept = 36;  // the longest of them

  typedef enum logic [1:0] {
    LengthHigh,
    LengthLow,
    Body,
    Ended
  } state_e;

  state_e state;
  logic [15:0] length;  // of the message being read
  logic [15:0] offset;  // of the next byte within it
  logic [63:0] messages;  // whole messages so far
  logic [7:0] message[Kept];  // its first bytes, by offset

  wire last = offset == length - 16'd1;
  // Looked at only with the last byte. All three are longer than one byte, so by then the type is
  // already kept.
  wire wanted = (message[0] == "A" && length == AddBytes) ||
      (message[0] == "E" && length == ExecutedBytes) || (message[0] == "D" && length == DeleteBytes);

  always_ff @(posedge clk) begin
    out_valid <= 1'b0;
    if (rst) begin
      state <= LengthHigh;
      messages <= '0;
    end else if (in_valid) begin
      case (state)
        LengthHigh: begin
          length[15:8] <= in_data;
          state <= LengthLow;
        end
        LengthLow: begin
          length[7:0] <= in_data;
          offset <= '0;
          state <= {length[15:8], in_data} == 16'd0 ? Ended : Body;
        end
        Body: begin
          if (offset < 16'(Kept)) begin
            message[offset[5:0]] <= in_data;
          end
          offset <= offset + 16'd1;
          if (last) begin
            messages <= messages + 64'd1;
            out_valid <= wanted;
            state <= LengthHigh;
          end
        end
        default: ;  // Ended
      endcase
    end
  end

  assign out_ended = state == Ended;
  assign out_seq = messages;

  // The fields, where the specification puts them. All numbers are big-endian, so the bytes are
  // simply joined in the order they arrived.
  assign out_type = message[0];
  assign out_stock_locate = {message[1], message[2]};
  assign out_tracking_number = {message[3], message[4]};
  assign out_timestamp = {
    message[5], message[6], message[7], message[8], message[9], message[10]
  };
  assign out_order_reference_number = {
    message[11], message[12], message[13], message[14],
    message[15], message[16], message[17], message[18]
  };

  // A: side at 19, shares at 20, stock at 24, price at 32.
  assign out_buy_sell_indicator = message[19];
  assign out_shares = {message[20], message[21], message[22], message[23]};
  assign out_stock = {
    message[24], message[25], message[26], message[27],
    message[28], message[29], message[30], message[31]
  };
  assign out_price = {message[32], message[33], message[34], message[35]};

  // E: executed shares at 19, match number at 23.
  assign out_executed_shares = {message[19], message[20], message[21], message[22]};
  assign out_match_number = {
    message[23], message[24], message[25], message[26],
    message[27], message[28], message[29], message[30]
  };

endmodule
