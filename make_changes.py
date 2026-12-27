"""Write changes.h: the bytes we change in scripts and plugins of other mods.

    python -I make_changes.py <list file> [--add]

Each line of the list has "script", "plugin" or "streamed", the original file
and the changed file, separated by "|". "script" is for every file that a mod
opens by itself, and "streamed" for a script of the game from script.img. For a
plugin the places are addresses in memory, for the others they are places in
the file.

With --add, changes.h keeps what it has, and the files of the list are added. Use it when the files of the earlier changes are not
at hand.
"""
import difflib
import os
import re
import struct
import sys
import zlib


def runs(old, new):
    out, i, n = [], 0, min(len(old), len(new))
    while i < n:
        if old[i] == new[i]:
            i += 1
            continue
        j = i
        while j < n and old[j] != new[j]:
            j += 1
        out.append((i, old[i:j], new[i:j]))
        i = j
    return out


def edits(old, new):
    """(place, old bytes, new bytes) for each difference between two files, which can have other lengths."""
    a, b = old.splitlines(keepends=True), new.splitlines(keepends=True)
    start, out = [0], []
    for line in a:
        start.append(start[-1] + len(line))
    for kind, i, j, k, m in difflib.SequenceMatcher(None, a, b, False).get_opcodes():
        if kind == 'equal':
            continue
        before, after, place = b''.join(a[i:j]), b''.join(b[k:m]), start[i]
        while before and after and before[0] == after[0]:
            before, after, place = before[1:], after[1:], place + 1
        while before and after and before[-1] == after[-1]:
            before, after = before[:-1], after[:-1]
        # Within a longer difference, for example in a compiled shader, keep the bytes that are the same.
        if len(before) * len(after) > 4000 and max(len(before), len(after)) < 20000:
            for kind2, i2, j2, k2, m2 in difflib.SequenceMatcher(None, before, after, False).get_opcodes():
                if kind2 != 'equal':
                    if out and place + i2 - (out[-1][0] + len(out[-1][1])) < 6 and out[-1][0] >= place:
                        last, gap = out[-1], old[out[-1][0] + len(out[-1][1]):place + i2]
                        out[-1] = (last[0], last[1] + gap + before[i2:j2], last[2] + gap + after[k2:m2])
                    else:
                        out.append((place + i2, before[i2:j2], after[k2:m2]))
        else:
            out.append((place, before, after))
    return out


def address(data, offset):
    pe = struct.unpack_from('<I', data, 60)[0]
    count, optional = struct.unpack_from('<H', data, pe + 6)[0], struct.unpack_from('<H', data, pe + 20)[0]
    for i in range(count):
        size, start, raw_size, raw = struct.unpack_from('<IIII', data, pe + 24 + optional + 40 * i + 8)
        if raw <= offset < raw + raw_size:
            return start + offset - raw
    raise ValueError(f'offset {offset:#x} is not in a section')


def text(data):
    return ', '.join(f'0x{b:02X}' for b in data)


TARGET = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'changes.h')
TABLES = {'script': 'File FILES', 'plugin': 'Plugin PLUGINS', 'streamed': 'StreamedScript STREAMED_SCRIPTS'}
lines = ['/* Written by make_changes.py. Do not edit. */', '']
tables = {'script': [], 'plugin': [], 'streamed': []}
first = 0
if '--add' in sys.argv:
    there = open(TARGET, encoding='utf-8').read()
    lines = there[:there.index('static const ' + TABLES['script'])].rstrip('\n').split('\n') + ['']
    for kind, name in TABLES.items():
        tables[kind] = re.search(r'static const %s\[\] = \{\n(.*?)\};' % name, there, re.S)[1].splitlines()
    first = 1 + max(int(n) for n in re.findall(r'CHANGES_(\d+)\[\]', there))
for number, line in enumerate(open(sys.argv[1], encoding='utf-8').read().splitlines(), first):
    kind, original, changed = line.split('|')
    old, new, name = open(original, 'rb').read(), open(changed, 'rb').read(), os.path.basename(changed)
    if kind == 'plugin':
        assert len(new) == len(old)
        parts = [(address(old, o), a, b) for o, a, b in runs(old, new)]
    elif kind == 'streamed':
        assert len(new) == len(old)
        # With the bytes around each change, so that we recognise the place in another version of the script.
        parts = [(o - 8, old[o - 8:o + len(a) + 8], new[o - 8:o + len(a) + 8]) for o, a, _ in runs(old, new)]
    else:
        parts = edits(old, new)
        assert len(new) == len(old) + sum(len(b) - len(a) for _, a, b in parts)
    assert parts
    lines.append(f'/* {name} */')
    for i, (_, a, b) in enumerate(parts):
        for word, data in (('OLD', a), ('NEW', b)):
            lines.append(f'static const uint8_t {word}_{number}_{i}[] = {{')
            lines += ['    ' + text(data[k:k + 20]) + ',' for k in range(0, len(data), 20)] or ['    0,  /* nothing */']
            lines.append('};')
    lines.append(f'static const Change CHANGES_{number}[] = {{')
    lines += [f'    {{0x{o:X}, {len(a)}, {len(b)}, OLD_{number}_{i}, NEW_{number}_{i}}},' for i, (o, a, b) in enumerate(parts)]
    lines += ['};', '']
    if kind == 'script':
        tables[kind].append(f'    {{"{name}", {len(old)}, {len(new)}, 0x{zlib.crc32(old):08X}, 0x{zlib.crc32(new):08X}, CHANGES_{number}, {len(parts)}}},')
    elif kind == 'streamed':
        tables[kind].append(f'    {{"{os.path.splitext(name)[0]}", CHANGES_{number}, {len(parts)}}},')
    else:
        stamp = struct.unpack_from('<I', old, struct.unpack_from('<I', old, 60)[0] + 8)[0]
        tables[kind].append(f'    {{L"{name}", 0x{stamp:08X}, CHANGES_{number}, {len(parts)}}},')
lines += ['static const File FILES[] = {', *tables['script'], '};', 'static const Plugin PLUGINS[] = {', *tables['plugin'], '};',
          'static const StreamedScript STREAMED_SCRIPTS[] = {', *tables['streamed'], '};', '']
open(TARGET, 'w', newline='\n').write('\n'.join(lines))
