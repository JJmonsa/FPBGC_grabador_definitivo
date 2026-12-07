// TinyUSB compila main.c como unidad única; módulos privados por responsabilidad.
// La selección de perfil debe conocerse antes de incluir las declaraciones generales.
#include "src/profile.h"
#include "src/firmware.h"
// Primero se definen las funciones comunes de tramas USB y acceso a los GPIO.
#include "src/usb_frames.inc"
#include "src/spi.inc"
// Incluir el adaptador de cartuchos únicamente en el perfil acelerado.
#if FPGBC_CART_ACCEL
#include "src/cartucho/cart_accel.inc"
#endif
// La configuración SSPI usa las funciones del bus; el decodificador se incluye al final.
#include "src/fpga_config.inc"
#include "src/protocol.inc"

//MAIN
int main(void) {
  // Inicializar el hardware mediante el soporte de placa de TinyUSB.
  board_init();

  // Inicializar TinyUSB en el puerto de la placa.
  tusb_rhport_init_t dev_init = {.role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_AUTO};
  tusb_init(BOARD_TUD_RHPORT, &dev_init);

  // Completar la inicialización de la placa después de iniciar USB.
  board_init_after_tusb();

  // Bucle cooperativo: atender eventos USB y entregar los bytes CDC al decodificador.
  while (1) {
    tud_task(); // tinyusb device task

    cdc_task();
  }
}

