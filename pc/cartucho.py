#!/usr/bin/env python3
"""Grabador USB para el cartucho EverSave MBC5 de 8 MiB."""
import argparse
from datetime import datetime
import hashlib
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

# Resolver las rutas desde el repositorio, sin depender del directorio de ejecución.
ROOT = Path(__file__).resolve().parents[1]
ROMS = ROOT / 'roms'
# El cargador genérico es independiente del código de cartuchos.
sys.path.insert(0, str(ROOT / 'micro' / 'pc'))
from fpga_config import read_fs, upload
from protocolo import ErrorProtocolo
from cart_bus import Cartucho, BANK_SIZE
from flash_write import CAPACITY, connect_flash, erase_limit, erase, program
import imagen

# Solo aparece si una operación destructiva fue interrumpida o quedó incierta.
PENDING = ROOT / '.operacion_nor_pendiente'


# Distinguir una comparación final fallida de una operación NOR aún incierta.
class VerificationError(Exception):
    pass


# Make comprueba las dependencias; cargar el entorno OSS CAD solo si se necesita compilar.
def ensure_bitstream():
    project = ROOT / 'fpga'
    bitstream = project / 'build' / 'cart_top.fs'
    make = ['make', '--no-print-directory', '-C', str(project), 'all']
    if subprocess.run(make + ['-q']).returncode != 0:
        print('Compilando diseño de grabador (solo si falta o cambió)...', flush=True)
        # Usar las herramientas disponibles en PATH antes de buscar el entorno configurado.
        if all(shutil.which(t) for t in ('yosys', 'nextpnr-himbaechel', 'gowin_pack')):
            subprocess.run(make, check=True)
        else:
            default = Path.home() / 'gitPackages/digital-logic-design-tools/oss-cad-suite-2026-07-24/environment'
            env = Path(os.environ.get('OSS_CAD_ENV', str(default))).expanduser()
            if not env.is_file():
                raise ValueError('Activa OSS CAD Suite o define OSS_CAD_ENV con la ruta de su archivo environment')
            subprocess.run(['bash', '-c', 'source "$1" && shift && exec "$@"', 'oss-cad', str(env), *make], check=True)
    return read_fs(bitstream)


# Buscar primero la ruta indicada y después roms/; no adivinar entre nombres ambiguos.
def input_file(name):
    path = Path(name).expanduser()
    for candidate in (path, ROMS / path):
        if candidate.is_file():
            return candidate
    if not path.suffix:
        found = {p.resolve() for directory in (path.parent, (ROMS / path).parent)
                 if directory.is_dir() for p in directory.iterdir()
                 if p.is_file() and p.stem == path.name and p.suffix.lower() in imagen.FORMATS}
        if len(found) == 1:
            return found.pop()
        if found:
            raise ValueError('nombre ambiguo; indica la extensión del archivo')
    raise ValueError(f'archivo no encontrado: {name}; colócalo en {ROMS}')


# Los nombres simples se guardan en roms/; nunca sobrescribir un archivo existente.
def output_file(name):
    path = Path(name).expanduser()
    if path.parent == Path('.') and not path.is_absolute():
        path = ROMS / path
    if not path.suffix:
        path = path.with_suffix('.bin')
    if path.suffix.lower() not in imagen.FORMATS:
        raise ValueError('extensión de salida no admitida')
    if path.exists() or not path.parent.is_dir():
        raise ValueError(f'salida existente o directorio inexistente: {path}')
    return path


