// Includes material from TinyUSB (c) 2019 Ha Thach; MIT notice in ../main.c.
//--------------------------------------------------------------------+
// PROCESAMIENTO DE COMANDOS
//--------------------------------------------------------------------+
// Una trama completa y con CRC válido llega aquí. Despachar según el comando.
static void procesar_trama(uint8_t cmd, uint8_t seq, uint8_t *datos, uint16_t len) {
  // Durante una carga SSPI solo admitir datos, cierre, estado o restauración del arranque.
  if (streaming && cmd!=CMD_DATA && cmd!=CMD_END && cmd!=CMD_FPGA_BOOT && cmd!=CMD_FPGA_STATUS) {
    enviar_nack(seq,NACK_STATE); return;
  }
  switch (cmd) {
    // SPI genérico: transferir los bytes en ambos sentidos reutilizando el búfer recibido.
    case CMD_SPI: {
      if (!design_ready || streaming || !GPIO_ReadInputDataBit(GPIOA,CFG_DONE)) { enviar_nack(seq,NACK_STATE); break; }
      if (!len || len>SPI_MAX_BYTES) { enviar_nack(seq,NACK_LEN); break; }
      spi_transferir(datos,len);
      enviar_respuesta(RESP_SPI,seq,datos,len);
      break;
    }

// Agregar los casos de lectura/programación acelerada solo al perfil de cartucho.
#if FPGBC_CART_ACCEL
#include "cartucho/cart_commands.inc"
#endif

    // Abrir la carga SRAM: tamaño y CRC32 declarados por el PC, en little-endian.
    case CMD_BEGIN: {
      if (len!=8) { enviar_nack(seq,NACK_LEN); break; }
      uint32_t size=get32(datos), expected=get32(datos+4);
      if (!size || size>2097152u) { enviar_nack(seq,NACK_LEN); break; }
      // Entrar en SSPI y comprobar el IDCODE de la FPGA antes de iniciar la transferencia.
      if (cfg_enter() || cfg_reg(0x11)!=0x0000081Bu) { cfg_release(); enviar_nack(seq,NACK_VERIFY); break; }
      stream_size=size; stream_expected=expected; stream_pos=0; stream_crc=0xFFFFFFFFu;
      // Preparar la configuración SRAM y abrir la sesión de escritura continua 0x3B.
      cfg_instruction(0x15); cfg_wait(2);
      cfg_select(); cfg_write(0x3B); // solo un byte, sin padding
      streaming=true; stream_ack(0x94,seq); break;
    }
    // Recibir un fragmento con offset absoluto. CS permanece bajo entre fragmentos.
    case CMD_DATA: {
      if (!streaming) { enviar_nack(seq,NACK_STATE); break; }
      if (len<=4 || len>MAX_DATOS) { enviar_nack(seq,NACK_LEN); break; }
      uint32_t off=get32(datos), n=len-4;
      // Rechazar saltos, repeticiones de offset o datos fuera de la longitud declarada.
      if (off!=stream_pos || n>stream_size-stream_pos) { enviar_nack(seq,NACK_OFFSET); break; }
      // Enviar los bytes SSPI y acumular el CRC32 sin guardar el bitstream completo.
      for(uint32_t i=0;i<n;i++) { cfg_write(datos[4+i]); stream_update(datos[4+i]); }
      stream_pos+=n; stream_ack(0x95,seq); break;
    }
    // Cerrar únicamente cuando se hayan recibido todos los bytes y coincida el CRC32.
    case CMD_END: {
      if (len!=0) { enviar_nack(seq,NACK_LEN); break; }
      if (!streaming || stream_pos!=stream_size || (~stream_crc)!=stream_expected) { enviar_nack(seq,NACK_VERIFY); break; }
      // Finalizar la sesión SSPI, ejecutar la instrucción de cierre y liberar el bus.
      cfg_deselect();
      cfg_instruction(0x3A);
      streaming=false; cfg_release();
      uint32_t start=tusb_time_millis_api();
      while(!GPIO_ReadInputDataBit(GPIOA,CFG_DONE) && (uint32_t)(tusb_time_millis_api()-start)<1500u) tud_task();
      // DONE habilita las operaciones de usuario; no verifica la funcionalidad del diseño.
      design_ready=GPIO_ReadInputDataBit(GPIOA,CFG_DONE)!=0;
      uint8_t r[5]; r[0]=design_ready?0:1; put32(r+1,stream_pos);
      enviar_respuesta(0x96,seq,r,sizeof(r)); break;
    }
    // Devolver versión del protocolo y estado lógico de sesión: 0, 1 o 2.
    case CMD_FPGA_STATUS: {
      if (len) { enviar_nack(seq, NACK_LEN); break; }
      uint8_t r[2] = {USB_VERSION, streaming ? 1 : (design_ready ? 2 : 0)};
      enviar_respuesta(RESP_FPGA_STATUS, seq, r, sizeof(r));
      break;
    }
    // Solicitar el arranque MSPI desde Flash externa, sin alterar la Flash externa.
    case CMD_FPGA_BOOT: {
      if (len != 0) { enviar_nack(seq, NACK_LEN); break; }
      uint8_t r = cfg_boot();
      enviar_respuesta(RESP_FPGA_BOOT, seq, &r, 1);
      break;
    }
    default: {
      enviar_nack(seq, NACK_CMD);
      break;
    }
  }
}

