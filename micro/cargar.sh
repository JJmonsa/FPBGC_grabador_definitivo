#!/usr/bin/env bash
# Solo programa el CH32V203; nunca la Flash de configuración de la FPGA.
set -euo pipefail
AQUI="$(cd "$(dirname "$0")" && pwd)"
# Seleccionar el binario ya compilado; este script no recompila el firmware.
case "${1:-cartucho}" in
  cartucho) BIN="$AQUI/build/firmware.bin" ;;
  generico) BIN="$AQUI/build/firmware-generico.bin" ;;
  *) echo 'Uso: ./cargar.sh [cartucho|generico]' >&2; exit 2 ;;
esac
# Validar argumentos, existencia del binario y disponibilidad del programador.
[ "$#" -le 1 ] || { echo 'Uso: ./cargar.sh [cartucho|generico]' >&2; exit 2; }
[ -s "$BIN" ] || { echo 'Ejecuta primero ./build.sh con el perfil correspondiente'; exit 1; }
command -v chprog >/dev/null || { echo 'Falta chprog'; exit 1; }
# Detectar el bootloader USB del MCU antes de iniciar una escritura.
if ! lsusb | grep -iE '(4348|1a86):55e0' >/dev/null; then
  echo 'No veo el bootloader 55e0; utiliza el procedimiento BOOT0 habitual.'; exit 1
fi
# Transferir el binario a la memoria interna del CH32V203.
chprog "$BIN"
echo 'Cargado. Suelta BOOT0, desconecta y vuelve a conectar USB.'
