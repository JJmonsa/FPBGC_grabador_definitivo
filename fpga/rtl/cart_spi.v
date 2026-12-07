// Transporte SPI modo 0: sincronización y desplazamiento de bytes.
// El MCU es maestro. SCLK, MOSI y CS_N se muestrean con clk; no crean otro dominio de reloj.
module cart_spi(input wire clk, sclk, mosi, cs_n,
    output wire miso, selected, rx_valid,
    output wire [7:0] rx_data, input wire [7:0] tx_data);
    // Sincronización de las señales externas con el reloj interno.
    reg [2:0] sclk_s = 0;
    reg [1:0] mosi_s = 0, cs_s = 2'b11;
    // Registros de recepción y transmisión. El contador de 3 bits se desborda cada ocho flancos.
    reg [7:0] rx_sh = 0, sal_sh = 0;
    reg [2:0] n_bits = 0;
    always @(posedge clk) begin
        sclk_s <= {sclk_s[1:0], sclk};
        mosi_s <= {mosi_s[0], mosi};
        cs_s <= {cs_s[0], cs_n};
    end
    // Comparar las dos últimas muestras sincronizadas de SCLK.
    wire rise = sclk_s[2:1] == 2'b01;
    wire fall = sclk_s[2:1] == 2'b10;
    // CS activo en bajo. rx_data incluye el bit entrante antes de actualizar rx_sh.
    assign selected = ~cs_s[1];
    assign rx_data = {rx_sh[6:0], mosi_s[1]};
    // Pulso de byte completo: válido durante el octavo flanco ascendente detectado.
    assign rx_valid = selected && rise && n_bits == 3'd7;
    // MISO entrega el MSB del registro de salida; en reposo conduce cero.
    assign miso = selected ? sal_sh[7] : 1'b0;
    // Captura en flanco ascendente, salida en descendente (modo 0).
    always @(posedge clk) begin
        // CS alto reinicia la trama SPI, no el controlador físico del cartucho.
        if (!selected) begin
            n_bits <= 0;
            rx_sh <= 0;
            sal_sh <= 0;
        end else begin
            if (rise) begin
                rx_sh <= rx_data;
                n_bits <= n_bits + 1'b1;
            end
            // Tras el octavo bit, cargar la respuesta del módulo superior para el siguiente byte.
            if (fall) begin
                if (n_bits == 0) sal_sh <= tx_data;
                else sal_sh <= {sal_sh[6:0], 1'b0};
            end
        end
    end
endmodule
