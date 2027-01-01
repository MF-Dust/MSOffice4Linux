#!/usr/bin/env python3
"""Inventory static x86_64 startup dependencies against a macho-run --exports snapshot.

Reads one .app, never loads it or probes the host for its dependencies. JSON on
stdout describes declared demand, not execution or a guarantee of compatibility.
"""
import argparse
from collections import Counter, defaultdict
import hashlib
import json
import os
from pathlib import Path
import plistlib
import sys
from xml.parsers.expat import ExpatError

import macho_scan as mo
from compat_imports import add_system_imports


# Image::parse in compat/macho_run.cpp. These are feature checks, not a second
# implementation of LLVM's Mach-O validation, relocation or bind interpreter.
DYLD_INFO = {mo.LC_DYLD_INFO, mo.LC_DYLD_INFO_ONLY}
SUPPORTED = DYLD_INFO | {
    mo.LC_SEGMENT_64, mo.LC_MAIN, mo.LC_RPATH, mo.LC_ID_DYLIB,
    mo.LC_LOAD_DYLIB, mo.LC_LOAD_WEAK_DYLIB, mo.LC_BUILD_VERSION,
    mo.LC_VERSION_MIN_MACOSX, mo.LC_SYMTAB, mo.LC_DYSYMTAB,
    0xe, 0x1b, 0x2a, 0x26, 0x29, 0x1d,  # dylinker, UUID, source, starts, data, signature
}
MACOS = 'Contents/MacOS'
FRAMEWORKS = 'Contents/Frameworks'


def d4_directory(spec, loader):
    base, _, suffix = spec.partition('/')
    directory = {'@executable_path': MACOS, '@loader_path': loader}.get(base)
    return (directory in (MACOS, FRAMEWORKS) and
            ('/' not in spec or (directory == MACOS and suffix == '../Frameworks')))


def loader_issues(image, is_main):
    flags = image['flags']
    cmds = set(image['load_commands'])
    types = {s['flags'] & 0xff for s in image['sections']}
    issues = []
    if 'fat_offset' in image or image['bits'] != 64 or image['endianness'] != 'little':
        issues.append('not_thin_x86_64')
    if not flags & mo.MH_TWOLEVEL or flags & 0x100 or image['filetype'] != (2 if is_main else 6):
        issues.append('image_type_or_namespace')
    if is_main and not flags & 0x200000:
        issues.append('not_pie')
    if flags & mo.MH_WEAK_DEFINES:
        issues.append('weak_defines')
    if flags & 0x800000 or types.intersection(range(0x11, 0x16)):
        issues.append('tls')
    if 0xa in types:
        issues.append('terminators')
    if image['weak_bind_size']:
        issues.append('weak_bind')
    if mo.LC_DYLD_CHAINED_FIXUPS in cmds:
        issues.append('chained_fixups')
    if not cmds & DYLD_INFO:
        issues.append('missing_dyld_info')
    if is_main and not image['entryoff']:
        issues.append('missing_entry')
    if not is_main and cmds & {mo.LC_MAIN, 0xe}:
        issues.append('executable_command_in_dylib')
    if mo.LC_BUILD_VERSION in cmds and image['platform'] != 'macOS':
        issues.append('not_macos')
    if not is_main and image['export_flags']:
        issues.append('export_flags')
    if any(not d4_directory(rp, os.path.dirname(image['relative_path'])) for rp in image['rpaths']):
        issues.append('rpath')
    for cmd in sorted(cmds - SUPPORTED - {mo.LC_DYLD_CHAINED_FIXUPS}):
        issues.append(f'load_command:{cmd:#x}')
    return issues


def bundle_path(path, links):
    """Resolve only relative links recorded inside the bundle, without filesystem access."""
    if not path or path.startswith('/'):
        return None
    pending = path.split('/')[::-1]
    parts = []
    hops = 0
    while pending:
        part = pending.pop()
        if part in ('', '.'):
            continue
        if part == '..':
            if not parts:
                return None
            parts.pop()
            continue
        parts.append(part)
        link = links.get('/'.join(parts))
        if link is not None:
            hops += 1
            if hops > 40 or link.startswith('/'):
                return None
            parts.pop()
            pending.extend(reversed(link.split('/')))
    return '/'.join(parts)


