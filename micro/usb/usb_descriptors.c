#include "bsp/board_api.h"
#include "tusb.h"

// Identificación USB del firmware CDC: PID 4007 y VID CAFE (valores de desarrollo).
// Garantiza una nueva enumeración al flashear; no corresponde al bootloader de chprog.
#define USB_PID           0x4007

#define USB_VID   0xCafe
#define USB_BCD   0x0200

// Descriptores de dispositivo

// Descriptor de dispositivo: versión USB, clase, identificación y referencias a cadenas.
static tusb_desc_device_t const desc_device = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = USB_BCD,

    // Usar Interface Association Descriptor (IAD) para CDC.
    // Según la especificación USB, la subclase debe ser clase común (2) y el protocolo IAD (1).
    .bDeviceClass       = TUSB_CLASS_MISC,
    .bDeviceSubClass    = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol    = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,

    .idVendor           = USB_VID,
    .idProduct          = USB_PID,
    .bcdDevice          = 0x0101,

    .iManufacturer      = 0x01,
    .iProduct           = 0x02,
    .iSerialNumber      = 0x03,

    .bNumConfigurations = 0x01
};

// Se invoca al recibir la solicitud GET DEVICE DESCRIPTOR.
// TinyUSB entrega este descriptor al host durante la enumeración.
uint8_t const *tud_descriptor_device_cb(void) {
  return (uint8_t const *) &desc_device;
}

// Descriptor de configuración

// CDC usa dos interfaces: control/comunicación y datos.
enum {
  ITF_NUM_CDC = 0,
  ITF_NUM_CDC_DATA,

  ITF_NUM_TOTAL
};

// Elegir números de endpoint según las restricciones del controlador USB del MCU.
// Las ramas de otras plataformas se conservan del ejemplo TinyUSB.
#if CFG_TUSB_MCU == OPT_MCU_LPC175X_6X || CFG_TUSB_MCU == OPT_MCU_LPC177X_8X || CFG_TUSB_MCU == OPT_MCU_LPC40XX
  // En LPC 17xx y 40xx el tipo de endpoint (bulk/interrupt/iso) está fijado por su número
  #define EPNUM_CDC_NOTIF   0x81
  #define EPNUM_CDC_OUT     0x02
  #define EPNUM_CDC_IN      0x82


#elif CFG_TUSB_MCU == OPT_MCU_CXD56
  // En CXD56 el tipo de endpoint y su dirección (IN/OUT) están fijados por su número
  #define EPNUM_CDC_NOTIF   0x83
  #define EPNUM_CDC_OUT     0x02
  #define EPNUM_CDC_IN      0x81


#elif CFG_TUD_ENDPOINT_ONE_DIRECTION_ONLY
  // MCUs que no soportan el mismo número de endpoint con distinta dirección IN y OUT
  #if TU_CHECK_MCU(OPT_MCU_MAX32650, OPT_MCU_MAX32666, OPT_MCU_MAX32690, OPT_MCU_MAX78002)
    // Ubicar bulk en EP>=8 para aprovechar FIFOs de 2048/4096 bytes
    #define EPNUM_CDC_NOTIF   0x81
    #define EPNUM_CDC_OUT     0x08
    #define EPNUM_CDC_IN      0x89

  #else
    #define EPNUM_CDC_NOTIF   0x81
    #define EPNUM_CDC_OUT     0x02
    #define EPNUM_CDC_IN      0x83

  #endif

#else
  #define EPNUM_CDC_NOTIF   0x81
  #define EPNUM_CDC_OUT     0x02
  #define EPNUM_CDC_IN      0x82


#endif

// Longitud del descriptor de configuración: cabecera y una función CDC.
#define CONFIG_TOTAL_LEN    (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN)

// Configuración Full Speed: notificaciones de 16 bytes y datos bulk de 64 bytes.
static uint8_t const desc_fs_configuration[] = {
    // Número de config, total interfaces, índice de cadena, longitud total, atributos, consumo en mA
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00, 100),

    // Número de interfaz, índice de cadena, dirección/tamaño EP notificación, dirección/tamaño EP datos (out, in)
    TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, 4, EPNUM_CDC_NOTIF, 16, EPNUM_CDC_OUT, EPNUM_CDC_IN, 64),

};

// Los descriptores High Speed solo se incluyen cuando la compilación lo habilita.
#if TUD_OPT_HIGH_SPEED

