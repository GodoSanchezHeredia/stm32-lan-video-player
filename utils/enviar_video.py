"""Envía video monocromo o RGB332 con audio PCM al reproductor STM32."""

import argparse
from pathlib import Path
import sys

from envio import DEFAULT_IP, SendCancelled, Transfer, send_media
from media import SendError


def main():
    if len(sys.argv) == 1 or sys.argv[1:] == ["--gui"]:
        from envio_gui import main as run_gui

        run_gui()
        return
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--video", "--bin", dest="video", type=Path,
                        required=True, help="archivo .bin o .rgb8")
    parser.add_argument("--wav", type=Path, help="por omisión, el WAV junto al video con el mismo nombre")
    parser.add_argument("--gui", action="store_true", help="abre la ventana de envío sin otros argumentos")
    parser.add_argument("--ip", default=DEFAULT_IP, help=f"dirección IPv4 (por omisión, {DEFAULT_IP})")
    parser.add_argument("--puerto", "--port", help="automático: 5000 para BIN o 5001 para RGB8")
    options = parser.parse_args()
    if options.gui:
        parser.error("usa --gui sin otros argumentos")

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
