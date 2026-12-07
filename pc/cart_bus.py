"""Transporte MBC5 C9: lectura y selección de banco."""
import time
from protocolo import transaccion, ErrorProtocolo, VERSION

# El mapper selecciona ventanas de 16 KiB; cada petición acelerada lee hasta 4 KiB.
BANK_SIZE = 0x4000
BLOCK = 4096

class Cartucho:
    """Cliente C9 sobre USB v7. Una solicitud USB por bloque de lectura."""
    # Crear una sesión exclusiva y exigir un diseño configurado antes de operar.
    def __init__(self, ser):
        self.ser = ser
        self.seq = 0
        self.bank = None
        self.verified = False
        if self.request(0x10) != bytes([VERSION, 2]):
            raise ErrorProtocolo('configuración FPGA no lista; se requiere USB v7')

    # La secuencia de un byte identifica la respuesta; vuelve a cero después de 255.
    def request(self, cmd, payload=b''):
        seq = self.seq
        self.seq = (seq + 1) & 255
        return transaccion(self.ser, cmd, seq, payload, esperado=(cmd+0x80,))[1]

    # El SPI transparente debe devolver 00 C9 antes de interpretar sus datos.
    def spi(self, tx):
        rx = self.request(0x05, tx)
        if len(rx) != len(tx) or rx[:2] != b'\x00\xc9':
            raise ErrorProtocolo('respuesta SPI inválida: ¿cart_top.fs cargado?')
        self.verified = True
        return rx

    def select_bank(self, bank):
        """Solicitar selección y esperar confirmación de la FPGA, no del chip."""
        if not 0 <= bank <= 511:
            raise ValueError('banco fuera de 0..511')
        # Caché válida solo en esta sesión exclusiva; ciclos Flash la invalidan.
        if self.bank == bank:
            return
        # Confirmar identidad antes de la primera escritura de control.
        if not self.verified:
            self.spi(b'\x53' + bytes(4))
        self.bank = None
        # El banco ocupa nueve bits; se transmite en dos bytes big-endian.
        header = bank.to_bytes(2, 'big')
        rx = self.spi(b'\x42' + header + b'\x00')
        if rx[3] != 0xA5:
            raise ErrorProtocolo('selección de banco rechazada')
        # Esperar que terminen las dos escrituras del mapper antes de actualizar la caché.
        deadline = time.monotonic() + 1.0
        while time.monotonic() < deadline:
            rx = self.spi(b'\x53' + bytes(4))
            if rx[2] == 1:
                continue
            if rx[2] != 0xA5 or rx[3:5] != header:
                raise ErrorProtocolo('selección de banco no confirmada por FPGA')
            self.bank = bank
            return
        raise ErrorProtocolo('timeout seleccionando banco')

    # No cruzar las ventanas 0000–3FFF y 4000–7FFF en una lectura.
    def _range(self, addr, n):
        if not 1 <= n <= BANK_SIZE or not 0 <= addr < 0x8000 or addr+n > (BANK_SIZE if addr < BANK_SIZE else 2*BANK_SIZE):
            raise ValueError('lectura fuera de una ventana ROM de 16 KiB')
        if addr >= BANK_SIZE and self.bank is None:
            raise ValueError('selecciona explícitamente un banco MBC5')

    def block(self, addr, n):
        """Leer un bloque mediante CMD_CART_READ; sin polling USB ni reintentos."""
        self._range(addr, n)
        if n > BLOCK:
            raise ValueError('bloque demasiado grande')
        # La extensión USB 18 agrupa la espera y la recepción SPI dentro del MCU.
        header = addr.to_bytes(2, 'big') + n.to_bytes(2, 'big')
        rx = self.request(0x18, header)
        if len(rx) != n + 4 or rx[:4] != header:
            raise ErrorProtocolo('respuesta de lectura no corresponde a la solicitud')
        self.verified = True  # el MCU comprobó la firma C9 antes de leer
        return rx[4:]

    def read(self, addr, n):
        self._range(addr, n)
        end = addr + n
        # Dividir la lectura en bloques compatibles con la memoria de la FPGA.
        return b''.join(self.block(a, min(BLOCK, end-a))
                        for a in range(addr, end, BLOCK))

    def read_image(self, length, progress=False):
        """Leer exactamente length bytes desde la dirección física cero."""
        if not 1 <= length <= 512 * BANK_SIZE:
            raise ValueError('longitud fuera de 1..8 MiB')
        result = bytearray()
        # Traducir el desplazamiento físico al banco MBC5 y su ventana de lectura.
        for off in range(0, length, BANK_SIZE):
            bank = off // BANK_SIZE
            if bank:
                self.select_bank(bank)
            count = min(BANK_SIZE, length - off)
            result.extend(self.read(BANK_SIZE if bank else 0, count))
            if progress and ((bank + 1) % 32 == 0 or len(result) == length):
                print(f'\rLectura: {len(result)}/{length} bytes ({len(result)/length:.1%})', end='', flush=True)
        if progress:
            print()
        if len(result) != length:
            raise ErrorProtocolo('lectura incompleta')
        return bytes(result)
