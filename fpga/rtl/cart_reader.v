// Almacenamiento de lectura con escritura y lectura síncronas: permite inferir BSRAM.
// No se inicializa la memoria: solo se transmiten posiciones válidas tras READY.
module cart_reader(input wire clk, sample_valid,
    input wire [11:0] sample_index, read_index,
    input wire [7:0] cart_data, output reg [7:0] read_data);
    // 4096 posiciones de 8 bits = 4 KiB; 12 bits de dirección por puerto.
    reg [7:0] buffer [0:4095];
    always @(posedge clk) begin
        // sample_valid habilita la escritura de un byte capturado por cart_bus.
        if (sample_valid) buffer[sample_index] <= cart_data;
        // Puerto de lectura síncrono: read_data se actualiza en el flanco de clk.
        read_data <= buffer[read_index];
    end
endmodule
