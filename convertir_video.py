"""Convierte un video a un par RGB332 + WAV para el reproductor STM32."""
import argparse
from pathlib import Path
import re
import shutil
import subprocess
from tempfile import TemporaryDirectory

from enviar_badapple import (
    COLOR_BYTES, COLOR_SUFFIX, FPS, HEIGHT, SAMPLES_PER_FRAME, SCRIPT_DIR, WIDTH, open_media,
)

SAMPLE_RATE = 44100


def ffmpeg_tool(name):
    local = SCRIPT_DIR / f"{name}.exe"
    if local.is_file():
        return str(local)
    executable = shutil.which(name)
    if not executable:
        raise OSError(f"No se encontró {name}. Instala FFmpeg y agrega su carpeta bin al PATH.")
    return executable



def convert_audio(ffmpeg, audio_input, wav, frames, has_audio):
    samples = frames * SAMPLES_PER_FRAME
    filters = [
        f"aresample={SAMPLE_RATE}:first_pts=0",
        "aformat=sample_fmts=fltp:channel_layouts=stereo",
        "apad",
        f"atrim=end_sample={samples}",
    ]
    audio_command = [*audio_input, "-map", "0:a:0", "-vn"]
    if has_audio:
        analysis = subprocess.run([
            *ffmpeg, "-loglevel", "info", "-nostats", *audio_command,
            "-af", ",".join([
                *filters, "astats=reset=0:measure_perchannel=none:measure_overall=Peak_level",
            ]),
            "-f", "null", "-",
        ], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        match = re.search(rb"Peak level dB:\s*([-+\w.]+)", analysis.stderr)
        if match is None:
            raise OSError("FFmpeg no pudo medir el nivel de pico del audio.")
        peak = float(match.group(1))
        if peak > 0:
            gain = -1.0 - peak
            print(f"Audio: ajuste de {gain:.2f} dB para evitar saturación al pasarlo a PCM16.")
            filters.append(f"volume={gain:.6f}dB")

    subprocess.run([
        *ffmpeg, *audio_command, "-af", ",".join(filters),
        "-ar", str(SAMPLE_RATE), "-ac", "2", "-c:a", "pcm_s16le", str(wav),
    ], check=True)

def convert(source, output_root):
    source = source.resolve(strict=True)
    if not source.is_file():
        raise OSError(f"Selecciona un archivo de video: {source}")
    output_root = output_root.resolve()
    destination = output_root / source.stem
    if destination.exists():
        raise FileExistsError(f"La salida ya existe: {destination}. Elige otra carpeta con --salida.")

    ffmpeg = [ffmpeg_tool("ffmpeg"), "-hide_banner", "-nostdin", "-loglevel", "error"]
    audio_stream = subprocess.check_output([
        ffmpeg_tool("ffprobe"), "-v", "error", "-select_streams", "a:0",
        "-show_entries", "stream=index", "-of", "csv=p=0", str(source),
    ]).strip()
    source_input = ["-copyts", "-start_at_zero", "-i", str(source)]
    output_root.mkdir(parents=True, exist_ok=True)

    with TemporaryDirectory(prefix=".stm32-", dir=output_root) as temporary:
        staging = Path(temporary) / source.stem
        staging.mkdir()
        video = staging / (source.stem + COLOR_SUFFIX)
        wav = staging / (source.stem + ".wav")

        fit = (f"scale='max(2,min({WIDTH},trunc({HEIGHT}*dar/2)*2))':"
               f"'max(2,min({HEIGHT},trunc({WIDTH}/dar/2)*2))'")
        pad = f"pad={WIDTH}:{HEIGHT}:(ow-iw)/2:(oh-ih)/2:black"
        video_filter = f"fps={FPS}:start_time=0,{fit},{pad},setsar=1,format=rgb8"
        subprocess.run([
            *ffmpeg, *source_input, "-map", "0:V:0", "-an", "-vf", video_filter,
            "-c:v", "rawvideo", "-threads:v", "1", "-f", "rawvideo", str(video),
        ], check=True)

        frames, remainder = divmod(video.stat().st_size, COLOR_BYTES)
        if not frames or remainder:
            raise OSError("FFmpeg no produjo cuadros RGB332 completos.")

        if audio_stream:
            audio_input = source_input
        else:
            audio_input = ["-f", "lavfi", "-i", f"anullsrc=r={SAMPLE_RATE}:cl=stereo"]
        convert_audio(ffmpeg, audio_input, wav, frames, bool(audio_stream))

        with open_media(video, wav) as media:
            if media.trailing_samples:
                raise OSError("La duración del WAV generado no coincide con la del video.")
        staging.rename(destination)

    return destination, frames


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("video", type=Path, help="archivo de entrada, por ejemplo MP4, MKV o MOV")
    parser.add_argument("--salida", type=Path, default=SCRIPT_DIR / "videos",
                        help="carpeta donde se crea una subcarpeta con el nombre del video")
    options = parser.parse_args()
    try:
        destination, frames = convert(options.video, options.salida)
    except (OSError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"No se pudo convertir el video: {exc}\n")
    print(f"{frames:,} cuadros RGB332 con audio PCM en {destination}")


if __name__ == "__main__":
    main()
