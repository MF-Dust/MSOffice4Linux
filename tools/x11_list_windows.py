#!/usr/bin/env python3
"""List top-level X11 windows on a display using libX11 via ctypes.

Usage:
  x11_list_windows.py [:98]
  x11_list_windows.py [:98] --wait-mapped <timeout_s> [--regex <re>] [--pid <pid>] [--interval 0.15]
  x11_list_windows.py [:98] --wait-clear <timeout_s> [--interval 0.1]

Prints one line per child of the root window: id, geometry, map state, title.
Wait modes reuse a single X11 connection to avoid repeated Python startup overhead.
Exit codes in --wait-mapped: 0=matched, 1=timeout, 2=pid exited.
Exit codes in --wait-clear:  0=cleared, 1=timeout.
"""
import argparse
import ctypes
import os
import re
import sys
import time

lib = ctypes.CDLL("libX11.so.6")
lib.XOpenDisplay.restype = ctypes.c_void_p
lib.XOpenDisplay.argtypes = [ctypes.c_char_p]
lib.XDefaultRootWindow.restype = ctypes.c_ulong
lib.XDefaultRootWindow.argtypes = [ctypes.c_void_p]
lib.XQueryTree.argtypes = [ctypes.c_void_p, ctypes.c_ulong,
                           ctypes.POINTER(ctypes.c_ulong), ctypes.POINTER(ctypes.c_ulong),
                           ctypes.POINTER(ctypes.POINTER(ctypes.c_ulong)),
                           ctypes.POINTER(ctypes.c_uint)]
lib.XFetchName.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.POINTER(ctypes.c_char_p)]
lib.XGetGeometry.argtypes = [ctypes.c_void_p, ctypes.c_ulong,
                             ctypes.POINTER(ctypes.c_ulong), ctypes.POINTER(ctypes.c_int),
                             ctypes.POINTER(ctypes.c_int),
                             ctypes.POINTER(ctypes.c_uint), ctypes.POINTER(ctypes.c_uint),
                             ctypes.POINTER(ctypes.c_uint), ctypes.POINTER(ctypes.c_uint)]
lib.XGetWindowAttributes.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_void_p]
lib.XFree.argtypes = [ctypes.c_void_p]
lib.XCloseDisplay.argtypes = [ctypes.c_void_p]


class XWindowAttributes(ctypes.Structure):
    _fields_ = [("x", ctypes.c_int), ("y", ctypes.c_int),
                ("width", ctypes.c_int), ("height", ctypes.c_int),
                ("border_width", ctypes.c_int), ("depth", ctypes.c_int),
                ("visual", ctypes.c_void_p), ("root", ctypes.c_ulong),
                ("class_", ctypes.c_int), ("bit_gravity", ctypes.c_int),
                ("win_gravity", ctypes.c_int), ("backing_store", ctypes.c_int),
                ("backing_planes", ctypes.c_ulong), ("backing_pixel", ctypes.c_ulong),
                ("save_under", ctypes.c_int), ("colormap", ctypes.c_ulong),
                ("map_installed", ctypes.c_int), ("map_state", ctypes.c_int),
                ("all_event_masks", ctypes.c_long), ("your_event_mask", ctypes.c_long),
                ("do_not_propagate_mask", ctypes.c_long), ("override_redirect", ctypes.c_int),
                ("screen", ctypes.c_void_p)]


def query_windows(d):
    root = lib.XDefaultRootWindow(d)
    root_ret = ctypes.c_ulong()
    parent_ret = ctypes.c_ulong()
    children = ctypes.POINTER(ctypes.c_ulong)()
    nchildren = ctypes.c_uint()
    if not lib.XQueryTree(d, root, ctypes.byref(root_ret), ctypes.byref(parent_ret),
                          ctypes.byref(children), ctypes.byref(nchildren)):
        return None, 0
    lines = []
    for i in range(nchildren.value):
        win = children[i]
        name = ctypes.c_char_p()
        title = ""
        if lib.XFetchName(d, win, ctypes.byref(name)) and name.value:
            title = name.value.decode("utf-8", "replace")
            lib.XFree(name)
        attrs = XWindowAttributes()
        if lib.XGetWindowAttributes(d, win, ctypes.byref(attrs)):
            lines.append((attrs.map_state,
                          f"window=0x{win:x} map_state={attrs.map_state} "
                          f"geometry={attrs.x},{attrs.y} {attrs.width}x{attrs.height} "
                          f"title={title!r}"))
    if children:
        lib.XFree(children)
    return lines, nchildren.value


def emit_listing(lines, total):
    for _, line in lines:
        print(line)
    print(f"total_children={total} listed={len(lines)}")


def pid_alive(pid):
    try:
        os.kill(pid, 0)
        return True
    except ProcessLookupError:
        return False
    except PermissionError:
        return True


def main():
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument("display", nargs="?", default=":99")
    parser.add_argument("--wait-mapped", type=float, default=None)
    parser.add_argument("--wait-clear", type=float, default=None)
    parser.add_argument("--regex", default=None)
    parser.add_argument("--pid", type=int, default=None)
    parser.add_argument("--interval", type=float, default=None)
    args = parser.parse_args()

    d = lib.XOpenDisplay(args.display.encode())
    if not d:
        print(f"cannot open display {args.display}", file=sys.stderr)
        return 1

    try:
        if args.wait_mapped is not None:
            pattern = re.compile(args.regex) if args.regex else None
            interval = args.interval if args.interval is not None else 0.15
            deadline = time.monotonic() + args.wait_mapped
            last_lines, last_total = [], 0
            while True:
                res, total = query_windows(d)
                if res is not None:
                    last_lines, last_total = res, total
                    if any(ms == 2 and (pattern is None or pattern.search(line))
                           for ms, line in res):
                        emit_listing(res, total)
                        return 0
                if args.pid is not None and not pid_alive(args.pid):
                    emit_listing(last_lines, last_total)
                    return 2
                if time.monotonic() >= deadline:
                    emit_listing(last_lines, last_total)
                    return 1
                time.sleep(interval)

        if args.wait_clear is not None:
            interval = args.interval if args.interval is not None else 0.1
            deadline = time.monotonic() + args.wait_clear
            while True:
                res, total = query_windows(d)
                if res is not None and not any(ms == 2 for ms, _ in res):
                    return 0
                if time.monotonic() >= deadline:
                    return 1
                time.sleep(interval)

        res, total = query_windows(d)
        if res is None:
            print("XQueryTree failed", file=sys.stderr)
            return 1
        emit_listing(res, total)
        return 0
    finally:
        lib.XCloseDisplay(d)


if __name__ == "__main__":
    sys.exit(main())
