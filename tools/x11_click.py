#!/usr/bin/env python3
"""Send a left-click at root-window coordinates on an X display (XTEST)."""
import sys
import time
from Xlib import X, display
from Xlib.ext import xtest


def main():
    if len(sys.argv) != 4:
        sys.exit("usage: x11_click.py DISPLAY X Y")
    d = display.Display(sys.argv[1])
    x, y = int(sys.argv[2]), int(sys.argv[3])
    ext = d.query_extension("XTEST")
    if ext is None or not getattr(ext, "present", 0):
        sys.exit("XTEST extension is not available")
    xtest.fake_input(d, X.MotionNotify, x=x, y=y)
    d.sync()
    time.sleep(0.2)
    xtest.fake_input(d, X.ButtonPress, 1)
    d.sync()
    time.sleep(0.1)
    xtest.fake_input(d, X.ButtonRelease, 1)
    d.sync()
    time.sleep(0.2)


if __name__ == "__main__":
    main()
