#!/usr/bin/env bash
# Builds synthetic Mach-O fixtures with the host clang + ld64.lld and verifies
# tools/macho_scan.py JSON/TSV output. No Darling installation needed.
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
export ROOT
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
cd "$TMP"

CC="clang -target x86_64-apple-macos10.15 -fuse-ld=lld -nostdlib -Wl,-undefined,dynamic_lookup"

mkdir -p Test.app/Contents/MacOS darling-root/usr/lib \
         darling-root/System/Library/Frameworks/CoreTest.framework/Versions/A

cat > base.c <<'EOF'
int base_func(int x){ return x + 1; }
__attribute__((weak)) int weak_def_func(int x){ return x - 1; }
EOF
cat > mid.c <<'EOF'
extern int base_func(int);
int mid_func(int x){ return base_func(x) + 2; }
EOF
cat > fake_full.c <<'EOF'
int fake_present(void){ return 1; }
int fake_missing(void){ return 2; }
EOF
cat > fake_short.c <<'EOF'
int fake_present(void){ return 1; }
EOF
cat > fw.c <<'EOF'
int coretest_sym(void){ return 7; }
EOF
cat > app.c <<'EOF'
extern int mid_func(int);
extern int base_func(int);
extern int fake_present(void);
extern int fake_missing(void);
extern int maybe_func(int) __attribute__((weak_import));
int main(void){
    int r = mid_func(1) + base_func(2) + fake_present() + fake_missing();
    if (maybe_func) r += maybe_func(3);
    return r;
}
EOF

$CC -dynamiclib base.c -o libbase.dylib -Wl,-install_name,/usr/lib/libbase.dylib
$CC -dynamiclib mid.c -o libmid.dylib -Wl,-install_name,/usr/lib/libmid.dylib \
    -Wl,-reexport_library,libbase.dylib
$CC -dynamiclib fake_full.c -o libfake.dylib -Wl,-install_name,/usr/lib/libfake.dylib
$CC -dynamiclib fake_short.c -o libfake_short.dylib -Wl,-install_name,/usr/lib/libfake.dylib
$CC -dynamiclib fw.c -o CoreTest -Wl,-install_name,/System/Library/Frameworks/CoreTest.framework/Versions/A/CoreTest
$CC app.c -o Test.app/Contents/MacOS/test -L. -lmid -lfake -lbase

# Fake Darling root: libmid re-exports libbase; libfake lacks fake_missing; CoreTest present.
cp libmid.dylib libbase.dylib darling-root/usr/lib/
cp libfake_short.dylib darling-root/usr/lib/libfake.dylib
cp CoreTest darling-root/System/Library/Frameworks/CoreTest.framework/Versions/A/CoreTest

python3 "$ROOT/tools/macho_scan.py" Test.app --darling-root "$TMP/darling-root" \
    --json scan.json --tsv scan.tsv --tsv-libraries libs.tsv --quiet

python3 - <<'EOF'
import json
d = json.load(open('scan.json'))
assert d['schema'] == 'darlingoffice.macho_scan/2'
s = d['summary']
assert s['macho_slices'] == 1, s
assert s['architectures'] == {'x86_64': 1}, s
f = d['files'][0]
assert f['arch'] == 'x86_64'
assert f['filetype_name'] == 'MH_EXECUTE'
assert f['min_os'] == '10.15.0', f['min_os']
load = {x['install_name']: x['load_type'] for x in f['dylibs']}
assert load['/usr/lib/libmid.dylib'] == 'strong', load
assert load['/usr/lib/libfake.dylib'] == 'strong', load
imports = {x['symbol']: x for x in f['imports']}
assert imports['_mid_func']['status'] == 'ok', imports['_mid_func']
assert imports['_base_func']['status'] == 'ok', imports['_base_func']
assert imports['_fake_present']['status'] == 'ok', imports['_fake_present']
assert imports['_fake_missing']['status'] == 'symbol_missing', imports['_fake_missing']
assert imports['_fake_missing']['ref_kind'] == 'strong'
libs = {l['install_name']: l for l in d['libraries']}
assert libs['/usr/lib/libmid.dylib']['status'] == 'ok', libs['/usr/lib/libmid.dylib']
assert libs['/usr/lib/libbase.dylib']['status'] == 'ok', libs['/usr/lib/libbase.dylib']
lf = libs['/usr/lib/libfake.dylib']
assert lf['status'] == 'incomplete', lf
assert [x['symbol'] for x in lf['missing_strong']] == ['_fake_missing'], lf['missing_strong']
# Re-export chain: libmid must expose libbase's symbols with a via chain.
ex = {e['symbol']: e for e in f['exports']}
assert '_main' in ex, ex
# check libmid exports through Darling index
import os, sys
sys.path.insert(0, os.path.join(os.environ['ROOT'], 'tools'))
import macho_scan
idx = macho_scan.DarlingIndex('darling-root')
me = idx.exports('/usr/lib/libmid.dylib', 'x86_64')
assert '_base_func' in me and '_weak_def_func' in me, me.keys()
assert me['_base_func']['via'][-1] == '/usr/lib/libbase.dylib', me['_base_func']
print('JSON assertions OK')
EOF

# TSV sanity
head -1 scan.tsv | grep -q $'^record\tfile\tarch\tlibrary\tsymbol\tkind\tstatus\tdetail$'
grep -q $'^missing\tContents/MacOS/test\tx86_64\t/usr/lib/libfake.dylib\t_fake_missing\tstrong\t' scan.tsv
grep -q $'^import\tContents/MacOS/test\tx86_64\t/usr/lib/libmid.dylib\t_mid_func\tstrong\tok\t' scan.tsv
head -1 libs.tsv | grep -q $'^library\tcategory\tstatus\tpresent\t'
grep -q $'^/usr/lib/libfake.dylib\tsystem\tincomplete\tyes\t' libs.tsv
echo "TSV assertions OK"

# D5 uses the native export table, never the synthetic Darling index above.
printf '/usr/lib/libfake.dylib\t_fake_present\n/usr/lib/libbase.dylib\t_fake_missing\n' > exports.tsv
python3 - <<'EOF'
import plistlib
with open('Test.app/Contents/Info.plist', 'wb') as f:
    plistlib.dump({'CFBundleExecutable': 'test'}, f)
EOF
python3 -B "$ROOT/tools/compat_startup.py" Test.app --exports exports.tsv > startup.json
python3 - <<'EOF'
import json
with open('startup.json') as f:
    d = json.load(f)
refs = {r['symbol']: r for r in d['system_imports']}
assert refs['_fake_present']['bound'] and not refs['_fake_missing']['bound']
assert not refs['_mid_func']['bound']
assert d['summary']['edge_issues']['unsupported_system_library'] >= 1
assert d['summary']['main_imports'] == d['summary']['startup_imports']
print('D5 exact system import / unsupported install name OK')
EOF

# Weak import check on an object file (no library ordinal; N_WEAK_REF).
cat > weak.c <<'EOF'
extern int weak_func(int) __attribute__((weak_import));
int caller(void){ return weak_func ? weak_func(1) : 0; }
EOF
clang -target x86_64-apple-macos10.15 -c weak.c -o weak.o
python3 "$ROOT/tools/macho_scan.py" weak.o --json weak.json --quiet
python3 - <<'EOF'
import json
d = json.load(open('weak.json'))
imp = {x['symbol']: x for x in d['files'][0]['imports']}
assert imp['_weak_func']['weak'] is True and imp['_weak_func']['ref_kind'] == 'weak', imp
print('weak reference assertion OK')
EOF
echo "test_macho_scan: ALL OK"
