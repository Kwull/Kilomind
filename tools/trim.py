#!/usr/bin/env python3
"""Copy a raw binary without its trailing zero bytes (kept 4-byte aligned)."""
import sys

data = open(sys.argv[1], "rb").read().rstrip(b"\0")
data += b"\0" * (-len(data) % 4)
open(sys.argv[2], "wb").write(data)
print(f"{sys.argv[2]}: {len(data)} bytes")