// Configuración High Speed
static uint8_t const desc_hs_configuration[] = {
    // Número de config, total interfaces, índice de cadena, longitud total, atributos, consumo en mA
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00, 100),

    // Número de interfaz, índice de cadena, dirección/tamaño EP notificación, dirección/tamaño EP datos (out, in)
    TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, 4, EPNUM_CDC_NOTIF, 16, EPNUM_CDC_OUT, EPNUM_CDC_IN, 512),

};

// Configuración para otra velocidad
static uint8_t desc_other_speed_config[CONFIG_TOTAL_LEN];

// El descriptor device_qualifier es similar al de dispositivo ya que no cambia la configuración por velocidad
static tusb_desc_device_qualifier_t const desc_device_qualifier = {
    .bLength            = sizeof(tusb_desc_device_qualifier_t),
    .bDescriptorType    = TUSB_DESC_DEVICE_QUALIFIER,
    .bcdUSB             = USB_BCD,

    .bDeviceClass       = TUSB_CLASS_MISC,
    .bDeviceSubClass    = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol    = MISC_PROTOCOL_IAD,

    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
    .bNumConfigurations = 0x01,
    .bReserved          = 0x00
};

// Se invoca al recibir la solicitud GET DEVICE QUALIFIER DESCRIPTOR.
uint8_t const *tud_descriptor_device_qualifier_cb(void) {
  return (uint8_t const *) &desc_device_qualifier;
}

// Se invoca al recibir la solicitud GET OTHER SPEED CONFIGURATION DESCRIPTOR.
uint8_t const *tud_descriptor_other_speed_configuration_cb(uint8_t index) {
  (void) index; // Para múltiples configuraciones

  // Si el enlace es High Speed devuelve la config Full Speed y viceversa
  memcpy(desc_other_speed_config,
         (tud_speed_get() == TUSB_SPEED_HIGH) ? desc_fs_configuration : desc_hs_configuration,
         CONFIG_TOTAL_LEN);

  desc_other_speed_config[1] = TUSB_DESC_OTHER_SPEED_CONFIG;

  return desc_other_speed_config;
}

#endif // highspeed

// Se invoca al recibir la solicitud GET CONFIGURATION DESCRIPTOR.
// Entrega al host el descriptor correspondiente a la velocidad activa.
uint8_t const *tud_descriptor_configuration_cb(uint8_t index) {
  (void) index; // Para múltiples configuraciones

#if TUD_OPT_HIGH_SPEED
  return (tud_speed_get() == TUSB_SPEED_HIGH) ? desc_hs_configuration : desc_fs_configuration;
#else
  return desc_fs_configuration;
#endif
}

// Descriptores de cadenas (String Descriptors)

// Índices de los descriptores de cadena
enum {
  STRID_LANGID = 0,
  STRID_MANUFACTURER,
  STRID_PRODUCT,
  STRID_SERIAL,
};

// Arreglo de punteros a los descriptores de cadena visibles para el host
static char const *string_desc_arr[] = {
    (const char[]) { 0x09, 0x04 }, // 0: Idioma soportado inglés (0x0409)
    "TinyUSB",                     // 1: Fabricante
    "TinyUSB Device",              // 2: Producto
    NULL,                          // 3: Número de serie (usa ID único de placa si está disponible)
    "TinyUSB CDC",                 // 4: Interfaz CDC
};

// Búfer persistente para convertir las cadenas ASCII a unidades UTF-16.
static uint16_t _desc_str[32 + 1];

// Se invoca al recibir la solicitud GET STRING DESCRIPTOR.
uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
  (void) langid;
  size_t chr_count;

  switch ( index ) {
    case STRID_LANGID:
      memcpy(&_desc_str[1], string_desc_arr[0], 2);
      chr_count = 1;
      break;

    // Obtener el número de serie mediante el soporte de placa, si está disponible.
    case STRID_SERIAL:
      chr_count = board_usb_get_serial(_desc_str + 1, 32);
      break;

    default:
      if ( !(index < sizeof(string_desc_arr) / sizeof(string_desc_arr[0])) ) { return NULL; }

      const char *str = string_desc_arr[index];

      // Limitar al máximo de caracteres permitidos
      chr_count = strlen(str);
      size_t const max_count = sizeof(_desc_str) / sizeof(_desc_str[0]) - 1;
      if ( chr_count > max_count ) { chr_count = max_count; }

      // Convertir cadena ASCII a UTF-16
      for ( size_t i = 0; i < chr_count; i++ ) {
        _desc_str[1 + i] = str[i];
      }
      break;
  }

  // Codificar longitud (incluyendo cabecera) y tipo del descriptor de cadena en la primera palabra.
  _desc_str[0] = (uint16_t) ((TUSB_DESC_STRING << 8) | (2 * chr_count + 2));
  return _desc_str;
}