"""
log_serial.py - saves the Arduino's data lines to a CSV file on the laptop.

Usage (close the Arduino Serial Monitor first):
    python log_serial.py COM5 sweep.csv       (Windows; port from Arduino IDE > Tools > Port)
    python log_serial.py /dev/ttyACM0 sweep.csv  (Linux)   /dev/cu.usbmodem... (Mac)

While it runs, type a letter and press Enter:
    - the letter is sent to the Arduino (d, x, z for sweep_test; s, r for mppt_logger)
    - it is also saved in the file as a time mark (h = shaded, f = covered, u = uncovered: used in Test 2)
    q + Enter  = stop logging and close the file  (Ctrl+C also works)

Each data line in the file:  t_s, <the Arduino's columns>
t_s = seconds since the logger started.
"""
import sys, time, threading, queue

try:
    import serial
except ImportError:
    sys.exit("pyserial is missing. Run:  pip install pyserial")

LABELS = {"h": "shaded (box held above)", "f": "covered (box on panel)", "u": "uncovered",
          "d": "sweep start", "x": "stop", "s": "charger stop", "r": "charger restart"}


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    port, out = sys.argv[1], sys.argv[2]
    ser = serial.Serial(port, 115200, timeout=0.1)
    print(f"Opened {port}. The Arduino restarts now; wait about 3 s.")
    t0 = time.time()
    typed = queue.Queue()

    def keyboard():
        while True:
            try:
                typed.put(input().strip())
            except EOFError:
                break

    threading.Thread(target=keyboard, daemon=True).start()
    rows = 0
    header_done = False
    buf = b""
    with open(out, "w", newline="") as f:
        try:
            while True:
                while not typed.empty():
                    k = typed.get()
                    if k.lower() == "q":
                        raise KeyboardInterrupt
                    if not k:
                        continue
                    t = time.time() - t0
                    ser.write(k[0].encode())
                    f.write(f"#MARK,{t:.2f},{k[0]},{LABELS.get(k[0], k)}\n")
                    f.flush()
                    print(f"  [{t:6.1f} s] mark '{k[0]}' ({LABELS.get(k[0], 'sent')})")

                try:
                    buf += ser.read(256)
                except serial.SerialException:
                    print("Arduino disconnected (USB cable?). Data so far is saved.")
                    break
                while b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    s = line.decode(errors="ignore").strip()
                    if not s:
                        continue
                    t = time.time() - t0
                    if s.startswith("#COLS,"):
                        if not header_done:
                            f.write("t_s," + s[6:] + "\n")
                            header_done = True
                        continue
                    if s.startswith("#"):
                        f.write(s + "\n")
                        print(f"  [{t:6.1f} s] {s[1:].strip()}")
                    elif s[0].isdigit() or s[0] == "-":
                        f.write(f"{t:.2f},{s}\n")
                        rows += 1
                        if rows % 4 == 1:
                            print(f"  [{t:6.1f} s] {s}")
                    f.flush()
        except KeyboardInterrupt:
            pass
    ser.close()
    print(f"Saved {rows} data rows to {out}")


if __name__ == "__main__":
    main()
