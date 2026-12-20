"""Formatos de archivo y validación de audio y video para el STM32."""

from contextlib import contextmanager
from dataclasses import dataclass
from pathlib import Path
import struct
from typing import BinaryIO

DEFAULT_PORT = 5000
COLOR_PORT = 5001
WIDTH, HEIGHT, FPS = 480, 272, 30
VIDEO_BYTES = WIDTH * HEIGHT // 8
COLOR_BYTES = WIDTH * HEIGHT
COLOR_SUFFIX = ".rgb8"
MONO_SUFFIX = ".bin"
SAMPLE_RATE = 44100
SAMPLES_PER_FRAME = SAMPLE_RATE // FPS
PCM_BYTES = SAMPLES_PER_FRAME * 4


class SendError(Exception):
    pass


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
                    (channels, rate, byte_rate, align, bits) != (2, SAMPLE_RATE, SAMPLE_RATE * 4, 4, 16)):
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
    bin_path = Path(bin_path).expanduser()
    wav_path = Path(wav_path).expanduser()
    if bin_path.suffix.lower() not in (MONO_SUFFIX, COLOR_SUFFIX):
        raise SendError(f"{bin_path.name}: usa .bin para monocromo o .rgb8 para color.")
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
