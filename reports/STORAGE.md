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

### 1.2 Top-level directories and share (before)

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
  installs are reflink-shared with their build outputs (`filefrag` shows `shared` extents),
  so deleting old `opt/darling` together with old `build` releases the physical extents.
- **dprefix**: logical total 7.25 GiB but only 0.03 GiB exclusive physical because all
  Office app deployments are reflink-shared with `samples/office2016/installed` and each
  other. Old `dprefix-m0` (4.2 MiB) and `dprefix-m1` (2.07 GiB logical, 1 MiB exclusive)
  are M0/M1 leftovers; M2 prefixes are `dprefix-m2`, `dprefix-m2-word`,
  `dprefix-m2-excel`, `dprefix-m2-powerpoint`.
- **samples**: original `samples/office2016` is kept:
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

### 1.3 Project `.git` and top-20 historical objects (before)

- `.git` apparent size: **1,851,489 B (1.77 MiB)**; `du -sh` = 2.4M.
- `git count-objects -vH`: 185 loose objects, 0 packs, size 2.24 MiB, garbage 0.
- All blobs in history: 153 blobs, 17,578,600 B (16.77 MiB); of those, **98 blobs
  (16,746,301 B = 15.97 MiB, 95.3%) were under `logs/`**.
- Local-only check: `git remote -v` was empty (no remotes), branches were linear
  (`m0` -> `m1` -> `m2`); safe for a local history rewrite after backup.

Top 20 blobs by size in project history (before rewrite):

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

### 1.4 Duplicate Office copies / reflink audit (before)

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
  `dprefix-m1` and `dprefix-m2-*` were already reflink-shared** with
  `samples/office2016/installed` (and `raw`); **no un-reflinked duplicate Office copies
  were found**. Whole-prefix exclusive values (3.5–12.3 MB) are prefix metadata/system
  state, not Office app data.
- `dprefix-m2-excel` and `dprefix-m2-powerpoint` were created by `tests/run_m2.sh` using
  `cp -a --reflink=always`; `dprefix-m2-word` and old `dprefix-m1` are likewise shared.
  No re-copy was needed; old `dprefix-m1` was removed as an old prefix.

## 2. Cleanup executed

### 2.1 Actions performed

1. **Removed stale M0/M1 build, install and prefixes**:
   - `rm -rf build opt/darling dprefix-m0 dprefix-m1 dprefix-m0.workdir dprefix-m1.workdir`
   - Stopped the leftover M0 `darlingserver` process before removal.
   - Kept: `build-m2`, `opt/darling-m2`, `dprefix-m2`, `dprefix-m2-word`,
     `dprefix-m2-excel`, `dprefix-m2-powerpoint`, `samples/office2016`, and all
     committed reports.
2. **Reflink duplicate Office deployments**: audit showed all dprefix Office app copies
   already had `Exclusive = 0` and shared extents; no un-reflinked copy existed, so no
   data copy was required. After removing `dprefix-m1`, the remaining M2 app copies were
   re-verified: Word/Excel/PowerPoint app directories still report `Exclusive = 0` and
   Set shared 1.749 / 1.326 / 1.219 GB respectively.
3. **Compressed large logs with zstd**:
   - `logs/m0` does not exist; M0 logs are directly under `logs/`. Compressed large
     root M0 logs and `logs/m1` JSON/TSV scans >100 KB with `zstd -q -T0 --rm`.
   - 16 large files compressed (root: `15-build.txt`, `16-icu-data-build.txt`,
     `17-install.txt`, `19-macho-scan-textedit.json`, `20-macho-scan-finder.json`;
     `logs/m1`: Word/Excel/PowerPoint scan JSON + TSV + libs TSV, postinstall copy-map
     JSON, 50-m1-analysis JSON).
   - `logs/m2` was already zstd-compressed in M2. All 63 `.zst` files pass `zstd -t`.
   - `logs` total: **258,314,240 B (246.4 MiB) -> 25,362,432 B (24.2 MiB)**,
     saving **232,951,808 B (222.2 MiB)**:
     - `logs/m1`: 227,622,912 -> 9,940,992 B
     - `logs/m2`: 14,217,216 -> 14,217,216 B (already compressed)
     - root M0 logs: ~16.5 MiB -> ~1.2 MiB
