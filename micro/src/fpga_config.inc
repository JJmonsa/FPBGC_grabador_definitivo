// Includes material from TinyUSB (c) 2019 Ha Thach; MIT notice in ../main.c.
// Entrada SSPI: preservar secuencia eléctrica validada.
// Seleccionar SSPI y reiniciar la configuración sin escribir la Flash externa.
static uint8_t cfg_enter(void) {
  streaming=false; design_ready=false;
  cfg_release();

  // Primero seleccionar modo, manteniendo el bus de datos en alta impedancia.
  GPIO_SetBits(GPIOA, CFG_MODE);
  cfg_gpio(GPIOA, CFG_MODE, GPIO_Mode_Out_PP);
  cfg_wait(2);
  if (!GPIO_ReadInputDataBit(GPIOA, CFG_MODE)) {
    return 3;
  }
  // Reset open-drain: nunca se fuerza a alto.
  GPIO_SetBits(GPIOA, CFG_RESET);
  cfg_gpio(GPIOA, CFG_RESET, GPIO_Mode_Out_OD);
  cfg_wait(2);
  GPIO_ResetBits(GPIOA, CFG_RESET);
  cfg_wait(2);

  GPIO_SetBits(GPIOA, CFG_RESET);
  // Esperar disponibilidad de la FPGA tras liberar RECONFIG_N.
  bool ready = cfg_wait_ready();
  cfg_wait(5);

  if (!GPIO_ReadInputDataBit(GPIOA, CFG_RESET)) return 2;
  if (!ready || !GPIO_ReadInputDataBit(GPIOA, CFG_READY)) return 1;
  // No se activa el bus hasta que READY indica disponibilidad.
  bus_outputs();
  return 0;
}
// Seleccionar el modo de arranque MSPI desde Flash externa mediante MODE0 bajo y un pulso de reset.
static uint8_t cfg_boot(void) {
  streaming=false; design_ready=false;
  cfg_release();
  GPIO_ResetBits(GPIOA, CFG_MODE);
  cfg_gpio(GPIOA, CFG_MODE, GPIO_Mode_Out_PP);
  GPIO_SetBits(GPIOA, CFG_RESET);
  cfg_gpio(GPIOA, CFG_RESET, GPIO_Mode_Out_OD);
  cfg_wait(2);
  GPIO_ResetBits(GPIOA, CFG_RESET);
  cfg_wait(2);
  GPIO_SetBits(GPIOA, CFG_RESET);
  // Dar tiempo al arranque y liberar las señales antes de comprobar DONE.
  cfg_wait(100);
  cfg_release();
  uint32_t start = tusb_time_millis_api();
  while (!GPIO_ReadInputDataBit(GPIOA, CFG_DONE)) {
    if ((uint32_t)(tusb_time_millis_api() - start) >= 1500u) return 1;
    tud_task();
  }
  return 0; // DONE confirma configuración, no la funcionalidad del diseño.
}

// TN652: CS alto con relojes entre instrucciones; 3B + datos en una sesión.
// Generar los relojes con CS inactivo que separan instrucciones SSPI.
static void cfg_select(void) {
  GPIO_SetBits(GPIOB,CFG_CS); cfg_write(0);
  GPIO_ResetBits(GPIOB,CFG_CS);
}
static void cfg_deselect(void) { GPIO_SetBits(GPIOB,CFG_CS); cfg_write(0); }
// Enviar una instrucción SSPI de cuatro bytes: operación y tres bytes de relleno.
static void cfg_instruction(uint8_t op) {
  cfg_select(); cfg_write(op); cfg_write(0); cfg_write(0); cfg_write(0); cfg_deselect();
}
// Leer un registro SSPI de 32 bits; el primer byte recibido es el más significativo.
static uint32_t cfg_reg(uint8_t op) {
  uint32_t value=0; cfg_select(); cfg_write(op); cfg_write(0); cfg_write(0); cfg_write(0);
  for(unsigned i=0;i<4;i++) value=(value<<8)|cfg_byte(0);
  cfg_deselect(); return value;
}
// Conversión little-endian para los campos de 32 bits del protocolo USB.
static uint32_t get32(const uint8_t *p) {
  return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static void put32(uint8_t *p,uint32_t v) { for(unsigned i=0;i<4;i++) p[i]=(uint8_t)(v>>(8*i)); }
// Confirmar al PC la posición acumulada de los datos transferidos.
static void stream_ack(uint8_t op,uint8_t seq) {
  uint8_t r[4]; put32(r,stream_pos); enviar_respuesta(op,seq,r,4);
}
// Actualizar CRC32 reflejado (0xEDB88320); CMD_END compara el complemento final.
static void stream_update(uint8_t b) {
  stream_crc ^= b;
  for(unsigned j=0;j<8;j++) stream_crc=(stream_crc>>1)^((stream_crc&1)?0xEDB88320u:0u);
}

