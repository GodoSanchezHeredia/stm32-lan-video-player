"""Configura la red del reproductor STM32 mediante el puerto serie USB."""

from ipaddress import IPv4Address, IPv4Network
from queue import Empty, SimpleQueue
import threading
import time
import tkinter as tk
from tkinter import ttk

try:
    from serial import Serial
    from serial.tools.list_ports import comports
except ImportError as exc:
    raise SystemExit("Instala pySerial para usar el configurador de red. Consulta el README.") from exc


ERROR_MESSAGES = {
    "address": "La placa rechazó la IP, la máscara o la puerta de enlace.",
    "busy": "Detén el envío y espera a que termine la reproducción antes de guardar.",
    "flash": "La placa no pudo guardar la configuración en Flash.",
    "syntax": "La placa rechazó el comando. Verifica que tenga el firmware actualizado.",
}
STATE_NAMES = {
    "static": "IP fija",
    "link-down": "sin enlace Ethernet",
    "acquiring": "esperando una IP por DHCP",
    "leased": "IP asignada por DHCP",
    "fallback": "IP de respaldo",
}


def static_command(ip, mask, gateway):
    address = IPv4Address(ip.strip())
    network = IPv4Network(f"{address}/{mask.strip()}", strict=False)
    router = IPv4Address(gateway.strip() or "0.0.0.0")

    def usable(host):
        return (0 < host.packed[0] < 224 and not host.is_loopback and host in network and
                (network.prefixlen >= 31 or host not in (network.network_address, network.broadcast_address)))

    if network.prefixlen == 0 or not usable(address):
        raise ValueError("La IP fija debe ser una dirección de host válida para esa máscara.")
    if int(router) and (router == address or not usable(router)):
        raise ValueError("La puerta de enlace debe ser otra dirección válida de la misma subred.")
    return f"static {address} {network.netmask} {router}"


def request(port, command):
    with Serial(port, baudrate=115200, timeout=0.25, write_timeout=2) as connection:
        connection.reset_input_buffer()
        connection.write(f"{command}\n".encode("ascii"))
        deadline = time.monotonic() + (3 if command == "show" else 12)
        reply = b""
        while time.monotonic() < deadline:
            reply += connection.read_until(b"\n", 128 - len(reply))
            if not reply.endswith(b"\n") and len(reply) < 128:
                continue
            line = reply.decode("ascii", errors="replace").strip()
            reply = b""
            if line.startswith("OK "):
                return line[3:]
            if line.startswith("ERR "):
                raise ValueError(ERROR_MESSAGES.get(line[4:], line))
    raise TimeoutError("La placa no respondió por USB. Comprueba el puerto y el firmware.")


