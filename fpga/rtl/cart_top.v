// Módulo principal: conecta SPI, controlador físico y BSRAM; interpreta las tramas C9/93.
module cart_top(input wire clk, spi_sclk, spi_mosi, spi_cs_n,
    output wire spi_miso, inout wire [7:0] cart_data,
    output wire [15:0] cart_addr,
    output wire cart_clk, cart_wr_n, cart_rd_n, cart_cs_n,
    output wire cart_ctrl_oe, cart_data_dir);
    // Polaridades del SOC.v de referencia: /CS selecciona FRAM, DIR=1 lectura.
    assign cart_clk = 1'b0;
    assign cart_cs_n = 1'b1;
    wire drive_data;
    wire [7:0] write_data;
    // Conducir D0-D7 solo durante escritura; alta impedancia durante lectura.
    assign cart_data = drive_data ? write_data : 8'bz;
    // Solicitudes de selección e identificación: pulsos de un ciclo.
    reg start_bank = 0;
    reg start_flash = 0;
    reg [3:0] flash_step = 0;
    wire flash_done;
    // Interfaz de modificación NOR y estado persistente del controlador físico.
    reg start_modify = 0;
    reg [7:0] modify_kind = 0;
    reg [15:0] modify_address = 0;
    wire modify_pending, mapper_locked;
    wire [2:0] buffer_error;
    // Recepción de página: 32 bytes, banco, dirección, CRC y aceptación de la trama.
    reg [255:0] page_payload = 0;
    reg [5:0] page_pos = 0;
    reg [15:0] page_bank = 0, page_address = 0;
    reg [15:0] page_crc = 16'hFFFF;
    reg [7:0] page_crc_hi = 0;
    reg page_accepted = 0;
    // CRC-16/CCITT-FALSE: polinomio 0x1021, inicial 0xFFFF, actualización por byte.
    function [15:0] crc_byte(input [15:0] crc, input [7:0] d);
        integer i; reg [15:0] c;
        begin
            c = crc ^ {d,8'b0};
            for(i=0;i<8;i=i+1) c = c[15] ? (c << 1) ^ 16'h1021 : c << 1;
            crc_byte = c;
        end
    endfunction
    // Banco solicitado de 9 bits y banco confirmado por cart_bus.
    reg [7:0] bank_hi = 0;
    reg [8:0] bank = 0;
    wire bank_valid;
    wire [8:0] selected_bank;
    // Interfaz paralela del transporte SPI.
    wire selected, rx_valid;
    wire [7:0] rx_data;
    reg [7:0] tx_data = 0;
    cart_spi transport(.clk(clk), .sclk(spi_sclk), .mosi(spi_mosi),
        .cs_n(spi_cs_n), .miso(spi_miso), .selected(selected),
        .rx_valid(rx_valid), .rx_data(rx_data), .tx_data(tx_data));
    // C9: lectura continua 54, control de banco 42/53 e identificación 49/4A.
    // Un byte de latencia SPI; CS alto reinicia exclusivamente el decodificador.
    // Decodificador: posición saturada a 15 para comandos cortos; page_pos es independiente.
    reg [7:0] op = 0;
    reg [3:0] pos = 0;
    reg [15:0] address = 0;
    reg [7:0] count_hi = 0;
    reg [12:0] count = 0;
    wire [15:0] requested_count = {count_hi,rx_data};
    // Extremo exclusivo de lectura con un bit extra para detectar desbordamiento.
    wire [16:0] end_addr = {1'b0,address} + {1'b0,requested_count};
    reg start = 0;
    wire busy, ready, sample_valid;
    // Dirección y longitud confirmadas; índices de la BSRAM de 4 KiB.
    wire [15:0] saved_address;
    wire [12:0] saved_count;
    wire [11:0] sample_index;
    reg [11:0] read_index = 0;
    wire [7:0] read_data;
    reg [12:0] remaining = 0;
    reg [7:0] snapshot = 0;
    // Fases de lectura: argumentos, espera, cabecera de respuesta, datos y final.
    localparam ARG = 0, POLL = 1, AH = 2, AL = 3, NH = 4, NL = 5,
               DATA = 6, FINISHED = 7, REJECTED = 8;
    reg [3:0] phase = ARG;

    // Controlador del bus: genera los ciclos eléctricos y supervisa la programación.
    cart_bus bus(.clk(clk), .start(start), .address(address), .count(count),
        .cart_addr(cart_addr), .cart_rd_n(cart_rd_n),
        .start_bank(start_bank), .start_flash(start_flash),
        .flash_step(flash_step), .flash_done(flash_done),
        .start_modify(start_modify), .modify_kind(modify_kind[1:0]),
        .modify_address(modify_address),
        .modify_page(page_payload), .cart_data_in(cart_data), .buffer_error(buffer_error),
        .modify_pending(modify_pending), .mapper_locked(mapper_locked), .bank(bank), .cart_wr_n(cart_wr_n),
        .cart_data_dir(cart_data_dir), .drive_data(drive_data), .write_data(write_data),
        .bank_valid(bank_valid), .selected_bank(selected_bank),
        .cart_ctrl_oe(cart_ctrl_oe), .busy(busy), .ready(ready),
        .saved_address(saved_address), .saved_count(saved_count),
        .sample_valid(sample_valid), .sample_index(sample_index));
    // Memoria temporal: captura los datos del bus y los entrega al transmisor SPI.
    cart_reader reader(.clk(clk), .sample_valid(sample_valid),
        .sample_index(sample_index), .read_index(read_index),
        .cart_data(cart_data), .read_data(read_data));

    always @(posedge clk) begin
        // Las solicitudes start se desactivan por defecto y solo se activan al aceptar un comando.
        start <= 0;
        start_bank <= 0;
        start_flash <= 0;
        start_modify <= 0;
        // CS alto reinicia la recepción/respuesta; las operaciones ya aceptadas siguen en cart_bus.
        if (!selected) begin
            pos <= 0;
            page_pos <= 0;
            page_crc <= 16'hFFFF;
            page_accepted <= 0;
            op <= 0;
            tx_data <= 0;
            snapshot <= 0;
            phase <= ARG;
            read_index <= 0;
            remaining <= 0;
        end else if (rx_valid) begin
            tx_data <= 0;
            if (pos != 15) pos <= pos + 1'b1;
            // Primer byte de trama: seleccionar comando y preparar la firma C9 para el siguiente byte.
            if (pos == 0) begin
                op <= rx_data;
                if (rx_data == 8'h54 || rx_data == 8'h42 || rx_data == 8'h53 ||
                    rx_data == 8'h49 || rx_data == 8'h4A || rx_data == 8'h57 || rx_data == 8'h58 ||
                    rx_data == 8'h59 || rx_data == 8'h5A) tx_data <= 8'hC9;
                // Guardar el estado inicial del banco para la respuesta del comando 53.
                snapshot <= busy ? 8'h01 : bank_valid ? 8'hA5 : 8'h00;
            end else if (op == 8'h54) begin
                // Cabecera: 54 AH AL NH NL. ACK y luego 01 hasta READY.
                // Después A5 AH AL NH NL y N bytes, sin subir CS.
                case (phase)
                    ARG: case (pos)
                        1: address[15:8] <= rx_data;
                        2: address[7:0] <= rx_data;
                        3: count_hi <= rx_data;
                        4: begin
                            // Validar longitud y límites antes de solicitar la lectura.
                            if (!busy && buffer_error == 0 && cart_ctrl_oe && requested_count != 0 &&
                                requested_count <= 4096 &&
                                ((address < 16'h4000 && end_addr <= 17'h04000) ||
                                 (bank_valid && address >= 16'h4000 && end_addr <= 17'h08000))) begin
                                count <= requested_count[12:0];
                                start <= 1;
                                tx_data <= 8'hA5;
                                phase <= POLL;
                            end else begin
                                tx_data <= 8'hE1;
                                phase <= REJECTED;
                            end
                        end
                    endcase
                    // Esperar a que el bus termine y el búfer contenga todos los datos solicitados.
                    POLL: if (!busy && ready) begin
                        tx_data <= 8'hA5;
                        remaining <= saved_count;
                        phase <= AH;
                    end else tx_data <= 8'h01;
                    // Transmitir dirección y cantidad confirmadas antes de enviar el bloque.
                    AH: begin tx_data <= saved_address[15:8]; phase <= AL; end
                    AL: begin tx_data <= saved_address[7:0]; phase <= NH; end
                    NH: begin tx_data <= {3'b0,saved_count[12:8]}; phase <= NL; end
                    NL: begin tx_data <= saved_count[7:0]; read_index <= 0; phase <= DATA; end
                    DATA: begin
                        // RAM síncrona: índice preparado al menos un byte antes.
                        tx_data <= read_data;
                        read_index <= read_index + 1'b1;
                        remaining <= remaining - 1'b1;
                        if (remaining == 1) phase <= FINISHED;
                    end
                    default: tx_data <= 0;
                endcase
            end else if (op == 8'h59) begin
                // 59 BH BL AH AL 32 datos CRC_H CRC_L 00. CRC incluye banco/dirección.
                // Nada se escribe hasta recibir el CRC completo y validar límites.
                // page_pos cuenta los bytes posteriores a 59; CRC cubre los 4 bytes de argumentos y los 32 datos.
                if (page_pos < 39) page_pos <= page_pos + 1'b1;
                if (page_pos < 36) page_crc <= crc_byte(page_crc,rx_data);
                case (page_pos)
                    0: page_bank[15:8] <= rx_data;
                    1: page_bank[7:0] <= rx_data;
                    2: page_address[15:8] <= rx_data;
                    3: page_address[7:0] <= rx_data;
                    36: page_crc_hi <= rx_data;
                    37: begin
                        // Aceptar únicamente si el banco coincide, la página es válida y el CRC es correcto.
                        if (!busy && !modify_pending && buffer_error == 0 && cart_ctrl_oe &&
                            bank_valid && page_bank == {7'b0,selected_bank} &&
                            ((selected_bank == 0 && page_address <= 16'h3FE0) ||
                             (selected_bank != 0 && page_address >= 16'h4000 && page_address <= 16'h7FE0)) &&
                            page_address[4:0] == 0 && page_crc == {page_crc_hi,rx_data}) begin
                            modify_kind <= 3;
                            modify_address <= page_address;
                            start_modify <= 1;
                            page_accepted <= 1;
                            tx_data <= 8'hA5;
                        end else tx_data <= 8'hE1;
                    end
                    // Después del ACK, mantener CS activo para consultar el estado hasta el resultado final.
                    38,39: if (page_accepted) tx_data <= busy ? 8'h01 : buffer_error != 0 ?
                        {5'b11100,buffer_error} : modify_pending ? 8'hE4 : 8'hA5;
                    default: if (page_pos >= 4 && page_pos < 36)
                        page_payload <= {page_payload[247:0],rx_data};
                endcase
            // 5A: capacidad 93 y estado de programación; errores E1/E2/E3, pendiente E4.
            end else if (op == 8'h5A) begin
                if (pos == 1) tx_data <= 8'h93;
                if (pos == 2) tx_data <= busy ? 8'h01 : buffer_error != 0 ?
                    {5'b11100,buffer_error} : modify_pending ? 8'hE4 : 8'hA5;
            end else if (op == 8'h58) begin
                // Estado del borrado y del bus NOR.
                if (pos == 1) tx_data <= 8'h91;
                if (pos == 2) tx_data <= {5'b0,mapper_locked,modify_pending,busy};
            end else if (op == 8'h57) begin
                // 57: el tipo 0 inicia borrado; el tipo 2 cierra la operación tras el polling del host.
                // 57 tipo AH AL 00 00: solo borrado de sector (0) y cierre (2).
                case (pos)
                    1: modify_kind <= rx_data;
                    2: modify_address[15:8] <= rx_data;
                    3: modify_address[7:0] <= rx_data;
                    4: begin
                        if (!busy && buffer_error == 0 && cart_ctrl_oe && rx_data == 0 &&
                            ((modify_kind == 2 && modify_pending && !mapper_locked && modify_address == 0) ||
                             (!modify_pending && bank_valid && modify_kind == 0 &&
                              ((selected_bank == 0 && (modify_address == 0 || modify_address == 16'h2000)) ||
                               (selected_bank > 0 && selected_bank < 4 && (modify_address == 16'h4000 || modify_address == 16'h6000)) ||
                               (selected_bank >= 4 && selected_bank[1:0] == 0 && modify_address == 16'h4000))))) begin
                            start_modify <= 1;
                            tx_data <= 8'hA5;
                        end else tx_data <= 8'hE1;
                    end
                endcase
            // 49 ejecuta un paso de identificación (0 a 7); 4A consulta su finalización.
            end else if (op == 8'h49) begin
                if (pos == 1) begin
                    if (!busy && !modify_pending && cart_ctrl_oe && rx_data <= 7) begin
                        flash_step <= rx_data[3:0];
                        start_flash <= 1;
                        tx_data <= 8'hA5;
                    end else tx_data <= 8'hE1;
                end
            end else if (op == 8'h4A) begin
                if (pos == 1) tx_data <= busy ? 8'h01 : flash_done ? 8'hA5 : 8'h00;
                if (pos == 2) tx_data <= {4'b0,flash_step};
            // 42 selecciona un banco de 0 a 511 mediante dos bytes.
            end else if (op == 8'h42) begin
                case(pos)
                    1: bank_hi <= rx_data;
                    2: begin
                        if (!busy && !modify_pending && cart_ctrl_oe && bank_hi <= 1) begin
                            bank <= {bank_hi[0],rx_data};
                            start_bank <= 1;
                            tx_data <= 8'hA5;
                        end else tx_data <= 8'hE1;
                    end
                endcase
            // 53 devuelve el estado capturado y, si es válido, los 9 bits del banco confirmado.
            end else if (op == 8'h53) begin
                case(pos)
                    1: tx_data <= snapshot;
                    2: if(snapshot == 8'hA5) tx_data <= {7'b0,selected_bank[8]};
                    3: if(snapshot == 8'hA5) tx_data <= selected_bank[7:0];
                endcase
            end
        end
    end
endmodule
