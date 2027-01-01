#!/usr/bin/env bash
# M1 feature tests for tools/macho_scan.py:
#   @rpath / @loader_path / @executable_path / LC_RPATH inheritance,
#   recursive dependency closure, LC_REEXPORT_DYLIB, LC_DYLD_INFO_ONLY,
#   LC_DYLD_EXPORTS_TRIE, LC_DYLD_CHAINED_FIXUPS, two-level namespace,
#   weak import, ObjC class/metaclass + classlist, fat x86_64 slice,
#   Info.plist metadata, parse-failure accounting.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
export ROOT
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
cd "$TMP"

CC="clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -Wl,-undefined,dynamic_lookup"
APP=RPathTest.app
FW="$APP/Contents/Frameworks"
mkdir -p "$APP/Contents/MacOS" "$FW/Foo.framework/Versions/A" "$TMP/fat"

# --- Info.plist metadata ---
cat > "$APP/Contents/Info.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleIdentifier</key><string>org.darlingoffice.m1.rpathtest</string>
<key>CFBundleName</key><string>RPathTest</string>
<key>CFBundleExecutable</key><string>RPathTest</string>
<key>CFBundleShortVersionString</key><string>1.2.3</string>
<key>CFBundleVersion</key><string>123</string>
<key>LSMinimumSystemVersion</key><string>10.15</string>
</dict></plist>
EOF

# --- @rpath, @loader_path, @executable_path, LC_RPATH inheritance ---
cat > sub.c <<'EOF'
int sub_fn(int x){ return x + 1; }
EOF
$CC -dynamiclib sub.c -o "$FW/libsub.dylib" -Wl,-install_name,@rpath/libsub.dylib

cat > helper.c <<'EOF'
int helper_fn(void){ return 2; }
EOF
$CC -dynamiclib helper.c -o "$FW/Foo.framework/Versions/A/libhelper.dylib" \
    -Wl,-install_name,@loader_path/libhelper.dylib

cat > foo.c <<'EOF'
extern int sub_fn(int);
extern int helper_fn(void);
int foo_fn(int x){ return sub_fn(x) + helper_fn(); }
EOF
$CC -dynamiclib foo.c -o "$FW/Foo.framework/Versions/A/Foo" \
    -Wl,-install_name,@rpath/Foo.framework/Versions/A/Foo \
    -L"$FW/Foo.framework/Versions/A" -lhelper -L"$FW" -lsub

cat > exe.c <<'EOF'
int exe_fn(void){ return 3; }
EOF
$CC -dynamiclib exe.c -o "$FW/libexe.dylib" \
    -Wl,-install_name,@executable_path/../Frameworks/libexe.dylib

ln -sfn A "$FW/Foo.framework/Versions/Current"
ln -sfn Versions/Current/Foo "$FW/Foo.framework/Foo"

cat > main.c <<'EOF'
extern int foo_fn(int);
extern int exe_fn(void);
int main(void){ return foo_fn(1) + exe_fn(); }
EOF
$CC main.c -o "$APP/Contents/MacOS/RPathTest" \
    -F"$FW" -framework Foo -L"$FW" -lexe \
    -Wl,-rpath,@executable_path/../Frameworks

python3 "$ROOT/tools/macho_scan.py" "$APP" --arch x86_64 \
    --json rpath.json --tsv rpath.tsv --tsv-libraries rpath-libs.tsv --quiet

python3 - <<'EOF'
import json
d = json.load(open('rpath.json'))
assert d['schema'] == 'darlingoffice.macho_scan/2', d['schema']
b = d['bundle']
assert b and b['identifier'] == 'org.darlingoffice.m1.rpathtest', b
assert b['executable'] == 'RPathTest' and b['short_version'] == '1.2.3', b
assert d['summary']['main_executable'].endswith('Contents/MacOS/RPathTest')
main = [f for f in d['files'] if f['relative_path'].endswith('Contents/MacOS/RPathTest')][0]
assert main['role'] == 'main_executable' and main['reachable_from_main']
assert main['two_level'] is True, main['flags']
assert main['rpaths'] == ['@executable_path/../Frameworks'], main['rpaths']
deps = {x['install_name']: x for x in main['dylibs']}
foo = deps['@rpath/Foo.framework/Versions/A/Foo']
assert foo['resolved_status'] == 'bundle_resolved', foo
assert foo['resolved_via'].startswith('rpath:') and foo['rpath_used'].endswith('Contents/Frameworks'), foo
exe = deps['@executable_path/../Frameworks/libexe.dylib']
assert exe['resolved_status'] == 'bundle_resolved', exe
assert exe['resolved_via'] == 'executable_path', exe
foo_file = [f for f in d['files'] if f['relative_path'].endswith('Versions/A/Foo')][0]
assert foo_file['role'] == 'reachable_from_main', foo_file['role']
fdeps = {x['install_name']: x for x in foo_file['dylibs']}
# Foo has no own LC_RPATH: @rpath/libsub.dylib must inherit the main executable's rpath.
sub = fdeps['@rpath/libsub.dylib']
assert sub['resolved_status'] == 'bundle_resolved', sub
assert sub['resolved_via'].startswith('rpath:') and sub['rpath_used'].endswith('Contents/Frameworks'), sub
helper = fdeps['@loader_path/libhelper.dylib']
assert helper['resolved_status'] == 'bundle_resolved', helper
assert helper['resolved_via'] == 'loader_path', helper
cl = d['dependency_closure']
assert 'direct' in cl and len(cl['direct']) >= 2
for want in ('@rpath/Foo.framework/Versions/A/Foo',
             '@executable_path/../Frameworks/libexe.dylib',
             '@rpath/libsub.dylib', '@loader_path/libhelper.dylib'):
    assert want in cl['recursive'], (want, cl['recursive'])