class NetworkWindow:
    def __init__(self, root):
        self.root = root
        self.events = SimpleQueue()
        self.busy = False
        root.title("STM32 · Configuración de red por USB")
        form = ttk.Frame(root, padding=16)
        form.grid(sticky="nsew")
        root.columnconfigure(0, weight=1)
        form.columnconfigure(1, weight=1)

        self.port = tk.StringVar()
        self.mode = tk.StringVar(value="static")
        self.ip = tk.StringVar(value="192.168.4.20")
        self.mask = tk.StringVar(value="255.255.255.0")
        self.gateway = tk.StringVar()
        self.status = tk.StringVar(value="Conecta el USB del ST-LINK y selecciona su puerto serie.")

        ttk.Label(form, text="Puerto serie USB").grid(row=0, column=0, sticky="w")
        self.ports = ttk.Combobox(form, textvariable=self.port, state="readonly", width=24)
        self.ports.grid(row=0, column=1, sticky="ew", padx=8)
        self.refresh = ttk.Button(form, text="Buscar puertos", command=self.find_ports)
        self.refresh.grid(row=0, column=2)
        modes = ttk.Frame(form)
        modes.grid(row=1, column=0, columnspan=3, sticky="w", pady=10)
        for label, value in (("DHCP", "dhcp"), ("IP fija", "static")):
            ttk.Radiobutton(modes, text=label, value=value, variable=self.mode,
                            command=self.update_fields).pack(side="left", padx=(0, 12))

        self.fields = []
        for row, label, value in ((2, "Dirección IPv4", self.ip), (3, "Máscara", self.mask),
                                  (4, "Puerta de enlace (opcional)", self.gateway)):
            ttk.Label(form, text=label).grid(row=row, column=0, sticky="w", pady=3)
            entry = ttk.Entry(form, textvariable=value)
            entry.grid(row=row, column=1, sticky="ew", padx=8, pady=3)
            self.fields.append(entry)

        actions = ttk.Frame(form)
        actions.grid(row=5, column=0, columnspan=3, sticky="w", pady=12)
        self.query = ttk.Button(actions, text="Consultar", command=lambda: self.start("show"))
        self.query.pack(side="left", padx=(0, 8))
        self.save = ttk.Button(actions, text="Guardar y aplicar", command=self.apply)
        self.save.pack(side="left")
        ttk.Label(form, textvariable=self.status, wraplength=460, justify="left").grid(
            row=6, column=0, columnspan=3, sticky="w")

        self.find_ports()
        root.after(60, self.poll)

    def find_ports(self):
        ports = comports()
        names = [port.device for port in ports]
        self.ports.configure(values=names)
        if self.port.get() not in names:
            stlink = next((port.device for port in ports if port.vid == 0x0483), None)
            self.port.set(stlink or (names[0] if len(names) == 1 else ""))

    def update_fields(self):
        state = "normal" if self.mode.get() == "static" else "disabled"
        for entry in self.fields:
            entry.configure(state=state)

    def apply(self):
        try:
            command = "dhcp" if self.mode.get() == "dhcp" else static_command(
                self.ip.get(), self.mask.get(), self.gateway.get())
        except ValueError as exc:
            self.status.set(f"Revisa la configuración de IP fija. {exc}")
            return
        self.start(command)

    def start(self, command):
        port = self.port.get()
        if self.busy:
            return
        if not port:
            self.status.set("Selecciona el puerto serie USB del ST-LINK.")
            return
        self.set_busy(True)
        self.status.set("Consultando la placa…" if command == "show" else "Guardando la configuración…")

        def work():
            try:
                self.events.put((True, request(port, command)))
            except (OSError, ValueError) as exc:
                self.events.put((False, str(exc)))

        threading.Thread(target=work, daemon=True).start()

    def set_busy(self, busy):
        self.busy = busy
        for button in (self.query, self.save, self.refresh):
            button.configure(state="disabled" if busy else "normal")
        self.ports.configure(state="disabled" if busy else "readonly")

    def show_status(self, response):
        if response == "saved":
            self.status.set("Configuración guardada. La placa se reinicia. Pulsa Consultar para ver la IP activa.")
            return
        fields = dict(part.split("=", 1) for part in response.split())
        self.mode.set(fields["mode"])
        if fields["mode"] == "static":
            self.ip.set(fields["ip"])
            self.mask.set(fields["mask"])
            self.gateway.set("" if fields["gateway"] == "0.0.0.0" else fields["gateway"])
        self.update_fields()
        state = STATE_NAMES[fields["state"]]
        link = "conectado" if fields["link"] == "1" else "desconectado"
        self.status.set(f"IP activa: {fields['ip']} ({state})\n"
                        f"Máscara: {fields['mask']} · Puerta de enlace: {fields['gateway']}\nEthernet: {link}")

    def poll(self):
        try:
            ok, response = self.events.get_nowait()
        except Empty:
            pass
        else:
            self.set_busy(False)
            if ok:
                try:
                    self.show_status(response)
                except (KeyError, ValueError):
                    self.status.set("Respuesta inesperada. Verifica el puerto y el firmware.")
            else:
                self.status.set(f"Error de configuración: {response}")
        self.root.after(60, self.poll)


if __name__ == "__main__":
    root = tk.Tk()
    NetworkWindow(root)
    root.mainloop()
