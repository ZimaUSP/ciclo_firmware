#!/usr/bin/env python3
"""
check_sd.py - read-only check of a Tela Ciclo SD card (or a staging folder).

Usage:
    python3 tools/check_sd.py /media/$USER/SDCARD

It never writes anything. It checks that the layout and every CSV match what
the website and the ESP32 sketch expect, and prints ERROR / WARN lines.
Exit code 0 = no errors (warnings allowed), 1 = errors found.

Expected layout:
    index.html.gz               (or index.html)
    patients.csv                nome,id,normal,resistivo,passivo
    patients/<id>.csv           numero,distancia,rpm,modo,data
    sessions/base-session.csv   tempo,rpm,velocidade,forcaAssistiva,forcaOpositora
    wifi/redes.csv              ssid,senha (redes Wi-Fi da tela)
"""
import gzip
import os
import re
import sys

ID_RE = re.compile(r"^[A-Za-z0-9_-]{1,40}$")      # same rule as the sketch
NUM_RE = re.compile(r"^-?\d+(\.\d+)?$")            # dot decimals only
INT_RE = re.compile(r"^\d+$")
DATE_RE = re.compile(r"^\d{1,2}/\d{1,2}/\d{4}$")   # DD/MM/YYYY
MODES = {"Normal", "Resistivo", "Passivo"}

errors = []
warnings = []


def err(msg):
    errors.append(msg)


def warn(msg):
    warnings.append(msg)


def find(root, rel):
    """Return the real path of rel under root, matching case-insensitively
    (FAT is case-insensitive, so the ESP32 will find it either way)."""
    path = root
    for part in rel.split("/"):
        if not os.path.isdir(path):
            return None
        exact = os.path.join(path, part)
        if os.path.exists(exact):
            path = exact
            continue
        match = [n for n in os.listdir(path) if n.lower() == part.lower()]
        if not match:
            return None
        path = os.path.join(path, match[0])
    return path


def read_rows(path, label, n_cols):
    """Read a CSV the way the site does: split lines on '\\n', skip the header,
    skip blank lines, split on ',' and trim. Returns a list of (line_no, fields)."""
    raw = open(path, "rb").read()
    try:
        text = raw.decode("utf-8-sig")
    except UnicodeDecodeError:
        err(f"{label}: not UTF-8 (probably saved by Excel as Windows-1252). "
            f"Convert it: iconv -f WINDOWS-1252 -t UTF-8")
        text = raw.decode("latin-1")

    lines = text.strip().split("\n")
    if not lines or not lines[0].strip():
        err(f"{label}: file is empty")
        return []
    header = lines[0]
    if ";" in header and "," not in header:
        err(f"{label}: uses ';' between columns. The site needs ','. "
            f"(If decimals use ',', change them to '.' first, then ';' to ',')")
        return []
    if len(lines) == 1:
        warn(f"{label}: has a header but no data rows")

    rows = []
    for i, line in enumerate(lines[1:], start=2):
        if not line.strip():
            continue
        if '"' in line:
            warn(f"{label} line {i}: contains quotes; the site does not remove them")
        fields = [f.strip() for f in line.split(",")]
        if len(fields) != n_cols:
            err(f"{label} line {i}: {len(fields)} columns, expected {n_cols} "
                f"(a ',' inside a value or a decimal comma?): {line.strip()!r}")
            continue
        rows.append((i, fields))
    return rows


def check_site(root):
    gz = find(root, "index.html.gz")
    plain = find(root, "index.html")
    if gz:
        try:
            head = gzip.open(gz).read(200).lstrip().lower()
            if not head.startswith(b"<!doctype html") and not head.startswith(b"<html"):
                err("index.html.gz: does not contain an HTML page")
        except OSError:
            err("index.html.gz: not a valid gzip file (do not rename index.html to .gz)")
        if plain:
            warn("both index.html.gz and index.html exist; the board serves "
                 "index.html.gz, so make sure it is the current build")
    elif plain:
        warn("only index.html (uncompressed) found; it works, but index.html.gz "
             "loads about 3x faster")
    else:
        err("site missing: put index.html.gz in the root of the card")


def check_patients(root):
    path = find(root, "patients.csv")
    if not path:
        err("patients.csv missing from the root of the card")
        return set()
    ids = set()
    for line, (nome, pid, normal, resistivo, passivo) in read_rows(path, "patients.csv", 5):
        where = f"patients.csv line {line}"
        if not nome:
            warn(f"{where}: empty name")
        if not ID_RE.match(pid):
            err(f"{where}: id {pid!r} is not allowed. Use only letters, digits, "
                f"'_' and '-' (no spaces, no accents); it becomes the file name")
            continue
        if pid.lower() in {i.lower() for i in ids}:
            err(f"{where}: id {pid!r} is repeated")
        ids.add(pid)
        for name, v in (("normal", normal), ("resistivo", resistivo), ("passivo", passivo)):
            if not INT_RE.match(v):
                warn(f"{where}: {name} = {v!r} is not a whole number (site shows 0)")
    if not ids:
        warn("patients.csv: no valid patients")
    return ids


