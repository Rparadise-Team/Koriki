#!/usr/bin/env python3
"""add_launcher.py ROOT LAUNCHER SECTION [SECTION...]
Append /mnt/SDCARD/.simplemenu/launchers/LAUNCHER at the end of the execs line
of each SECTION in every SimpleMenu section file under ROOT (Koriki convention:
new emulators go last). Files: .simplemenu/section_groups/*.ini,
.simplemenu/scripts/*.sh and App/SectionsSelector/{sections,scripts}/**."""
import sys, os, glob
root, launcher, sections = sys.argv[1], sys.argv[2], sys.argv[3:]
path = '/mnt/SDCARD/.simplemenu/launchers/' + launcher
files = (glob.glob(os.path.join(root, '.simplemenu/section_groups/*.ini')) +
         glob.glob(os.path.join(root, '.simplemenu/scripts/*.sh')) +
         glob.glob(os.path.join(root, 'App/SectionsSelector/sections/*/section_groups/*.ini')) +
         glob.glob(os.path.join(root, 'App/SectionsSelector/scripts/*/scripts/*.sh')))
for f in sorted(files):
    raw = open(f, 'rb').read().decode('utf-8', 'surrogateescape')
    lines = raw.split('\n'); changed = []
    for i, l in enumerate(lines):
        name = l.strip().rstrip('\r')
        if name.startswith('[') and name.endswith(']') and name[1:-1] in sections:
            for j in range(i + 1, min(i + 6, len(lines))):
                if lines[j].startswith('['):
                    break
                if lines[j].startswith('execs = '):
                    cr = '\r' if lines[j].endswith('\r') else ''
                    body = lines[j].rstrip('\r')
                    if path not in body.split('execs = ', 1)[1].split(','):
                        lines[j] = body + ',' + path + cr
                        changed.append(name[1:-1])
                    break
    if changed:
        open(f, 'wb').write('\n'.join(lines).encode('utf-8', 'surrogateescape'))
        print('%-70s %s' % (os.path.relpath(f, root), ', '.join(changed)))
