#!/usr/bin/env python3
"""
reduzir_imagens.py - reduz as imagens exportadas pelo SquareLine para o tamanho
em que aparecem na tela.

O SquareLine exporta cada imagem no tamanho original (ex.: 503x496, ~1 MB cada
em 32 bits) e usa lv_img_set_zoom() para mostrar pequena. Isso não cabe na
memória da ESP32. Este script, para cada ui_img_*.c:
  1. acha em qual tela a imagem é usada e com qual zoom;
  2. reduz a imagem para (largura * zoom / 256) x (altura * zoom / 256);
  3. comenta a linha lv_img_set_zoom(), porque a imagem já está no tamanho final.
A aparência na tela fica a mesma. As imagens originais, em PNG, ficam em assets/tela/.

Uso (depois de exportar a interface do SquareLine para libraries/ui):
    python3 tools/reduzir_imagens.py libraries/ui

Rodar de novo não muda nada: imagens sem zoom ativo são deixadas como estão.
"""
import glob
import os
import re
import sys


def resize_bgra(data, w, h, nw, nh):
    """Redução por média de área, com alfa pré-multiplicado. Pixels em B,G,R,A
    (LVGL 8, LV_COLOR_DEPTH 32, LV_IMG_CF_TRUE_COLOR_ALPHA)."""
    out = bytearray(nw * nh * 4)
    for oy in range(nh):
        y0 = oy * h // nh
        y1 = max((oy + 1) * h // nh, y0 + 1)
        for ox in range(nw):
            x0 = ox * w // nw
            x1 = max((ox + 1) * w // nw, x0 + 1)
            sb = sg = sr = sa = 0
            n = 0
            for y in range(y0, y1):
                row = y * w
                for x in range(x0, x1):
                    i = (row + x) * 4
                    a = data[i + 3]
                    sb += data[i] * a
                    sg += data[i + 1] * a
                    sr += data[i + 2] * a
                    sa += a
                    n += 1
            o = (oy * nw + ox) * 4
            if sa:
                out[o] = min(255, round(sb / sa))
                out[o + 1] = min(255, round(sg / sa))
                out[o + 2] = min(255, round(sr / sa))
            out[o + 3] = round(sa / n)
    return out


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        sys.exit(2)
    ui_dir = sys.argv[1]
    screens = {}
    for path in glob.glob(os.path.join(ui_dir, "ui_*.c")):
        if not os.path.basename(path).startswith("ui_img_"):
            screens[path] = open(path, encoding="utf-8").read()

    for img_path in sorted(glob.glob(os.path.join(ui_dir, "ui_img_*.c"))):
        name = os.path.basename(img_path)[:-2]          # ui_img_zima_png
        src = open(img_path, encoding="utf-8").read()

        # Onde a imagem é usada e com qual zoom
        uses = []
        for spath, s in screens.items():
            for m in re.finditer(r"lv_img_set_src\((\w+), &" + name + r"\);", s):
                obj = m.group(1)
                zm = re.search(r"^(\s*)lv_img_set_zoom\(" + obj + r", (\d+)\);", s, re.M)
                uses.append((spath, obj, int(zm.group(2)) if zm else 256))
        if not uses:
            print(f"{name}: não é usada em nenhuma tela, ignorada")
            continue
        zooms = {z for _, _, z in uses}
        if len(zooms) > 1:
            print(f"{name}: usada com zooms diferentes {sorted(zooms)}, ignorada")
            continue
        zoom = zooms.pop()
        if zoom >= 256:
            print(f"{name}: sem redução (zoom {zoom})")
            continue

        w = int(re.search(r"\.header\.w = (\d+),", src).group(1))
        h = int(re.search(r"\.header\.h = (\d+),", src).group(1))
        m = re.search(r"(const LV_ATTRIBUTE_MEM_ALIGN uint8_t " + name +
                      r"_data\[\]\s*=\s*\{)(.*?)(\};)", src, re.S)
        data = bytes(int(b, 16) for b in re.findall(r"0x([0-9A-Fa-f]{2})", m.group(2)))
        if len(data) != w * h * 4:
            print(f"{name}: tamanho inesperado ({len(data)} bytes para {w}x{h}), ignorada")
            continue

        nw, nh = max(1, round(w * zoom / 256)), max(1, round(h * zoom / 256))
        small = resize_bgra(data, w, h, nw, nh)
        rows = "\n".join("    " + ",".join(f"0x{b:02X}" for b in small[i:i + 32]) + ","
                         for i in range(0, len(small), 32))
        src = src[:m.start()] + m.group(1) + "\n" + rows + "\n" + m.group(3) + src[m.end():]
        src = src.replace(f".header.w = {w},", f".header.w = {nw},", 1)
        src = src.replace(f".header.h = {h},", f".header.h = {nh},", 1)
        src = src.replace("// IMAGE DATA:",
                          f"// Reduzida de {w}x{h} para {nw}x{nh} (zoom {zoom}/256) por tools/reduzir_imagens.py\n"
                          "// IMAGE DATA:", 1)
        open(img_path, "w", encoding="utf-8").write(src)

        for spath, obj, _ in uses:
            s = screens[spath]
            s = re.sub(r"^(\s*)(lv_img_set_zoom\(" + obj + r", \d+\);)",
                       r"\1// \2  -> imagem já reduzida por tools/reduzir_imagens.py",
                       s, count=1, flags=re.M)
            screens[spath] = s
            open(spath, "w", encoding="utf-8").write(s)

        print(f"{name}: {w}x{h} ({len(data)} bytes) -> {nw}x{nh} ({len(small)} bytes)")


if __name__ == "__main__":
    main()
