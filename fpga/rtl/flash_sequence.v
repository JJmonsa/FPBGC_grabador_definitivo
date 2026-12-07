// NOR x8 normal: secuencias cerradas; no hay borrado de chip ni bypass.
// Tabla NOR: S29GL-N_01_09, tabla 10.3. Bloqueo MBC: GB.c de BurnMaster.
module flash_sequence(input wire [1:0] kind, input wire [5:0] step,
    input wire [15:0] target, input wire [7:0] payload,
    output wire [15:0] addr, output wire [7:0] value, output wire last);
    // Cada paso produce {last, dirección de 16 bits, dato de 8 bits}. No genera pulsos ni espera a la NOR.
    function [24:0] decode;
        input [1:0] kind;
        input [5:0] step;
        input [15:0] target;
        input [7:0] payload;
        reg [15:0] addr;
        reg [7:0] value;
        reg last;
        begin
        // Valores predeterminados de la tabla combinacional.
        addr = 16'h0000; value = 8'h00; last = 1'b1;
        case (kind)
            2'd0: begin // Borrar sector de 8 o 64 KiB, banco seleccionado.
                // AA, 55, 80, AA, 55, 30: confirmar el borrado en la dirección del sector.
                last = step == 5;
                case (step)
                    0,3: begin addr=16'h0AAA; value=8'hAA; end
                    1,4: begin addr=16'h0555; value=8'h55; end
                    2: begin addr=16'h0AAA; value=8'h80; end
                    5: begin addr=target; value=8'h30; end
                    default: begin addr=0; value=0; end
                endcase
            end
            2'd2: begin addr=0; value=0; last=1; end // Liberar mapper.
            2'd3: begin // Write Buffer Program: 32 bytes x8, página alineada.
                // Bloqueo, desbloqueo NOR, comando 25, cantidad 31, 32 datos y confirmación 29.
                last = step == 37;
                case (step)
                    0: begin addr=0; value=8'h0B; end
                    1: begin addr=16'h0AAA; value=8'hAA; end
                    2: begin addr=16'h0555; value=8'h55; end
                    3: begin addr=target; value=8'h25; end
                    4: begin addr=target; value=8'h1F; end
                    37: begin addr=target; value=8'h29; end
                    // En los pasos válidos 5 a 36, avanzar por las 32 direcciones de la página.
                    default: begin addr=target+{10'b0,step}-16'd5; value=payload; end
                endcase
            end
            default: begin addr=0; value=0; last=1; end
        endcase
        // last indica fin de la secuencia de comandos, no fin de la operación interna de la NOR.
        decode = {last,addr,value};
        end
    endfunction
    assign {last,addr,value} = decode(kind,step,target,payload);
endmodule
