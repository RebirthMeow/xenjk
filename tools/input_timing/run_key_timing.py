"""Run key_timing_probe for in_keyTiming 0 and 1 and print markdown tables.

    python tools/input_timing/run_key_timing.py <probe.exe> <SDL2.dll> [<SDL2.dll> ...] [--taps N] [--out raw.txt]

Build the probe first with tools/input_timing/build_probe.bat <folder>. Runs one
probe at a time (timing runs alone). The probe posts real key messages to its
own hidden window; it never touches the desktop or another program.
"""
import argparse
import re
import subprocess

CASES = [(8, 0), (8, 3), (4, 1), (16, 4)]  # frame ms, work ms (125, 125, 250, 60 fps)


def run(probe, dll, frame, work, taps, mode):
    out = subprocess.run([probe, dll, str(frame), str(work), str(taps), str(mode)],
                         capture_output=True, text=True, timeout=120).stdout
    taps_rows = [dict(re.findall(r'(\w+)=([-+\d./]+)', line)) | {'line': line}
                 for line in out.splitlines() if line.startswith('TAP ')]
    summary = next(line for line in out.splitlines() if line.startswith('SUMMARY'))
    return out, taps_rows, dict(re.findall(r'(\w+)=([-\d.]+)', summary)), summary


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('probe')
    ap.add_argument('dlls', nargs='+')
    ap.add_argument('--taps', type=int, default=40)
    ap.add_argument('--out')
    args = ap.parse_args()
    raw = []
    print('| SDL | frame ms | work ms | in_keyTiming | stamp late, mean ms | SDL timestamp late, mean ms '
          '| first cmd forwardmove, mean | first cmd true, mean | last cmd forwardmove, mean | last cmd true, mean '
          '| first cmd error, mean | held ms true | held ms in cmds |')
    print('|---|---|---|---|---|---|---|---|---|---|---|---|---|')
    for dll in args.dlls:
        for frame, work in CASES:
            for mode in (0, 1):
                out, rows, s, summary = run(args.probe, dll, frame, work, args.taps, mode)
                raw.append(out)
                version = re.search(r'SDL (\S+)', summary).group(1)
                first = [int(r['first_cmd']) for r in rows]
                last = [int(r['last_cmd']) for r in rows]
                tf = [float(t) for t in re.findall(r'first_cmd=\d+ \(true ([\d.]+)\)', '\n'.join(r['line'] for r in rows))]
                tl = [float(t) for t in re.findall(r'last_cmd=\d+ \(true ([\d.]+)\)', '\n'.join(r['line'] for r in rows))]
                mean = lambda xs: sum(xs) / len(xs) if xs else float('nan')
                print(f"| {version} | {frame} | {work} | {mode} | {float(s['mean_stamp_late_ms']):.2f} "
                      f"| {float(s['mean_sdl_stamp_late_ms']):.2f} | {mean(first):.0f} | {mean(tf):.0f} "
                      f"| {mean(last):.0f} | {mean(tl):.0f} | {float(s['mean_first_cmd_err']):.1f} "
                      f"| {float(s['held_ms_true']):.1f} | {float(s['held_ms_from_cmds']):.1f} |", flush=True)
    if args.out:
        with open(args.out, 'w', encoding='utf-8') as f:
            f.write('\n'.join(raw))


if __name__ == '__main__':
    main()