//--------------------------------------------------------------------+
// MÁQUINA DE ESTADOS DE RECEPCIÓN
//--------------------------------------------------------------------+
// Formato USB: A5 | CMD | SEQ | LEN_L LEN_H | datos | CRC_L CRC_H.
typedef enum {
  ST_SOF = 0,
  ST_CMD,
  ST_SEQ,
  ST_LEN_L,
  ST_LEN_H,
  ST_DATOS,
  ST_CRC_L,
  ST_CRC_H
} rx_state_t;

// FSM persistente: las variables static conservan la recepción entre paquetes USB.
static void protocolo_rx_byte(uint8_t b) {
  static rx_state_t state = ST_SOF;
  static uint8_t    cmd, seq;
  static uint16_t   len, idx, crc_calc, crc_rx;
  static uint8_t    rx_buf[MAX_DATOS];

  switch (state) {
    // Buscar la marca de inicio y reiniciar el cálculo CRC.
    case ST_SOF:
      if (b == SOF) {
        crc_calc = 0xFFFF;
        state = ST_CMD;
      }
      break;

    case ST_CMD:
      cmd = b;
      crc_calc = crc16_update(crc_calc, b);
      state = ST_SEQ;
      break;

    case ST_SEQ:
      seq = b;
      crc_calc = crc16_update(crc_calc, b);
      state = ST_LEN_L;
      break;

    case ST_LEN_L:
      len = b;
      crc_calc = crc16_update(crc_calc, b);
      state = ST_LEN_H;
      break;

    // Completar longitud little-endian y decidir si hay datos. Descartar longitudes excesivas.
    case ST_LEN_H:
      len |= ((uint16_t)b << 8);
      crc_calc = crc16_update(crc_calc, b);
      if (len > MAX_DATOS) {
        state = ST_SOF;
      } else if (len == 0) {
        state = ST_CRC_L;
      } else {
        idx = 0;
        state = ST_DATOS;
      }
      break;

    // Acumular el contenido y actualizar el CRC byte a byte.
    case ST_DATOS:
      rx_buf[idx++] = b;
      crc_calc = crc16_update(crc_calc, b);
      if (idx >= len) {
        state = ST_CRC_L;
      }
      break;

    case ST_CRC_L:
      crc_rx = b;
      state = ST_CRC_H;
      break;

    // Completar el CRC recibido y volver a buscar inicio antes de ejecutar el comando.
    case ST_CRC_H:
      crc_rx |= ((uint16_t)b << 8);
      state = ST_SOF;
      if (crc_rx == crc_calc) {
        procesar_trama(cmd, seq, rx_buf, len);
      } else {
        enviar_nack(seq, NACK_CRC);
      }
      break;
  }
}

// Recepción USB CDC; no se utiliza MSC ni parpadeo de LED aquí.
static void cdc_task(void) {
  // Leer el FIFO CDC solo si contiene datos.
  if (tud_cdc_available()) {
    // Extraer hasta 64 bytes del FIFO; una trama puede ocupar varias llamadas.
    uint8_t  buf[64];
    uint32_t count = tud_cdc_read(buf, sizeof(buf));
    for (uint32_t i = 0; i < count; i++) {
      protocolo_rx_byte(buf[i]);
    }
  }
}