4. **Git history cleanup**:
   - Added `logs/` to `.gitignore`.
   - Project repo had no remotes (local-only), linear `m0 -> m1 -> m2` history; backed up
     `.git` and logs to `/home/mf/MSOffice4Linux-slim-backup/` (`project-pre-filter-repo.bundle`
     1.2 MB, `project-git-dir-pre.tar.gz` 1.7 MB).
   - Ran `git filter-repo --force --path logs/ --invert-paths` using official
     `git-filter-repo` script (31ebad4c8fb3), then
     `git gc --prune=now --aggressive`.
   - Removed 98 log blobs (16,746,301 B logical) from history; `git rev-list --objects
     --all | grep ' logs/'` returns 0.
   - `.git` size: **1,851,489 B (1.77 MiB) apparent / 2.4M disk -> 259,697 B (254 KiB)
     apparent / 360K disk** immediately after `filter-repo` + first gc; after the final
     cleanup commit and second gc: **263,820 B (~258 KiB) apparent / 372K disk**,
     `git count-objects -vH`: 0 loose, 1 pack, 91 objects, 222.06 KiB pack size,
     garbage 0.
   - Old commit hashes were rewritten; mapping:
     - M0 `642bb84` -> `d61d7ff` (old log-only M0 final sanity commit `39f3fcb` became
       empty after removing `logs/` and was pruned)
     - M1 `5cf3c68` -> `aec8016`
     - M2 storage audit `5886397` -> `d533609`
     - M2 tests/tools `c7f3a1c` -> `32bd68e`
     - M2 reports `d07fbf4` -> `c8b4700`
     - Storage baseline audit `ce03b69` -> `7e48e19`
   - Updated `reports/M2-PATCHES.md` project commit references to the rewritten hashes.
5. **Branch/tag consolidation**:
   - Project repo:
     - Tags: `m0` -> `d61d7ff`, `m1` -> `aec8016`, `m2` -> `c8b4700`
     - Deleted local branches `m0`, `m1`; kept single current development branch `m2`
       (cleanup commit on top of `m2`; tag `m2` marks the M2 milestone commit `c8b4700`).
   - Darling repo (`upstream/darling`):
     - Tags: `m0` -> `9d3e7fc33`, `m1` -> `9d3e7fc33` (M0/M1 used the same baseline),
       `m2` -> `5cb242cf7`
     - Deleted local branches `darlingoffice/m0`, `darlingoffice/m1`, `master`; kept
       single current development branch `darlingoffice/m2`. (`origin/master` remote
       tracking ref remains; no history rewrite in Darling.)

### 2.2 Filesystem after cleanup

`df -h /home`:

```
Filesystem      Size  Used Avail Use% Mounted on
/dev/sda2       477G   91G  385G  19% /home
```

`btrfs filesystem usage -h /home`:

```
Device size:      476.44GiB
Device allocated: 153.02GiB
Device unallocated: 323.41GiB
Used:              89.78GiB
Free (estimated): 384.40GiB (min: 222.69GiB)
Data,single: Size 147.01GiB, Used 86.02GiB (58.51%)
Metadata,DUP: Size 3.00GiB, Used 1.88GiB (62.59%)
```

Before/after comparison:

| Metric | Before | After | Delta |
|---|---:|---:|---:|
| `df -h` Used | 92G | 91G | -1G (rounded) |
| `df -h` Avail | 384G | 385G | +1G (rounded) |
| `btrfs usage` Used | 90.79 GiB | 89.78 GiB | -1.01 GiB |
| Data Used | 86.89 GiB | 86.02 GiB | -0.87 GiB |
| Metadata Used | 1.95 GiB | 1.88 GiB | -0.07 GiB |
| Project root `btrfs du` Total | 36.19 GiB | 30.59 GiB | **-5.60 GiB** |
| Project root `btrfs du` Exclusive | 19.16 GiB | 16.42 GiB | **-2.74 GiB** |
| Project root `btrfs du` Set shared | 2.59 GiB | 2.40 GiB | -0.19 GiB |
| `logs` btrfs Total | 246.4 MiB | 24.2 MiB | **-222.2 MiB** |
| `.git` apparent size | 1.77 MiB | ~258 KiB | **~-1.52 MiB** |

Exact project root `btrfs filesystem du -s --raw .`:

- Before: Total `38,859,997,184` (36.19 GiB), Exclusive `20,572,983,296` (19.16 GiB),
  Set shared `2,782,453,760` (2.59 GiB)
- After: Total `32,846,950,400` (30.59 GiB), Exclusive `17,633,902,592` (16.42 GiB),
  Set shared `2,581,499,904` (2.40 GiB)
