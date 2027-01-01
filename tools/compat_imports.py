#!/usr/bin/env python3
"""Compare x86_64 system imports with the native runner's exact export table.

The inventory covers every Mach-O in the inputs, including optional helpers.
It does not infer runtime reachability or API semantics from a symbol match.
"""
import argparse
from collections import defaultdict
from pathlib import Path
import subprocess

from macho_scan import collect_macho_files, is_system_library


def add_system_imports(imports, images):
    for image in images:
        for item in image["imports"]:
            name, symbol = item["library"], item["symbol"]
            if is_system_library(name):
                # A strong reference anywhere takes precedence over a weak one.
                imports[name][symbol] = imports[name].get(symbol, False) or not item["weak"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("inputs", nargs="+", type=Path, help="Mach-O files or .app bundles")
    parser.add_argument("--library", help="list symbols for this install name or basename")
    parser.add_argument("--runner", type=Path, default=Path(__file__).resolve().parents[1]
                        / "build/compat/macho-run")
    args = parser.parse_args()
    try:
        output = subprocess.check_output([args.runner, "--exports"], text=True)
    except (OSError, subprocess.CalledProcessError) as error:
        parser.error(f"{error} (build the runner with make -C compat)")
    exports = set(output.splitlines())

    imports = defaultdict(dict)
    for path in args.inputs:
        slices, errors, _ = collect_macho_files(str(path), {"x86_64"})
        if errors:
            parser.error(f"{path}: {len(errors)} scan error(s), first: {errors[0]['error']}")
        if not slices:
            parser.error(f"{path}: no x86_64 Mach-O found")
        add_system_imports(imports, slices)

    if args.library:
        imports = {name: refs for name, refs in imports.items()
                   if args.library in (name, Path(name).name)}
        if not imports:
            parser.error(f"no imports from {args.library}")
        print("library\tsymbol\tkind\tstatus")
    else:
        print("library\tstrong\tbound_strong\tmissing_strong\tmissing_weak")
    for name, refs in sorted(imports.items()):
        missing = optional = 0
        for symbol, strong in sorted(refs.items()):
            bound = f"{name}\t{symbol}" in exports
            if not bound:
                if strong:
                    missing += 1
                else:
                    optional += 1
            if args.library:
                print(name, symbol, "strong" if strong else "weak",
                      "bound" if bound else "missing", sep="\t")
        if not args.library:
            total = sum(refs.values())
            print(name, total, total - missing, missing, optional, sep="\t")


if __name__ == "__main__":
    main()
