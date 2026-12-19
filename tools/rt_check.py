"""rt_check.py -- one quick in-game look at a renderer build (ray-traced lighting work, docs/renderer-raytracing.md).

    python -I tools/rt_check.py \
        --dll build/rt-x64/Release/rd-vulkan_x86_64.dll --tag m1-cortao --map mp/ffa3 \
        --view "100 200 64 90" --shot gtao "r_ssao 2" --shot cortao "r_ssao 3" [--latched "r_ssao 3"]

Runs the installed game's bin64/xenjk.x86_64.exe ($XENJK_RT_GAME; its own path, so no new firewall entry) with a
private home and the renderer under test, hard-linked into $XENJK_RT_DLLDIR/<tag>/ from one stored
copy per distinct file in its _store/ (a scratch folder outside GameData) and loaded by a relative cl_renderer. Hidden (moved off the desktop), muted, net off, 1920x1080 window.

Each --shot NAME "CVARS" sets its cvars (vid_restart when one of them is latched: pass --restart), waits, takes
screenshot_png rtc_<tag>_<NAME>, waits 5 frames (the shot is taken at the end of the next frame), then records
r_gpuTimes 1 for ~60 frames. Results: .codex-research/rt-check/<tag>/ (qconsole.log, the PNGs, gputimes.txt with the
VKGPU lines averaged per shot). Not a timing study: one short sample per state. One run at a time: it takes the GPU.
The disk check covers the volumes of the game, $XENJK_RT_DLLDIR and the results folder; $XENJK_RT_DLLDIR must be on the
game's drive (cl_renderer is a relative path).
"""
import argparse
import ctypes
import os
import re
import shutil
import subprocess
import sys
import threading
import time
from ctypes import wintypes
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import xenjk_paths  # noqa: E402

# the installed game the runs use ($XENJK_RT_GAME, else xenjk_paths' game directory) and the scratch folder the renderer
# under test is hard-linked from ($XENJK_RT_DLLDIR: on the game's drive, so the links cost no space; else under
# .codex-research)
GAME = Path(os.environ['XENJK_RT_GAME']) if os.environ.get('XENJK_RT_GAME') else xenjk_paths.gamedata()
EXE = GAME / 'bin64' / 'xenjk.x86_64.exe'
DLLDIR = Path(os.environ['XENJK_RT_DLLDIR']) if os.environ.get('XENJK_RT_DLLDIR') else xenjk_paths.research('rt-dll')
OUT = ROOT / '.codex-research' / 'rt-check'


