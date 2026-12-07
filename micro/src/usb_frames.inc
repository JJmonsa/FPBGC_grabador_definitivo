// Includes material from TinyUSB (c) 2019 Ha Thach; MIT notice in ../main.c.
//--------------------------------------------------------------------+
// CRC16-CCITT-FALSE (poly 0x1021, init 0xFFFF)
//--------------------------------------------------------------------+
// Incorporar un byte al CRC16 CCITT-FALSE, procesando primero el bit más significativo.
static uint16_t crc16_update(uint16_t crc, uint8_t data) {
  crc ^= (uint16_t)data << 8;
  for (uint8_t i = 0; i < 8; i++) {
    if (crc & 0x8000) {
      crc = (crc << 1) ^ 0x1021;
    } else {
      crc <<= 1;
    }
  }
  return crc;
}


//--------------------------------------------------------------------+
// ENVÍO DE TRAMAS DE RESPUESTA
//--------------------------------------------------------------------+
// Enviar todos los bytes en fragmentos según el espacio disponible en el FIFO CDC.
// Si no se completa en un segundo, devolver error al llamador.
static bool cdc_write_all(const uint8_t *buf, uint32_t len) {
  uint32_t sent = 0;
  uint32_t start = tusb_time_millis_api();
  while (sent < len) {
    if ((uint32_t)(tusb_time_millis_api() - start) >= 1000u) return false;
    uint32_t avail = tud_cdc_write_available();
    if (avail > 0) {
      uint32_t chunk = (len - sent < avail) ? (len - sent) : avail;
      sent += tud_cdc_write(buf + sent, chunk);
    } else {
      tud_cdc_write_flush();
      tud_task(); // Mantiene vivo el stack USB si el FIFO TX se llena
    }
  }
  return true;
}

// Construir cabecera, contenido y CRC sin reservar un segundo búfer de trama.
static void enviar_respuesta(uint8_t cmd, uint8_t seq, const uint8_t *datos, uint16_t len) {
  uint8_t cab[5] = {
    SOF,
    cmd,
    seq,
    (uint8_t)(len & 0xFF),
    (uint8_t)((len >> 8) & 0xFF)
  };

  uint16_t crc = 0xFFFF;
  for (uint8_t i = 1; i < 5; i++) { // El CRC cubre CMD, SEQ, LEN_L, LEN_H
    crc = crc16_update(crc, cab[i]);
  }
  for (uint16_t i = 0; i < len; i++) {
    crc = crc16_update(crc, datos[i]);
  }

  // El CRC USB se transmite en little-endian; SOF queda fuera del cálculo.
  uint8_t crc_bytes[2] = {
    (uint8_t)(crc & 0xFF),
    (uint8_t)((crc >> 8) & 0xFF)
  };

  // Si falla una parte, no continuar enviando una respuesta incompleta. El PC detecta el error.
  if (!cdc_write_all(cab, 5)) return;
  if (len > 0 && datos != NULL) {
    if (!cdc_write_all(datos, len)) return;
  }
  if (!cdc_write_all(crc_bytes, 2)) return;
  tud_cdc_write_flush();
}

// Respuesta negativa con un byte que identifica el motivo del rechazo.
static void enviar_nack(uint8_t seq, uint8_t codigo) {
  enviar_respuesta(RESP_NACK, seq, &codigo, 1);
}

