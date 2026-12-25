# M6 — KDE Plasma Desktop Launcher (`tools/run_office_desktop.sh`)

## Purpose
`tools/run_office_desktop.sh` provides a single, non-invasive launcher for running Microsoft Word, Excel, and PowerPoint directly on a real KDE Plasma (Wayland + XWayland / X11) desktop via DarlingOffice without modifying host packages or global shell configuration.

## Usage
```bash
# Launch Word / Excel / PowerPoint on default dprefix-m6 + opt/darling-m2
tools/run_office_desktop.sh word
tools/run_office_desktop.sh excel
tools/run_office_desktop.sh powerpoint

# Open a host document (automatically mapped to /Volumes/SystemRoot/...)
tools/run_office_desktop.sh word -- samples/m5/sample.docx

# Use slim runtime or alternate prefix
tools/run_office_desktop.sh word --slim --prefix /path/to/dprefix

# Override XIM or locale explicitly
tools/run_office_desktop.sh word --im fcitx --locale zh_CN.UTF-8

# Preview resolved environment & command without launching
tools/run_office_desktop.sh word --dry-run -- samples/m5/sample.docx

# Cleanly terminate the running guest app inside the prefix
tools/run_office_desktop.sh word --kill
```

## Environment Passthrough
The script forwards only the required runtime variables into `darling shell env`:
- `DISPLAY` (defaults to `:0`)
- `XAUTHORITY` (auto-detected from `/run/user/$(id -u)/xauth_*` when unset)
- `DARLING_APPKIT_BACKEND` (defaults to `x11`)
- `LANG` / `LC_CTYPE` (inherits host locale, fallback `zh_CN.UTF-8`)
- `XMODIFIERS` (inherits host, or auto-detects `fcitx5`/`fcitx` → `@im=fcitx`, `ibus-daemon` → `@im=ibus`, else `@im=none`)
- `GTK_IM_MODULE` / `QT_IM_MODULE` (passed through if set)

No host files, system packages, or Office binaries are modified.

## Verification Results

### 1. `--dry-run` checks (word / excel --slim / powerpoint)
- `word --dry-run -- samples/m5/sample.docx`: resolved `RUNTIME=opt/darling-m2`, `PREFIX=dprefix-m6`, `DISPLAY=:0`, `XAUTHORITY=/run/user/1000/xauth_bJKidx`, `LANG=zh_CN.UTF-8`, `LC_CTYPE=zh_CN.UTF-8`, `XMODIFIERS=@im=fcitx`, mapped doc to `/Volumes/SystemRoot/home/mf/MSOffice4Linux/samples/m5/sample.docx`.
- `excel --slim --dry-run`: resolved `RUNTIME=opt/darling-slim`.
- `powerpoint --im fcitx --dry-run`: resolved `XMODIFIERS=@im=fcitx`.

### 2. Non-destructive launch + `--kill` check (`Xvfb :98`)
- Launched Word via `DISPLAY=:98 XMODIFIERS=@im=none tools/run_office_desktop.sh word --prefix dprefix-m6 -- samples/m5/sample.docx` (`logs/m6/desktop-script-word.txt`).
- Word mapped window `0x200004` (`800×600`).
- `tools/run_office_desktop.sh word --prefix dprefix-m6 --kill` stopped Word cleanly (`Stopped Microsoft Word in /home/mf/MSOffice4Linux/dprefix-m6`).

### 3. Live KDE Plasma Desktop Notes (`DISPLAY=:0`, Wayland + XWayland + Fcitx5)
- Earlier M5→M6 transition live desktop testing confirmed Word opens both `sample [Compatibility Mode]` (`800×600`) and `Word 2016 for Mac` (`580×695`) on KDE Plasma `DISPLAY=:0` with Fcitx5 XIM connected (`XOpenIM` succeeded, `XLocaleOfIM=zh_CN.UTF-8`).
- Found and fixed a real-desktop modal focus issue in `AppKit/NSCGSInputMethod.m`: while a modal sheet (`Word 2016 for Mac`) is active, KWin delivers `FocusIn` to the background document window; skipping `firstResponderChanged` / `candidateRectChanged` on non-modal windows during modal sessions matches macOS behavior.
- Closing the mandatory login/activation window (`X` button) ends `SetupUI_ShowUIFlow` and exits Word (known teardown `SIGSEGV` `rc=139` in `ASTiledLayer -dispose` → `ASTextureTiler -setEnabled:0` recorded in `reports/M6-BLOCKERS.md`).
