"""Archivos ROM/binarios y HEX. Direcciones relativas al inicio de la Flash."""
import os
import tempfile
from pathlib import Path

# Límite físico de la memoria y extensiones aceptadas por la interfaz.
CAPACITY = 0x800000
FORMATS = {'.gb', '.gbc', '.bin', '.hex'}


def parse_intel_hex(text):
    """Intel HEX: datos, EOF, base de segmento/lineal y metadatos de inicio."""
    # Los huecos de Intel HEX se interpretan como FF; seen detecta solapamientos contradictorios.
    data = bytearray(b'\xff' * CAPACITY)
    seen = bytearray(CAPACITY)
    base = end = 0
    eof = False
    for number, line in enumerate(text.splitlines(), 1):
        line = line.strip()
        if not line:
            continue
        try:
            if eof or not line.startswith(':') or len(line) % 2 != 1:
                raise ValueError('registro inválido o posterior a EOF')
            # Cada registro incluye longitud, dirección, tipo, datos y checksum de ocho bits.
            raw = bytes.fromhex(line[1:])
            if len(raw) < 5 or len(raw) != raw[0] + 5 or sum(raw) & 255:
                raise ValueError('longitud/checksum incorrectos')
            n, addr, kind = raw[0], int.from_bytes(raw[1:3], 'big'), raw[3]
            payload = raw[4:-1]
            # Tipo 00: datos en la dirección relativa a la base de segmento o lineal.
            if kind == 0:
                start = base + addr
                stop = start + n
                if addr + n > 65536 or not 0 <= start <= stop <= CAPACITY:
                    raise ValueError('dirección fuera de la Flash (0x000000..0x7FFFFF)')
                if any(seen[start:stop]):
                    if any(seen[start+i] and data[start+i] != b for i, b in enumerate(payload)):
                        raise ValueError('registros de datos superpuestos y contradictorios')
                data[start:stop] = payload
                seen[start:stop] = b'\x01' * n
                if n:
                    end = max(end, stop)
            # Tipo 01: fin obligatorio; tipos 02/04: actualizar base; tipos 03/05: metadatos de ejecución.
            elif kind == 1 and n == 0 and addr == 0:
                eof = True
            elif kind in (2, 4) and n == 2 and addr == 0:
                base = int.from_bytes(payload, 'big') << (4 if kind == 2 else 16)
            elif kind in (3, 5) and n == 4 and addr == 0:
                pass  # dirección de ejecución, no es contenido a grabar
            else:
                raise ValueError(f'tipo/longitud de registro no admitidos: {kind:02X}')
        except ValueError as exc:
            raise ValueError(f'Intel HEX, línea {number}: {exc}') from exc
    # No admitir imágenes vacías ni incompletas; conservar hasta el último byte descrito.
    if not eof or not end:
        raise ValueError('Intel HEX vacío o sin registro EOF')
    return bytes(data[:end])


# GB, GBC y BIN son bytes crudos; HEX puede ser Intel HEX o texto hexadecimal.
def load(path):
    path = Path(path)
    ext = path.suffix.lower()
    if ext not in FORMATS:
        raise ValueError('formatos admitidos: .gb, .gbc, .bin y .hex')
    if ext == '.hex':
        text = path.read_text(encoding='utf-8-sig')
        data = parse_intel_hex(text) if text.lstrip().startswith(':') else bytes.fromhex(text)
    else:
        if not 1 <= path.stat().st_size <= CAPACITY:
            raise ValueError('archivo fuera de 1..8 MiB')
        data = path.read_bytes()
    if not 1 <= len(data) <= CAPACITY:
        raise ValueError('imagen vacía o superior a 8 MiB')
    return data


# Construir un registro Intel HEX con checksum de complemento a dos.
def record(address, kind, payload):
    body = bytes([len(payload)]) + address.to_bytes(2, 'big') + bytes([kind]) + payload
    return ':' + (body + bytes([-sum(body) & 255])).hex().upper() + '\n'


def save(path, data):
    """Guardar de forma atómica sin sobrescribir el archivo del usuario."""
    path = Path(path)
    if path.suffix.lower() not in FORMATS:
        raise ValueError('extensión de salida no admitida')
    if path.exists():
        raise ValueError(f'la salida ya existe: {path}')
    if not path.parent.is_dir():
        raise ValueError(f'directorio inexistente: {path.parent}')
    if not 1 <= len(data) <= CAPACITY:
        raise ValueError('imagen de salida fuera de 1..8 MiB')
    # Crear un temporal en el mismo directorio para publicar sin reemplazar el destino.
    fd, tmp = tempfile.mkstemp(prefix='.' + path.name + '.', dir=path.parent)
    try:
        with os.fdopen(fd, 'wb') as f:
            if path.suffix.lower() == '.hex':
                # Emitir registros de 32 bytes y cambiar la base cada 64 KiB.
                for off in range(0, len(data), 32):
                    if off % 65536 == 0:
                        f.write(record(0, 4, (off >> 16).to_bytes(2, 'big')).encode('ascii'))
                    f.write(record(off & 65535, 0, data[off:off+32]).encode('ascii'))
                f.write(record(0, 1, b'').encode('ascii'))
            else:
                f.write(data)
            # Vaciar el búfer y sincronizar el contenido antes de publicar el nombre final.
            f.flush()
            os.fsync(f.fileno())
        os.link(tmp, path)  # publicación atómica, sin reemplazo
    finally:
        os.unlink(tmp)
