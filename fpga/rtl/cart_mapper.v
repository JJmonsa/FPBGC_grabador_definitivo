// Tabla cerrada de ciclos de identificación NOR. No programa ni borra.
// Las asignaciones continuas producen salidas definidas desde el arranque,
// incluso cuando el primer comando deja flash_step en su valor inicial (0).
// Aunque se llama cart_mapper, este módulo solo traduce pasos de identificación; la selección MBC5 está en cart_bus.
module cart_mapper(input wire [3:0] flash_step,
    output wire [15:0] flash_address, output wire [7:0] flash_value);
    // Direcciones vistas desde el bus del cartucho (no direcciones físicas de 23 bits).
    assign flash_address =
        (flash_step == 4'd0) ? 16'h6000 :
        (flash_step == 4'd2) ? 16'h00AA :
        (flash_step == 4'd4 || flash_step == 4'd7) ? 16'h0555 :
        (flash_step <= 4'd7) ? 16'h0AAA : 16'h0000;

    // 0: preparar mapper; 1: reset NOR; 2: CFI; 3-5: Autoselect; 6-7: variante D0/D1.
    assign flash_value =
        (flash_step == 4'd1) ? 8'hF0 :
        (flash_step == 4'd2) ? 8'h98 :
        (flash_step == 4'd3) ? 8'hAA :
        (flash_step == 4'd4) ? 8'h55 :
        (flash_step == 4'd5) ? 8'h90 :
        (flash_step == 4'd6) ? 8'hA9 :
        (flash_step == 4'd7) ? 8'h56 : 8'h00;
endmodule
