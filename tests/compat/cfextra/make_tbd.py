#!/usr/bin/env python3
"""Merge stock CoreFoundation.tbd symbols with cf_extra bindings into one .tbd."""
import re
import sys
from pathlib import Path

CF_INSTALL_NAME = "/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation"


def extract_stock_symbols(text: str) -> list[str]:
    m = re.search(r"\bsymbols\s*:\s*\[(.*?)\]", text, re.S)
    if not m:
        raise SystemExit("could not find symbols array in stock .tbd")
    tokens = re.split(r"[\s,]+", m.group(1).strip())
    syms = [t for t in tokens if t.startswith("_") and re.fullmatch(r"_[A-Za-z0-9_$]+", t)]
    if not syms:
        raise SystemExit("stock .tbd symbols array is empty")
    return syms


def main() -> None:
    if len(sys.argv) != 4:
        raise SystemExit("usage: make_tbd.py <stock CoreFoundation.tbd> <bindings.txt> <out.tbd>")
    stock = Path(sys.argv[1]).read_text()
    stock_syms = extract_stock_symbols(stock)
    binding_text = Path(sys.argv[2]).read_text()
    new_syms = []
    for line in binding_text.splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        m = re.match(r'^BIND\("([^"]+)",\s*"([^"]+)",\s*&cf_extra::[A-Za-z0-9_]+\),?$', line)
        if not m or m.group(1) != CF_INSTALL_NAME:
            raise SystemExit(f"invalid binding line for CoreFoundation: {line}")
        new_syms.append(m.group(2))
    merged = sorted(set(stock_syms) | set(new_syms))
    lines = [
        "--- !tapi-tbd",
        "tbd-version: 4",
        "targets: [ x86_64-macos ]",
        f"install-name: '{CF_INSTALL_NAME}'",
        "exports:",
        "  - targets: [ x86_64-macos ]",
        "    symbols: [ " + ", ".join(merged) + " ]",
        "...",
        "",
    ]
    Path(sys.argv[3]).write_text("\n".join(lines))
    print(f"merged tbd: stock={len(set(stock_syms))} added={len(set(new_syms) - set(stock_syms))} total={len(merged)}")


if __name__ == "__main__":
    main()