def check_patient_files(root, ids):
    folder = find(root, "patients")
    if not folder or not os.path.isdir(folder):
        if ids:
            err("folder patients/ missing")
        return
    for pid in sorted(ids):
        path = find(root, f"patients/{pid}.csv")
        label = f"patients/{pid}.csv"
        if not path:
            # The site also tries /<id>.csv in the root
            if find(root, f"{pid}.csv"):
                warn(f"{label} missing, but /{pid}.csv is in the root (works as a fallback)")
            else:
                err(f"{label} missing: patient {pid!r} will show an error on the site")
            continue
        numeros = set()
        for line, (numero, distancia, rpm, modo, data) in read_rows(path, label, 5):
            where = f"{label} line {line}"
            if not INT_RE.match(numero):
                warn(f"{where}: numero {numero!r} is not a whole number")
            elif numero in numeros:
                warn(f"{where}: session number {numero} is repeated")
            numeros.add(numero)
            if not NUM_RE.match(distancia):
                warn(f"{where}: distancia {distancia!r} is not a number with '.' decimals")
            if not NUM_RE.match(rpm):
                warn(f"{where}: rpm {rpm!r} is not a number with '.' decimals")
            if modo not in MODES:
                warn(f"{where}: modo {modo!r} is not one of {sorted(MODES)}")
            if not DATE_RE.match(data):
                warn(f"{where}: data {data!r} is not DD/MM/YYYY")
    known = {i.lower() + ".csv" for i in ids}
    for name in sorted(os.listdir(folder)):
        if name.lower().endswith(".csv") and name.lower() not in known:
            warn(f"patients/{name}: no patient with this id in patients.csv; "
                 f"the site will never open it (rename it to <id>.csv?)")


def check_session(root):
    path = find(root, "sessions/base-session.csv")
    label = "sessions/base-session.csv"
    if not path:
        if find(root, "base-session.csv"):
            warn(f"{label} missing, but /base-session.csv is in the root (works as a fallback)")
            path, label = find(root, "base-session.csv"), "base-session.csv"
        else:
            err(f"{label} missing: the session chart will show an error")
            return
    names = ["rpm", "velocidade", "forcaAssistiva", "forcaOpositora"]
    rows = read_rows(path, label, 5)
    for line, fields in rows:
        for name, v in zip(names, fields[1:]):
            if not NUM_RE.match(v):
                warn(f"{label} line {line}: {name} = {v!r} is not a number with "
                     f"'.' decimals (chart shows 0)")


def check_wifi(root):
    """wifi/redes.csv: cabeçalho ssid,senha e uma rede por linha. A senha é tudo
    depois da primeira vírgula. Nunca mostra as senhas."""
    path = find(root, "wifi/redes.csv")
    if not path:
        warn("wifi/redes.csv missing: the screen will have no Wi-Fi networks to choose")
        return
    raw = open(path, "rb").read()
    try:
        text = raw.decode("utf-8-sig")
    except UnicodeDecodeError:
        err("wifi/redes.csv: not UTF-8. Convert it: iconv -f WINDOWS-1252 -t UTF-8")
        return
    lines = text.strip().split("\n")
    count = 0
    for i, line in enumerate(lines[1:], start=2):
        if not line.strip():
            continue
        if "," not in line:
            err(f"wifi/redes.csv line {i}: no ',' between network name and password")
            continue
        ssid, password = (p.strip() for p in line.split(",", 1))
        if not ssid:
            err(f"wifi/redes.csv line {i}: empty network name")
            continue
        if len(ssid.encode("utf-8")) > 32:
            err(f"wifi/redes.csv line {i}: network name longer than 32 bytes")
        if password and not 8 <= len(password) <= 63:
            warn(f"wifi/redes.csv line {i}: password for {ssid!r} has {len(password)} "
                 f"characters (WPA passwords have 8 to 63)")
        count += 1
    if count == 0:
        warn("wifi/redes.csv: no networks")
    elif count > 8:
        warn(f"wifi/redes.csv: {count} networks, the board only reads the first 8")


def check_names(root):
    for dirpath, _, files in os.walk(root):
        rel = os.path.relpath(dirpath, root)
        if rel.startswith(".") and rel != ".":
            continue
        for name in files:
            shown = name if rel == "." else f"{rel}/{name}"
            if name.endswith(".tmp"):
                warn(f"{shown}: leftover temp file")
            elif name.lower().endswith(".csv"):
                stem = name[:-4]
                if not ID_RE.match(stem):
                    warn(f"{shown}: name has characters the board refuses to serve "
                         f"(only letters, digits, '_' and '-')")


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        sys.exit(2)
    root = sys.argv[1]
    if not os.path.isdir(root):
        print(f"Not a folder: {root}")
        sys.exit(2)

    check_site(root)
    ids = check_patients(root)
    check_patient_files(root, ids)
    check_session(root)
    check_wifi(root)
    check_names(root)

    for m in errors:
        print("ERROR", m)
    for m in warnings:
        print("WARN ", m)
    print(f"\n{len(errors)} error(s), {len(warnings)} warning(s), "
          f"{len(ids)} patient(s) in patients.csv")
    sys.exit(1 if errors else 0)


if __name__ == "__main__":
    main()
