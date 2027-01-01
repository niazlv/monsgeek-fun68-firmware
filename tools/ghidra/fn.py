#!/usr/bin/env python3
"""Print decompiled functions from re/v506_decomp.c by address or name substring."""
import re, sys
src = open(sys.argv[1] if sys.argv[1].endswith('.c') else 're/v506_decomp.c').read()
keys = [k for k in sys.argv[1:] if not k.endswith('.c')]
parts = re.split(r'(?m)^// ===== ', src)
for p in parts[1:]:
    head = p.split('\n', 1)[0]
    if any(k.lower() in head.lower() for k in keys):
        print('// ===== ' + p.rstrip() + '\n')
