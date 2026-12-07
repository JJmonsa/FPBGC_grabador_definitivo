// Adaptador opcional de aplicación C9/93; no pertenece a la configuración SSPI.
// Lectura dedicada C9: una sesión CS, cabecera, polling local y datos.
// data contiene AH AL NH NL al entrar y conserva esa cabecera al salir.
// El búfer USB de 4100 bytes aloja también los 4096 bytes de respuesta.
static uint8_t spi_cart_read(uint8_t *data, uint16_t n) {
  uint8_t error = NACK_VERIFY;
  spi_begin();
  // Enviar el comando de lectura y verificar la firma de la FPGA en el siguiente byte.
  (void)cfg_byte(0x54);
  if (cfg_byte(data[0]) != 0xC9) goto done;
  (void)cfg_byte(data[1]);
  (void)cfg_byte(data[2]);
  (void)cfg_byte(data[3]);
  if (cfg_byte(0) != 0xA5) goto done;
  // Consultar localmente el estado hasta READY/A5, evitando viajes USB por cada consulta.
  uint32_t start = tusb_time_millis_api();
  uint8_t status;
  do {
    if ((uint32_t)(tusb_time_millis_api() - start) >= 100u) {
      error = NACK_TIMEOUT;
      goto done;
    }
    status = cfg_byte(0);
  } while (status == 1);
  if (status != 0xA5) goto done;
  // Confirmar que la FPGA devuelve la dirección y cantidad solicitadas.
  for (unsigned i = 0; i < 4; ++i) {
    if (cfg_byte(0) != data[i]) goto done;
  }
  // Conservar cfg_byte(0): mantiene la temporización validada de SCLK.
  for (uint16_t i = 0; i < n; ++i) data[4+i] = cfg_byte(0);
  error = 0;
// Cerrar CS también en las rutas de error.
done:
  spi_end();
  return error;
}

// Adaptador C9/93 de USB v7: lote de páginas NOR x8, sin otro búfer.
// 5A comprueba capacidad 93, ocupado 01, listo A5 o fallo enclavado E1..E4.
static uint8_t spi_program_status(void) {
  spi_begin();
  (void)cfg_byte(0x5A);
  uint8_t sig = cfg_byte(0), cap = cfg_byte(0), state = cfg_byte(0);
  spi_end();
  return sig == 0xC9 && cap == 0x93 ? state : 0xF1;
}
// Programar un lote de hasta 128 páginas de 32 bytes en una región ya borrada.
// completed incluye páginas FF omitidas, no solo páginas escritas físicamente.
static uint8_t spi_program_batch(const uint8_t *data, uint16_t n, uint8_t *completed) {
  *completed = 0;
  // Comprobar capacidad y disponibilidad del controlador antes de escribir el lote.
  uint8_t state = spi_program_status();
  if (state != 0xA5) return state ? state : 0xF3;
  uint16_t addr = ((uint16_t)data[2] << 8) | data[3];
  uint32_t begin = tusb_time_millis_api();
  // Recorrer el lote por páginas alineadas; el plazo de 750 ms cubre todo el lote.
  for (uint16_t off = 0; off < n; off += 32, addr += 32) {
    if ((uint32_t)(tusb_time_millis_api()-begin) >= 750u) return 0xF2;
    const uint8_t *page = data + 4 + off;
    // Omitir páginas totalmente FF: no requieren pulsos de programación tras el borrado.
    bool empty = true;
    for (unsigned i=0; i<32; ++i) if (page[i] != 0xff) empty=false;
    // Solo se invoca sobre una región previamente borrada con estado NOR confirmado.
    if (!empty) {
      uint8_t header[4] = {data[0],data[1],(uint8_t)(addr>>8),(uint8_t)addr};
      // CRC16 sobre banco, dirección y datos de la página; distinto de la trama USB externa.
      uint16_t crc = 0xffff;
      spi_begin();
      (void)cfg_byte(0x59);
      for (unsigned i=0;i<4;++i) {
        uint8_t rx = cfg_byte(header[i]);
        if (i==0 && rx!=0xC9) { spi_end(); return 0xF1; }
        crc=crc16_update(crc,header[i]);
      }
      for (unsigned i=0;i<32;++i) {
        (void)cfg_byte(page[i]); crc=crc16_update(crc,page[i]);
      }
      // El CRC del comando 59 se transmite primero por su byte alto.
      (void)cfg_byte((uint8_t)(crc>>8)); (void)cfg_byte((uint8_t)crc);
      uint8_t ack=cfg_byte(0);
      // ACK confirma aceptación de la página; todavía debe terminar la operación NOR.
      if (ack!=0xA5) { spi_end(); return 0xF4; }
      // CS permanece bajo: la FPGA entrega BUSY/resultado por cada dummy.
      do {
        if ((uint32_t)(tusb_time_millis_api()-begin) >= 750u) { spi_end(); return 0xF2; }
        state=cfg_byte(0);
      } while (state==1);
      spi_end();
      // Detener el lote ante un fallo NOR; no reintentar automáticamente la escritura.
      if (state!=0xA5) return state ? state : 0xF3;
    }
    // Contabilizar la página completada u omitida y atender los eventos USB.
    ++*completed;
    tud_task();
  }
  return 0;
}
