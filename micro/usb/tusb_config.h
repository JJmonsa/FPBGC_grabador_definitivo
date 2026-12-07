#ifndef TUSB_CONFIG_H_
#define TUSB_CONFIG_H_

#ifdef __cplusplus
 extern "C" {
#endif

// Configuración específica de la placa

// El sistema de compilación de la placa puede definir el puerto raíz USB (por defecto 0).
#ifndef BOARD_TUD_RHPORT
#define BOARD_TUD_RHPORT      0
#endif

// Velocidad máxima operativa del puerto raíz USB definida por la placa.
#ifndef BOARD_TUD_MAX_SPEED
#define BOARD_TUD_MAX_SPEED   OPT_MODE_DEFAULT_SPEED
#endif


// Configuración común


// El tipo de MCU procede de las opciones de compilación de TinyUSB.
#ifndef CFG_TUSB_MCU
#error CFG_TUSB_MCU must be defined
#endif

// Firmware sin sistema operativo: el bucle principal atiende TinyUSB.
#ifndef CFG_TUSB_OS
#define CFG_TUSB_OS           OPT_OS_NONE
#endif

#ifndef CFG_TUSB_DEBUG
#define CFG_TUSB_DEBUG        0
#endif

// Habilitar la pila USB en modo dispositivo (Device)
#define CFG_TUD_ENABLED       1

// Por defecto usa la velocidad máxima soportada por el controlador físico integrado
#define CFG_TUD_MAX_SPEED     BOARD_TUD_MAX_SPEED

/* En algunos MCU el DMA USB solo accede a una región específica de SRAM con restricciones de alineación.
 * TinyUSB usa estas macros para ubicar la memoria de transferencia en dicha sección:
 * - CFG_TUSB_MEM_SECTION : __attribute__ (( section(".usb_ram") ))
 * - CFG_TUSB_MEM_ALIGN   : __attribute__ ((aligned(4)))
 */
#ifndef CFG_TUSB_MEM_SECTION
#define CFG_TUSB_MEM_SECTION
#endif

// Configuración del dispositivo USB

// Endpoint de control empleado en la enumeración y las solicitudes USB estándar.
#ifndef CFG_TUD_ENDPOINT0_SIZE
#define CFG_TUD_ENDPOINT0_SIZE   64
#endif

//Clases USB 
// Solo CDC está habilitado. MSC, HID, MIDI y Vendor permanecen desactivados.
#define CFG_TUD_CDC              1
#define CFG_TUD_MSC              0
#define CFG_TUD_HID              0
#define CFG_TUD_MIDI             0
#define CFG_TUD_VENDOR           0

#define CFG_TUD_CDC_NOTIFY       1 // Habilita el endpoint de notificación

// Tamaño de las FIFO de recepción y transmisión CDC: 64 B en Full Speed o 512 B en High Speed.
// No confundir estos tamaños con el búfer de 4100 B de nuestro protocolo.
#define CFG_TUD_CDC_RX_BUFSIZE   (TUD_OPT_HIGH_SPEED ? 512 : 64)
#define CFG_TUD_CDC_TX_BUFSIZE   (TUD_OPT_HIGH_SPEED ? 512 : 64)

// Tamaño del búfer de transferencia del endpoint de datos CDC (máximo paquete bulk: 512 HS, 64 FS).
#define CFG_TUD_CDC_RX_EPSIZE  (TUD_OPT_HIGH_SPEED ? 512 : 64)
#define CFG_TUD_CDC_TX_EPSIZE  (TUD_OPT_HIGH_SPEED ? 512 : 64)

#ifdef __cplusplus
 }
#endif

#endif /* TUSB_CONFIG_H_ */