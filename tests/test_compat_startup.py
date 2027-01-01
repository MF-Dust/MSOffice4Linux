"""Unit tests for the static inventory. No app, runner or compiler required."""
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import macho_scan
from compat_startup import (bundle_path, closure, inventory, loader_issues,
                            required_images, system_imports)


class LoaderIssuesTest(unittest.TestCase):
    def image(self):
        img = macho_scan._empty_slice('', '', 'x86_64')
        img.update(flags=0x200080, filetype=2, bits=64, endianness='little',
                   load_commands=[0x19, 0x80000022, 0x80000028],
                   entryoff=4096, weak_bind_size=0)
        return img

    def test_normal_main(self):
        self.assertEqual(loader_issues(self.image(), True), [])

    def test_single_issues(self):
        cases = [
            ('weak_defines', lambda m: m.update(flags=m['flags'] | 0x8000)),
            ('weak_bind', lambda m: m.update(weak_bind_size=1)),
            ('tls', lambda m: m.update(sections=[{'flags': 0x11}])),
            ('terminators', lambda m: m.update(sections=[{'flags': 0xa}])),
            ('chained_fixups', lambda m: m['load_commands'].append(0x80000034)),
        ]
        for label, mutate in cases:
            with self.subTest(label=label):
                m = self.image()
                mutate(m)
                self.assertEqual(loader_issues(m, True), [label])


class SystemImportsTest(unittest.TestCase):
    def check(self, images, exports, expected):
        def key(r):
            return r["library"], r["symbol"]

        self.assertEqual(sorted(system_imports(images, exports), key=key),
                         sorted(expected, key=key))

    def test_exact_library_and_symbol_match(self):
        a, b = "/usr/lib/libExactA.dylib", "/usr/lib/libExactB.dylib"
        images = [{"imports": [
            {"library": a, "symbol": "_same", "weak": False},
            {"library": b, "symbol": "_same", "weak": False},
        ]}]
        expected = [
            {"library": a, "symbol": "_same", "weak": False, "bound": False},
            {"library": b, "symbol": "_same", "weak": False, "bound": True},
        ]
        self.check(images, {(b, "_same"), (a, "_other")}, expected)

    def test_strong_overrides_weak(self):
        lib = "/usr/lib/libStrongWins.dylib"
        images = [{"imports": [{"library": lib, "symbol": "_s", "weak": True}]},
                  {"imports": [{"library": lib, "symbol": "_s", "weak": False}]}]
        expected = [{"library": lib, "symbol": "_s", "weak": False, "bound": True}]
        self.check(images, {(lib, "_s")}, expected)

    def test_weak_only(self):
        lib = "/usr/lib/libWeakOnly.dylib"
        images = [{"imports": [
            {"library": lib, "symbol": "_bound", "weak": True},
            {"library": lib, "symbol": "_missing", "weak": True},
        ]}]
        expected = [
            {"library": lib, "symbol": "_bound", "weak": True, "bound": True},
            {"library": lib, "symbol": "_missing", "weak": True, "bound": False},
        ]
        self.check(images, {(lib, "_bound")}, expected)

    def test_excludes_bundle_and_special_references(self):
        names = ["@self", "@dynamic_lookup", "@executable", "@rpath/libInBundle.dylib",
                 "@loader_path/libInBundle.dylib", "@executable_path/../Frameworks/libX.dylib"]
        images = [{"imports": [{"library": n, "symbol": "_x", "weak": False}
                               for n in names]}]
        self.check(images, {(n, "_x") for n in names}, [])


ROOT = 'Contents/MacOS/Demo'
FW = 'Contents/Frameworks/'
RPATH = '@executable_path/../Frameworks'


def image(name, deps=(), rpaths=()):
    return {
        'rpaths': list(rpaths),
        'dylibs': [
            {'install_name': dep, 'load_type': kind, 'ordinal': i}
            for i, (dep, kind) in enumerate(deps, 1)
        ],
        'install_name': name,
    }


