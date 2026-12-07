# CH32V203 — Cargador USB de FPGA

Firmware para configurar temporalmente la SRAM de una FPGA Gowin GW2AR-LV18EQ144PC8/I7 mediante SSPI, desde un computador conectado por USB. También proporciona SPI transparente para comunicarse con el diseño cargado. Esta carpeta se puede utilizar independientemente de la aplicación de cartuchos: no requiere su código Python, sus módulos RTL ni un bitstream externo al proyecto que se quiera cargar.

La configuración SSPI se realiza en SRAM (volátil). El firmware del CH32V203 sí se instala en la Flash interna del microcontrolador. Ninguna operación del cargador escribe la Flash externa de configuración FPGA.

## 1. Perfiles e instalación

| Perfil | Contenido | Archivo generado |
|---|---|---|
| `generico` | USB CDC, protocolo, SSPI, SPI transparente | `build/firmware-generico.bin` |
| `cartucho` (predeterminado) | Núcleo genérico más aceleración de lectura/escritura C9/93 | `build/firmware.bin` |

El perfil `cartucho` permite cargar igualmente cualquier diseño compatible. El perfil `generico` excluye el código específico del cartucho mediante `FPGBC_CART_ACCEL=0`. La selección es en compilación, no durante la ejecución.

### Dependencias

- Linux, GNU Make, Bash, TinyUSB con soporte de placa `ch32v203c_r0_1v0` y dependencias de esa plataforma.
- Toolchain que proporcione `riscv32-unknown-elf-gcc` y `riscv32-unknown-elf-nm`.
- `chprog` y `lsusb` para la instalación mediante el bootloader USB.
- Python 3 y pyserial para los comandos del cargador.

Desde `micro/`:

```bash
chmod +x build.sh cargar.sh fpga
python3 -m pip install -r pc/requirements.txt
./build.sh cartucho
```

Por defecto se buscan TinyUSB en `$HOME/tinyusb` y las herramientas RISC-V en `$HOME/Digital2/toolchain/bin`. Si están en otras rutas:

```bash
TINYUSB=/ruta/tinyusb RISCV_BIN=/ruta/toolchain/bin ./build.sh cartucho
```

`build.sh` crea una copia temporal de `examples/device/cdc_msc` al mismo nivel del árbol TinyUSB para mantener las rutas relativas del sistema de construcción. Sustituye allí las fuentes de aplicación y descriptores USB, genera `profile.h` y ejecuta Make con `BOARD=ch32v203c_r0_1v0 PORT=1 CROSS_COMPILE=riscv32-unknown-elf- PROJECT=cdc_msc`. Solo se habilita CDC, a pesar del nombre del ejemplo. La copia temporal se elimina al terminar. Se conserva el ejemplo externo sin sobrescribirlo.

Se comprueba que el binario exista, no exceda 64 KiB y que no queden símbolos MSC detectados en el ELF. El tamaño binario no garantiza por sí solo el uso correcto de RAM; revisar también la salida del linker. Los ELF, binarios, registros de compilación y listas de símbolos se generan en `micro/build/`.

### Instalar el firmware en el MCU

1. Compilar el perfil deseado.
2. Activar BOOT0 según la conexión de la placa, reiniciar o reconectar para entrar al bootloader USB del CH32V203. Comprobar con `lsusb`: el script acepta `4348:55e0` o `1a86:55e0`.
3. Ejecutar `./cargar.sh cartucho` (o `./cargar.sh generico` si compilaste ese perfil).
4. Retirar BOOT0, desconectar y reconectar USB. El firmware CDC debe enumerarse como puerto serial.

Para utilizar solamente el núcleo independiente:

```bash
./build.sh generico
# Entrar al bootloader USB mediante BOOT0
./cargar.sh generico
```

El script no recompila automáticamente. El firmware queda en la Flash interna del MCU y no se necesita reinstalarlo para cada carga FPGA. No se distribuyen binarios de firmware precompilados.

## 2. Uso con cualquier diseño FPGA compatible

Genera un archivo `.fs` para el dispositivo indicado mediante tu flujo de síntesis y empaquetado. Desde `micro/`:

