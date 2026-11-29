#!/usr/bin/env python3
"""Check that a packed program has the size asked for.

  padto.py FILE WANTED CURRENT_FLAG

WANTED empty: nothing to check. Otherwise the build fails unless FILE is WANTED bytes long,
and the message names the PAD value to put into the Makefile (the filler bytes in src/uncm.S).
"""
import os
import re
import sys

path, wanted, flag = sys.argv[1], sys.argv[2], sys.argv[3]
if not wanted:
    sys.exit(0)
size = os.path.getsize(path)
m = re.search(r"PAD=(\d+)", flag)
pad = int(m.group(1)) if m else 0
if size == int(wanted):
    print(f"{path}: exactly {size} bytes ({pad} of them filler)")
    sys.exit(0)
need = pad + int(wanted) - size
if need < 0:
    sys.exit(f"{path}: {size - pad} bytes without filler, {-need} more than {wanted}")
sys.exit(f"{path}: {size} bytes; set PAD={need} in the Makefile to make it {wanted}")
