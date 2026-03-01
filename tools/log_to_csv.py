import csv
import sys
from pathlib import Path
import serial

# -------- SETTINGS --------
BAUD = 115200
DEFAULT_PORT = "COM6"

OUT_FILE = Path("csv_data") / "sensors.csv"
OUT_FILE.parent.mkdir(parents=True, exist_ok=True)

HEADER = ["t_ms", "flame", "water_raw", "hall", "temp_c"]
# --------------------------


def parse_line(line: str):
    parts = [p.strip() for p in line.split(",")]
    if len(parts) != 5:
        return None
    try:
        return [
            int(parts[0]),      # t_ms
            int(parts[1]),      # flame
            int(parts[2]),      # water_raw
            int(parts[3]),      # hall
            float(parts[4])     # temp_c
        ]
    except ValueError:
        return None


def main():
    port = sys.argv[1] if len(sys.argv) > 1 else DEFAULT_PORT

    print(f"[INFO] Logging from {port} @ {BAUD}")
    print(f"[INFO] Writing to {OUT_FILE}")
    print("[INFO] CLOSE PlatformIO Serial Monitor first!")
    print("[INFO] Press Ctrl+C to stop logging.\n")

    ser = serial.Serial(port=port, baudrate=BAUD, timeout=2)

    write_header = (not OUT_FILE.exists()) or (OUT_FILE.stat().st_size == 0)
    rows = 0

    try:
        with open(OUT_FILE, "a", newline="", encoding="utf-8") as f:
            writer = csv.writer(f)

            if write_header:
                writer.writerow(HEADER)

            while True:
                raw = ser.readline().decode(errors="ignore").strip()
                if not raw:
                    continue

                # skip device header
                if raw.startswith("t_ms,flame,water_raw,hall,temp_c"):
                    continue

                parsed = parse_line(raw)
                if parsed is None:
                    continue

                writer.writerow(parsed)
                f.flush()
                rows += 1

                if rows % 50 == 0:
                    print(f"[INFO] {rows} rows saved...")

    except KeyboardInterrupt:
        print(f"\n[INFO] Stopped. Total rows saved: {rows}")

    finally:
        ser.close()
        print(f"[INFO] CSV saved at: {OUT_FILE}")


if __name__ == "__main__":
    main()
