"""Read an input journal written by g_netJournal 1 (codemp/game/g_netjournal.c).

    python tools/netjournal.py <file.njl>            summary: records by type, frames, players, commands
    python tools/netjournal.py <file.njl> --dump N   also print the first N records

Checks the file's structure: every record complete, every frame ('F') closed by its hash ('H') with the same time,
and frame times increasing. Exits 1 if any check fails.
"""
import argparse
import collections
import struct
import sys

NAMES = {'I': 'init', 'F': 'frame', 'C': 'usercmd', 'K': 'connect', 'U': 'userinfo', 'B': 'begin',
         'D': 'disconnect', 'T': 'command', 'H': 'hash'}


def records(data):
    if data[:4] != b'NJL1':
        raise ValueError('not a journal (no NJL1)')
    i = 4
    while i < len(data):
        if i + 3 > len(data):
            raise ValueError(f'truncated record header at byte {i}')
        t = chr(data[i])
        n = data[i + 1] | data[i + 2] << 8
        if i + 3 + n > len(data):
            raise ValueError(f'truncated {t!r} record at byte {i}')
        yield t, data[i + 3:i + 3 + n]
        i += 3 + n


def describe(t, p):
    if t == 'I':
        lt, seed = struct.unpack_from('<ii', p)
        parts = p[8:].split(b'\0')
        return f'levelTime {lt} seed {seed} serverinfo {len(parts[0])} B systeminfo {len(parts[1]) if len(parts) > 1 else 0} B'
    if t in 'F':
        return f'levelTime {struct.unpack_from("<i", p)[0]}'
    if t == 'C':
        c, st, a0, a1, a2, buttons = struct.unpack_from('<BiiiiI', p)
        w, fs, inv, gen, fm, rm, um = struct.unpack_from('<BBBBbbb', p, 21)
        return f'client {c} serverTime {st} buttons {buttons:#x} weapon {w} move {fm} {rm} {um} generic {gen}'
    if t == 'K':
        return f'client {p[0]} firstTime {p[1]} bot {p[2]} userinfo {len(p) - 4} B'
    if t in 'UBD':
        return f'client {p[0]}'
    if t == 'T':
        args = [a.decode(errors='replace') for a in p[2:].split(b'\0')[:p[1]]]
        return f'client {"console" if p[0] == 255 else p[0]} ' + ' '.join(args)
    if t == 'H':
        lt = struct.unpack_from('<i', p)[0]
        return f'levelTime {lt} players {(len(p) - 4) // 5}'
    return f'{len(p)} B'


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('file')
    ap.add_argument('--dump', type=int, default=0)
    a = ap.parse_args()
    data = open(a.file, 'rb').read()
    counts = collections.Counter()
    cmds = collections.Counter()
    problems = []
    open_frame = None
    last_time = None
    first = last = None
    players = set()
    commands = collections.Counter()
    try:
        for k, (t, p) in enumerate(records(data)):
            counts[t] += 1
            if k < a.dump:
                print(f'{k:6d} {NAMES.get(t, t):10s} {describe(t, p)}')
            if t == 'F':
                lt = struct.unpack_from('<i', p)[0]
                if open_frame is not None:
                    problems.append(f'frame {open_frame} has no hash before frame {lt}')
                if last_time is not None and lt <= last_time:
                    problems.append(f'frame time {lt} after {last_time}')
                open_frame = last_time = lt
                first = lt if first is None else first
                last = lt
            elif t == 'H':
                lt = struct.unpack_from('<i', p)[0]
                if lt != open_frame:
                    problems.append(f'hash {lt} does not close frame {open_frame}')
                open_frame = None
                for j in range(4, len(p), 5):
                    players.add(p[j])
            elif t == 'C':
                cmds[p[0]] += 1
            elif t == 'T':
                commands[p[2:].split(b'\0')[0].decode(errors='replace')] += 1
    except ValueError as e:
        if str(e).startswith('truncated') and counts['F']:
            print(f'note: {e} (the server stopped while writing; everything before it is whole)')
        else:
            problems.append(str(e))
    print(f'{a.file}: {len(data)} bytes')
    print('records: ' + ', '.join(f'{NAMES.get(t, t)} {n}' for t, n in sorted(counts.items())))
    if first is not None:
        print(f'frames: {counts["F"]}, level time {first} to {last} ({(last - first) / 1000:.1f} s)')
    print(f'players hashed: {sorted(players)}')
    print('usercmds per client: ' + ', '.join(f'{c}: {n}' for c, n in sorted(cmds.items())))
    if commands:
        print('commands: ' + ', '.join(f'{c} {n}' for c, n in commands.most_common(12)))
    if open_frame is not None:
        print(f'note: the last frame ({open_frame}) has no hash (the server stopped inside it)')
    for p in problems[:20]:
        print('PROBLEM:', p)
    sys.exit(1 if problems else 0)


if __name__ == '__main__':
    main()
