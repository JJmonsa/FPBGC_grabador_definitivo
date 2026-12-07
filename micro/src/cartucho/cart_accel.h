// Identificadores USB del adaptador opcional C9/93; no se necesitan para cargar la FPGA.
#ifndef CART_ACCEL_H
#define CART_ACCEL_H
#define CMD_CART_READ 0x18
#define CMD_CART_PROGRAM 0x19
#define RESP_CART_READ 0x98
#define RESP_CART_PROGRAM 0x99
#define NACK_TIMEOUT 7
// Límite de datos por operación acelerada, sin contar los cuatro bytes de cabecera.
#define CART_MAX_BYTES 4096
#endif