class ClosureGraphTests(unittest.TestCase):
    def test_rpath_diamond_and_missing_weak(self):
        images = {
            ROOT: image('Demo', [('@rpath/libA.dylib', 'strong'),
                                 ('@rpath/libB.dylib', 'strong')], [RPATH]),
            FW + 'libA.dylib': image('@rpath/libA.dylib', [('@rpath/libC.dylib', 'strong')]),
            FW + 'libB.dylib': image('@rpath/libB.dylib', [('@rpath/libC.dylib', 'strong')]),
            FW + 'libC.dylib': image('@rpath/libC.dylib', [('@rpath/libMissing.dylib', 'weak')]),
            FW + 'libHelper.dylib': image('@rpath/libHelper.dylib'),
        }
        reachable, edges = closure(ROOT, images)
        targets = [edge['target'] for edge in edges]
        self.assertEqual(reachable, {ROOT, FW + 'libA.dylib', FW + 'libB.dylib', FW + 'libC.dylib'})
        self.assertNotIn(FW + 'libHelper.dylib', reachable)
        self.assertNotIn(FW + 'libHelper.dylib', targets)
        self.assertEqual(targets.count(None), 1)


    def test_weak_path_only_until_strong_reference_and_cycle(self):
        edges = [dict(source='root', target='a', load_type='weak'),
                 dict(source='a', target='b', load_type='strong'),
                 dict(source='b', target='a', load_type='strong')]
        self.assertEqual(required_images('root', edges), {'root'})
        edges.append(dict(source='root', target='b', load_type='strong'))
        self.assertEqual(required_images('root', edges), {'root', 'a', 'b'})

    def test_rpath_scope_no_basename_or_id_fallback(self):
        a, b, sub = ['@rpath/' + name + '.dylib' for name in ('A', 'B', 'Sub')]
        images = {
            ROOT: image('', [(a, 'strong'), (b, 'strong')], [RPATH]),
            FW + 'A.dylib': image(a, [(a, 'strong')], ['@loader_path/private']),
            FW + 'B.dylib': image(b, [(sub, 'strong')]),
            FW + 'private/Sub.dylib': image(sub),
        }
        reachable, edges = closure(ROOT, images)
        self.assertEqual(len(reachable), 3)
        self.assertIn('cycle', edges[1]['issues'])
        self.assertIn('unresolved', edges[-1]['issues'])

    def test_framework_alias_stays_inside_inventory(self):
        base = FW + 'Example.framework/'
        links = {base + 'Resources': 'Versions/Current/Resources', base + 'Versions/Current': 'A'}
        name = '@rpath/Example.framework/Resources/sub.dylib'
        target = base + 'Versions/A/Resources/sub.dylib'
        images = {ROOT: image('', [(name, 'strong')], [RPATH]), target: image(name)}
        reachable, edges = closure(ROOT, images, links)
        self.assertIn(target, reachable)
        self.assertEqual(set(edges[0]['issues']), {'bundle_symlink', 'framework_path'})
        for link in ('/outside', '../outside', 'loop'):
            self.assertIsNone(bundle_path('loop/lib', {'loop': link}))


class InputTests(unittest.TestCase):
    def test_bad_exports_and_external_plist(self):
        with tempfile.TemporaryDirectory() as tmp:
            app = Path(tmp) / 'Demo.app'
            (app / 'Contents').mkdir(parents=True)
            (app / 'Contents/Info.plist').symlink_to('../../outside')
            for bad in (b'', b'library-only', b'/usr/lib/x\t'):
                with self.assertRaisesRegex(ValueError, 'export'):
                    inventory(app, bad)
            with self.assertRaisesRegex(ValueError, 'Info.plist'):
                inventory(app, b'/usr/lib/libTest.dylib\t_test')


if __name__ == '__main__':
    unittest.main()
