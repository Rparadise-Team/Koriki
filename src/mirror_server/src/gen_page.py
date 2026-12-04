#!/usr/bin/env python3
"""Embed page.html into page.h as a C string (run by the Makefile)."""
import json, sys
src, dst = sys.argv[1], sys.argv[2]
lines = [l for l in open(src, encoding='utf-8').read().split('\n') if l.strip()]
with open(dst, 'w') as f:
    f.write('/* generated from page.html by the build step, do not edit */\nstatic const char PAGE[] =\n')
    for l in lines:
        f.write('    ' + json.dumps(l + '\n') + '\n')
    f.write('    ;\n')
