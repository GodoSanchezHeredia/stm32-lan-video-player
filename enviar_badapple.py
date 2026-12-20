"""Envía video monob o RGB332 con audio PCM al reproductor STM32."""
import argparse
from contextlib import contextmanager
from dataclasses import dataclass
from ipaddress import IPv4Address
from pathlib import Path
import select
import socket
import struct
import threading
import time
from typing import BinaryIO

DEFAULT_IP = "192.168.4.20"
DEFAULT_PORT = 5000
COLOR_PORT = 5001
WIDTH, HEIGHT, FPS = 480, 272, 30
VIDEO_BYTES = WIDTH * HEIGHT // 8
COLOR_BYTES = WIDTH * HEIGHT
COLOR_SUFFIX = ".rgb8"
SAMPLES_PER_FRAME = 1470
PCM_BYTES = SAMPLES_PER_FRAME * 4
SCRIPT_DIR = Path(__file__).resolve().parent


class SendError(Exception):
    pass


class SendCancelled(Exception):
    pass


def default_media(filename):
    for candidate in (SCRIPT_DIR / filename, SCRIPT_DIR / "badapple" / filename):
        if candidate.is_file():
            return candidate
    return SCRIPT_DIR / filename


def media_path(path):
    return SCRIPT_DIR / Path(path).expanduser()


def video_port(path):
    return COLOR_PORT if Path(path).suffix.lower() == COLOR_SUFFIX else DEFAULT_PORT


@dataclass
class Media:
    video: BinaryIO
    audio: BinaryIO
    frames: int
    video_bytes: int
    trailing_samples: int


def locate_pcm(audio, filename):
    """Leave the file positioned at the PCM data and return stereo sample count."""
    file_size = audio.seek(0, 2)
    audio.seek(0)
    header = audio.read(12)
    if len(header) != 12 or header[:4] != b"RIFF" or header[8:] != b"WAVE":
        raise SendError(f"{filename}: se requiere un WAV RIFF.")
    end = 8 + int.from_bytes(header[4:8], "little")
    if end > file_size:
        raise SendError(f"{filename}: el archivo está truncado.")

    found_format = False
    while audio.tell() + 8 <= end:
        chunk, size = struct.unpack("<4sI", audio.read(8))
        payload = audio.tell()
        next_chunk = payload + size + size % 2
        if next_chunk > end:
            raise SendError(f"{filename}: un bloque WAV está truncado.")
        if chunk == b"fmt " and size >= 16:
            fmt = audio.read(min(size, 40))
            tag, channels, rate, byte_rate, align, bits = struct.unpack_from("<HHIIHH", fmt)
            # WAVE_FORMAT_EXTENSIBLE uses this GUID and valid-bit count for PCM16.
            pcm_extensible = (tag == 0xFFFE and len(fmt) == 40 and
                              struct.unpack_from("<HH", fmt, 16) == (22, 16) and
                              fmt[24:40] == bytes.fromhex("0100000000001000800000aa00389b71"))
            if ((tag != 1 and not pcm_extensible) or
                    (channels, rate, byte_rate, align, bits) != (2, 44100, 176400, 4, 16)):
                raise SendError(f"{filename}: se requiere WAV PCM estéreo de 16 bits a 44 100 Hz.")
            found_format = True
        elif chunk == b"data":
            if not found_format or size % 4:
                raise SendError(f"{filename}: cabecera o muestras PCM incompletas.")
            return size // 4
        audio.seek(next_chunk)
    raise SendError(f"{filename}: falta el bloque de datos PCM.")


@contextmanager
def open_media(bin_path, wav_path):
    bin_path = media_path(bin_path)
    wav_path = media_path(wav_path)
    with bin_path.open("rb") as video, wav_path.open("rb") as audio:
        size = video.seek(0, 2)
        video_bytes = COLOR_BYTES if video_port(bin_path) == COLOR_PORT else VIDEO_BYTES
        frames, remainder = divmod(size, video_bytes)
        if not frames or remainder:
            raise SendError(
                f"{bin_path.name}: se requieren cuadros completos de {video_bytes:,} bytes."
            )
        video.seek(0)
        required = frames * SAMPLES_PER_FRAME
        available = locate_pcm(audio, wav_path.name)
        if available < required:
            raise SendError(
                f"{wav_path.name}: contiene {available:,} muestras por canal. "
                f"El video requiere {required:,}."
            )
        yield Media(video, audio, frames, video_bytes, available - required)


