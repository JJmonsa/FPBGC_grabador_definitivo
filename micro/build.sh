#!/usr/bin/env bash
# TinyUSB CDC-only. Compilar en una copia temporal; no sobrescribir el ejemplo externo.
set -euo pipefail
# Resolver las rutas respecto al script, no al directorio actual.
AQUI="$(cd "$(dirname "$0")" && pwd)"
# Seleccionar el perfil que se compilará. Sin argumento se incluye el acelerador.
PROFILE=${1:-cartucho}
case "$PROFILE" in
  cartucho) ACCEL=1; OUTPUT=firmware.bin ;;
  generico) ACCEL=0; OUTPUT=firmware-generico.bin ;;
  *) echo 'Uso: ./build.sh [cartucho|generico]' >&2; exit 2 ;;
esac
[ "$#" -le 1 ] || { echo 'Uso: ./build.sh [cartucho|generico]' >&2; exit 2; }
# Dependencias externas. Las variables de entorno permiten cambiar sus rutas.
TINYUSB=${TINYUSB:-$HOME/tinyusb}
RISCV_BIN=${RISCV_BIN:-$HOME/Digital2/toolchain/bin}
[ -d "$TINYUSB" ] || { echo "No encuentro TinyUSB: $TINYUSB"; exit 1; }
TINYUSB="$(cd "$TINYUSB" && pwd)"
EJ="$TINYUSB/examples/device/cdc_msc"
export PATH="$RISCV_BIN:$PATH"
# Invalidar el binario anterior del perfil para no cargarlo si falla la compilación.
mkdir -p "$AQUI/build"
rm -f -- "$AQUI/build/$OUTPUT"
command -v riscv32-unknown-elf-gcc >/dev/null || { echo "Falta compilador: $RISCV_BIN"; exit 1; }
[ -f "$EJ/Makefile" ] && [ -f "$EJ/src/main.c" ] || { echo "No encuentro el ejemplo TinyUSB: $EJ"; exit 1; }
# Misma profundidad en el árbol TinyUSB: conserva includes/rutas relativas de Make.
# El directorio temporal se crea vacío antes de copiar las fuentes.
WORK=$(mktemp -d "$TINYUSB/examples/device/fpgbc_build_XXXXXX")
trap 'rm -rf -- "$WORK"' EXIT
# Copia el árbol del ejemplo, excepto resultados anteriores; no toca su fuente.
tar -C "$EJ" --exclude='./_build' --exclude='./.git' -cf - . | tar -C "$WORK" -xf -
# Instalar nuestras fuentes en la copia temporal del ejemplo, sin modificar TinyUSB original.
rm -rf -- "$WORK/src/src"
mkdir -p "$WORK/src/src"
cp "$AQUI/main.c" "$WORK/src/main.c"
cp "$AQUI/usb/"*.h "$AQUI/usb/"*.c "$WORK/src/"
cp "$AQUI/src/"*.inc "$AQUI/src/"*.h "$WORK/src/src/"
if [ "$ACCEL" -eq 1 ]; then
  cp -a "$AQUI/src/cartucho" "$WORK/src/src/cartucho"
fi
# Generar la selección de perfil que verá el preprocesador de C.
printf '#define FPGBC_CART_ACCEL %s\n' "$ACCEL" > "$WORK/src/src/profile.h"
# Compilar con la placa CH32V203 y guardar la salida de Make en un registro.
cd "$WORK"
if ! make BOARD=ch32v203c_r0_1v0 PORT=1 CROSS_COMPILE=riscv32-unknown-elf- PROJECT=cdc_msc all 2>&1 | tee "$AQUI/build/build-$PROFILE.log"; then
  echo "Compilación fallida: $AQUI/build/build-$PROFILE.log"; exit 1
fi
# Algunas revisiones de TinyUSB derivan PROJECT del nombre del directorio.
mapfile -t BINS < <(find _build/ch32v203c_r0_1v0 -maxdepth 1 -type f -name '*.bin')
[ "${#BINS[@]}" -eq 1 ] && [ -s "${BINS[0]}" ] || { echo 'No se generó un único binario'; exit 1; }
BIN=${BINS[0]}
# Limitar el tamaño de la imagen binaria a 64 KiB; no mide el consumo de RAM.
SIZE=$(stat -c %s "$BIN")
[ "$SIZE" -le 65536 ] || { echo 'Binario superior a 64 KiB'; exit 1; }
# Revisar los símbolos del ejecutable para detectar componentes MSC del ejemplo.
ELF="${BIN%.bin}.elf"
riscv32-unknown-elf-nm -S --size-sort --radix=d "$ELF" > "$AQUI/build/symbols-$PROFILE.txt"
if grep -E ' (msc_disk|_mscd_[[:alnum:]_]*|mscd_[[:alnum:]_]*|tud_msc_[[:alnum:]_]*)(\.[[:alnum:]_]+)*$' "$AQUI/build/symbols-$PROFILE.txt"; then
  echo 'ERROR: quedan símbolos MSC; no se publica binario.'; exit 1
fi
# Conservar el ELF y binario de cada perfil, independientemente de la dependencia TinyUSB.
cp "$ELF" "$AQUI/build/${OUTPUT%.bin}.elf"
cp "$BIN" "$AQUI/build/$OUTPUT"
echo "OK: $AQUI/build/$OUTPUT ($SIZE bytes), perfil $PROFILE, CDC-only"