```bash
./fpga cargar /ruta/mi_diseno.fs
./fpga estado
./fpga --puerto /dev/ttyACM1 cargar /ruta/mi_diseno.fs
```

Desde la raíz de este proyecto, el mismo ejecutable es `./micro/fpga`. El cargador no exige que el bitstream implemente el protocolo de cartuchos. Para SPI transparente después de la configuración, el diseño debe asignar los cuatro pines SPI de la tabla siguiente y empaquetarse con `gowin_pack --sspi_as_gpio`. Utiliza modo 0 y MSB primero, con temporizaciones compatibles con el maestro por software.

Cuando la FPGA esté libre de operaciones no interrumpibles, `./fpga restaurar` selecciona MSPI y solicita arranque desde la Flash externa. No programa ni requiere una imagen específica en esa memoria. DONE confirma que se completó la configuración, no que la lógica cargada sea funcional. Si falla una carga SRAM, recuperar una condición segura y repetir desde el principio; no reanudar desde un offset incierto.

## 3. Conexiones físicas

| Señal | GPIO MCU | Pin MCU | Pin FPGA | Dirección |
|---|---|---:|---:|---|
| MODE0 | PA7 | 17 | 144 | MCU → FPGA |
| READY | PA3 | 13 | 22 | FPGA → MCU |
| DONE | PA4 | 14 | 21 | FPGA → MCU |
| RECONFIG_N | PA5 | 15 | 20 | MCU → FPGA, drenador abierto |
| SCLK | PA6 | 16 | 15 | MCU → FPGA |
| SI / MOSI | PB3 | 39 | 90 | MCU → FPGA |
| SO / MISO | PB4 | 40 | 88 | FPGA → MCU |
| CS_N | PB5 | 41 | 87 | MCU → FPGA |
| Reservado | PB15 | 28 | 92* | Entrada, no utilizado |

* PB15 se mantiene como entrada; la continuidad con el pin FPGA 92 no está confirmada. No se necesita para el cargador. MODE1/MODE2 y CLKHOLD_N no se controlan desde este firmware. Mantener niveles eléctricos y alimentación compatibles con el hardware de referencia; RECONFIG_N no se fuerza activamente a nivel alto.

```mermaid
flowchart LR
    H[PC: cliente Python] <-->|USB CDC| U[CH32V203]
    U -->|MODE0 y RECONFIG_N| G[FPGA]
    G -->|READY y DONE| U
    U -->|SCLK, CS_N, SI| G
    G -->|SO| U
```

Los pines SSPI son de configuración durante la carga y, si el bitstream lo habilita, GPIO de usuario después de DONE. El maestro SPI utiliza `cfg_byte` y `cfg_write` de `src/spi.inc`. El código genera los flancos mediante GPIO (bit banging), no DMA ni un periférico SPI dedicado. Las esperas y estados de salida protegen la transición entre configuración y diseño de usuario.

## 4. Organización del firmware

```text
micro/
├── README.md
├── build.sh                 # Construcción del perfil seleccionado
├── cargar.sh                # Programación MCU vía bootloader
├── fpga                     # Entrada CLI al cargador
├── main.c                   # Inicialización y bucle principal
├── pc/
│   ├── fpga_config.py       # Lectura .fs, carga y control
│   ├── protocolo.py        # Tramas, CRC y transacciones USB
│   └── requirements.txt    # pyserial
├── usb/
│   ├── tusb_config.h        # Clases y FIFO USB
│   └── usb_descriptors.c    # Identidad e interfaces CDC
└── src/
    ├── profile.h            # Selección de perfil
    ├── firmware.h          # Constantes y declaraciones
    ├── usb_frames.inc       # CRC16 y respuestas CDC
    ├── spi.inc              # GPIO, sesión y transporte SPI
    ├── fpga_config.inc      # Operaciones de configuración SSPI
    ├── protocol.inc         # Parser y despacho de comandos
    └── cartucho/
        ├── cart_accel.h     # Constantes de la extensión
        ├── cart_accel.inc   # Lectura y programación aceleradas
        └── cart_commands.inc # Validación y respuestas de comandos 18/19
```

