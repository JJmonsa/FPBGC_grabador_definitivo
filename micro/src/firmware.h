// Includes material from TinyUSB (c) 2019 Ha Thach; MIT notice in ../main.c.
// Guardia de inclusión: las declaraciones se incorporan una sola vez.
#ifndef FPGBC_FIRMWARE_H
#define FPGBC_FIRMWARE_H
#include "bsp/board_api.h"
#include "tusb.h"
#include "ch32v20x.h"   // GPIO y RCC del CH32V203 (enlace SPI con la FPGA)
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

//--------------------------------------------------------------------+
// Núcleo USB v7; ver ../README.md
//--------------------------------------------------------------------+
// Marca de inicio de trama USB; no forma parte del CRC16.
#define SOF           0xA5

// Comandos del núcleo genérico: SPI de usuario, estado, arranque y carga SRAM.
#define CMD_SPI       0x05
#define CMD_FPGA_STATUS 0x10
#define CMD_FPGA_BOOT   0x12
#define RESP_FPGA_STATUS 0x90
#define RESP_FPGA_BOOT   0x92
#define NACK_STATE 4
#define CMD_BEGIN 0x14
#define CMD_DATA 0x15
#define CMD_END 0x16
#define NACK_OFFSET 5
#define NACK_VERIFY 6

// Respuesta de error común y respuesta de transferencia SPI.
#define RESP_NACK     0x15
#define RESP_SPI      0x85

// Códigos de error que interpreta el cliente Python.
#define NACK_CRC      1
#define NACK_LEN      2
#define NACK_CMD      3

// Búfer de recepción compartido: 4 bytes de cabecera de aplicación + 4096 de datos.
#define MAX_DATOS     (4 + 4096)

// Enlace SPI con la FPGA (el micro es el maestro, modo 0, por software)
// PA6 = SCLK -> FPGA15; PB3 = MOSI -> FPGA90; PB4 = MISO <- FPGA88
// PB5 = CS -> FPGA87; PB15 = reservado (entrada)
#define SPI_MAX_BYTES  4096
// Versión del protocolo USB, independiente de la versión del repositorio.
#define USB_VERSION 7
// Los identificadores específicos del cartucho quedan fuera del perfil genérico.
#if FPGBC_CART_ACCEL
#include "cartucho/cart_accel.h"
#endif

//--------------------------------------------------------------------+
// Declaración adelantada de recepción CDC
//--------------------------------------------------------------------+

static void cdc_task(void);

#endif