assert d['summary']['dependency_closure_direct'] == len(cl['direct'])
assert d['summary']['dependency_closure_recursive'] == len(cl['recursive'])
assert not d['unresolved_dependencies'], d['unresolved_dependencies']
# Imports of Foo are resolved against the bundled sub/helper dylibs.
imp = {x['symbol']: x for x in foo_file['imports']}
assert imp['_sub_fn']['status'] == 'ok' and imp['_helper_fn']['status'] == 'ok', imp
print('rpath/loader/executable/inheritance/closure OK')
EOF

# D5: the runner rejects versioned framework paths, but their dependencies
# still belong in the inventory. Do not count an unrelated helper as startup.
python3 -B "$ROOT/tests/test_compat_startup.py"
cp "$APP/Contents/MacOS/RPathTest" "$APP/Contents/MacOS/Other"
printf '/usr/lib/libSystem.B.dylib\t_puts\n' > exports.tsv
python3 -B "$ROOT/tools/compat_startup.py" "$APP" --exports exports.tsv > startup.json
python3 - <<'EOF'
import json
with open('startup.json') as f:
    d = json.load(f)
assert d['excluded'] == ['Contents/MacOS/Other']
assert d['summary']['startup_images'] == d['summary']['required_images'] == 5
assert d['summary']['edge_issues']['framework_path'] == 1
assert all(e['target'] for e in d['edges'])
assert next(i for i in d['images'] if i['path'] == d['main'])['entryoff'] > 0
assert d['version'] == '1.2.3' and d['exports'] == 1
print('D5 framework / excluded helper / entry point OK')
EOF

# --- chained fixups + weak import + two-level namespace ---
cat > cf.c <<'EOF'
extern int ext_fn(int);
extern int weak_fn(int) __attribute__((weak_import));
int cf_local(int x){ return ext_fn(x) + (weak_fn ? weak_fn(x) : 0); }
EOF
clang -target x86_64-apple-macos13.0 -fuse-ld=lld -nostdlib -Wl,-undefined,dynamic_lookup \
    -dynamiclib cf.c -o libcf.dylib -Wl,-install_name,/usr/lib/libcf.dylib -Wl,-fixup_chains
llvm-objdump --macho --private-headers libcf.dylib | grep -q LC_DYLD_CHAINED_FIXUPS
python3 "$ROOT/tools/macho_scan.py" libcf.dylib --json cf.json --quiet
python3 - <<'EOF'
import json
d = json.load(open('cf.json'))
f = d['files'][0]
assert f['has_chained_fixups'] is True, f.get('has_chained_fixups')
cf = f['chained_fixups']
assert cf['present'] and cf['imports_parsed'] >= 2 and not cf['errors'], cf
assert f['export_trie_source'] == 'LC_DYLD_EXPORTS_TRIE', f['export_trie_source']
imp = {x['symbol']: x for x in f['imports']}
assert '_ext_fn' in imp and imp['_ext_fn']['ref_kind'] == 'strong'
assert '_weak_fn' in imp and imp['_weak_fn']['weak'] is True and imp['_weak_fn']['ref_kind'] == 'weak', imp['_weak_fn']
assert imp['_weak_fn']['source'] in ('chained_fixups', 'symtab+chained_fixups'), imp['_weak_fn']
assert f['two_level'] is True, f['two_level']
print('chained fixups / weak import / two-level OK')
EOF

# --- ObjC class / metaclass + __objc_classlist ---
cat > objc_fixture.m <<'EOF'
__attribute__((objc_root_class))
@interface Root { Class isa; } @end
@implementation Root @end
@interface Widget : Root { int _x; } - (int)value; @end
@implementation Widget - (int)value { return 42; } @end
int widget_entry(void){ return 1; }
EOF
clang -target x86_64-apple-macos10.15 -fobjc-runtime=macosx-10.15 -fuse-ld=lld -nostdlib \
    -Wl,-undefined,dynamic_lookup -dynamiclib objc_fixture.m -o libobjcfix.dylib \
    -Wl,-install_name,/usr/lib/libobjcfix.dylib
