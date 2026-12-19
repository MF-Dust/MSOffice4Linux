# Storage Audit and Safe Slimming

Audit date: 2026-12-19 (CachyOS x86_64, Btrfs `/home`, mount options
`compress=zstd:3,ssd,discard=async,space_cache=v2`).

## 1. Baseline audit (before cleanup)

Measurements were taken after `sync` so Btrfs extent accounting is stable.

### 1.1 Filesystem baseline

`df -h /home`:

```
Filesystem      Size  Used Avail Use% Mounted on
/dev/sda2       477G   92G  384G  20% /home
```

`btrfs filesystem usage -h /home`:

```
Device size:      476.44GiB
Device allocated: 153.02GiB
Device unallocated: 323.41GiB
Used:              90.79GiB
Free (estimated): 383.53GiB (min: 221.82GiB)
Data,single: Size 147.01GiB, Used 86.89GiB (59.11%)
Metadata,DUP: Size 3.00GiB, Used 1.95GiB (64.94%)
```

`btrfs filesystem du -s --raw .` (project root):

- **Total (logical)**: 38,859,997,184 B = **36.19 GiB**
- **Exclusive (physical, unique to this tree)**: 20,572,983,296 B = **19.16 GiB**
- **Set shared (physical, shared extents counted once)**: 2,782,453,760 B = **2.59 GiB**
- Sum of top-level apparent sizes: 38,667,090,146 B = **36.01 GiB**
- Unique physical extents = Exclusive + Set shared = **21.75 GiB** (Btrfs zstd
  compression accounts for the rest of the logical-vs-physical difference; reflinked
  copies and shared extents are not double counted).

Note: `btrfs filesystem du` "Total" is logical size, while Exclusive/Set shared are
physical allocated extents. The `.workdir/private/work` paths are root-only and are not
accessible as the normal user; their visible entries are 0 bytes.

### 1.2 Top-level directories and share

Percentages are relative to the logical sum (36.01 GiB) and the exclusive physical sum
(19.16 GiB).

| Directory / group | Logical (apparent) | btrfs Total | Exclusive physical | Set shared physical | Logical share | Exclusive share |
|---|---:|---:|---:|---:|---:|---:|
| build (old M0/M1) | 2.78 GiB | 2.83 GiB | 2.51 GiB | 0.19 GiB | 7.7% | 13.1% |
| build-m2 (current) | 5.63 GiB | 5.69 GiB | 5.30 GiB | 0.29 GiB | 15.6% | 27.7% |
| dprefix-m0 | 0.004 GiB | 0.004 GiB | 0.004 GiB | 0 | 0.0% | 0.0% |
| dprefix-m1 | 2.06 GiB | 2.07 GiB | 0.00 GiB | 1.63 GiB | 5.7% | 0.0% |
| dprefix-m2 (shared tests) | 0.002 GiB | 0.002 GiB | 0.002 GiB | 0 | 0.0% | 0.0% |
| dprefix-m2-word | 2.07 GiB | 2.08 GiB | 0.01 GiB | 1.63 GiB | 5.7% | 0.1% |
| dprefix-m2-excel | 1.61 GiB | 1.63 GiB | 0.00 GiB | 1.24 GiB | 4.5% | 0.0% |
| dprefix-m2-powerpoint | 1.51 GiB | 1.52 GiB | 0.01 GiB | 1.14 GiB | 4.2% | 0.1% |
| opt (darling + darling-m2) | 0.99 GiB | 0.99 GiB | 0.00 GiB | 0.53 GiB | 2.7% | 0.0% |
| samples | 11.56 GiB | 11.64 GiB | 3.73 GiB | 2.06 GiB | 32.1% | 19.5% |
| logs | 0.24 GiB | 0.24 GiB | 0.24 GiB | 0.00 GiB | 0.7% | 1.3% |
| upstream | 7.55 GiB | 7.48 GiB | 7.32 GiB | 0.07 GiB | 21.0% | 38.2% |
| .git | 1.8 MiB | 1.8 MiB | 1.8 MiB | 0 | 0.0% | 0.0% |
| .venv | 0.014 GiB | 0.015 GiB | 0.015 GiB | 0.00 GiB | 0.0% | 0.1% |
| reports / tests / tools | < 1 MiB each | < 1 MiB | < 1 MiB | 0 | 0.0% | 0.0% |
| **build 合计 (build + build-m2)** | **8.40 GiB** | **8.52 GiB** | **7.82 GiB** | **0.48 GiB** | **23.3%** | **40.8%** |
| **dprefix 合计** | **7.25 GiB** | **7.30 GiB** | **0.03 GiB** | **5.63 GiB** | **20.1%** | **0.2%** |
| **opt 合计** | **0.99 GiB** | **0.99 GiB** | **0.00 GiB** | **0.53 GiB** | **2.7%** | **0.0%** |
| **samples 合计** | **11.56 GiB** | **11.64 GiB** | **3.73 GiB** | **2.06 GiB** | **32.1%** | **19.5%** |
| **logs 合计** | **0.24 GiB** | **0.24 GiB** | **0.24 GiB** | **0.00 GiB** | **0.7%** | **1.3%** |
| **upstream 合计** | **7.55 GiB** | **7.48 GiB** | **7.32 GiB** | **0.07 GiB** | **21.0%** | **38.2%** |