def closure(root, images, links=None):
    """DFS in load-command order. Only look up paths in the scanned inventory.

    Resolve versioned frameworks for *analysis* even when D4 would reject the
    path. Never guess by basename/ID or probe the host's file system.
    """
    seen, active, edges = set(), set(), []
    links = links or {}

    def visit(path, inherited):
        seen.add(path)
        active.add(path)
        image = images[path]
        loader = os.path.dirname(path)

        def expand(spec):
            base, _, suffix = spec.partition('/')
            directory = {'@executable_path': os.path.dirname(root), '@loader_path': loader}.get(base)
            if directory is not None:
                return os.path.join(directory, suffix)

        own = [expand(rp) for rp in image['rpaths']]
        search = list(dict.fromkeys(rp for rp in own + inherited if rp is not None))
        for dep in image['dylibs']:
            name, kind = dep['install_name'], dep['load_type']
            edge = dict(dep, source=path, target=None, issues=[])
            edges.append(edge)
            if mo.is_system_library(name):
                edge['scope'] = 'system'
                continue
            if name.startswith('@rpath/'):
                candidates = (os.path.join(rp, name[7:]) for rp in search)
            else:
                candidates = [expand(name)]
            target = None
            for candidate in candidates:
                resolved = bundle_path(candidate, links)
                if resolved in images:
                    target = resolved
                    if resolved != os.path.normpath(candidate):
                        edge['issues'].append('bundle_symlink')
                    break
            edge.update(scope='bundle' if target else 'unresolved', target=target)
            spec, _, filename = name.rpartition('/')
            if '.framework/' in name:
                edge['issues'].append('framework_path')
            elif (not filename.endswith('.dylib') or filename[:-6] in ('', '.', '..') or
                  (spec != '@rpath' and not d4_directory(spec, loader))):
                edge['issues'].append('unsupported_path')
            if not target:
                if kind not in ('weak', 'lazy'):
                    edge['issues'].append('unresolved')
                continue
            if images[target]['install_name'] != name:
                edge['issues'].append('install_name_mismatch')
            if target in active:
                edge['issues'].append('cycle')
            elif target not in seen and kind != 'lazy':
                visit(target, search)
        active.remove(path)

    visit(root, [])
    return seen, edges


def required_images(root, edges):
    # A second pass handles a shared library discovered first through a weak edge.
    deps = defaultdict(set)
    for edge in edges:
        if edge['target'] and edge['load_type'] not in ('weak', 'lazy'):
            deps[edge['source']].add(edge['target'])
    required, pending = set(), {root}
    while pending:
        path = pending.pop()
        required.add(path)
        pending.update(deps[path] - required)
    return required


def system_imports(images, exports):
    refs = defaultdict(dict)
    add_system_imports(refs, images)
    return [{'library': lib, 'symbol': symbol, 'weak': not strong, 'bound': (lib, symbol) in exports}
            for lib, symbols in sorted(refs.items()) for symbol, strong in sorted(symbols.items())]


def counts(rows):
    return {'strong': sum(not r['weak'] for r in rows),
            'bound_strong': sum(not r['weak'] and r['bound'] for r in rows),
            'weak': sum(r['weak'] for r in rows),
            'bound_weak': sum(r['weak'] and r['bound'] for r in rows)}


def image_summary(image, is_main):
    sections = image['sections']
    segments = [s for s in image['segments'] if s['vmaddr'] or s['filesize'] or s['initprot']]
    span = max((s['vmaddr'] + s['vmsize'] for s in segments), default=0)
    span -= min((s['vmaddr'] for s in segments), default=0)
    slots = Counter()
    for section in sections:
        kind = section['flags'] & 0xff
        if kind in (9, 0x16, 10):
            slots[kind] += section['size'] // (4 if kind == 0x16 else 8)
    return {'path': image['relative_path'], 'issues': loader_issues(image, is_main),
            'flags': hex(image['flags']), 'weak_bind_bytes': image['weak_bind_size'],
            'entryoff': image['entryoff'], 'rpaths': image['rpaths'], 'export_flags': image['export_flags'],
            'mapped_bytes_4k': (span + 4095) & ~4095,
            'initializers': slots[9] + slots[0x16], 'terminators': slots[10],
            'objc_sections': any(s['sectname'].startswith('__objc_') for s in sections),
            'special_imports': sum(mo.is_special_token(i['library']) for i in image['imports']),
            'metadata_warnings': image['unsupported'] + image['objc'].get('errors', [])}