# Leer una vez toda la región borrada y comparar bytes, no únicamente los hashes.
def verify(cart, expected):
    print(f'Única verificación final: {len(expected)} bytes...', flush=True)
    start = time.monotonic()
    actual = cart.read_image(len(expected), progress=True)
    if len(actual) != len(expected):
        raise VerificationError('lectura final incompleta')
    elapsed = time.monotonic() - start
    print(f'Verificación: {elapsed:.3f} s; SHA256={hashlib.sha256(actual).hexdigest()}', flush=True)
    # Contabilizar todas las diferencias, mostrando solo las primeras 16 para diagnóstico.
    if actual != expected:
        count = 0
        banks = set()
        for off, (read, wanted) in enumerate(zip(actual, expected)):
            if read != wanted:
                if count < 16:
                    print(f'0x{off:06X}: leído {read:02X}, esperado {wanted:02X}')
                count += 1
                banks.add(off // BANK_SIZE)
        print('SHA256 esperado: ' + hashlib.sha256(expected).hexdigest())
        raise VerificationError(f'{count} bytes diferentes; bancos afectados: {sorted(banks)}')
    print(f'OK: {len(expected)} bytes coinciden exactamente.', flush=True)
    return actual


def run_write(cart, data=None, whole=False):
    """data=None borra toda la Flash; no hay lecturas de contenido intermedias."""
    # Identificar y validar la NOR antes de realizar cualquier borrado.
    writer = connect_flash(cart, writing=True)
    # Alinear al final del sector físico y considerar FF el espacio sobrante.
    limit = CAPACITY if whole or data is None else erase_limit(len(data))
    expected = b'\xff' * limit if data is None else data.ljust(limit, b'\xff')
    if data is not None:
        print(f'Archivo: {len(data)} bytes; región borrada/verificada: {limit} bytes.', flush=True)
        if limit < CAPACITY:
            print(f'Resto de la Flash (0x{limit:06X} en adelante): sin modificar.', flush=True)
    # La marca persiste únicamente si no se confirmó la terminación de todas las operaciones NOR.
    with PENDING.open('x', encoding='utf-8') as marker:
        marker.write('Operación NOR no confirmada. Esperar fin, apagar/encender, usar --recuperado.\n')
        marker.flush()
        os.fsync(marker.fileno())
    total = t = time.monotonic()
    # Terminar todos los borrados antes de enviar los datos; sin blank check por sector.
    erase(writer, limit)
    print(f'Borrado: {time.monotonic()-t:.3f} s', flush=True)
    # El modo borrar no envía páginas de programación.
    if data is not None:
        t = time.monotonic()
        sent = program(writer, expected)
        elapsed = time.monotonic()-t
        print(f'Programación: {sent} bytes enviados en {elapsed:.3f} s; {sent/1024/max(elapsed,1e-9):.2f} KiB/s (lotes útiles)', flush=True)
    # Todos los comandos NOR terminaron. Es seguro repetir desde cero si la comparación falla.
    PENDING.unlink()
    verify(cart, expected)
    print(f'Tiempo borrado/programación/verificación: {time.monotonic()-total:.3f} s', flush=True)


# Aceptar cantidades de bytes en decimal o con prefijo 0x.
def size_arg(text):
    try:
        size = int(text, 0)
    except ValueError as exc:
        raise argparse.ArgumentTypeError('tamaño entero en bytes, decimal o 0xHEX') from exc
    if not 1 <= size <= CAPACITY:
        raise argparse.ArgumentTypeError('tamaño fuera de 1..8388608')
    return size


def main(argv=None):
    # La interfaz pública solo ofrece grabar, guardar y borrar (limpiar).
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('-p', '--puerto', default='/dev/ttyACM0')
    parser.add_argument('--recuperado', action='store_true', help='solo tras esperar el fin NOR y apagar/encender si hubo interrupción')
    sub = parser.add_subparsers(dest='cmd', required=True)
    write = sub.add_parser('grabar', help='borrar lo necesario, grabar un archivo y verificar una vez')
    write.add_argument('archivo', help='ruta o nombre dentro de roms/')
    write.add_argument('--todo', action='store_true', help='borrar también el resto de los 8 MiB y verificar toda la Flash')
    read = sub.add_parser('guardar', help='guardar el contenido físico del cartucho')
    read.add_argument('archivo', nargs='?', default=None, help='archivo de salida; sin nombre usa fecha/hora dentro de roms/')
    read.add_argument('--tamano', type=size_arg, default=CAPACITY, help='bytes desde cero; por defecto 8388608')
    sub.add_parser('borrar', aliases=['limpiar'], help='borrar y verificar los 8 MiB completos')
    args = parser.parse_args(argv)
    start = time.monotonic()
    try:
        # Validar los archivos antes de abrir el puerto o modificar hardware.
        data = imagen.load(input_file(args.archivo)) if args.cmd == 'grabar' else None
        output = output_file(args.archivo or datetime.now().strftime('cartucho_%Y%m%d_%H%M%S.bin')) if args.cmd == 'guardar' else None
        if PENDING.exists() and not args.recuperado:
            raise ErrorProtocolo('hay una operación NOR anterior no confirmada; no reconfigurar antes de recuperarla')
        import serial
        bitstream = ensure_bitstream()
        # Evitar que otro cliente local utilice simultáneamente este puerto CDC.
        with serial.Serial(args.puerto, 115200, timeout=1, write_timeout=3, exclusive=True) as ser:
            if PENDING.exists():
                if not args.recuperado:
                    raise ErrorProtocolo('operación NOR anterior no confirmada')
                PENDING.unlink()
            ser.reset_input_buffer()
            # Un solo diseño de aplicación, cargado automáticamente a SRAM en cada ejecución.
            upload(ser, bitstream)
            cart = Cartucho(ser)
            # Guardar es una lectura independiente; no modifica el contenido NOR.
            if args.cmd == 'guardar':
                connect_flash(cart)
                t = time.monotonic()
                saved = cart.read_image(args.tamano, progress=True)
                imagen.save(output, saved)
                print(f'Guardado: {output}; {len(saved)} bytes; {time.monotonic()-t:.3f} s')
                print('SHA256: ' + hashlib.sha256(saved).hexdigest())
            else:
                run_write(cart, data, whole=args.cmd != 'grabar' or args.todo)
        print(f'Tiempo total: {time.monotonic()-start:.3f} s')
        return 0
    # Si todas las operaciones NOR terminaron, es posible repetir la escritura desde cero.
    except VerificationError as exc:
        print(f'FALLO DE VERIFICACIÓN: {exc}\nPuedes repetir el mismo comando: se borrará de nuevo la región.', file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print('\nOperación interrumpida.', file=sys.stderr)
        code = 130
    except (ImportError, OSError, ValueError, ErrorProtocolo, subprocess.CalledProcessError) as exc:
        print(f'ERROR: {exc}', file=sys.stderr)
        code = 1
    # Ante una interrupción incierta, conservar la marca y exigir recuperación explícita.
    if PENDING.exists():
        print('NOR posiblemente activa: no reintentes ni reconfigures ahora. Espera su finalización (hasta 120 s para un sector; si persiste, comprueba el hardware), apaga/enciende y repite con --recuperado antes del comando.', file=sys.stderr)
    else:
        print('Corrige el error y repite el comando. No se inicia ningún reintento automático.', file=sys.stderr)
    return code


if __name__ == '__main__':
    sys.exit(main())