Los `.inc` son fuentes incluidas textualmente en `main.c`, en un orden que respeta sus dependencias. Constituyen una unidad de traducción de la aplicación; las fuentes de TinyUSB y soporte de placa se compilan según su propio sistema. No es necesario convertir los `.inc` en módulos `.c` separados.

### Arranque y recepción USB

```mermaid
flowchart TD
    A[main] --> B[board_init]
    B --> C[tusb_init: modo dispositivo]
    C --> D[board_init_after_tusb]
    D --> E[tud_task: eventos USB]
    E --> F[cdc_task: leer hasta 64 bytes disponibles]
    F --> G[protocolo_rx_byte: reconstruir trama]
    G --> H{Trama completa y CRC válido}
    H -->|Sí| I[procesar_trama]
    H -->|No| E
    I --> J[Ejecutar comando y enviar respuesta]
    J --> E
```

No hay sistema operativo ni ejecución paralela de transferencias. El estado del parser permanece entre llamadas y las operaciones largas atienden `tud_task()` en las esperas previstas. Los descriptores USB anuncian una función CDC, VID/PID de desarrollo `CAFE:4007`, y los endpoints de control, notificación y datos IN/OUT. En Full Speed los FIFO CDC configurados son de 64 bytes. Los 115200 del puerto serial virtual no determinan la velocidad de señalización USB.

## 5. Protocolo USB v7

La comunicación es petición/respuesta, una operación a la vez, con secuencia de ocho bits. El host utiliza pyserial y abre el puerto de forma exclusiva.

```text
 A5 | CMD | SEQ | LEN_L LEN_H | PAYLOAD (0–4100 B) | CRC_L CRC_H
 SOF   1B    1B       2B               N B                2B
```

CRC16-CCITT-FALSE, polinomio `0x1021`, inicial `0xFFFF`, sin incluir SOF; el CRC se transmite en little-endian. Vector de referencia ASCII `123456789`: `29B1`. Los tamaños y offsets de configuración FPGA de 32 bits son little-endian. Las cabeceras de cartucho usan big-endian.

```mermaid
stateDiagram-v2
    [*] --> ST_SOF
    ST_SOF --> ST_CMD: A5
    ST_CMD --> ST_SEQ
    ST_SEQ --> ST_LEN_L
    ST_LEN_L --> ST_LEN_H
    ST_LEN_H --> ST_SOF: longitud > 4100
    ST_LEN_H --> ST_CRC_L: longitud = 0
    ST_LEN_H --> ST_DATOS: longitud válida
    ST_DATOS --> ST_DATOS: quedan datos
    ST_DATOS --> ST_CRC_L: último dato
    ST_CRC_L --> ST_CRC_H
    ST_CRC_H --> ST_SOF: ejecutar si CRC válido o NACK
```

| CMD | Respuesta | Payload de petición | Payload de respuesta |
|---|---|---|---|
| 05 | 85 | 1–4096 bytes SPI | N bytes SPI recibidos |
| 10 | 90 | Vacío | versión 7, estado (0 reposo, 1 carga, 2 listo) |
| 12 | 92 | Vacío | 0 DONE, 1 timeout |
| 14 | 94 | tamaño u32 + CRC32 u32 | offset u32 = 0 |
| 15 | 95 | offset u32 + 1–4096 bytes | offset siguiente u32 |
| 16 | 96 | Vacío | resultado u8 (0 correcto) + cantidad u32 |

NACK `15` como respuesta de error (distinto del comando DATA `15`): 1 CRC, 2 longitud/rango, 3 comando desconocido, 4 estado, 5 offset, 6 verificación, 7 timeout (extensión cartucho). En streaming solo se admiten DATA, END, BOOT y STATUS. El comando SPI genérico requiere `design_ready`, DONE alto y ausencia de streaming. No verifica firmas de aplicación ni interpreta los bytes SPI.

Ejemplo de cliente genérico una vez cargado un diseño que implemente su propio protocolo (desde la raíz del proyecto):

```python
import sys
import serial
sys.path.insert(0, 'micro/pc')
from protocolo import transaccion

with serial.Serial('/dev/ttyACM0', 115200, timeout=1,
                   write_timeout=3, exclusive=True) as ser:
    # Sustituir los bytes según el diseño de usuario.
    _, respuesta = transaccion(ser, 0x05, 0, b'\x01\x00', esperado=(0x85,))
    print(respuesta.hex(' '))
```

