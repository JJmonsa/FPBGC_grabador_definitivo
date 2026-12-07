# Imágenes de cartucho

Directorio para archivos de entrada y salida. Se pueden grabar datos arbitrarios; no se exige una cabecera de Game Boy válida. El límite físico del cartucho compatible es 8 MiB (8.388.608 bytes).

## Archivo de ejemplo

`ejemplo.bin` contiene 65.536 bytes del patrón sintético `AA BB CC DD EE` repetido de forma continua, sin reiniciar el patrón entre bancos o páginas. No contiene una ROM de juego, firmware ni información extraída de un cartucho.

```text
000000: AA BB CC DD EE AA BB CC DD EE AA BB CC DD EE AA
000010: BB CC DD EE AA BB CC DD EE AA BB CC DD EE AA BB
000020: CC DD EE AA BB CC DD EE AA BB CC DD EE AA BB CC
```

SHA256: `dba0e0fe04339c4f2ce8d63545daa93076d51f665d043881b3487ae7561338e4`.

## Formatos admitidos

| Extensión | Al grabar | Al guardar |
|---|---|---|
| `.gb`, `.gbc`, `.bin` | Bytes crudos desde dirección física cero | Bytes crudos sin modificaciones |
| `.hex` | Intel HEX o texto hexadecimal simple | Intel HEX |

El texto hexadecimal simple admite pares de dígitos separados por espacios o saltos de línea, o concatenados. No admite prefijos `0x` ni comentarios. Ejemplo: `AA BB CC DD EE`.

Intel HEX utiliza registros `:LLAAAATT[DATOS]CC`, con longitud, dirección, tipo y checksum. Las direcciones son relativas al comienzo de la NOR (000000–7FFFFF); los huecos se rellenan con FF y se conserva hasta el último byte descrito. Se admiten los tipos 00 (datos), 01 (EOF obligatorio), 02 (base de segmento), 04 (base lineal) y 03/05 (dirección de inicio, ignorada al grabar). Se rechazan datos contradictorios superpuestos, checksums incorrectos y direcciones fuera de rango.

Por ejemplo, estos registros describen cinco bytes a partir de cero:

```text
:05000000AABBCCDDEEFF
:00000001FF
```

Al guardar Intel HEX se emiten registros de hasta 32 bytes, base lineal al cambiar de bloque de 64 KiB y EOF. La representación textual puede ocupar más de 8 MiB en el disco sin exceder la capacidad física del cartucho.

## Uso desde la raíz del proyecto

```bash
./cartucho grabar ejemplo.bin
./cartucho grabar ejemplo
./cartucho grabar "mi archivo.gbc"
./cartucho grabar /ruta/archivo.hex --todo
./cartucho guardar copia.bin
./cartucho guardar copia.hex --tamano 0x10000
./cartucho guardar
./cartucho borrar
```

`grabar` borra los sectores necesarios para la imagen y comprueba la región al final. Los bytes que sobren dentro del último sector borrado quedan FF. Con `--todo`, toda la NOR se borra y verifica, aunque la imagen sea pequeña. `guardar` lee 8 MiB por defecto o la cantidad indicada mediante `--tamano` (en bytes, decimal o 0x hexadecimal). Si no se da nombre, se genera un archivo con fecha y hora. Nunca se sobrescribe un archivo existente.

`borrar` (también `limpiar`) elimina toda la NOR ROM y verifica los 8 MiB de FF. No modifica la FRAM de partidas. No se guarda un respaldo automáticamente. Grabar datos arbitrarios no garantiza que sean ejecutables en la consola.

Los archivos del usuario se ignoran en Git. Solo `ejemplo.bin` se incluye en la distribución; los volcados y resultados de uso no forman parte del repositorio de fuentes. Para detalles de instalación, protocolos y recuperación de errores, consulta el [README principal](../README.md).
