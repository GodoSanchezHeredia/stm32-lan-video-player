"""Transmisión TCP al reproductor STM32."""

from contextlib import contextmanager
from ipaddress import IPv4Address
from pathlib import Path
import select
import socket
import threading
import time

from media import PCM_BYTES, SendError, open_media, video_port

DEFAULT_IP = "192.168.4.20"


class SendCancelled(Exception):
    pass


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

    if not bin_path:
        raise SendError("Selecciona un archivo de video .bin o .rgb8.")
    wav_path = wav_path or Path(bin_path).with_suffix(".wav")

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
