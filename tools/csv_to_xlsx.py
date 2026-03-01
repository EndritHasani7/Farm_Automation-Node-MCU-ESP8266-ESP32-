import csv
import math
import sys
from pathlib import Path
import xlsxwriter

# ===================== AXIS LIMITS =====================
TEMP_YMIN, TEMP_YMAX = 15, 50
WATER_YMIN, WATER_YMAX = 0, 100
DIG_YMIN, DIG_YMAX = 0, 1

WATER_RAW_MAX = 4095  # ADC max -> 100%
# ======================================================


def is_number(x: str) -> bool:
    try:
        float(x)
        return True
    except:
        return False


def parse_row(row):
    # expected CSV:
    # t_ms, flame, water_raw, hall, temp_c
    if len(row) < 5:
        return None

    if row[0].strip().lower() in ("t_ms", "time", ""):
        return None

    if row[4].strip().lower() == "nan":
        return None

    if not all(is_number(v) for v in row[:5]):
        return None

    t_ms = int(float(row[0]))
    flame = int(float(row[1]))
    water_raw = int(float(row[2]))
    hall = int(float(row[3]))
    temp_c = float(row[4])

    if flame < 0 or water_raw < 0 or hall < 0:
        return None
    if math.isnan(temp_c):
        return None

    return t_ms, flame, water_raw, hall, temp_c


def water_raw_to_pct(water_raw: int) -> float:
    pct = (water_raw / WATER_RAW_MAX) * 100.0
    return max(0.0, min(100.0, pct))


def make_monotonic_time_seconds(t_ms_list):
    offset = 0
    last = t_ms_list[0]
    out = []
    last_ts = None

    for t in t_ms_list:
        if t < last:
            offset += last

        ts = (t + offset) / 1000.0

        # ensure strictly increasing time
        if last_ts is not None and ts <= last_ts:
            ts = last_ts + 0.001

        out.append(ts)
        last = t
        last_ts = ts

    return out


def add_xy_chart(wb, ws, title, y_col, y_min, y_max, cell, last_row):
    chart = wb.add_chart({"type": "scatter", "subtype": "straight"})
    chart.set_title({"name": title})
    chart.set_x_axis({"name": "Time (s)"})
    chart.set_y_axis({"name": title, "min": y_min, "max": y_max})
    chart.set_legend({"none": True})

    chart.add_series({
        "categories": ["data", 1, 0, last_row, 0],  # t_s
        "values":     ["data", 1, y_col, last_row, y_col],
        "line": {"width": 1.25},
    })

    chart.set_size({"width": 980, "height": 280})
    ws.insert_chart(cell, chart)


def main():
    if len(sys.argv) < 2:
        print("Usage: python tools/csv_to_xlsx.py csv_data\\sensors.csv")
        sys.exit(1)

    csv_path = Path(sys.argv[1])
    if not csv_path.exists():
        print("CSV file not found")
        sys.exit(1)

    xlsx_path = csv_path.with_suffix(".xlsx")

    # -------- read CSV --------
    t_ms_vals, flame_vals, water_raw_vals, hall_vals, temp_vals = [], [], [], [], []

    with open(csv_path, newline="", encoding="utf-8") as f:
        reader = csv.reader(f)
        for row in reader:
            parsed = parse_row(row)
            if parsed is None:
                continue
            t_ms, flame, water_raw, hall, temp_c = parsed
            t_ms_vals.append(t_ms)
            flame_vals.append(flame)
            water_raw_vals.append(water_raw)
            hall_vals.append(hall)
            temp_vals.append(temp_c)

    if len(t_ms_vals) < 2:
        print("[ERROR] Not enough valid data rows.")
        sys.exit(2)

    t_s_vals = make_monotonic_time_seconds(t_ms_vals)
    water_pct_vals = [water_raw_to_pct(w) for w in water_raw_vals]

    print(f"[OK] Valid rows loaded: {len(t_ms_vals)}")
    print(f"[OK] Writing Excel: {xlsx_path}")

    # -------- write XLSX --------
    wb = xlsxwriter.Workbook(str(xlsx_path))
    ws = wb.add_worksheet("data")

    # ----- Excel formats -----
    header_fmt = wb.add_format({
        "bold": True,
        "border": 1,
        "align": "center",
        "valign": "vcenter"
    })

    cell_fmt = wb.add_format({
        "border": 1
    })

    headers = ["Time_s", "t_ms_raw", "Flame", "Water_raw", "Water_pct", "Hall-effect", "Temp_c"]

    for c, h in enumerate(headers):
        ws.write(0, c, h, header_fmt)

    for i in range(len(t_ms_vals)):
        r = i + 1
        ws.write_number(r, 0, t_s_vals[i], cell_fmt)
        ws.write_number(r, 1, t_ms_vals[i], cell_fmt)
        ws.write_number(r, 2, flame_vals[i], cell_fmt)
        ws.write_number(r, 3, water_raw_vals[i], cell_fmt)
        ws.write_number(r, 4, water_pct_vals[i], cell_fmt)
        ws.write_number(r, 5, hall_vals[i], cell_fmt)
        ws.write_number(r, 6, temp_vals[i], cell_fmt)

    # Column widths
    ws.set_column("A:A", 10)
    ws.set_column("B:B", 12)
    ws.set_column("C:F", 11)
    ws.set_column("G:G", 10)

    last_row = len(t_ms_vals)

    # Charts
    add_xy_chart(wb, ws, "Temperature - NTC (°C)", 6, TEMP_YMIN, TEMP_YMAX, "I2", last_row)
    add_xy_chart(wb, ws, "Water Sensor (%)",        4, WATER_YMIN, WATER_YMAX, "I20", last_row)
    add_xy_chart(wb, ws, "Hall Effect Sensor (0/1)",       5, DIG_YMIN,  DIG_YMAX,  "I38", last_row)
    add_xy_chart(wb, ws, "Flame Sensor (0/1)",      2, DIG_YMIN,  DIG_YMAX,  "I56", last_row)

    wb.close()
    print("[DONE] Excel generated successfully.")


if __name__ == "__main__":
    main()
