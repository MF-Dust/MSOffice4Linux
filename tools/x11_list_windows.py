#!/usr/bin/env python3
"""List top-level X11 windows on a display using libX11 via ctypes.

Usage: x11_list_windows.py [:99]
Prints one line per child of the root window: id, geometry, map state, title.
Used as lightweight evidence that a guest AppKit window was mapped, since
xwininfo/xdotool are not installed on the M0 host.
"""
import ctypes
import sys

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


def main():
    display = sys.argv[1] if len(sys.argv) > 1 else ":99"
    d = lib.XOpenDisplay(display.encode())
    if not d:
        print(f"cannot open display {display}", file=sys.stderr)
        return 1
    root = lib.XDefaultRootWindow(d)
    root_ret = ctypes.c_ulong()
    parent_ret = ctypes.c_ulong()
    children = ctypes.POINTER(ctypes.c_ulong)()
    nchildren = ctypes.c_uint()
    if not lib.XQueryTree(d, root, ctypes.byref(root_ret), ctypes.byref(parent_ret),
                          ctypes.byref(children), ctypes.byref(nchildren)):
        print("XQueryTree failed", file=sys.stderr)
        return 1
    found = 0
    for i in range(nchildren.value):
        win = children[i]
        name = ctypes.c_char_p()
        title = ""
        if lib.XFetchName(d, win, ctypes.byref(name)) and name.value:
            title = name.value.decode("utf-8", "replace")
            lib.XFree(name)
        attrs = XWindowAttributes()
        if lib.XGetWindowAttributes(d, win, ctypes.byref(attrs)):
            print(f"window=0x{win:x} map_state={attrs.map_state} "
                  f"geometry={attrs.x},{attrs.y} {attrs.width}x{attrs.height} "
                  f"title={title!r}")
            found += 1
    if children:
        lib.XFree(children)
    lib.XCloseDisplay(d)
    print(f"total_children={nchildren.value} listed={found}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
