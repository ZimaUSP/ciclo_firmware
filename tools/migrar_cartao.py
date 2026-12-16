#!/usr/bin/env python3
"""
migrar_cartao.py - prepara o cartão para o formato novo de ids e sessões

  1. Ids dos pacientes em 4 dígitos hexadecimais (0001, 0002, ...), em ordem
     alfabética dos nomes. patients.csv é reescrito nessa ordem e cada
     patients/<id antigo>.csv é renomeado para patients/<id novo>.csv.
     Pacientes que já têm id hexadecimal ficam como estão.
  2. Para cada paciente, cria uma sessão de exemplo de cada modo (Normal,
     Resistivo, Passivo): a primeira sessão do modo em patients/<id>.csv recebe
     sessions/<id>_<numero>.csv, uma cópia de sessions/base-session.csv.
     Sessões que já existem não são sobrescritas.

Uso:
    python3 tools/migrar_cartao.py /media/$USER/CARTAOCICLO            # só mostra
    python3 tools/migrar_cartao.py /media/$USER/CARTAOCICLO --aplicar  # grava
"""
import os
import re
import shutil
import sys
import unicodedata

HEX_ID = re.compile(r"^[0-9A-Fa-f]{4}$")
MODES = ("Normal", "Resistivo", "Passivo")


def sort_key(name):
    plain = unicodedata.normalize("NFKD", name).encode("ascii", "ignore").decode()
    return plain.lower()


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    apply = "--aplicar" in sys.argv
    if len(args) != 1:
        print(__doc__)
        sys.exit(2)
    root = args[0]
    patients_csv = os.path.join(root, "patients.csv")
    base = os.path.join(root, "sessions", "base-session.csv")
    if not os.path.isfile(patients_csv) or not os.path.isfile(base):
        print("Faltam patients.csv ou sessions/base-session.csv em", root)
        sys.exit(1)

    lines = open(patients_csv, encoding="utf-8-sig").read().strip().split("\n")
    header, rows = lines[0].strip(), [l.strip().split(",") for l in lines[1:] if l.strip()]

    # 1. Ids em hexadecimal
    renames = []                                    # (id antigo, id novo)
    if all(HEX_ID.match(r[1].strip()) for r in rows):
        print("Ids já estão em hexadecimal: nada a renomear.")
    else:
        rows.sort(key=lambda r: sort_key(r[0]))
        used = {int(r[1], 16) for r in rows if HEX_ID.match(r[1].strip())}
        next_id = 1
        for r in rows:
            if HEX_ID.match(r[1].strip()):
                continue
            while next_id in used:
                next_id += 1
            new = f"{next_id:04X}"
            used.add(next_id)
            renames.append((r[1].strip(), new))
            r[1] = new
        for old, new in renames:
            name = next(r[0] for r in rows if r[1] == new)
            print(f"  {name:<20} {old} -> {new}")

    # 2. Sessões de exemplo
    copies = []                                     # caminho da sessão nova
    for r in rows:
        new_id = r[1]
        old_id = next((o for o, n in renames if n == new_id), new_id)
        plist = os.path.join(root, "patients", f"{old_id}.csv")
        if not os.path.isfile(plist):
            print(f"  aviso: patients/{old_id}.csv não existe ({r[0]})")
            continue
        sessions = [l.strip().split(",") for l in open(plist, encoding="utf-8-sig").read().strip().split("\n")[1:] if l.strip()]
        for mode in MODES:
            first = next((s for s in sessions if len(s) >= 4 and s[3].strip() == mode), None)
            if first is None:
                print(f"  aviso: {r[0]} não tem sessão {mode}")
                continue
            path = os.path.join(root, "sessions", f"{new_id}_{first[0].strip()}.csv")
            if os.path.exists(path):
                continue
            copies.append(path)
    for p in copies:
        print("  nova sessão:", os.path.relpath(p, root))

    if not apply:
        print(f"\n{len(renames)} id(s) a trocar, {len(copies)} sessão(ões) a criar. "
              f"Nada foi gravado: rode com --aplicar.")
        return

    for old, new in renames:
        os.rename(os.path.join(root, "patients", f"{old}.csv"),
                  os.path.join(root, "patients", f"{new}.csv"))
    if renames:
        tmp = patients_csv + ".tmp"
        with open(tmp, "w", encoding="utf-8", newline="\n") as f:
            f.write(header + "\n")
            for r in rows:
                f.write(",".join(c.strip() for c in r) + "\n")
        os.replace(tmp, patients_csv)
    for p in copies:
        shutil.copyfile(base, p)
    print(f"\nFeito: {len(renames)} id(s) trocado(s), {len(copies)} sessão(ões) criada(s).")


if __name__ == "__main__":
    main()
