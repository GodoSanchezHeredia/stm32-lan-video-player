"""Interfaz gráfica para enviar video por Ethernet al STM32."""
from pathlib import Path
from queue import Empty, SimpleQueue
import threading
import time
import tkinter as tk
from tkinter import filedialog, ttk

from envio import DEFAULT_IP, SendCancelled, Transfer, send_media
from media import DEFAULT_PORT, SendError, video_port

MEDIA_DIR = Path(__file__).resolve().parent.parent / "videos"


class SenderWindow:
    def __init__(self, root):
        self.root = root
        self.transfer = None
        self.events = SimpleQueue()

        root.title("STM32 · Video por Ethernet")
        root.minsize(590, 0)
        root.protocol("WM_DELETE_WINDOW", self.close)

        form = ttk.Frame(root, padding=18)
        form.grid(sticky="nsew")
        root.columnconfigure(0, weight=1)
        form.columnconfigure(1, weight=1)

        self.ip = tk.StringVar(value=DEFAULT_IP)
        self.port = tk.StringVar(value=str(DEFAULT_PORT))
        self.video = tk.StringVar()
        self.audio = tk.StringVar()
        self.suggested_port = str(DEFAULT_PORT)
        self.video.trace_add("write", self.update_port)
        self.status = tk.StringVar(value="Listo para conectar.")
        self.count = tk.StringVar(value="Cuadros enviados desde la laptop: 0 / —")

        network = ttk.Frame(form)
        network.grid(row=0, column=0, columnspan=3, sticky="w", pady=(0, 10))
        ttk.Label(network, text="IP de la placa").pack(side="left", padx=(0, 8))
        ttk.Entry(network, textvariable=self.ip, width=17).pack(side="left", padx=(0, 18))
        ttk.Label(network, text="Puerto").pack(side="left", padx=(0, 8))
        ttk.Entry(network, textvariable=self.port, width=7).pack(side="left")

        self.file_row(form, 1, "Video", self.video, ("*.bin", "*.rgb8"))
        self.file_row(form, 2, "Audio WAV", self.audio, "*.wav")

        actions = ttk.Frame(form)
        actions.grid(row=3, column=0, columnspan=3, sticky="w", pady=12)
        self.start_button = ttk.Button(actions, text="Iniciar envío", command=self.start)
        self.start_button.pack(side="left", padx=(0, 8))
        self.stop_button = ttk.Button(actions, text="Detener envío", command=self.stop,
                                      state="disabled")
        self.stop_button.pack(side="left")

        self.bar = ttk.Progressbar(form, mode="determinate")
        self.bar.grid(row=4, column=0, columnspan=3, sticky="ew")
        ttk.Label(form, textvariable=self.count).grid(
            row=5, column=0, columnspan=3, sticky="w", pady=(5, 12))
        ttk.Label(form, textvariable=self.status, wraplength=550, justify="left").grid(
            row=6, column=0, columnspan=3, sticky="w")
        root.after(60, self.poll)

    def update_port(self, *_):
        port = str(video_port(self.video.get()))
        if self.port.get() == self.suggested_port:
            self.port.set(port)
        self.suggested_port = port

    def file_row(self, parent, row, label, value, extension):
        ttk.Label(parent, text=label).grid(row=row, column=0, sticky="w", pady=4)
        ttk.Entry(parent, textvariable=value, width=54).grid(
            row=row, column=1, sticky="ew", padx=8, pady=4)

        def choose():
            initial_dir = Path(value.get()).expanduser().parent if value.get() else MEDIA_DIR
            filename = filedialog.askopenfilename(
                parent=self.root, title=f"Seleccionar {label}",
                initialdir=initial_dir if initial_dir.is_dir() else Path.cwd(),
                filetypes=[(label, extension), ("Todos los archivos", "*.*")],
            )
            if filename:
                value.set(filename)
                if value is self.video:
                    self.audio.set(str(Path(filename).with_suffix(".wav")))

        ttk.Button(parent, text="Examinar…", command=choose).grid(row=row, column=2)

    def start(self):
        if self.transfer is not None:
            return
        transfer = self.transfer = Transfer()
        paths_and_address = self.video.get(), self.audio.get(), self.ip.get(), self.port.get()
        self.start_button.configure(state="disabled")
        self.stop_button.configure(state="normal")
        self.bar.configure(value=0)
        self.count.set("Cuadros enviados desde la laptop: 0 / —")
        self.status.set("Validando archivos…")

        def work():
            next_update = 0.0

            def progress(sent, total):
                nonlocal next_update
                now = time.monotonic()
                if sent <= 1 or sent == total or now >= next_update:
                    self.events.put(("progress", (sent, total)))
                    next_update = now + 0.05

            try:
                send_media(*paths_and_address, transfer=transfer,
                           on_status=lambda msg: self.events.put(("status", msg)),
                           on_progress=progress)
            except SendCancelled:
                self.events.put(("status", "Envío cancelado."))
            except (SendError, OSError) as exc:
                self.events.put(("status", f"Error: {exc}"))
            finally:
                self.events.put(("idle", None))

        threading.Thread(target=work, daemon=True).start()

    def stop(self):
        if self.transfer is not None:
            self.transfer.cancel()
            self.status.set("Cancelando envío…")
            self.stop_button.configure(state="disabled")

    def poll(self):
        try:
            while True:
                kind, payload = self.events.get_nowait()
                if kind == "status":
                    self.status.set(payload)
                elif kind == "progress":
                    sent, total = payload
                    self.bar.configure(maximum=total, value=sent)
                    self.count.set(f"Cuadros enviados desde la laptop: {sent:,} / {total:,}")
                else:
                    self.transfer = None
                    self.start_button.configure(state="normal")
                    self.stop_button.configure(state="disabled")
        except Empty:
            self.root.after(60, self.poll)

    def close(self):
        if self.transfer is not None:
            self.transfer.cancel()
        self.root.destroy()


def main():
    try:
        root = tk.Tk()
    except tk.TclError as exc:
        raise SystemExit(f"No se pudo abrir la interfaz gráfica: {exc}") from exc
    SenderWindow(root)
    root.mainloop()