Breakdown notes:

- **build**: old `build` is 2.83 GiB total / 2.51 GiB exclusive; `build-m2` is 5.69 GiB
  total / 5.30 GiB exclusive. `build-m2` is the single retained incremental build tree.
- **opt**: `opt/darling` (old M0/M1) = 0.47 GiB logical, 0 exclusive / 0.25 GiB shared;
  `opt/darling-m2` (current) = 0.52 GiB logical, 0 exclusive / 0.34 GiB shared. Both
  installs are reflink-shared with their build outputs (filefrag shows `shared` extents),
  so deleting old `opt/darling` together with old `build` releases the physical extents.
- **dprefix**: logical total 7.25 GiB but only 0.03 GiB exclusive physical because all
  Office app deployments are reflink-shared with `samples/office2016/installed` and each
  other. Old `dprefix-m0` (4.2 MiB) and `dprefix-m1` (2.07 GiB logical, 1 MiB exclusive)
  are M0/M1 leftovers; M2 prefixes are `dprefix-m2`, `dprefix-m2-word`,
  `dprefix-m2-excel`, `dprefix-m2-powerpoint`.
- **samples**: original `samples/office2016` must be kept:
  - `installed`: 5.16 GiB logical, 0 exclusive, 2.06 GiB shared (reflinked from raw and
    used as reflink source for dprefix app copies)
  - `raw`: 2.97 GiB logical, 0.30 GiB exclusive, 2.06 GiB shared
  - `xar`: 1.74 GiB exclusive (compressed package payload)
  - `Microsoft_Office_16.16.20101200_Installer.pkg`: 1.70 GiB exclusive (original PKG)
- **logs**: 0.24 GiB all exclusive:
  - `logs/m1` = 217.1 MiB (uncompressed large JSON/TSV scans, see below)
  - `logs/m2` = 13.6 MiB (already zstd-compressed)
  - `logs/m0` directory does not exist; M0 logs are the large files directly under
    `logs/` (`15-build.txt` 12.2 MB, `16-icu-data-build.txt` 2.2 MB, `17-install.txt`
    1.4 MB, etc.).
- **upstream**: 7.48 GiB total / 7.32 GiB exclusive; contains Darling source, WebKit
  source and submodules required for `build-m2`; not removed in this cleanup.

### 1.3 Project `.git` and top-20 historical objects

- `.git` apparent size: **1,851,489 B (1.77 MiB)**; `du -sh` = 2.4M.
- `git count-objects -vH`: 185 loose objects, 0 packs, size 2.24 MiB, garbage 0.
- All blobs in history: 153 blobs, 17,578,600 B (16.77 MiB); of those, **98 blobs
  (16,746,301 B = 15.97 MiB, 95.3%) are under `logs/`**.
- Local-only check: `git remote -v` is empty (no remotes), branches are linear
  (`m0` -> `m1` -> `m2`); safe for a local history rewrite after backup.

Top 20 blobs by size in project history:

