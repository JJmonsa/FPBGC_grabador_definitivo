// Bus físico común a lectura, selección MBC5, identificación y programación NOR.
// Una FSM comparte el bus entre lectura, escrituras de registros MBC5 y comandos NOR.
module cart_bus #(parameter [17:0] POLL_LIMIT = 18'd180000)(
    input wire clk, start, start_bank, start_flash,
    input wire [7:0] cart_data_in,
    input wire [255:0] modify_page,
    output reg [2:0] buffer_error,
    input wire [3:0] flash_step,
    input wire start_modify, input wire [1:0] modify_kind,
    input wire [15:0] modify_address,
    output reg modify_pending, output reg mapper_locked,
    output reg flash_done,
    input wire [15:0] address, input wire [12:0] count,
    input wire [8:0] bank,
    output reg [15:0] cart_addr,
    output reg cart_rd_n, cart_wr_n, cart_data_dir, drive_data,
    output reg [7:0] write_data, output wire cart_ctrl_oe,
    output reg busy, ready, bank_valid,
    output reg [8:0] selected_bank,
    output reg [15:0] saved_address, output reg [12:0] saved_count,
    output wire sample_valid, output wire [11:0] sample_index);
    // Estado inicial: RD_N y WR_N inactivos, transceptor en lectura y FPGA sin conducir el bus.
    initial begin
        cart_addr = 0;
        cart_rd_n = 1;
        cart_wr_n = 1;
        cart_data_dir = 1;
        drive_data = 0;
        write_data = 0;
        flash_done = 0;
        buffer_error = 0;
        modify_pending = 0;
        mapper_locked = 0;
        busy = 0;
        ready = 0;
        bank_valid = 0;
        selected_bank = 0;
        saved_address = 0;
        saved_count = 0;
    end
    // Habilitar la interfaz de control tras cuatro flancos del reloj interno.
    reg [2:0] startup = 0;
    always @(posedge clk) if (!startup[2]) startup <= startup + 1'b1;
    assign cart_ctrl_oe = startup[2];
    // Lectura: SETUP / ACCESS / HOLD. Escritura: TURN / WSET /
    // WACCESS / WHOLD / RELEASE / RETURN. Cada espera usa el reloj de 40 MHz.
    localparam IDLE = 0, SETUP = 1, ACCESS = 2, HOLD = 3,
    TURN = 4, WSET = 5, WACCESS = 6, WHOLD = 7, RELEASE = 8, RETURN = 9, MOD_FIRST = 10, MOD_NEXT = 11,
    PSET = 12, PACCESS = 13, PHOLD = 14, PDECIDE = 15;
    // timer cuenta hasta cero inclusive: 1 equivale a 2 ciclos y 15 a 16 ciclos a 40 MHz.
    reg [3:0] state = IDLE;
    reg [4:0] timer = 0;
    // Índice del búfer de lectura; capturar el dato en el último ciclo de ACCESS.
    reg [11:0] index = 0;
    assign sample_valid = state == ACCESS && timer == 0;
    assign sample_index = index;
    // Banco solicitado y fase de escritura MBC5 (parte baja y parte alta).
    reg [8:0] pending_bank = 0;
    reg high_part = 0;
    // Distinguir escrituras de identificación/NOR de las escrituras de banco.
    reg flash_cycle = 0;
    reg modifying = 0;
    // Tipo y paso de la secuencia NOR activa, independientes de la trama SPI.
    reg [1:0] active_kind = 0;
    reg [5:0] modify_step = 0;
    // Copia estable de la página aceptada; se desplaza un byte tras cada escritura de datos.
    reg [255:0] active_page = 0;
    // last_data conserva el DQ7 esperado del último byte; poll_data guarda el estado leído.
    reg [7:0] last_data = 0, poll_data = 0;
    // Límite de iteraciones de polling y fallo detectado que requiere una lectura adicional.
    reg [17:0] poll_count = 0;
    reg [2:0] poll_fault = 0;
    reg [15:0] target_address = 0;
    // Tabla combinacional de comandos de modificación NOR.
    wire [15:0] seq_address;
    wire [7:0] seq_data;
    wire seq_last;
    flash_sequence sequence_table(.kind(active_kind), .step(modify_step),
        .target(target_address), .payload(active_page[255:248]), .addr(seq_address),
        .value(seq_data), .last(seq_last));
    // Extender la suma a 17 bits para comprobar el extremo exclusivo de la lectura.
    wire [16:0] end_addr = {1'b0,address}+{4'b0,count};
    // Tabla independiente de comandos de identificación.
    wire [15:0] flash_address;
    wire [7:0] flash_value;
    cart_mapper mapper(.flash_step(flash_step), .flash_address(flash_address),
        .flash_value(flash_value));
    // FSM síncrona: los registros conservan su valor si el estado no los modifica.
    always @(posedge clk) begin
        case(state)
            // Prioridad en reposo: modificación, identificación, selección de banco y lectura.
            IDLE: if (start_modify && cart_ctrl_oe && buffer_error == 0) begin
                ready <= 0;
                flash_done <= 0;
                // El host comprueba DQ7 antes de cerrar la operación.
                // En borrado no se bloquea el mapper (procedimiento BurnMaster).
                if (modify_kind == 2 && modify_pending && !mapper_locked) begin
                    modify_pending <= 0;
                // Validar geometría: sectores de 8 KiB en bancos 0-3; de 64 KiB a partir del banco 4.
                end else if (!modify_pending && bank_valid &&
                     ((modify_kind == 0 &&
                       ((selected_bank == 0 && (modify_address == 0 || modify_address == 16'h2000)) ||
                        (selected_bank > 0 && selected_bank < 4 && (modify_address == 16'h4000 || modify_address == 16'h6000)) ||
                        // Para programar, exigir una página alineada dentro de la ventana del banco.
                        (selected_bank >= 4 && selected_bank[1:0] == 0 && modify_address == 16'h4000))) ||
                      (modify_kind == 3 && modify_address[4:0] == 0 &&
                       ((selected_bank == 0 && modify_address <= 16'h3FE0) ||
                        (selected_bank != 0 && modify_address >= 16'h4000 && modify_address <= 16'h7FE0))))) begin
                    busy <= 1;
                    // Conservar los parámetros antes de iniciar los ciclos de escritura.
                    flash_cycle <= 1;
                    modifying <= 1;
                    active_kind <= modify_kind;
                    modify_step <= 0;
                    target_address <= modify_address;
                    active_page <= modify_page;
                    last_data <= modify_page[7:0];
                    cart_data_dir <= 0;
                    state <= MOD_FIRST;
                end
            end else if (start_flash && cart_ctrl_oe && !modify_pending && flash_step <= 7) begin
                // Un paso de identificación invalida la caché del banco seleccionado.
                busy <= 1;
                ready <= 0;
                flash_done <= 0;
                bank_valid <= 0;
                flash_cycle <= 1;
                cart_addr <= flash_address;
                write_data <= flash_value;
                cart_data_dir <= 0;
                timer <= 15;
                state <= TURN;
            end else if (start_bank && cart_ctrl_oe && !modify_pending) begin
                // Seleccionar banco mediante dos escrituras MBC5: 0x2000 y 0x3000.
                flash_cycle <= 0;
                flash_done <= 0;
                busy <= 1;
                ready <= 0;
                bank_valid <= 0;
                pending_bank <= bank;
                high_part <= 0;
                cart_addr <= 16'h2000;
                write_data <= bank[7:0];
                cart_data_dir <= 0;
                timer <= 15;
                state <= TURN;
            // Aceptar hasta 4096 bytes, sin cruzar los límites de la ventana ROM.
            end else if (start && cart_ctrl_oe && buffer_error == 0 && count != 0 && count <= 4096 &&
                ((address<16'h4000 && end_addr <= 17'h04000) ||
                (bank_valid && address >= 16'h4000 && end_addr <= 17'h08000))) begin
                busy <= 1;
                ready <= 0;
                saved_address <= address;
                saved_count <= count;
                cart_addr <= address;
                index <= 0;
                timer <= 1;
                state <= SETUP;
            end
            // SETUP: estabilizar dirección; ACCESS: activar RD_N y capturar; HOLD: mantener dirección.
            SETUP: if(timer == 0) begin
                cart_rd_n <= 0;
                timer <= 15;
                state <= ACCESS;
            end
            else timer <= timer-1'b1;
            ACCESS: if(timer == 0) begin
                cart_rd_n <= 1;
                timer <= 1;
                state <= HOLD;
            end else timer <= timer-1'b1;
            // Finalizar el bloque o avanzar a la dirección y posición siguientes.
            HOLD: if(timer == 0) begin
                if ({1'b0,index}+13'd1 == saved_count) begin
                    busy <= 0;
                    ready <= 1;
                    state <= IDLE;
                end
                else begin
                    index <= index+1'b1;
                    cart_addr <= cart_addr+1'b1;
                    timer <= 1;
                    state <= SETUP;
                end
            end else timer <= timer-1'b1;
            // Primer comando NOR: cambiar dirección del transceptor antes de conducir datos.
            MOD_FIRST: begin
                cart_addr <= seq_address;
                write_data <= seq_data;
                timer <= 15;
                state <= TURN;
            end
            // Comandos siguientes: reutilizar el modo escritura sin repetir TURN.
            MOD_NEXT: begin
                cart_addr <= seq_address;
                write_data <= seq_data;
                timer <= 15;
                state <= WSET;
            end
            // RD permanece alto. Primero DIR, luego habilitar salida FPGA.
            TURN: if(timer == 0) begin
                drive_data <= 1;
                timer <= 15;
                state <= WSET;
            end
            else timer <= timer-1'b1;
            WSET: if(timer == 0) begin
                cart_wr_n <= 0;
                timer <= 15;
                state <= WACCESS;
            end
            else timer <= timer-1'b1;
            WACCESS: if(timer == 0) begin
                cart_wr_n <= 1;
                timer <= 15;
                state <= WHOLD;
            end
            else timer <= timer-1'b1;
            // Continuar la secuencia NOR, completar el banco MBC5 o liberar el bus.
            WHOLD: if(timer == 0) begin
                // Durante una página, desplazar datos solo después de completar los pasos 5 a 36.
                if (modifying && !seq_last) begin
                    if (active_kind == 3 && modify_step >= 5 && modify_step <= 36)
                        active_page <= {active_page[247:0],8'b0};
                    modify_step <= modify_step + 1'b1;
                    state <= MOD_NEXT;
                // En selección de banco, escribir ahora el bit 8.
                end else if(!flash_cycle && !high_part) begin
                    high_part <= 1;
                    cart_addr <= 16'h3000;
                    write_data <= {7'b0,pending_bank[8]};
                    timer <= 15;
                    state <= WSET;
                end else begin
                    drive_data <= 0;
                    timer <= 15;
                    state <= RELEASE;
                end
            end else timer <= timer-1'b1;
            // Primero liberar las salidas de la FPGA y después retornar DIR a lectura.
            RELEASE: if(timer == 0) begin
                cart_data_dir <= 1;
                timer <= 15;
                state <= RETURN;
            end
            else timer <= timer-1'b1;
            RETURN: if(timer == 0) begin
                if (modifying && active_kind == 3) begin
                    // Supervisar la última dirección cargada, con DIR ya en lectura.
                    modify_pending <= 1;
                    mapper_locked <= 1;
                    cart_addr <= target_address + 16'd31;
                    poll_count <= 0;
                    poll_fault <= 0;
                    timer <= 1;
                    state <= PSET;
                end else begin
                    // En borrado, busy termina antes del borrado físico: modify_pending sigue activo hasta el cierre del host.
                    if (modifying) begin
                        // El borrado conserva el polling en el host; el buffer lo hace en FPGA.
                        modify_pending <= active_kind != 2;
                        mapper_locked <= 0;
                        modifying <= 0;
                    end else if (flash_cycle) begin
                        flash_done <= 1;
                    end else begin
                        // Confirmar el banco únicamente cuando ambas escrituras hayan finalizado.
                        selected_bank <= pending_bank;
                        bank_valid <= 1;
                    end
                    busy <= 0;
                    state <= IDLE;
                end
            end else timer <= timer-1'b1;
            // Ciclo de lectura de estado NOR, sin escribir el resultado en el búfer de lectura.
            PSET: if (timer == 0) begin
                cart_rd_n <= 0; timer <= 15; state <= PACCESS;
            end else timer <= timer-1'b1;
            PACCESS: if (timer == 0) begin
                poll_data <= cart_data_in;
                cart_rd_n <= 1; timer <= 1; state <= PHOLD;
            end else timer <= timer-1'b1;
            PHOLD: if (timer == 0) state <= PDECIDE;
            else timer <= timer-1'b1;
            // Evaluar DQ7 y las condiciones de error después de la captura.
            PDECIDE: begin
                if (poll_data[7] == last_data[7]) begin
                    // Éxito DQ7: cerrar el bloqueo con el ciclo ya validado 0000:00.
                    active_kind <= 2;
                    modify_step <= 0;
                    cart_data_dir <= 0;
                    state <= MOD_FIRST;
                end else if (poll_fault != 0 || poll_count == POLL_LIMIT) begin
                    // Fallo enclavado: no liberar ni repetir una operación incierta.
                    // Recuperación NOR específica requerida antes de reintentar.
                    buffer_error <= poll_fault != 0 ? poll_fault : 3'd3;
                    busy <= 0;
                    modifying <= 0;
                    state <= IDLE;
                end else begin
                    // Releer DQ7 si DQ5 o DQ1 aparece: puede haber transición a fin.
                    if (poll_data[5]) poll_fault <= 1;
                    else if (poll_data[1]) poll_fault <= 2;
                    poll_count <= poll_count + 1'b1;
                    timer <= 1; state <= PSET;
                end
            end
        endcase
    end
endmodule
