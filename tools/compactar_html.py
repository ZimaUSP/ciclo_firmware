#!/usr/bin/env python3
"""
compactar_html.py - remove identacao e espacos extras de um arquivo HTML,
deixando o codigo compactado e valido para o navegador.

Uso:
    python3 tools/compactar_html.py entrada.html
    python3 tools/compactar_html.py entrada.html -o saida.html
    python3 tools/compactar_html.py entrada.html -i
    cat entrada.html | python3 tools/compactar_html.py
"""
import argparse
import re
import sys

RAW_TAGS = ("pre", "code", "textarea", "script", "style")
BLOCK_TAG_RE = re.compile(
    r"(<(?:" + "|".join(RAW_TAGS) + r")\b[^>]*>.*?</(?:" + "|".join(RAW_TAGS) + r")>)",
    re.IGNORECASE | re.DOTALL,
)
HTML_COMMENT_RE = re.compile(r"<!--(?!\[if).*?-->", re.DOTALL)


def compact_style(block):
    """Remove identacao e quebras de linha dentro de <style>...</style>."""
    m = re.match(r"^(<style\b[^>]*>)(.*?)(</style>)$", block, re.IGNORECASE | re.DOTALL)
    if not m:
        return block
    open_tag, css, close_tag = m.groups()
    css = re.sub(r"/\*.*?\*/", "", css, flags=re.DOTALL)
    css = re.sub(r"\s+", " ", css).strip()
    css = re.sub(r"\s*([{}:;,])\s*", r"\1", css)
    css = css.replace(";}", "}")
    return f"{open_tag}{css}{close_tag}"


def compact_script(block):
    """Remove identacao e linhas vazias dentro de <script>...</script> sem quebrar JS."""
    m = re.match(r"^(<script\b[^>]*>)(.*?)(</script>)$", block, re.IGNORECASE | re.DOTALL)
    if not m:
        return block
    open_tag, js, close_tag = m.groups()
    lines = [line.strip() for line in js.splitlines() if line.strip()]
    return f"{open_tag}" + "\n".join(lines) + f"{close_tag}"


def compact_html_fragment(fragment):
    """Compacta um trecho HTML fora de tags especiais."""
    fragment = HTML_COMMENT_RE.sub("", fragment)
    fragment = re.sub(r">\s*\n\s*<", "><", fragment)
    fragment = re.sub(r"[ \t]*\n[ \t]*", " ", fragment)
    fragment = re.sub(r"[ \t]{2,}", " ", fragment)
    return fragment


def compact_html(html):
    """Retorna o HTML compactado preservando o conteudo de pre, code e textarea."""
    parts = BLOCK_TAG_RE.split(html)
    out = []
    for part in parts:
        if not part:
            continue
        low = part.lower()
        if low.startswith("<style"):
            out.append(compact_style(part))
        elif low.startswith("<script"):
            out.append(compact_script(part))
        elif low.startswith(("<pre", "<code", "<textarea")):
            out.append(part)
        else:
            out.append(compact_html_fragment(part))
    return "".join(out).strip()


def main():
    parser = argparse.ArgumentParser(
        description="Compacta um arquivo HTML removendo identacao e espacos extras."
    )
    parser.add_argument("entrada", nargs="?", help="Arquivo HTML de entrada (ou stdin)")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("-o", "--output", help="Arquivo de saida")
    group.add_argument("-i", "--in-place", action="store_true", help="Sobrescreve o arquivo de entrada")
    args = parser.parse_args()

    if args.in_place and not args.entrada:
        parser.error("-i/--in-place exige um arquivo de entrada.")

    if args.entrada:
        with open(args.entrada, "r", encoding="utf-8") as f:
            raw = f.read()
    else:
        raw = sys.stdin.read()

    result = compact_html(raw)

    if args.in_place:
        with open(args.entrada, "w", encoding="utf-8") as f:
            f.write(result)
    elif args.output:
        with open(args.output, "w", encoding="utf-8") as f:
            f.write(result)
    else:
        sys.stdout.write(result + "\n")


if __name__ == "__main__":
    main()