def inventory(app, export_data):
    exports = set()
    for line in export_data.decode().splitlines():
        pair = line.split('\t')
        if len(pair) != 2 or not all(pair) or not mo.is_system_library(pair[0]):
            raise ValueError('expected macho-run --exports TSV')
        exports.add(tuple(pair))
    if not exports:
        raise ValueError('empty export table')
    plist = app / 'Contents/Info.plist'
    if (app.is_symlink() or app.suffix != '.app' or plist.parent.is_symlink() or
            plist.is_symlink() or not plist.is_file()):
        raise ValueError('expected an .app directory with a regular Contents/Info.plist')
    with plist.open('rb') as f:
        info = plistlib.load(f)
    name = info.get('CFBundleExecutable') if isinstance(info, dict) else None
    if not isinstance(name, str) or name in ('', '.', '..') or '/' in name or '\0' in name:
        raise ValueError('invalid CFBundleExecutable')
    root = f'{MACOS}/{name}'
    links = {}
    slices, errors, _ = mo.collect_macho_files(str(app), {'x86_64'}, links=links)
    if errors:
        raise ValueError(f"{len(errors)} scan error(s), first: {errors[0]['path']}: {errors[0]['error']}")
    images = {s['relative_path']: s for s in slices}
    if len(images) != len(slices) or root not in images or images[root]['filetype'] != 2:
        raise ValueError('expected one x86_64 slice per image and an MH_EXECUTE main executable')
    reachable, edges = closure(root, images, links)
    required = required_images(root, edges)
    startup = [images[p] for p in sorted(reachable)]
    details = [dict(image_summary(s, s['relative_path'] == root), required=s['relative_path'] in required)
               for s in startup]
    mapped = sum(d['mapped_bytes_4k'] for d in details)
    provided = {lib for lib, _ in exports}
    refs = system_imports(startup, exports)
    by_library = defaultdict(list)
    for r in refs:
        by_library[r['library']].append(r)
    for edge in edges:
        if edge['scope'] == 'system':
            lib = edge['install_name']
            by_library.setdefault(lib, [])
            # D4 rejects an unknown absolute install name even for a weak load.
            if lib not in provided:
                edge['issues'].append('unsupported_system_library')
    strong_loads = {e['install_name'] for e in edges if e['source'] in required and
                    e['load_type'] not in ('weak', 'lazy')}
    libraries = [dict(library=lib, provided=lib in provided, required=lib in strong_loads, **counts(rows))
                 for lib, rows in sorted(by_library.items())]
    return {'schema': 'compat_startup/1', 'main': root, 'version': info.get('CFBundleShortVersionString'),
            'exports_sha256': hashlib.sha256(export_data).hexdigest(), 'exports': len(exports),
            'summary': {'all_images': len(images), 'startup_images': len(reachable),
                        'required_images': len(required),
                        'required_imports': counts(system_imports((images[p] for p in required), exports)),
                        'mapped_bytes_4k': mapped, 'over_1_gib': mapped > 1 << 30,
                        'over_64_dylibs': len(reachable) - 1 > 64,
                        'image_issues': Counter(i for d in details for i in d['issues']),
                        'edge_issues': Counter(i for e in edges for i in e['issues']),
                        'main_imports': counts(system_imports([images[root]], exports)),
                        'startup_imports': counts(refs), 'all_imports': counts(system_imports(slices, exports))},
            'images': details, 'excluded': sorted(images.keys() - reachable), 'edges': edges,
            'system_libraries': libraries, 'system_imports': refs}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('app', type=Path)
    parser.add_argument('--exports', required=True, type=Path, help='saved macho-run --exports TSV')
    args = parser.parse_args()
    try:
        report = inventory(args.app, args.exports.read_bytes())
    except (OSError, ValueError, plistlib.InvalidFileException, ExpatError) as error:
        parser.error(str(error))
    json.dump(report, sys.stdout, ensure_ascii=False, indent=2)
    print()


if __name__ == '__main__':
    main()