| # | Blob | Size (bytes) | Path |
|---:|---|---:|---|
| 1 | 4ccf5b15a01dafa4181d0a675b057c45864d3c0c | 12,158,338 | `logs/15-build.txt` |
| 2 | dbe0f0484a1654a7ef491b6e860100a0765304cd | 2,235,220 | `logs/16-icu-data-build.txt` |
| 3 | 5dd2bf42cef6ab239c2cbff381e3310cd6d43008 | 1,442,649 | `logs/17-install.txt` |
| 4 | fb038d0817a8005e38da42bc95e9ab7a8b54945c | 108,191 | `logs/19-macho-scan-textedit.json` |
| 5 | 43dc084674bad9be72fc7194682227d06e628bd0 | 106,954 | `reports/M1-MISSING-SYMBOLS.tsv` |
| 6 | 6da11ccac54072bc8c70515dbbee77d5c9f87b56 | 106,229 | `logs/20-macho-scan-finder.json` |
| 7 | c21aee7595b4a3e42ef0cace61b69398c0793d66 | 96,924 | `tools/macho_scan.py` |
| 8 | b29f49a957f525499992b8cb80eb0dcc4af198a6 | 95,337 | `logs/m1/09-xar-toc.xml` |
| 9 | 5c4f838f092cb5726dfabbd69d3c41e921188608 | 77,011 | `reports/M2-SYMBOL-DIFF.tsv` |
| 10 | af82db6c7caf03ef1913ca19329c3e96cf53c9bd | 76,711 | `logs/19-macho-scan-textedit.tsv` |
| 11 | 3e3b31551b9c5bba4fa4f9a37c4794b62432465e | 72,434 | `logs/20-macho-scan-finder.tsv` |
| 12 | 7fe0424cb281d35738abf8beaadbc23cc50f1773 | 65,853 | `tools/__pycache__/macho_scan.cpython-314.pyc` |
| 13 | eabdef008806934ae6df151afd1eb553d36d3f62 | 58,769 | `logs/13-cmake-configure.txt` |
| 14 | a1e76ab5c1dd05ea97c4597cca8a6f7622f2a3b6 | 55,741 | `logs/m1/07-pkg-7z-list.txt` |
| 15 | 7a5711ae24a29c2c5a0136677ed77e1562d73ec2 | 54,169 | `logs/08-build-instructions.html` |
| 16 | 74272446ee906f450f4334e8400805ddf8420139 | 51,073 | `tools/macho_scan.py` |
| 17 | 0bb3bdb671d25db5786480e4a98d28b406781c57 | 47,943 | `reports/M1-SHARED-GAPS.tsv` |
| 18 | 8752498554ba55346dbf7d4fe9f102f42aa762e4 | 32,695 | `reports/M1-BLOCKERS.md` |
| 19 | 9d228c9c511671778c4d1ebf4326412199434fd8 | 32,405 | `logs/07-clone-darling.txt` |
| 20 | 9ae64031a2f260f5f325904835ceeaf0a6043c57 | 25,953 | `logs/08-build-instructions.txt` |

### 1.4 Duplicate Office copies / reflink audit

`btrfs filesystem du -s --raw` on each Office copy:

| Copy | Logical Total | Exclusive | Set shared | Inode / links (main executable) |
|---|---:|---:|---:|---|
| `samples/office2016/installed/Applications/Microsoft Word.app` | 2.219 GB | 0 | 1.749 GB | 4597867 / 1 |
| `samples/office2016/raw/word/Microsoft Word.app` | 2.219 GB | 0 | 1.749 GB | 4515537 / 1 |
| `dprefix-m1/Applications/Microsoft Word.app` | 2.219 GB | 0 | 1.749 GB | 4693932 / 1 |
| `dprefix-m2-word/Applications/Microsoft Word.app` | 2.219 GB | 0 | 1.749 GB | 4844963 / 1 |
| `samples/office2016/installed/Applications/Microsoft Excel.app` | 1.744 GB | 0 | 1.326 GB | 4620756 / 1 |
| `dprefix-m2-excel/Applications/Microsoft Excel.app` | 1.744 GB | 0 | 1.326 GB | 4885024 / 1 |
| `samples/office2016/installed/Applications/Microsoft PowerPoint.app` | 1.614 GB | 0 | 1.219 GB | 4632486 / 1 |
| `dprefix-m2-powerpoint/Applications/Microsoft PowerPoint.app` | 1.614 GB | 0 | 1.219 GB | 4913270 / 1 |

- All Office app copies have **Exclusive = 0** and identical Set shared physical sizes
  per app; inode numbers differ and `links = 1`; `filefrag -v` on the Office binaries
  reports extents flagged `shared` (not hardlinks). Conclusion: **all Office copies in
  `dprefix-m1` and `dprefix-m2-*` are already reflink-shared** with
  `samples/office2016/installed` (and `raw`); **no un-reflinked duplicate Office copies
  were found**. Whole-prefix exclusive values (3.5–12.3 MB) are prefix metadata/system
  state, not Office app data.
- `dprefix-m2-excel` and `dprefix-m2-powerpoint` were created by `tests/run_m2.sh` using
  `cp -a --reflink=always`; `dprefix-m2-word` and old `dprefix-m1` are likewise shared.
  No re-copy is needed; old `dprefix-m1` will be removed as an old prefix.

## 2. Cleanup actions (to be recorded after execution)

Planned per instructions:

1. Remove old `build` and `opt/darling`, old `dprefix-m0` and `dprefix-m1` (+ workdirs);
   keep `build-m2`, `opt/darling-m2`, `dprefix-m2`, M2 app prefixes, `samples/office2016`
   and committed reports.
2. Verify/reflink duplicate Office deployments in dprefix (audit shows already reflinked;
   no data copy needed).
3. zstd-compress large uncompressed text/JSON logs in `logs/m1` and M0 root logs
   (`logs/m0` does not exist).
4. Add `logs/` to `.gitignore`; run `git filter-repo --path logs/ --invert-paths` after
   backup and `git gc --prune=now --aggressive` (project repo is local-only, no remotes).
5. Tag `m0`/`m1`/`m2` and keep a single current development branch in project and
   Darling repositories.