- Delta: Total `-6,013,046,784` (-5.60 GiB), Exclusive `-2,939,080,704` (-2.74 GiB),
  Set shared `-200,953,856` (-0.19 GiB).

### 2.3 Top-level directories after cleanup

| Directory / group | Logical (apparent) | btrfs Total | Exclusive physical | Set shared physical | Logical share | Exclusive share |
|---|---:|---:|---:|---:|---:|---:|
| build-m2 | 5.63 GiB | 5.69 GiB | 5.30 GiB | 0.29 GiB | 18.5% | 32.3% |
| dprefix-m2 | 0.00 GiB | 0.00 GiB | 0.00 GiB | 0.00 GiB | 0.0% | 0.0% |
| dprefix-m2-word | 2.07 GiB | 2.08 GiB | 0.01 GiB | 1.63 GiB | 6.8% | 0.1% |
| dprefix-m2-excel | 1.61 GiB | 1.63 GiB | 0.00 GiB | 1.24 GiB | 5.3% | 0.0% |
| dprefix-m2-powerpoint | 1.51 GiB | 1.52 GiB | 0.01 GiB | 1.14 GiB | 4.9% | 0.1% |
| opt (darling-m2 only) | 0.52 GiB | 0.51 GiB | 0.00 GiB | 0.34 GiB | 1.7% | 0.0% |
| samples | 11.56 GiB | 11.64 GiB | 3.73 GiB | 2.06 GiB | 37.9% | 22.7% |
| logs | 0.02 GiB | 0.02 GiB | 0.02 GiB | 0.00 GiB | 0.1% | 0.1% |
| upstream | 7.55 GiB | 7.48 GiB | 7.32 GiB | 0.07 GiB | 24.8% | 44.6% |
| .git | ~258 KiB | ~249 KiB | ~249 KiB | 0 | 0.0% | 0.0% |
| .venv | 0.014 GiB | 0.015 GiB | 0.015 GiB | 0.00 GiB | 0.0% | 0.1% |
| reports / tests / tools | < 1 MiB each | < 1 MiB | < 1 MiB | 0 | 0.0% | 0.0% |
| **build 合计 (build-m2)** | **5.63 GiB** | **5.69 GiB** | **5.30 GiB** | **0.29 GiB** | **18.5%** | **32.3%** |
| **dprefix 合计** | **5.19 GiB** | **5.23 GiB** | **0.03 GiB** | **4.00 GiB** | **17.0%** | **0.2%** |
| **opt 合计** | **0.52 GiB** | **0.51 GiB** | **0.00 GiB** | **0.34 GiB** | **1.7%** | **0.0%** |
| **samples 合计** | **11.56 GiB** | **11.64 GiB** | **3.73 GiB** | **2.06 GiB** | **37.9%** | **22.7%** |
| **logs 合计** | **0.02 GiB** | **0.02 GiB** | **0.02 GiB** | **0.00 GiB** | **0.1%** | **0.1%** |
| **upstream 合计** | **7.55 GiB** | **7.48 GiB** | **7.32 GiB** | **0.07 GiB** | **24.8%** | **44.6%** |

### 2.4 Verification

- Old paths removed: `build`, `opt/darling`, `dprefix-m0`, `dprefix-m1`.
- Retained artifacts present: `build-m2`, `opt/darling-m2`, `dprefix-m2*`,
  `samples/office2016`, committed reports.
- `tools/m2_jsc_verify.py`: JSC x86_64, install_name correct, exports 22521,
  closure 22521, Office JS symbols 57/57 present, missing `[]`, recursive deps 81
  unresolved `[]`.
- Guest smoke test: `tests/bin-m2/hello` -> `HELLO_MACHO_OK`.
- Remaining dprefix Office copies: Word/Excel/PowerPoint app directories all
  `Exclusive = 0` (reflink shared); no un-reflinked duplicate.
- `zstd -t` on all 63 `.zst` logs: PASS.
- Project repo: history has no `logs/` blobs, `.git` ~258 KiB apparent, single branch
  `m2`; tags `m0`, `m1`, `m2`.
- Darling repo: single local branch `darlingoffice/m2`; tags `m0`, `m1`, `m2`.
- Rollback safety backup retained outside project:
  `/home/mf/MSOffice4Linux-slim-backup/project-pre-filter-repo.bundle` and
  `project-git-dir-pre.tar.gz` (~2.9 MB); raw logs backup was removed after compressed
  logs passed integrity checks.

---

## 3. M7 Storage Slimming & Prefix Consolidation (2026-12-20)

