# FPGBC — Grabador USB de cartuchos

Grabador de cartuchos basado en el microcontrolador CH32V203 y una FPGA Gowin. Permite grabar archivos, recuperar el contenido físico de la memoria y borrar completamente la ROM del cartucho desde Linux. El diseño digital se compila a partir del Verilog de este repositorio y se carga temporalmente en SRAM por SSPI. El firmware del MCU se compila a partir de `micro/`; no requiere imágenes de firmware de terceros ni un bitstream preexistente para realizar estas operaciones.

- [Instalación](#1-instalación)
- [Uso](#2-uso)
- [Arquitectura y protocolo](#3-arquitectura-y-protocolo)
- [Diseño FPGA](#4-diseño-fpga)
- [Aplicación Python](#5-aplicación-python)
- [Integridad y recuperación](#6-integridad-y-recuperación)
- [Resultados y alcance](#7-resultados-y-alcance)
- [Estructura y referencias](#8-estructura-y-referencias)

## 1. Instalación

### Hardware y alcance

| Elemento | Configuración |
|---|---|
| MCU | CH32V203C8T6, firmware USB CDC del repositorio, perfil `cartucho` |
| FPGA | GW2AR-LV18EQ144PC8/I7, reloj físico de 40 MHz |
| Cartucho admitido | EverSave MBC5, NOR S29GL064N x8 normal, bottom boot |
| Capacidad | 8 MiB (8.388.608 bytes), 512 bancos de 16 KiB |
| Identificación | 01 7E 10 00, command set CFI 2, búfer NOR de 32 bytes |
| Geometría | 8 sectores de 8 KiB + 127 sectores de 64 KiB |

El grabador opera únicamente sobre la NOR ROM del cartucho. No programa la Flash externa de configuración de la FPGA ni la FRAM de partidas. No es un programador universal de todos los tipos de cartucho o mapper. Una ROM que pueda grabarse como archivo no necesariamente será ejecutable en ese hardware.

### Software

Se requiere Linux, Python 3, pyserial, GNU Make y OSS CAD Suite con `yosys`, `nextpnr-himbaechel` y `gowin_pack`. Para compilar y cargar el MCU también se requiere TinyUSB, toolchain RISC-V y `chprog` (ver [micro/README.md](micro/README.md)).

```bash
chmod +x cartucho micro/fpga micro/build.sh micro/cargar.sh
python3 -m pip install -r micro/pc/requirements.txt
```

Puede instalarse pyserial en un entorno virtual si la distribución restringe la instalación global de paquetes. El entorno virtual debe estar activo al ejecutar los comandos.

Si el MCU ya ejecuta el protocolo USB v7 con la extensión de cartucho C9/93, no hace falta volver a instalarlo. Para la instalación inicial, compila y carga el perfil `cartucho` siguiendo las instrucciones de [micro/README.md](micro/README.md). BOOT0 se utiliza solamente para instalar el firmware del microcontrolador, no para grabar cada cartucho.

La aplicación usa las herramientas que encuentre en `PATH`. Si no están disponibles, busca el archivo `environment` de OSS CAD Suite en la ruta predeterminada del equipo de desarrollo:

```text
$HOME/gitPackages/digital-logic-design-tools/oss-cad-suite-2026-07-24/environment
```

En otro equipo, activa el entorno antes de ejecutar o define la ruta:

```bash
export OSS_CAD_ENV=/ruta/oss-cad-suite/environment
```

La primera operación compila el diseño. Las siguientes reutilizan los resultados mientras no cambien las dependencias. No se distribuyen bitstreams ni firmware precompilados.

## 2. Uso

Introduce el cartucho con el equipo apagado, conecta el USB y ejecuta desde la raíz del repositorio. No retires el cartucho ni desconectes la alimentación durante una operación NOR.

> **Grabar y borrar destruyen el contenido de los sectores afectados.** No se exige respaldo ni confirmación adicional. Guarda primero lo que quieras conservar.

| Comando | Operación |
|---|---|
| `./cartucho grabar ejemplo.bin` | Grabar el ejemplo sintético de 64 KiB. |
| `./cartucho grabar juego.gbc` | Grabar un archivo, borrar únicamente los sectores necesarios y verificar la región. |
| `./cartucho grabar juego.gbc --todo` | Borrar toda la NOR, grabar el archivo y verificar los 8 MiB. |
| `./cartucho guardar` | Guardar los 8 MiB en `roms/cartucho_FECHA_HORA.bin`. |
| `./cartucho guardar copia.bin` | Guardar los 8 MiB con nombre explícito. |
| `./cartucho guardar copia.hex --tamano 0x10000` | Guardar 64 KiB desde cero como Intel HEX. |
| `./cartucho borrar` | Borrar toda la NOR y comprobar que todos los bytes sean FF. |
| `./cartucho limpiar` | Alias de `borrar`. |

Se admiten `.gb`, `.gbc`, `.bin` y `.hex`, con un contenido físico de 1 byte a 8 MiB. Los nombres simples se buscan primero en el directorio actual y después en `roms/`. También se admite una ruta absoluta y omitir la extensión cuando hay una coincidencia única. Usa comillas si hay espacios. La explicación de formatos está en [roms/README.md](roms/README.md).

`grabar` redondea la longitud al final del último sector afectado; el espacio sobrante de ese sector debe quedar FF. Los sectores posteriores permanecen intactos salvo con `--todo`. `guardar` no presupone la existencia de una cabecera ROM válida: lee la cantidad física solicitada y no sobrescribe archivos existentes.

El puerto predeterminado es `/dev/ttyACM0`. Si Linux asigna otro, indica el puerto antes del subcomando:

```bash
./cartucho --puerto /dev/ttyACM1 grabar ejemplo.bin
./cartucho --help
./cartucho grabar --help
```

Cada operación carga automáticamente el diseño del grabador en SRAM. No es necesario usar el cargador genérico manualmente. Cuando no hay ninguna operación NOR pendiente, se puede seleccionar el arranque MSPI desde la Flash externa mediante `./micro/fpga restaurar`. Esta acción es independiente del contenido de esa memoria; no instala ni descarga ningún diseño.

### Secuencia automática

```mermaid
flowchart TD
    A[Validar argumentos y archivo] --> B[Preparar bitstream con Make]
    B --> C[Configurar SRAM por USB y SSPI]
    C --> D[Identificar NOR y validar estado]
    D --> E{Operación}
    E -->|Guardar| F[Leer región solicitada y guardar archivo]
    E -->|Grabar| G[Borrar sectores necesarios]
    E -->|Borrar| H[Borrar los 135 sectores]
    G --> I[Programar páginas útiles]
    I --> J[Una lectura final de la región]
    H --> J
    J --> K{Comparación exacta}
    K -->|Igual| L[OK, tiempos y SHA256]
    K -->|Diferente| M[Error, diferencias y bancos afectados]
```

## 3. Arquitectura y protocolo

```mermaid
flowchart LR
    PC[Aplicación Python] <-->|USB CDC, CRC16| MCU[CH32V203]
    MCU -->|SSPI: carga de SRAM| FPGA[FPGA Gowin]
    MCU <-->|SPI modo 0, C9/93| FPGA
    FPGA <-->|A 16 bits, D 8 bits, RD y WR| CART[MBC5 y NOR 8 MiB]
```

El MCU recibe tramas USB de hasta 4100 bytes de contenido (4096 bytes de datos más cuatro de cabecera de aplicación). No almacena la ROM ni el bitstream completo. El perfil `cartucho` agrupa las operaciones repetitivas de SPI dentro del MCU; el núcleo USB/SSPI/SPI puede reutilizarse con otros diseños FPGA compatibles. El protocolo USB completo y las conexiones del MCU se documentan en [micro/README.md](micro/README.md).

### Protocolo SPI de aplicación

El primer byte de respuesta es `00`; en los comandos reconocidos, el segundo es `C9`. Las direcciones, bancos y tamaños del protocolo SPI se transmiten primero por el byte alto. Las transacciones conservan CS bajo mientras se reciben argumentos y respuestas.

| Comando | Solicitud (hexadecimal) | Función |
|---|---|---|
| 42 | `42 BH BL 00` | Seleccionar banco de 0 a 511. |
| 53 | `53 00 00 00 00` | Consultar banco confirmado por la FPGA. |
| 54 | `54 AH AL NH NL ...` | Leer hasta 4096 bytes; ACK, polling, cabecera y datos. |
| 49 | `49 STEP 00` | Ejecutar un paso de identificación NOR (0–7). |
| 4A | `4A 00 00 00` | Consultar finalización y paso de identificación. |
| 57 | `57 KIND AH AL 00 00` | Tipo 0: borrar sector; tipo 2: cerrar operación. |
| 58 | `58 00 00 00` | Firma 91 y estado del bus (busy, modify_pending, mapper_locked). |
| 59 | `59 BH BL AH AL [32 datos] CRC_H CRC_L 00 ...` | Programar página alineada; CRC16 y polling bajo el mismo CS. |
| 5A | `5A 00 00 00` | Firma de capacidad 93 y estado de programación. |

`BH/BL` son los bytes del banco, `AH/AL` la dirección del bus y `NH/NL` la cantidad de lectura. `A5` representa aceptación o finalización según la fase; `01` ocupado. En programación, `E1/E2/E3` indican fallo NOR DQ5/DQ1/timeout cuando se consulta el resultado, y `E4` una operación pendiente. Un rechazo de argumentos puede devolver `E1` en la fase de aceptación. La firma y los códigos de estado son comprobaciones del protocolo, no una lectura de verificación del contenido.

### Geometría y direccionamiento

```text
Dirección física de 23 bits = banco de 9 bits + offset de 14 bits
Banco 0:         0000–3FFF (ventana fija)
Bancos 1–511:    4000–7FFF (ventana conmutable)
000000–00FFFF:  8 sectores × 8192 bytes
010000–7FFFFF:  127 sectores × 65536 bytes
```

El banco se selecciona escribiendo sus ocho bits bajos en `0x2000` y el noveno bit en `0x3000`. La caché del banco se invalida durante los ciclos de identificación. No se cruza el límite de una ventana en una solicitud de lectura o programación.

## 4. Diseño FPGA

### Construcción

`fpga/Makefile` contiene las dependencias de tres etapas. `make -C fpga` ejecuta las que correspondan: Yosys genera `cart_top_synth.json`; nextpnr ubica y enruta según el CST/SDC y genera `cart_top_pnr.json`; Gowin Pack crea `cart_top.fs` con `--sspi_as_gpio`. El archivo final se publica después de completar el empaquetado. `make -C fpga clean` elimina solo `fpga/build/`.

`constraints/cart.cst` asigna pines de 3,3 V; `cart.sdc` exige 25 ns de periodo (40 MHz). Las temporizaciones del bus dependen de ese reloj. No se debe aumentar la frecuencia basándose únicamente en la frecuencia máxima interna que reporte nextpnr.

| Grupo | Señales y pines FPGA |
|---|---|
| Reloj | clk 11 |
| SPI | SCLK 15, MOSI 90, MISO 88, CS_N 87 |
| Control | CLK 60, WR_N 61, RD_N 62, CS_N 63, CTRL_OE 48, DATA_DIR 59 |
| A0–A15 | 64, 65, 66, 67, 68, 69, 70, 71, 72, 76, 78, 79, 80, 82, 83, 84 |
| D0–D7 | 45, 44, 43, 42, 41, 40, 39, 38 |

### Módulos Verilog

```mermaid
flowchart TD
    T[cart_top: decodificador y puertos]
    T --> S[cart_spi: transporte]
    T --> B[cart_bus: FSM física]
    T --> R[cart_reader: RAM de lectura]
    B --> M[cart_mapper: tabla de identificación]
    B --> N[flash_sequence: tabla NOR]
    B -->|sample_valid, sample_index, datos| R
    R -->|read_data| T
    B <-->|direcciones, datos, control| C[Cartucho]
```

| Archivo en `fpga/rtl/` | Función |
|---|---|
| `cart_top.v` | Decodifica comandos, valida rangos y CRC de páginas, coordina lectura y programación, conecta módulos. |
| `cart_spi.v` | Esclavo modo 0, MSB primero. Sincroniza SCLK/MOSI/CS_N con clk, detecta flancos, ensambla y transmite bytes. |
| `cart_bus.v` | Máquina de 16 estados; selecciona banco, ejecuta ciclos físicos y supervisa programación NOR. |
| `cart_reader.v` | RAM síncrona 4096 × 8, inferida como BSRAM; almacena un bloque leído y lo entrega al TOP. |
| `cart_mapper.v` | Tabla combinacional de identificación CFI, Autoselect y reset. La selección MBC5 se implementa en cart_bus. |
| `flash_sequence.v` | Tabla combinacional de borrado, programación mediante búfer y liberación del mapper. |

El TOP mantiene `cart_clk=0` y `cart_cs_n=1` durante el acceso ROM. El puerto de datos es bidireccional; la FPGA conduce los datos únicamente durante escritura y queda en alta impedancia durante lectura. El transceptor usa DATA_DIR=1 para lectura y 0 para escritura. Los pulsos `start*` duran un ciclo. Una transacción SPI puede finalizar sin cancelar una operación NOR ya aceptada.

La máquina de estados física puede entenderse por grupos (diagrama simplificado, las transiciones exactas están comentadas en `cart_bus.v`):

```mermaid
flowchart TD
    IDLE -->|Lectura| SETUP --> ACCESS --> HOLD
    HOLD -->|Más bytes| SETUP
    HOLD -->|Fin| IDLE
    IDLE -->|Escritura| TURN --> WSET --> WACCESS --> WHOLD
    IDLE -->|Secuencia NOR| MOD_FIRST --> TURN
    WHOLD -->|Más comandos NOR| MOD_NEXT --> WSET
    WHOLD -->|Fin de secuencia| RELEASE --> RETURN
    RETURN -->|Ciclo terminado| IDLE
    RETURN -->|Programación pendiente| PSET --> PACCESS --> PHOLD --> PDECIDE
    PDECIDE -->|Ocupado| PSET
    PDECIDE -->|DQ7 correcto| MOD_FIRST
    PDECIDE -->|Fallo enclavado| IDLE
```

Los contadores de 1 y 15 se decrementan hasta cero inclusive: 2 y 16 ciclos, equivalentes a 50 ns y 400 ns. La lectura utiliza SETUP/ACCESS/HOLD (20 ciclos nominales por byte). En las secuencias NOR se reutiliza el modo de escritura para no cambiar la dirección del bus con cada byte. `last` de una tabla indica que se ha enviado el último ciclo, no que la memoria haya terminado su operación interna.

En la programación, `page_payload` recibe una página completa de 32 bytes y `active_page` conserva una copia estable mientras la FSM la desplaza hacia el bus. No son búferes alternados ni existe programación de páginas en paralelo. La RAM de lectura es independiente de estos registros. No se han modificado los tiempos eléctricos validados ni se ha incorporado Chip Erase.

## 5. Aplicación Python

| Archivo | Responsabilidad |
|---|---|
| `cartucho` (raíz) | Ejecuta `pc/cartucho.py` sin depender del directorio de trabajo. |
| `pc/cartucho.py` | CLI, resolución de archivos, Make, carga de FPGA, gestión de operación y verificación final. |
| `pc/cart_bus.py` | Cliente USB/SPI, caché de banco y lectura física por bloques. |
| `pc/flash_id.py` | Identificación CFI y Autoselect, validación de geometría, reset y regreso a modo lectura. |
| `pc/flash_write.py` | Mapa de sectores, comandos de borrado, polling y programación por lotes. |
| `pc/imagen.py` | Carga y guardado de binarios e Intel HEX. |

El transporte USB (`micro/pc/protocolo.py`) y el cargador (`micro/pc/fpga_config.py`) se reutilizan sin duplicarlos. `flash_id.py` reconoce una posible variante con D0/D1 intercambiados, pero `flash_write.py` exige el dispositivo x8 normal y la geometría exacta descrita arriba. La identificación incluye una pequeña muestra de modo lectura antes y después de CFI: no es una verificación del contenido escrito.

### Eficiencia de programación

1. Borrar todos los sectores de destino, esperar DQ7/DQ5 en cada sector y cerrar la operación.
2. Dividir la imagen en lotes de 4 KiB y omitir los lotes totalmente FF. Recortar los extremos FF a páginas completas.
3. En el MCU, dividir cada lote útil en páginas de 32 bytes, omitir las páginas internas totalmente FF y consultar el estado NOR localmente mientras CS permanece bajo.
4. Una vez que finalicen todas las operaciones de programación, leer la región completa una sola vez y compararla byte por byte, incluyendo el relleno FF.

El flujo no usa doble búfer, respaldo obligatorio, reintentos automáticos ni blank check por sector. En `borrar`, no se envía ninguna página de programación y la comparación final abarca toda la memoria.

## 6. Integridad y recuperación

| Mecanismo | Propósito |
|---|---|
| CRC16 USB | Protege comando, secuencia, longitud y contenido de cada trama. |
| CRC32 del bitstream | Comprueba los bytes de configuración recibidos por el MCU y, junto a longitud y DONE, permite confirmar la carga. |
| CRC16 de página SPI | Protege banco, dirección y 32 bytes antes de iniciar programación. |
| DQ7/DQ5/DQ1, ACK, timeout | Determinan disponibilidad y finalización de operaciones NOR o errores. |
| Comparación final y SHA256 | Verifica la región completa una sola vez después de borrar/programar. |

La comparación final es exacta, no solo un hash. Se imprimen hasta 16 diferencias, su número total y los bancos afectados. Si la verificación falla tras finalizar todas las operaciones NOR, se puede repetir el mismo comando; se borrará la región de nuevo.

Si se interrumpe la comunicación durante el borrado o la escritura, el archivo local `.operacion_nor_pendiente` conserva la advertencia de que el estado físico puede ser incierto. No lo borres manualmente ni utilices el cargador genérico para reconfigurar una FPGA cuyo bus pueda estar ocupado. El timeout del borrado es de 120 s por sector; si la memoria no termina, inspecciona el hardware. Solo cuando sea seguro apagar y encender y se haya recuperado el dispositivo, ejecuta:

```bash
./cartucho --recuperado grabar ejemplo.bin
```

`--recuperado` es una confirmación del usuario, no una prueba automática de que la NOR ya está libre. No garantiza recuperación de una operación que haya fallado físicamente. Los errores devuelven un código de salida distinto de cero.

## 7. Resultados y alcance

Mediciones físicas del diseño funcional que sirve de base a este código comentado (no son resultados de una nueva síntesis):

| Operación medida | Resultado |
|---|---|
| Programar 8 MiB con marcas de dirección | 78,426 s; 104,46 KiB/s |
| Borrar 135 sectores (escritura integral) | 55,314 s |
| Verificación integral | 35,651 s; 8.388.608 bytes iguales |
| Tiempo total de la escritura integral | 170,185 s (incluye preparación) |
| Grabar ejemplo 64 KiB | Borrado 0,569 s, programa 0,595 s, verificación 0,278 s |
| Guardar 8 MiB | 35,653 s de lectura; 39,918 s total |
| Borrar 8 MiB | 52,150 s de borrado; 36,763 s de verificación; 93,167 s total |
| Última síntesis física validada | 1258 LUT4, 925 DFF, 218 ALU, 2 BSRAM, PASS a 40 MHz |

Los tres comandos principales funcionaron en el hardware de referencia; la verificación integral de 8 MiB con direcciones marcadas incluyó el banco 511. El borrado completo produjo el SHA256 de 8 MiB de FF. La revisión documental posterior conserva el código operativo, pero no se ha vuelto a compilar ni medido físicamente en esta entrega. Los resultados no certifican compatibilidad con cualquier cartucho ni el arranque de todos los juegos.

## 8. Estructura y referencias

```text
FPGBC_grabador/
├── cartucho
├── README.md
├── .gitignore
├── fpga/
│   ├── Makefile
│   ├── constraints/       # CST y SDC
│   └── rtl/               # Seis módulos Verilog
├── micro/                 # Cargador genérico y aceleración opcional
│   ├── README.md
│   ├── build.sh
│   ├── cargar.sh
│   ├── fpga
│   ├── main.c
│   ├── pc/
│   ├── usb/
│   └── src/cartucho/
├── pc/                    # Aplicación del grabador
└── roms/
    ├── README.md
    └── ejemplo.bin
```

`build/`, `__pycache__/`, volcados del usuario y el estado de recuperación son archivos locales generados; no forman parte de la distribución de fuentes. No se incluye ningún firmware comercial ni se necesita importar uno para compilar el proyecto. El hardware y el diseño que pudiera residir previamente en la Flash de arranque no son parte del código distribuido.

Referencias técnicas conservadas por atribución: Gowin TN652 (SSPI), documentación S29GL-N (secuencias NOR, tabla 10.3), TinyUSB (avisos MIT en los archivos correspondientes) y `HDR/Burnmaster-Firmware/CartReaderApp/GB.c` (referencia de comportamiento para identificación y bloqueo del mapper). Se conservan las atribuciones de terceros; no se ha auditado exhaustivamente la licencia de todas las dependencias. Antes de distribuir públicamente, verificar las licencias aplicables. No se ha publicado el repositorio en ningún servicio externo.