def place(src, dst):
    """the renderer's files beside the game's drive (cl_renderer is relative, so they must be on C:): one copy per
    distinct file in DLLDIR/_store/<sha1><ext>, hard-linked into the run's folder, so a run costs no space on C: for
    a build or NGX redistributable an earlier run already placed (a plain copy where a link cannot be made)"""
    import hashlib
    h = hashlib.sha1()
    with open(src, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    store = DLLDIR / '_store' / (h.hexdigest() + Path(src).suffix)
    if not store.exists():
        store.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(src, store.with_suffix('.part'))
        os.replace(store.with_suffix('.part'), store)
    if Path(dst).exists():
        Path(dst).unlink()
    try:
        os.link(store, dst)
    except OSError:
        shutil.copy2(store, dst)


def volume(p):
    """the root of the volume p is on (p need not exist yet)"""
    return Path(os.path.abspath(p)).anchor


def hide_window(pid, stop):
    user32 = ctypes.windll.user32
    WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    while not stop.is_set():
        found = []

        def cb(hwnd, _):
            p = wintypes.DWORD()
            user32.GetWindowThreadProcessId(hwnd, ctypes.byref(p))
            if p.value == pid and user32.IsWindowVisible(hwnd):
                found.append(hwnd)
            return True
        user32.EnumWindows(WNDENUMPROC(cb), 0)
        for h in found:
            r = wintypes.RECT()
            user32.GetWindowRect(h, ctypes.byref(r))
            if r.left > -3000:
                # SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE
                user32.SetWindowPos(h, 0, -4000, -4000, 0, 0, 0x0001 | 0x0004 | 0x0010)
        time.sleep(0.05)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dll', required=True)
    ap.add_argument('--tag', required=True)
    ap.add_argument('--map', default='mp/ffa3')
    ap.add_argument('--view', default=None, help='setviewpos x y z yaw (after spawning)')
    ap.add_argument('--pitch', default=None, help='cl pitch to look at after the view')
    ap.add_argument('--set', action='append', default=[], help='"cvar value" set on the command line')
    ap.add_argument('--cfg', action='append', default=[], help='"cvar value" set in the private home\'s autoexec.cfg '
                    '(read at startup, before the renderer: no command-line slot, see the 32-command gotcha)')
    ap.add_argument('--shot', nargs=2, action='append', default=[], metavar=('NAME', 'CVARS'))
    ap.add_argument('--restart', action='store_true', help='vid_restart after each shot\'s cvars (latched ones)')
    ap.add_argument('--settle', type=int, default=240, help='frames waited before each shot')
    ap.add_argument('--burst', type=int, default=1, help='screenshots of that many consecutive frames a shot '
                    '(NAME_00, NAME_01, ...: for a temporal-stability measure)')
    ap.add_argument('--timeout', type=int, default=420)
    ap.add_argument('--pk3', action='append', default=[], help='a pack copied into the private home (a test map: rt_showcase)')
    a = ap.parse_args()

    if not EXE.exists():
        sys.exit('no game at %s (set XENJK_RT_GAME)' % EXE)
    if volume(DLLDIR).lower() != volume(EXE).lower():
        sys.exit('XENJK_RT_DLLDIR (%s) is not on the game\'s drive (%s): cl_renderer is relative, so the renderer must '
                 'be placed there' % (DLLDIR, volume(EXE)))
    free = {v: round(shutil.disk_usage(v).free / 2**30, 1) for v in sorted({volume(p) for p in (GAME, DLLDIR, OUT)})}
    if min(free.values()) < 20:
        sys.exit('low disk: %s' % free)
    out = OUT / a.tag
    if (out / 'qconsole.log').exists():
        sys.exit('%s already ran: new --tag' % out)
    home = out / 'home'
    (home / 'base').mkdir(parents=True, exist_ok=True)
    for pk in a.pk3:
        shutil.copy2(ROOT / pk, home / 'base' / Path(pk).name)
    dlldir = DLLDIR / a.tag
    dlldir.mkdir(parents=True, exist_ok=True)
    place(ROOT / a.dll, dlldir / 'rd-vulkan_x86_64.dll')
    pdb = (ROOT / a.dll).with_suffix('.pdb')
    if pdb.exists():
        place(pdb, dlldir / 'rd-vulkan_x86_64.pdb')
    for ngx in ('nvngx_dlss.dll', 'nvngx_dlssd.dll'):  # NGX's redistributables, found beside the renderer
        if ((ROOT / a.dll).parent / ngx).exists():
            place((ROOT / a.dll).parent / ngx, dlldir / ngx)
    rel = Path(os.path.relpath(dlldir, EXE.parent)).as_posix() + '/rd-vulkan'  # (the game's drive: a relative cl_renderer)
    if (EXE.parent / (rel + '_x86_64.dll')).resolve() != (dlldir / 'rd-vulkan_x86_64.dll').resolve():
        sys.exit('cl_renderer %s does not reach %s' % (rel, dlldir))

    lines = ['wait 600', 'vid_restart', 'wait 300', 'cg_draw2D 0', 'g_synchronousClients 0', 'god', 'notarget', 'cg_thirdPerson 0']
    if a.view:
        lines += ['setviewpos ' + a.view, 'wait 120']
    if a.pitch:
        lines += ['cl_pitchspeed 0', 'set cl_freelook 1']
    for name, cvars in a.shot:
        lines += ['echo RTC_SHOT_BEGIN ' + name]
        lines += [c.strip() for c in cvars.split(';') if c.strip()]
        if a.restart:
            lines += ['vid_restart', 'wait 300']
            if a.view:
                lines += ['setviewpos ' + a.view, 'wait 60']
        lines += ['wait %d' % a.settle]
        base = 'rtc_%s_%s' % (a.tag.replace('-', '_'), name)
        if a.burst > 1:
            for k in range(a.burst):
                lines += ['screenshot_png %s_%02d' % (base, k), 'wait 2']
        else:
            lines += ['screenshot_png ' + base]
        lines += ['wait 5', 'r_gpuTimes 1', 'wait 60', 'r_gpuTimes 0', 'echo RTC_SHOT_END ' + name, 'wait 5']
    lines += ['echo RTC_DONE', 'wait 30', 'quit']
    if a.cfg:
        (home / 'base' / 'autoexec.cfg').write_text(''.join('set %s\n' % c for c in a.cfg), encoding='ascii')
    (home / 'base' / 'rtc.cfg').write_text('\n'.join(lines) + '\n', encoding='ascii')

    cmd = [str(EXE), '+set', 'fs_basepath', str(GAME), '+set', 'fs_homepath', str(home), '+set', 'fs_game', 'base',
           '+set', 'cl_renderer', rel, '+set', 'com_unpackLibraries', '0', '+set', 'net_enabled', '0',
           '+set', 'net_ip', '127.0.0.1', '+set', 's_volume', '0', '+set', 's_musicvolume', '0', '+set', 's_mute', '1',
           '+set', 'logfile', '2', '+set', 'sv_cheats', '1', '+set', 'r_mode', '-1', '+set', 'r_customwidth', '1920',
           '+set', 'r_customheight', '1080', '+set', 'r_fullscreen', '0', '+set', 'r_noborder', '1', '+set', 'vid_xpos', '-4000',
           '+set', 'vid_ypos', '-4000', '+set', 'in_nograb', '1', '+set', 'com_maxfps', '0', '+set', 'r_swapInterval', '0']
    for s in a.set:
        k, _, v = s.partition(' ')
        cmd += ['+set', k, v]
    cmd += ['+devmap', a.map, '+exec', 'rtc.cfg']
    (out / 'command.txt').write_text(subprocess.list2cmdline(cmd), encoding='utf-8')
    t0 = time.time()
    proc = subprocess.Popen(cmd, cwd=str(EXE.parent), creationflags=0x00004000)   # BELOW_NORMAL_PRIORITY_CLASS
    stop = threading.Event()
    th = threading.Thread(target=hide_window, args=(proc.pid, stop), daemon=True)
    th.start()
    log = home / 'base' / 'qconsole.log'
    try:
        while proc.poll() is None and time.time() - t0 < a.timeout:
            time.sleep(1)
    finally:
        stop.set()
        if proc.poll() is None:
            proc.kill()
            print('timeout: client killed')
    text = log.read_text(encoding='latin-1', errors='replace') if log.exists() else ''
    shutil.copy2(log, out / 'qconsole.log') if log.exists() else None
    # shots and per-shot pass times
    report = ['exit %s, wall %.1f s' % (proc.returncode, time.time() - t0)]
    for name, _ in a.shot:
        m = re.search(r'RTC_SHOT_BEGIN %s\b(.*?)RTC_SHOT_END %s\b' % (re.escape(name), re.escape(name)), text, re.S)
        if not m:
            report.append('%s: no shot block' % name)
            continue
        frames = [l for l in m.group(1).splitlines() if 'VKGPU' in l]
        tot, passes = [], {}
        for f in frames:
            mt = re.search(r'VKGPU\s+([\d.]+)', f)
            if mt:
                tot.append(float(mt.group(1)))
            for pn, ms in re.findall(r'Pass ([^:|]+?):\s*([\d.]+)ms', f):
                passes.setdefault(pn.strip(), []).append(float(ms))
        avg = lambda v: sum(v) / len(v) if v else 0.0  # noqa: E731
        report.append('%s: %d frames, gpu frame %.3f ms' % (name, len(frames), avg(tot)))
        for pn, v in sorted(passes.items(), key=lambda kv: -avg(kv[1])):
            report.append('    %-32s %.3f ms' % (pn, sum(v) / max(len(frames), 1)))
    for png in (home / 'base' / 'screenshots').glob('*.png') if (home / 'base' / 'screenshots').exists() else []:
        shutil.copy2(png, out / png.name)
    errs = [l for l in text.splitlines() if re.search(r'(?i)error|warning|r_rt|cortao|VK_ERROR|DEVICE_LOST', l)][:80]
    report += ['', 'log lines:'] + errs
    (out / 'report.txt').write_text('\n'.join(report) + '\n', encoding='utf-8')
    print('\n'.join(report))
    print('out:', out)


if __name__ == '__main__':
    main()
