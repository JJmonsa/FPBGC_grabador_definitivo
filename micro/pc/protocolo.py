"""Transporte USB CDC: tramas, CRC16 y transacciones request/response."""
import binascii
import struct
import time

# Constantes compartidas con firmware.h y el adaptador de cartuchos.
SOF = 0xA5
RESP_NACK = 0x15
NACK_CRC = 1
NACK_TEXTO = {1: 'CRC incorrecto', 2: 'longitud inválida', 3: 'comando desconocido',
              4: 'estado incompatible', 5: 'offset inesperado', 6: 'verificación fallida', 7: 'timeout del dispositivo'}
# Un bloque contiene hasta 4096 bytes más cuatro bytes de cabecera de aplicación.
MAX_BLOQUE = 4096
MAX_DATOS = MAX_BLOQUE + 4
VERSION = 7
TIMEOUT_RESP = 1.0

def crc16(datos: bytes) -> int:
    """CRC16-CCITT-FALSE. Prueba: crc16(b'123456789') == 0x29B1."""
    return binascii.crc_hqx(datos, 0xFFFF)


# Codificar CMD, SEQ, longitud little-endian y datos; agregar SOF y CRC16.
def armar_trama(cmd: int, seq: int, datos: bytes = b"") -> bytes:
    if len(datos) > MAX_DATOS:
        raise ValueError(f"trama superior a {MAX_DATOS} bytes")
    cuerpo = bytes([cmd, seq & 0xFF]) + struct.pack("<H", len(datos)) + datos
    return bytes([SOF]) + cuerpo + struct.pack("<H", crc16(cuerpo))


class ErrorTrama(Exception):
    """La respuesta no llegó, llegó incompleta o con CRC malo."""


class ErrorProtocolo(Exception):
    """El micro respondió algo que no se puede resolver reintentando."""


# Leer exactamente n bytes dentro de un plazo monotónico, aunque CDC entregue fragmentos.
def _leer_n(ser, n, limite):
    datos = bytearray()
    while len(datos) < n:
        restante = limite - time.monotonic()
        if restante <= 0:
            raise ErrorTrama("timeout esperando respuesta")
        ser.timeout = restante
        trozo = ser.read(n - len(datos))
        if trozo:
            datos += trozo
    return bytes(datos)


def leer_trama(ser, timeout=TIMEOUT_RESP):
    """Lee una trama del micro. Devuelve (cmd, seq, datos). Lanza ErrorTrama."""
    limite = time.monotonic() + timeout
    while True:  # buscar la marca de inicio, descartando basura
        if _leer_n(ser, 1, limite)[0] == SOF:
            break
    # Leer los cuatro bytes de cabecera después de SOF y limitar la longitud anunciada.
    cab = _leer_n(ser, 4, limite)
    cmd, seq, largo = cab[0], cab[1], struct.unpack("<H", cab[2:4])[0]
    if largo > MAX_DATOS:
        raise ErrorTrama(f"longitud absurda en la respuesta ({largo})")
    resto = _leer_n(ser, largo + 2, limite)
    datos, crc_rx = resto[:largo], struct.unpack("<H", resto[largo:])[0]
    # Comprobar integridad de la respuesta antes de devolverla a la aplicación.
    if crc16(cab + datos) != crc_rx:
        raise ErrorTrama("CRC incorrecto en la respuesta")
    return cmd, seq, datos


def transaccion(ser, cmd, seq, datos=b"", esperado=(0x06,), timeout=TIMEOUT_RESP):
    """Una solicitud y una respuesta; no repetir operaciones con efectos."""
    # Enviar una sola solicitud. No repetir automáticamente una operación con efectos.
    trama = armar_trama(cmd, seq, datos)
    if ser.write(trama) != len(trama):
        raise ErrorProtocolo('escritura USB incompleta')
    limite = time.monotonic() + timeout
    try:
        while True:
            restante = limite - time.monotonic()
            if restante <= 0:
                raise ErrorTrama('timeout esperando secuencia')
            c, s, d = leer_trama(ser, restante)
            # Ignorar respuestas con otra secuencia hasta alcanzar el plazo de esta transacción.
            if s == (seq & 255):
                break
    except ErrorTrama as e:
        raise ErrorProtocolo(str(e)) from e
    # Traducir el rechazo del firmware o una respuesta inesperada a ErrorProtocolo.
    if c == RESP_NACK:
        codigo = d[0] if d else 0
        raise ErrorProtocolo(f'NACK: {NACK_TEXTO.get(codigo, codigo)}')
    if c not in esperado:
        raise ErrorProtocolo(f'respuesta inesperada 0x{c:02X}')
    return c, d
