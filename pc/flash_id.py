"""Identificación NOR x8, exclusivamente consultas y reset.
Referencia de comportamiento: HDR/Burnmaster-Firmware, CartReaderApp/GB.c.
No contiene operaciones de borrado ni de programación.
"""
import time
from dataclasses import dataclass, field
from protocolo import ErrorProtocolo


# Descripción inmutable obtenida de CFI y Autoselect; se compara con la geometría admitida.
@dataclass(frozen=True)
class FlashInfo:
    swapped: bool
    capacity: int
    regions: tuple
    ids: bytes
    command_set: int
    buffer_bytes: int = field(default=0, compare=False)


# Compensar el intercambio D0/D1 únicamente al interpretar la identificación.
def swap_bits(v):
    return (v & 0xfc) | ((v & 1) << 1) | ((v & 2) >> 1)


# Comprobar que la lógica SPI cargada implementa el protocolo de cartucho.
def flash_spi(cart, tx):
    rx = cart.request(0x05, tx)
    if len(rx) != len(tx) or rx[:2] != b'\x00\xc9':
        raise ErrorProtocolo('se requiere el diseño FPGA C9')
    return rx


# Ejecutar un paso de la tabla cerrada de identificación y esperar su finalización.
def cycle(cart, step):
    if not 0 <= step <= 7:
        raise ValueError('ciclo Flash no autorizado')
    cart.bank = None  # cart_bus invalida selección en cada ciclo Flash
    rx = flash_spi(cart, bytes([0x49, step, 0]))
    if rx[2] != 0xa5:
        raise ErrorProtocolo('ciclo rechazado')
    deadline = time.monotonic() + 1
    while time.monotonic() < deadline:
        rx = flash_spi(cart, b'\x4a\0\0\0')
        if rx[2] == 1:
            continue
        if rx[2:] == bytes([0xa5, step]):
            return
        raise ErrorProtocolo('ciclo no confirmado')
    raise ErrorProtocolo('timeout de ciclo Flash')


# Restablecer el modo de lectura NOR mediante los dos ciclos ya validados.
def reset(cart):
    for _ in range(2):
        cycle(cart, 1)
        time.sleep(0.1)


def identify(cart):
    # Confirmar firma C9 antes de escribir.
    flash_spi(cart, b'\x4a\0\0\0')
    # Muestra breve para distinguir el modo CFI de los datos almacenados y comprobar el retorno a lectura.
    before = cart.read(0, 0x150)
    try:
        cycle(cart, 0)
        cart.select_bank(0)
        reset(cart)
        cycle(cart, 2)
        raw = cart.read(0, 0x80)
        # CFI x8 devuelve los campos duplicados; tomar los bytes de posiciones pares.
        signature = raw[0x20:0x25:2]
        if signature not in (b'QRY', b'RQZ') or raw == before[:0x80]:
            raise ErrorProtocolo(f'CFI x8 no detectado: {signature.hex(" ")}; no continuar a programación')
        swapped = signature == b'RQZ'
        fields = bytes(swap_bits(v) if swapped else v for v in raw[::2])
        # Capacidad y tamaño del búfer se expresan como exponentes de dos en CFI.
        exp = fields[0x27]
        regions = fields[0x2c]
        buffer_exp = int.from_bytes(fields[0x2a:0x2c], 'little')
        buffer_bytes = 1 << buffer_exp if 0 < buffer_exp <= 16 else 0
        if not 14 <= exp <= 23 or not 1 <= regions <= 4:
            raise ErrorProtocolo('geometría CFI fuera de rango')
        # No inferir geometría por el tamaño de la ROM del juego.
        total = 0
        geometry = []
        for i in range(regions):
            off = 0x2d + 4*i
            n = int.from_bytes(fields[off:off+2], 'little') + 1
            size = int.from_bytes(fields[off+2:off+4], 'little') * 256 or 128
            total += n*size
            geometry.append((n, size))
        if total != 1 << exp:
            raise ErrorProtocolo('geometría no coincide con capacidad CFI')
        # Salir de CFI antes de entrar en Autoselect para recuperar los identificadores.
        reset(cart)
        for step in ((6,7,5) if swapped else (3,4,5)):
            cycle(cart, step)
        ids = cart.read(0, 32)
        if ids == before[:32]:
            raise ErrorProtocolo("Autoselect no cambió la respuesta de la ROM")
        ids = bytes(swap_bits(v) if swapped else v for v in ids)
        info = FlashInfo(swapped, 1 << exp, tuple(geometry),
                         bytes(ids[i] for i in (0,2,0x1c,0x1e)),
                         int.from_bytes(fields[0x13:0x15], 'little'), buffer_bytes)
    # Intentar recuperar el modo de lectura incluso si la identificación falla.
    finally:
        reset(cart)
        if cart.read(0, 0x150) != before:
            raise ErrorProtocolo('ROM no coincide tras reset; apagar completamente la consola')
    return info
