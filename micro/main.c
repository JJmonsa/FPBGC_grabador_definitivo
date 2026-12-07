/*
 * The MIT License (MIT)
 *
 * Copyright (c) 2019 Ha Thach (tinyusb.org)
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 *
 */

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

/*------------- MAIN -------------*/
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