El ejemplo no es un comando de prueba de cartucho: muestra la interfaz de transporte reutilizable. Solo se debe enviar al diseño que conozca esos bytes.

## 6. Configuración SSPI

`fpga_config.py` convierte el texto binario de un `.fs` a bytes MSB primero, ignora comentarios `//` y líneas vacías, exige grupos completos de ocho bits y una longitud entre 1 byte y 2 MiB. Calcula el CRC32 con `zlib.crc32` y envía fragmentos confirmando el offset absoluto después de cada uno.

```mermaid
sequenceDiagram
    participant PC
    participant MCU
    participant FPGA
    PC->>MCU: STATUS 10
    MCU-->>PC: versión 7 y estado
    PC->>MCU: BEGIN 14, tamaño y CRC32
    MCU->>FPGA: MODE0 alto, RECONFIG_N, esperar READY
    MCU->>FPGA: IDCODE 11, preparación 15, abrir 3B
    MCU-->>PC: offset 0
    loop Cada fragmento de hasta 4096 bytes
        PC->>MCU: DATA 15, offset y bytes
        MCU->>FPGA: bytes SSPI, CS activo
        MCU-->>PC: siguiente offset
    end
    PC->>MCU: END 16
    MCU->>MCU: validar longitud y CRC32
    MCU->>FPGA: cerrar sesión, instrucción 3A
    FPGA-->>MCU: DONE
    MCU-->>PC: resultado y longitud
```

El IDCODE exigido es `0x0000081B`, correspondiente al dispositivo de referencia. No se garantiza compatibilidad con otros dispositivos solo porque utilicen una interfaz SSPI parecida. Se calcula CRC32 progresivamente (polinomio reflejado `0xEDB88320`); el MCU no almacena el bitstream completo. `DONE` y el CRC no sustituyen una validación del diseño de usuario. La secuencia eléctrica sigue Gowin TN652.

## 7. Extensión de cartuchos (opcional)

Con `FPGBC_CART_ACCEL=1` se añaden dos comandos. El núcleo sigue funcionando igual sin esta carpeta cuando se compila el perfil genérico.

| CMD | Respuesta | Petición | Respuesta útil |
|---|---|---|---|
| 18 | 98 | AH AL NH NL | misma cabecera + N bytes (hasta 4096) |
| 19 | 99 | vacío | `93` + estado de programación |
| 19 | 99 | BH BL AH AL + 32–4096 bytes, múltiplo de 32 | cabecera de 4 bytes + páginas completadas + resultado (0 correcto) |

`spi_cart_read` ejecuta la sesión SPI 54 completa, comprueba la firma C9, espera localmente el estado listo, confirma dirección y longitud y devuelve los datos. Reutiliza el búfer recibido de 4100 bytes. `spi_program_batch` consulta 5A, divide los lotes en páginas, omite las páginas FF y transmite cada página con CRC16 big-endian sobre banco, dirección y datos. Conserva CS bajo durante el polling de cada página y atiende los eventos USB entre páginas. El contador de páginas completadas incluye las omitidas. Timeout local: 100 ms de espera de lectura y 750 ms por lote de programación.

No hay doble búfer ni relectura de contenido por página. La comprobación final de la NOR corresponde al programa del computador, una vez terminados todos los comandos de modificación. El perfil genérico rechaza 18/19 con NACK de comando desconocido. La extensión no es necesaria para configurar FPGA ni para SPI transparente.

## 8. Referencias y limitaciones

Se conservan los avisos MIT de TinyUSB en el código derivado y la referencia Gowin TN652. La selección de pines y la secuencia eléctrica están asociadas al hardware de referencia. El perfil genérico y el adaptador comparten el código USB/SSPI; no se ha recompilado el MCU con el toolchain de destino en esta revisión de comentarios y documentación. No se distribuye ni se depende de un firmware comercial para cargar los diseños de usuario. Antes de publicar, revisar las licencias de las dependencias utilizadas.