class Transfer:
    """Control de una transmisión. cancel() se puede llamar desde la GUI."""

    def __init__(self):
        self._cancelled = threading.Event()
        self._lock = threading.Lock()
        self._socket = None

    def check(self):
        if self._cancelled.is_set():
            raise SendCancelled()

    def cancel(self):
        self._cancelled.set()
        with self._lock:
            if self._socket is not None:
                # Interrumpe el envío bloqueado. Cualquier bloque parcial se descarta en la placa.
                try:
                    self._socket.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass
                self._socket.close()

    @contextmanager
    def connection(self):
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as connection:
            with self._lock:
                self.check()
                self._socket = connection
            try:
                yield connection
            finally:
                with self._lock:
                    self._socket = None


def destination(ip, port):
    try:
        ip = str(IPv4Address(ip.strip()))
    except ValueError as exc:
        raise SendError("Escribe una dirección IPv4 válida, por ejemplo 192.168.4.20.") from exc
    try:
        port = int(port)
    except (TypeError, ValueError) as exc:
        raise SendError("El puerto debe ser un entero entre 1 y 65535.") from exc
    if not 1 <= port <= 65535:
        raise SendError("El puerto debe estar entre 1 y 65535.")
    return ip, port


def connect(connection, address, transfer):
    connection.setblocking(False)
    connection.connect_ex(address)
    deadline = time.monotonic() + 4
    while time.monotonic() < deadline:
        transfer.check()
        _, writable, failed = select.select([], [connection], [connection], 0.1)
        if writable or failed:
            error = connection.getsockopt(socket.SOL_SOCKET, socket.SO_ERROR)
            if error or failed:
                raise OSError(error, "conexión rechazada o inaccesible")
            connection.settimeout(10)
            return
    raise TimeoutError("la placa no respondió dentro de 4 s")


def send_media(bin_path, wav_path, ip=DEFAULT_IP, port=None, *,
               transfer=None, on_status=lambda message: None,
               on_progress=lambda sent, total: None):
    transfer = transfer or Transfer()
    address = destination(ip, video_port(bin_path) if port is None else port)
    endpoint = f"{address[0]}:{address[1]}"
    on_status("Validando archivos…")
    transfer.check()

    with open_media(bin_path, wav_path) as media:
        on_progress(0, media.frames)
        on_status(f"Conectando a {endpoint}…")
        with transfer.connection() as connection:
            try:
                connect(connection, address, transfer)
            except (OSError, ValueError) as exc:
                transfer.check()
                raise SendError(
                    f"No se pudo conectar a {endpoint}. Verifica el cable Ethernet, "
                    f"la IP y que la placa esté encendida y escuchando. Detalle: {exc}"
                ) from exc

            on_status("Enviando desde la laptop…")
            try:
                for frame in range(media.frames):
                    transfer.check()
                    video = media.video.read(media.video_bytes)
                    pcm = media.audio.read(PCM_BYTES)
                    if len(video) != media.video_bytes or len(pcm) != PCM_BYTES:
                        raise SendError(f"Datos incompletos en el cuadro {frame + 1}.")
                    connection.sendall(video + pcm)
                    on_progress(frame + 1, media.frames)
                transfer.check()
                connection.shutdown(socket.SHUT_WR)
            except OSError as exc:
                transfer.check()
                raise SendError(f"Se interrumpió el envío a {endpoint}: {exc}") from exc

        message = "Envío finalizado desde la laptop."
        if media.trailing_samples:
            message += f" WAV: {media.trailing_samples:,} muestras finales por canal omitidas."
        on_status(message)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--video", "--bin", dest="video", type=Path,
                        default=default_media("badapple.bin"), help="archivo .bin o .rgb8")
    parser.add_argument("--wav", type=Path, default=default_media("badapple.wav"))
    parser.add_argument("--ip", default=DEFAULT_IP)
    parser.add_argument("--puerto", "--port", help="automático: 5000 para BIN o 5001 para RGB8")
    options = parser.parse_args()

    def show_progress(sent, total):
        if sent % 30 == 0 or sent == total:
            print(f"Cuadros enviados: {sent:,} / {total:,}", flush=True)

    transfer = Transfer()
    try:
        send_media(options.video, options.wav, options.ip, options.puerto, transfer=transfer,
                   on_status=lambda status: print(status, flush=True), on_progress=show_progress)
    except (KeyboardInterrupt, SendCancelled):
        transfer.cancel()
        parser.exit(130, "Envío cancelado.\n")
    except (SendError, OSError) as exc:
        parser.exit(1, f"Error: {exc}\n")


if __name__ == "__main__":
    main()