### 3.1 Actions Performed
1. **Consolidated runtime prefixes** (keeping only active `dprefix-m7` and slim `dprefix-slim`; updated default prefix in `tests/run_tests.sh` and `tools/run_office_desktop.sh` to `dprefix-m7` in commit `d7ea109`):
   - Removed: `dprefix-m2`, `dprefix-m2-word`, `dprefix-m2-excel`, `dprefix-m2-powerpoint`, `dprefix-m3`, `dprefix-m4`, `dprefix-m4.5`, `dprefix-m5`, `dprefix-m6`, and all corresponding `.workdir` directories (including `dprefix-m4-fresh.workdir`).
   - Kept: `dprefix-m7` (+ `.workdir`), `dprefix-slim` (+ `.workdir`).
   - Policy going forward: reuse the single active runtime prefix rather than cloning a new `dprefix-mN` each milestone.
2. **Removed WebKit / JSC intermediate `.o` files in `build-m2`**:
   - Deleted **2,255** `.o` files (`22.68 GiB`) under `build-m2/src/external/WebKit/darling/x86_64/` (`WebCore` `14G`, `WebKit` `5.2G`, `JavaScriptCore` `2.6G`, `WebKitLegacy` `935M`, `WTF` `81M`, `bmalloc` `12M`).
   - Installed `JavaScriptCore.framework` and `WebKit.framework` remain intact in `opt/darling-m2` and `opt/darling-slim`.
   - High-frequency incremental build artifacts remain intact (`cocotron` `80M`, `cfnetwork` `5.6M`, `corefoundation` `15M`).
3. **Removed intermediate `xar` unpack directory**:
   - Removed `samples/office2016/xar` (`1.8G`).
   - Retained `Microsoft_Office_16.16.20101200_Installer.pkg` (`1.7G`), `raw` (`3.2G`), and `installed` (`5.4G`).
4. **Compressed remaining large logs (`> 1 MiB`)**:
   - Compressed `logs/m5/build-nscgsim-fix.txt` (`1.5M`) → `.zst` (verified with `zstd -t`); `0` uncompressed logs `> 1 MiB` remain under `logs/`.
5. **Consolidated Git branches** (all milestone history preserved via tags `m0`..`m6`):
   - Project repo: deleted `m2`, `m3`, `m4`, `m4.5`, `m5`, `m6`; kept single branch **`m7`**.
   - Darling repo: deleted local `darlingoffice/m2`, `m3`, `m4`, `m4.5`, `m5`, `m6`; kept single local branch **`darlingoffice/m7`**.

### 3.2 Before / After Comparison

| Metric | Before | After | Delta |
|---|---:|---:|---:|
| `df -h .` Used | 99G (21%) | **92G (20%)** | **-7G** |
| `df -h .` Avail | 378G | **384G** | **+6G** |
| `du -xhd1 .` total | 92G | **35G** | **-57G (-62.0%)** |
| `btrfs filesystem du -s .` Total (logical) | 88.73 GiB | **32.59 GiB** | **-56.14 GiB (-63.3%)** |
| `btrfs filesystem du -s .` Exclusive (physical) | 37.03 GiB | **12.41 GiB** | **-24.62 GiB (-66.5%)** |
| `btrfs filesystem du -s .` Set shared (physical) | 2.58 GiB | **2.56 GiB** | -0.02 GiB |
| `build-m2` (`du -sh`) | 27G | **3.6G** | **-23.4G** |
| `build-m2/src/external/WebKit` | 24G | **644M** | **-23.4G** |
| `samples` (`du -sh`) | 12G | **11G** | **-1.8G** (`xar`) |
| `logs` (`du -sh`) | 56M | **55M** | -1M |

Note: `dprefix-*.workdir/private/work` are root-only overlayfs work directories; `du` and `btrfs filesystem du` emit expected permission warnings for the two retained workdirs (`dprefix-m7.workdir`, `dprefix-slim.workdir`).

### 3.3 Top-Level Breakdown After Cleanup (`du -xhd1 .`)

| Directory | Size |
|---|---:|
| `samples` | 11G |
| `upstream` | 8.6G |
| `dprefix-m7` | 5.6G |
| `dprefix-slim` | 5.5G |
| `build-m2` | 3.6G |
| `opt` | 1.1G |
| `logs` | 55M |
| `.venv` | 34M |
| `tests` | 4.8M |
| `.git` | 1.2M |
| `reports` / `tools` | 660K / 436K |
| **Total** | **35G** |
