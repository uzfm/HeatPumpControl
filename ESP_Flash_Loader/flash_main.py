import hashlib
import queue
import subprocess
import sys
import threading
import tkinter as tk
from serial.tools import list_ports
from pathlib import Path
from tkinter import filedialog, messagebox, ttk


ROOT = Path(sys.executable if getattr(sys, "frozen", False) else __file__).resolve().parent
BUNDLE_ROOT = Path(getattr(sys, "_MEIPASS", ROOT))
ESPTOOL = BUNDLE_ROOT / "esptool.exe"


class Flasher(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title("ESP Flash Loader")
        self.geometry("560x430")
        self.resizable(False, False)
        self.events = queue.Queue()
        self.port = tk.StringVar()
        self.firmware = tk.StringVar(value=str(ROOT / "firmware.bin"))
        self.address = tk.StringVar(value="0x20000")
        self.status = tk.StringVar(value="Готово")
        self._build()
        self.after(100, self._poll)

    def _build(self):
        pad = {"padx": 18, "pady": 8}
        ttk.Label(self, text="ESP Flash Loader", font=("Segoe UI", 18, "bold")).pack(anchor="w", **pad)
        ttk.Label(self, text="Виберіть BIN-файл. Для першого запису dual-OTA main адреса: 0x20000.").pack(anchor="w", **pad)
        file_row = ttk.Frame(self); file_row.pack(fill="x", **pad)
        ttk.Label(file_row, text="Файл:").pack(side="left")
        ttk.Entry(file_row, textvariable=self.firmware, width=48).pack(side="left", padx=8, fill="x", expand=True)
        ttk.Button(file_row, text="Вибрати...", command=self._choose_file).pack(side="left")
        row = ttk.Frame(self); row.pack(fill="x", **pad)
        ttk.Label(row, text="COM-порт:").pack(side="left")
        self.port_box = ttk.Combobox(row, textvariable=self.port, width=22, state="readonly")
        self.port_box.pack(side="left", padx=8)
        ttk.Label(row, text="Адреса:").pack(side="left", padx=(18, 4))
        ttk.Entry(row, textvariable=self.address, width=10).pack(side="left")
        ttk.Button(row, text="Оновити порти", command=self._ports).pack(side="left")
        self.info = tk.Text(self, height=10, width=66, state="disabled", wrap="word")
        self.info.pack(fill="both", expand=True, padx=18, pady=8)
        buttons = ttk.Frame(self)
        buttons.pack(pady=12)
        self.button = ttk.Button(buttons, text="Прошити ESP32", command=self._start)
        self.button.pack(side="left", padx=6)
        ttk.Button(buttons, text="Help", command=self._help).pack(side="left", padx=6)
        ttk.Label(self, textvariable=self.status).pack(pady=(0, 12))
        self._ports()

    def _write(self, text):
        self.info.configure(state="normal")
        self.info.insert("end", text + "\n")
        self.info.see("end")
        self.info.configure(state="disabled")

    def _ports(self):
        ports = list(list_ports.comports())
        values = [f"{p.device} — {p.description or 'USB'}" for p in ports]
        self.port_box["values"] = values
        if values:
            self.port.set(values[0])
            self._write("Знайдені COM-порти: " + ", ".join(p.device for p in ports))
        else:
            self.port.set("")
            self._write("COM-порти не знайдені. Підключіть ESP32 і натисніть «Оновити порти».")

    def _choose_file(self):
        path = filedialog.askopenfilename(title="Виберіть BIN-файл", filetypes=[("Firmware BIN", "*.bin"), ("Усі файли", "*.*")])
        if path:
            self.firmware.set(path)

    def _help(self):
        messagebox.showinfo("ESP Flash Loader — Help",
            "ESP Flash Loader прошиває BIN-файли ESP32-S3 через USB.\n\n"
            "1. Підключіть ESP32 та виберіть COM-порт.\n"
            "2. Натисніть «Вибрати…» і вкажіть firmware.bin.\n"
            "3. Для першого запису dual-OTA main залиште адресу 0x20000.\n"
            "4. Натисніть «Прошити ESP32».\n\n"
            "Main у проєкті:\n"
            "ESP32S3_HeatPumpGateway\\.pio\\build\\esp32-s3\\firmware.bin\n\n"
            "Після першого запису оновлення виконуйте через сторінку налаштувань:"
            " http://192.168.0.9:81/settings.\n\n"
            "Стара recovery-схема та адреса 0x70000 більше не використовуються.")

    def _start(self):
        firmware = Path(self.firmware.get().strip())
        if not firmware.exists() or firmware.suffix.lower() != ".bin" or not ESPTOOL.exists():
            messagebox.showerror("Помилка", f"Не знайдено BIN-файл або внутрішній esptool.\n\nФайл: {firmware}\nІснує: {firmware.exists()}")
            return
        self.button.configure(state="disabled")
        self.status.set("Прошивання...")
        threading.Thread(target=self._flash, daemon=True).start()

    def _flash(self):
        firmware = Path(self.firmware.get().strip())
        digest = hashlib.sha256(firmware.read_bytes()).hexdigest().upper()
        self.events.put(f"Файл: {firmware}")
        self.events.put(f"Розмір: {firmware.stat().st_size:,} байт")
        self.events.put(f"SHA-256: {digest}")
        selected_port = self.port.get().split(" — ", 1)[0].strip()
        if not selected_port:
            self.events.put("COM-порт не вибраний")
            self.events.put(("success", False))
            return
        cmd = [str(ESPTOOL), "--chip", "esp32s3", "--port", selected_port,
               "--baud", "460800", "write-flash", self.address.get().strip(), str(firmware)]
        try:
            p = subprocess.Popen(cmd, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                 text=True, encoding="utf-8", errors="replace")
            for line in p.stdout:
                self.events.put(line.rstrip())
            code = p.wait()
            self.events.put("ГОТОВО: hash перевірено." if code == 0 else f"ПОМИЛКА, код {code}")
            self.events.put(("success", code == 0))
        except Exception as exc:
            self.events.put(f"Помилка запуску: {exc}")
            self.events.put(("success", False))

    def _poll(self):
        try:
            while True:
                item = self.events.get_nowait()
                if isinstance(item, tuple):
                    ok = item[1]
                    self.button.configure(state="normal")
                    self.status.set("Успішно" if ok else "Помилка")
                    if ok: messagebox.showinfo("Готово", "ESP32 прошито. Натисніть reset або дочекайтеся перезапуску.")
                else: self._write(item)
        except queue.Empty:
            pass
        self.after(100, self._poll)


if __name__ == "__main__":
    Flasher().mainloop()
