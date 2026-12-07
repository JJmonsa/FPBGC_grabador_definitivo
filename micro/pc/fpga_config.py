#!/usr/bin/env python3
"""Configurar la SRAM de la FPGA por USB/SSPI; nunca escribir la Flash externa."""
import argparse
import struct
import sys
import zlib
from pathlib import Path
from protocolo import transaccion, ErrorProtocolo, MAX_BLOQUE, VERSION

# Comandos de estado y arranque MSPI desde Flash externa; no requieren un bitstream.
def execute(ser, cmd):
    op, size = {'status': (0x10, 2), 'boot': (0x12, 1)}[cmd]
    _, data = transaccion(ser, op, 1, esperado=(op+0x80,), timeout=3)
    if len(data) != size:
        raise ErrorProtocolo('longitud de respuesta incorrecta')
    if cmd == 'status':
        print(f'Protocolo v{data[0]}; estado={data[1]} (0: reposo, 1: carga, 2: diseño listo)')
        return int(data[0] != VERSION)
    print('MSPI: DONE confirmado; comprobar el diseño cargado.' if not data[0] else 'MSPI: timeout DONE')
    return int(data[0] != 0)


def read_fs(path):
    """Convertir texto .fs a bytes MSB-first, conservando cabecera y pie."""
    # Leer el archivo .fs textual y convertir sus grupos de bits en bytes MSB primero.
    result = bytearray()
    with Path(path).open(encoding='ascii') as source:
        for number, line in enumerate(source, 1):
            # Ignorar comentarios y líneas vacías, sin descartar bytes de la cabecera o el pie.
            line = line.split('//', 1)[0].strip()
            if not line:
                continue
            if len(line) % 8 or any(c not in '01' for c in line):
                raise ValueError(f'.fs: línea {number} no es una secuencia de bytes binarios')
            if len(result) + len(line)//8 > 2097152:
                raise ValueError('bitstream supera 2 MiB')
            result.extend(int(line, 2).to_bytes(len(line)//8, 'big'))
    if not result or len(result) > 2097152:
        raise ValueError('tamaño de bitstream fuera del límite de 2 MiB')
    return bytes(result)


# Transferir el diseño a SRAM mediante el protocolo USB v7, en bloques confirmados.
def upload(ser, data, block=MAX_BLOQUE):
    if not 1 <= block <= MAX_BLOQUE or not 0 < len(data) <= 2097152:
        raise ValueError('tamaño o bloque inválido')
    def request(op, seq, payload=b''):
        return transaccion(ser, op, seq, payload, esperado=(op+0x80,), timeout=15)[1]
    # Comprobar compatibilidad antes de iniciar la configuración.
    version = request(0x10, 0)
    if len(version)!=2 or version[0]!=VERSION:
        raise ErrorProtocolo(f'se necesita firmware SSPI v{VERSION}')
    # CRC32 global de los bytes del bitstream, distinto del CRC16 de cada trama USB.
    checksum = zlib.crc32(data)
    print(f'Bitstream: {len(data)} bytes; CRC32=0x{checksum:08X}', flush=True)
    try:
        # BEGIN declara longitud y CRC32; la respuesta debe confirmar offset cero.
        if request(0x14, 1, struct.pack('<II', len(data), checksum)) != bytes(4):
            raise ErrorProtocolo('BEGIN no confirmó offset cero')
        seq = 2
        # DATA lleva offset little-endian y hasta 4096 bytes; confirmar el siguiente offset.
        for off in range(0, len(data), block):
            chunk = data[off:off+block]
            end = off+len(chunk)
            response = request(0x15, seq, struct.pack('<I', off)+chunk)
            if response != struct.pack('<I', end):
                raise ErrorProtocolo(f'offset no confirmado: {end}')
            seq = (seq+1)&255
            if off//block % 32 == 0 or end == len(data):
                print(f'\r{end}/{len(data)} bytes ({end/len(data):.1%})', end='', flush=True)
        print()
        # END confirma DONE y la longitud recibida; no modifica la Flash externa.
        response = request(0x16, seq)
        if len(response)!=5:
            raise ErrorProtocolo('respuesta END inválida')
        result, count = struct.unpack('<BI', response)
        if result or count != len(data):
            raise ErrorProtocolo('DONE o cantidad de bytes incorrectos')
        print('SRAM: DONE=1; CRC32 y longitud confirmados.')
        return 0
    # No continuar desde una posición incierta tras un fallo o interrupción.
    except (Exception, KeyboardInterrupt):
        print('\nTransferencia interrumpida. No reanudar: ejecutar restaurar y repetir desde cero.', file=sys.stderr)
        raise


# Interfaz autónoma del cargador: cargar, consultar estado y restaurar.
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('comando', choices=('cargar', 'estado', 'restaurar'), help='cargar .fs en SRAM; estado; restaurar arranque MSPI desde Flash externa')
    parser.add_argument('archivo', nargs='?')
    parser.add_argument('-p', '--puerto', default='/dev/ttyACM0')
    args = parser.parse_args()
    if args.comando == 'cargar' and not args.archivo:
        parser.error('cargar requiere un archivo .fs')
    if args.comando != 'cargar' and args.archivo:
        parser.error('solo cargar admite un archivo')
    # Validar el archivo antes de abrir el puerto y comenzar una operación de hardware.
    try:
        data = read_fs(args.archivo) if args.comando == 'cargar' else None
    except (ValueError, OSError) as exc:
        print(f'ERROR: {exc}', file=sys.stderr)
        return 1
    try:
        import serial
    except ImportError:
        print('Instala pyserial: python3 -m pip install pyserial', file=sys.stderr)
        return 1
    try:
        # Abrir CDC de forma exclusiva; 115200 es el ajuste serial, no el reloj físico USB.
        with serial.Serial(args.puerto, 115200, timeout=3, write_timeout=3, exclusive=True) as ser:
            ser.reset_input_buffer()
            if args.comando == 'cargar':
                return upload(ser, data)
            return execute(ser, {'estado':'status', 'restaurar':'boot'}.get(args.comando,args.comando))
    except (serial.SerialException, ErrorProtocolo, OSError, ValueError) as exc:
        print(f'ERROR: {exc}', file=sys.stderr)
        return 1

if __name__ == '__main__':
    sys.exit(main())
