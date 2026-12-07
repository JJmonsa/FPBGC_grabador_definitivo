"""Operaciones NOR validadas: borrado por sector, programación por lotes y verificación final."""
import time
from flash_id import FlashInfo, identify
from protocolo import ErrorProtocolo

# Geometría y límites exactos del único chip admitido para escritura.
BANK = 0x4000
CAPACITY = 0x800000
PAGE = 32
BATCH = 4096
EXPECTED = FlashInfo(False, CAPACITY, ((8,8192),(127,65536)),
                     bytes.fromhex('01 7e 10 00'), 2, PAGE)

# No extrapolar el algoritmo a otros dispositivos aunque tengan capacidad similar.
def require_flash(info):
    if info != EXPECTED or info.buffer_bytes != PAGE:
        raise ErrorProtocolo('Flash no compatible: se requiere S29GL064N x8 normal, 8 MiB, bottom boot, búfer 32 B')

# Control de borrado y programación sobre una sesión de cartucho ya configurada.
class FlashWriter:
    def __init__(self, cart):
        self.cart = cart
        if self.status() != 0:
            raise ErrorProtocolo('operación pendiente o controlador ocupado; no iniciar otra escritura')

    # Estado SPI 58: firma 91 y bits busy, modify_pending y mapper_locked.
    def status(self):
        rx = self.cart.spi(b'\x58\0\0\0')
        if rx[2] != 0x91 or rx[3] & ~7:
            raise ErrorProtocolo('controlador NOR incompatible')
        return rx[3]

    # Esperar la finalización de los ciclos eléctricos, no la finalización interna de la NOR.
    def _wait_bus(self, expected):
        deadline = time.monotonic() + 1.0
        while time.monotonic() < deadline:
            state = self.status()
            if state & 1:
                continue
            if state != expected:
                raise ErrorProtocolo(f'estado de operación inesperado: {state:02X}')
            return
        raise ErrorProtocolo('timeout del bus FPGA; no repetir la operación')

    # El tipo 0 inicia borrado; el tipo 2 cierra la operación tras el polling del host.
    def _command(self, kind, address=0):
        tx = bytes([0x57, kind]) + address.to_bytes(2,'big') + b'\0\0'
        if self.cart.spi(tx)[5] != 0xa5:
            raise ErrorProtocolo('operación Flash rechazada')
        self._wait_bus({0:2,2:0}[kind])

    def _poll(self, address, value, timeout, interval=0):
        """DQ7 indica fin; DQ5 exige releer DQ7 antes de declarar fallo."""
        # Leer únicamente el estado DQ7/DQ5; no comparar aquí el contenido del sector.
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            status = self.cart.read(address,1)[0]
            if (status ^ value) & 0x80 == 0:
                return
            if status & 0x20:
                status = self.cart.read(address,1)[0]
                if (status ^ value) & 0x80 == 0:
                    return
                raise ErrorProtocolo(f'DQ5: fallo NOR en 0x{address:04X}; no repetir')
            if interval:
                time.sleep(interval)
        raise ErrorProtocolo(f'timeout NOR en 0x{address:04X}; no repetir')

    # La extensión 93 debe estar disponible y en reposo antes de escribir.
    def require_buffer(self):
        if self.cart.request(0x19) != b'\x93\xa5':
            raise ErrorProtocolo('se requiere el perfil cartucho USB v7 y la extensión FPGA 93 en reposo')


def geometry():
    """Mapa físico bottom boot, en orden creciente."""
    return [(i * 8192, 8192) for i in range(8)] + [(i * 65536, 65536) for i in range(1, 128)]


# Banco cero usa la ventana fija; los demás bancos usan la ventana conmutable.
def window(physical):
    if not 0 <= physical < CAPACITY:
        raise ValueError('dirección fuera de la Flash')
    bank, low = divmod(physical, BANK)
    return bank, low if bank == 0 else BANK + low


def erase_limit(length):
    """Redondear al límite de sector físico, no al de banco ni página."""
    if not 1 <= length <= CAPACITY:
        raise ValueError('longitud fuera de 1..8 MiB')
    return next(start + size for start, size in geometry() if start + size >= length)


# Borrar los sectores en orden físico, confirmando el estado antes de continuar.
def erase(writer, limit):
    sectors = [(start, size) for start, size in geometry() if start < limit]
    if not sectors or sectors[-1][0] + sectors[-1][1] != limit:
        raise ValueError('límite de borrado no alineado a sector')
    print(f'Borrando {len(sectors)} sectores...', flush=True)
    for index, (physical, _) in enumerate(sectors, 1):
        bank, addr = window(physical)
        writer.cart.select_bank(bank)
        writer._command(0, addr)
        time.sleep(0.005)  # conserva la ventana de aceptación de la NOR validada
        writer._poll(addr, 0xff, 120, 0.005)
        # Cerrar la operación solo después de confirmar DQ7.
        writer._command(2)
        if index % 16 == 0 or index == len(sectors):
            print(f'\rBorrado: {index}/{len(sectors)} sectores', end='', flush=True)
    print()


def program(writer, data):
    """Imagen de la región borrada, alineada a 4 KiB; una solicitud por lote útil."""
    if not data or len(data) > CAPACITY or len(data) % BATCH:
        raise ValueError('imagen de programación fuera de límites o no alineada')
    # Una región borrada ya contiene FF; no enviar lotes completamente vacíos.
    empty = b'\xff' * BATCH
    sent = 0
    for off in range(0, len(data), BATCH):
        block = data[off:off+BATCH]
        if block != empty:
            # Los extremos FF no necesitan viajar por USB. Mantener páginas completas.
            first = (len(block) - len(block.lstrip(b'\xff'))) // PAGE * PAGE
            last = (len(block.rstrip(b'\xff')) + PAGE - 1) // PAGE * PAGE
            block = block[first:last]
            bank, addr = window(off + first)
            writer.cart.select_bank(bank)
            # Cabecera big-endian: banco y dirección de la primera página útil.
            header = bank.to_bytes(2, 'big') + addr.to_bytes(2, 'big')
            reply = writer.cart.request(0x19, header + block)
            if len(reply) != 6 or reply[:4] != header:
                raise ErrorProtocolo(f'respuesta de lote inválida en 0x{off+first:06X}')
            # Confirmar el número de páginas procesadas y el resultado del lote, sin releer los datos.
            if reply[5] != 0 or reply[4] != len(block) // PAGE:
                raise ErrorProtocolo(f'lote 0x{off+first:06X}: páginas {reply[4]}, estado 0x{reply[5]:02X}')
            sent += len(block)
        end = off + BATCH
        if end % 0x80000 == 0 or end == len(data):
            print(f'\rProgramación: {end}/{len(data)} bytes ({end/len(data):.1%})', end='', flush=True)
    print()
    return sent


# Exigir el dispositivo, geometría y protocolo correctos antes del acceso.
def connect_flash(cart, writing=False):
    writer = FlashWriter(cart)
    if writing:
        writer.require_buffer()
    info = identify(cart)
    require_flash(info)
    print('Flash: S29GL064N, 8 MiB, 135 sectores, búfer 32 B; ID ' + info.ids.hex(' ').upper(), flush=True)
    return writer