python3 "$ROOT/tools/macho_scan.py" libobjcfix.dylib --json objc.json --quiet
python3 - <<'EOF'
import json
d = json.load(open('objc.json'))
f = d['files'][0]
o = f['objc']
assert 'Widget' in o['classes_defined'] and 'Root' in o['classes_defined'], o
assert 'Widget' in o['metaclasses_defined'] and 'Root' in o['metaclasses_defined'], o
assert o['classlist_present'] and o['classlist_parsed'], o
classes = {c['name']: c for c in o['classes']}
assert classes['Widget']['superclass'] == 'Root', classes
assert classes['Widget']['metaclass'] == 'Widget', classes
ex = {e['symbol']: e for e in f['exports']}
assert ex['_OBJC_CLASS_$_Widget']['objc_kind'] == 'class'
assert ex['_OBJC_METACLASS_$_Widget']['objc_kind'] == 'metaclass'
assert ex['_OBJC_IVAR_$_Widget._x']['objc_kind'] == 'ivar'
print('ObjC class/metaclass/classlist OK')
EOF

# --- fat binary x86_64 slice ---
clang -target x86_64-apple-macos10.15 -c -x c - -o fat/x.o <<'EOF'
int x86_entry(void){ return 1; }
EOF
clang -target arm64-apple-macos11.0 -c -x c - -o fat/a.o <<'EOF'
int arm_entry(void){ return 2; }
EOF
clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -Wl,-undefined,dynamic_lookup \
    -dynamiclib fat/x.o -o fat/x.dylib -Wl,-install_name,/usr/lib/libfat.dylib
clang -target arm64-apple-macos11.0 -fuse-ld=lld -nostdlib -Wl,-undefined,dynamic_lookup \
    -dynamiclib fat/a.o -o fat/a.dylib -Wl,-install_name,/usr/lib/libfat.dylib
llvm-lipo -create fat/x.dylib fat/a.dylib -output fat/libfat.dylib
python3 "$ROOT/tools/macho_scan.py" fat/libfat.dylib --arch x86_64 --json fat_x86.json --quiet
python3 "$ROOT/tools/macho_scan.py" fat/libfat.dylib --arch all --json fat_all.json --quiet
python3 - <<'EOF'
import json
x = json.load(open('fat_x86.json'))
a = json.load(open('fat_all.json'))
assert x['summary']['macho_slices'] == 1 and x['summary']['architectures'] == {'x86_64': 1}, x['summary']
assert sorted(a['summary']['architectures']) == ['arm64', 'x86_64'], a['summary']
assert {f['arch'] for f in a['files']} == {'arm64', 'x86_64'}
assert a['summary']['architectures']['x86_64'] == 1
print('fat x86_64 slice OK')
EOF

# --- parse failure accounting (must not be silently zero) ---
mkdir -p bad.app/Contents/MacOS
cp "$APP/Contents/MacOS/RPathTest" bad.app/Contents/MacOS/good
printf '\xcf\xfa\xed\xfe\x00\x00\x00\x00' > bad.app/Contents/MacOS/bad
python3 "$ROOT/tools/macho_scan.py" bad.app --arch x86_64 --json bad.json --quiet
python3 - <<'EOF'
import json
d = json.load(open('bad.json'))
s = d['summary']
assert s['parse_failures'] >= 1, s
assert s['files_with_parse_errors'] >= 1, s
assert d['errors'], d['errors']
assert s['macho_slices'] >= 1
print('parse failure accounting OK')
EOF


# --- LC_DYLD_INFO_ONLY export trie + LC_REEXPORT_DYLIB ---
mkdir -p reexp/darling-root/usr/lib
cat > reexp/base.c <<'XEOF'
int reexp_base(int x){ return x + 10; }
XEOF
cat > reexp/mid.c <<'XEOF'
extern int reexp_base(int);
int reexp_mid(int x){ return reexp_base(x) + 1; }
XEOF
$CC -dynamiclib reexp/base.c -o reexp/libbase.dylib -Wl,-install_name,/usr/lib/libbase.dylib
$CC -dynamiclib reexp/mid.c -o reexp/libmid.dylib -Wl,-install_name,/usr/lib/libmid.dylib \
    -Wl,-reexport_library,reexp/libbase.dylib
cp reexp/libbase.dylib reexp/libmid.dylib reexp/darling-root/usr/lib/
python3 "$ROOT/tools/macho_scan.py" reexp/libmid.dylib --json reexp.json --quiet
python3 - <<'XEOF'
import json, sys, os
d = json.load(open('reexp.json'))
f = d['files'][0]
assert f['export_trie_source'] == 'LC_DYLD_INFO_ONLY', f['export_trie_source']
loads = {x['install_name']: x['load_type'] for x in f['dylibs']}
assert loads.get('/usr/lib/libbase.dylib') == 'reexport', loads
sys.path.insert(0, os.path.join(os.environ['ROOT'], 'tools'))
import macho_scan as m
idx = m.DarlingIndex('reexp/darling-root')
ex = idx.exports('/usr/lib/libmid.dylib', 'x86_64')
assert '_reexp_base' in ex and ex['_reexp_base']['via'][-1] == '/usr/lib/libbase.dylib', ex
assert '_reexp_mid' in ex
print('LC_DYLD_INFO_ONLY / LC_REEXPORT_DYLIB OK')
XEOF

echo "test_macho_scan_m1: ALL OK"
