// Includes material from TinyUSB (c) 2019 Ha Thach; MIT notice in ../main.c.
//--------------------------------------------------------------------+
// Estado de sesión y bus compartido
//--------------------------------------------------------------------+
// listo indica GPIO preparados para SPI; streaming indica una carga SSPI abierta.
// design_ready indica que la última carga SRAM terminó con DONE.
static bool listo = false;
static bool streaming = false, design_ready = false;
// Longitud declarada, posición confirmada y CRC32 acumulado/esperado del bitstream.
static uint32_t stream_size, stream_pos, stream_crc, stream_expected;

//--------------------------------------------------------------------+
// SSPI dedicado (TN652-1.3E) y SPI de usuario; configuración SRAM solamente.
//--------------------------------------------------------------------+
// GPIO de selección de modo y configuración de la FPGA; CFG_RESET es RECONFIG_N.
// PA7: MODE0; PA5: RECONFIG_N; PA3: READY; PA4: DONE; PA6: SCLK.
#define CFG_MODE GPIO_Pin_7
#define CFG_RESET GPIO_Pin_5
#define CFG_READY GPIO_Pin_3
#define CFG_DONE GPIO_Pin_4
#define CFG_CLK GPIO_Pin_6
// Puerto B: PB5 selecciona el esclavo, PB4 recibe y PB3 transmite. PB15 queda como entrada.
#define CFG_CS GPIO_Pin_5
#define CFG_SO GPIO_Pin_4
#define CFG_RESERVED GPIO_Pin_15 // FPGA pin 92; input only
#define CFG_SI GPIO_Pin_3
// Máscaras de los GPIO que se liberan juntos al terminar o abandonar la sesión.
#define CFG_A (CFG_MODE | CFG_RESET | CFG_READY | CFG_DONE | CFG_CLK)
#define CFG_B (CFG_CS | CFG_SO | CFG_RESERVED | CFG_SI)

// Configurar modo de entrada/salida y velocidad de salida de los GPIO.
// GPIO_Speed_2MHz es una configuración eléctrica, no fija la frecuencia SPI.
static void cfg_gpio(GPIO_TypeDef *port, uint16_t pins, GPIOMode_TypeDef mode) {
  GPIO_InitTypeDef g = {0};
  g.GPIO_Pin = pins;
  g.GPIO_Mode = mode;
  g.GPIO_Speed = GPIO_Speed_2MHz;
  GPIO_Init(port, &g);
}
// Habilitar el reloj de los periféricos GPIO antes de configurar sus registros.
static void cfg_clocks(void) {
  RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB, ENABLE);
}
// Liberar el enlace en alta impedancia para no conducir señales fuera de la sesión.
static void cfg_release(void) {
  cfg_clocks();
  cfg_gpio(GPIOA, CFG_A, GPIO_Mode_IN_FLOATING);
  cfg_gpio(GPIOB, CFG_B, GPIO_Mode_IN_FLOATING);
  listo = false;
}
// Espera en milisegundos manteniendo atendido el stack USB.
static void cfg_wait(uint32_t ms) {
  uint32_t start = tusb_time_millis_api();
  while ((uint32_t)(tusb_time_millis_api() - start) < ms) tud_task();
}
// READY debe activarse en un máximo de 500 ms; no esperar indefinidamente.
static bool cfg_wait_ready(void) {
  uint32_t start = tusb_time_millis_api();
  while (!GPIO_ReadInputDataBit(GPIOA, CFG_READY)) {
    if ((uint32_t)(tusb_time_millis_api() - start) >= 500u) return false;
    tud_task();
  }
  return true;
}
// Transferencia simultánea de un byte, MSB primero: fijar MOSI, subir SCLK,
// leer MISO y bajar SCLK. El reloj lo genera el software.
static uint8_t cfg_byte(uint8_t tx) {
  uint8_t rx = 0;
  for (int i = 7; i >= 0; --i) {
    if (tx & (1u << i)) GPIO_SetBits(GPIOB, CFG_SI);
    else GPIO_ResetBits(GPIOB, CFG_SI);
    GPIO_SetBits(GPIOA, CFG_CLK);
    rx = (uint8_t)((rx << 1) | GPIO_ReadInputDataBit(GPIOB, CFG_SO));
    GPIO_ResetBits(GPIOA, CFG_CLK);
  }
  return rx;
}
// Escritura SSPI: no leer MISO cuando no existe respuesta útil.
static void cfg_write(uint8_t tx) {
  for (int i = 7; i >= 0; --i) {
    if (tx & (1u << i)) GPIO_SetBits(GPIOB, CFG_SI);
    else GPIO_ResetBits(GPIOB, CFG_SI);
    GPIO_SetBits(GPIOA, CFG_CLK);
    GPIO_ResetBits(GPIOA, CFG_CLK);
  }
}
// Mismo bus físico; la lectura MISO prolonga el pulso alto en cfg_byte().
// Fijar CS alto y SCLK/MOSI bajos antes de habilitar las salidas push-pull.
static void bus_outputs(void) {
  GPIO_SetBits(GPIOB, CFG_CS);
  GPIO_ResetBits(GPIOB, CFG_SI);
  GPIO_ResetBits(GPIOA, CFG_CLK);
  cfg_gpio(GPIOB, CFG_CS | CFG_SI, GPIO_Mode_Out_PP);
  cfg_gpio(GPIOA, CFG_CLK, GPIO_Mode_Out_PP);
}
// El bus de usuario conserva la temporización de cfg_byte() validada.
// Preparar los GPIO solo en la primera sesión tras liberarlos; después activar CS.
static void spi_begin(void) {
  if (!listo) {
    bus_outputs();
    cfg_gpio(GPIOB, CFG_SO | CFG_RESERVED, GPIO_Mode_IN_FLOATING);
    listo = true;
  }
  GPIO_ResetBits(GPIOB, CFG_CS);
}
// Cerrar la transacción manteniendo los GPIO preparados para la siguiente.
static void spi_end(void) { GPIO_SetBits(GPIOB, CFG_CS); }

// La recepción pisa el byte ya transmitido: no se reserva otro búfer.
static void spi_transferir(uint8_t *data, uint16_t n) {
  spi_begin();
  for (uint16_t i = 0; i < n; ++i) data[i] = cfg_byte(data[i]);
  spi_end();
}

