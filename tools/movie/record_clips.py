"""Record demos as movie clips with the movie cgame (cg_movie 1): one game launch per take, the video written by the
engine's ffmpeg capture (cl_video*), an optional name card laid over afterwards.

    python tools/movie/record_clips.py                    every demo in the clips folder not yet recorded
    python tools/movie/record_clips.py f0006 f0045        demos whose names start with these
    python tools/movie/record_clips.py --redo f0006       record again even if the video exists
    python tools/movie/record_clips.py --size 1920x1080 --killcam off --out D:/clips

Folders (all options; see tools/movie/README.md):
    --gamedata   the game folder (fs_basepath; default $XENJK_GAMEDATA or the one tools/xenjk_paths.py finds)
    --home       the movie home (fs_homepath; default <gamedata>/movie): base/movie.cfg, base/movie_models.txt,
                 the optional shooters.tsv / victims.tsv / recorder.json. Start from tools/movie/example_home.
    --clips      the demos (default <gamedata>/base/demos/good_clips)
    --exe        the client (default <gamedata>/bin64/xenjk.x86_64.exe)
    --out        the videos (default <home>/videos)

The game runs with the movie home as fs_homepath, so the normal base/openjk.cfg is read and never written.

Each demo can come out twice: <demo>.mp4 as played and "<demo> killcam.mp4", where each kill by the viewed player gets
a slow-motion close shot of the victim (a projectile is ridden from the shooter first). A demo cannot look ahead, so a
small first pass (cg_movieKillLog) logs the kills and the victims; a demo with no kill by the viewed player gets a
"<demo> killcam.none" note instead.

Models: base/movie_models.txt is the pool that stock or missing player models are drawn as (cg_movieModels). Two
optional tables pin people to models, tab separated, "#" comments:
    shooters.tsv   demo-name-prefix  model  card-name  [note]      the demo's own player; card-name goes on the card
    victims.tsv    demo-name-prefix|*  player-name  model          a victim in that demo, or a name anywhere ("*")

recorder.json (optional) overrides the render, sound and card settings in DEFAULTS below.
The name card needs Pillow and ffmpeg/ffprobe on PATH; --no-card leaves it off.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

DEFAULTS = {
    # renderer settings read at start-up (latched), so they go on the command line
    'latched': {'r_ext_multisample': '8', 'r_g2SampleShading': '1', 'r_ext_texture_filter_anisotropic': '1',
                'r_ext_max_anisotropy': '16', 'r_ssao_halfRes': '0', 'r_ssao_samples': '16', 'r_cloth': '1',
                'r_clothProfile': '1', 'r_picmip': '0'},
    # the window on screen stays this small; the frame is drawn and recorded at --size (r_renderScale 3)
    'window': [1280, 720],
    # effects and voices mixed into the file at this level, speakers silent (at 0 the mix runs at full level and clips)
    's_volume': '0.2',
    'timeout_s': 900,
    'min_free_gb': 5,
    'killcam_suffix': ' killcam',
    'card': {
        'label': 'FRAG BY',
        'color': [240, 186, 72],
        'box': [8, 10, 14, 150],
        'font': 'C:/Windows/Fonts/bahnschrift.ttf',   # any TrueType font; variable fonts take the weights below
        'label_weight': 'SemiBold',
        'name_weight': 'Bold',
        'cap': 0.038,                                 # cap height, a part of the frame height
        'left': 0.035,                                # box left edge, a part of the frame width
        'bottom': 0.909,                              # box bottom edge, a part of the frame height
        'fade_in': [0.4, 0.4],                        # start and length, seconds
        # re-encode after the card goes on: like the game's capture (cl_videoCodec hevc, cl_videoQuality 18 on NVENC)
        'encode': ['-c:v', 'hevc_nvenc', '-preset', 'p6', '-tune', 'hq', '-rc', 'vbr', '-cq', '18', '-b:v', '0',
                   '-tag:v', 'hvc1'],
    },
}
HIDE_POS = (0, 12000)   # below every monitor


def settings(home):
    s = json.loads(json.dumps(DEFAULTS))
    f = home / 'recorder.json'
    if f.exists():
        user = json.loads(f.read_text(encoding='utf-8'))
        for k, v in user.items():
            if isinstance(v, dict) and isinstance(s.get(k), dict):
                s[k].update(v)
            else:
                s[k] = v
    return s


def hide_windows(pid, fg):
    """The game's windows moved below the desktop without activating them, and the foreground given back: a
    recording runs out of sight (SDL places its window itself, so this repeats while the game runs)."""
    import ctypes
    from ctypes import wintypes
    u = ctypes.windll.user32
    u.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def each(hwnd, _):
        owner = wintypes.DWORD()
        u.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid and u.IsWindowVisible(hwnd):
            r = wintypes.RECT()
            u.GetWindowRect(hwnd, ctypes.byref(r))
            if r.top < HIDE_POS[1] // 2:
                u.SetWindowPos(hwnd, None, HIDE_POS[0], HIDE_POS[1], 0, 0, 0x0001 | 0x0004 | 0x0010)
        return True

    u.EnumWindows(each, 0)
    if fg and u.GetForegroundWindow() != fg:
        owner = wintypes.DWORD()
        u.GetWindowThreadProcessId(u.GetForegroundWindow(), ctypes.byref(owner))
        if owner.value == pid:
            u.SetForegroundWindow(fg)


def foreground():
    if os.name != 'nt':
        return None
    import ctypes
    return ctypes.windll.user32.GetForegroundWindow()


def read_tsv(path):
    if not path.exists():
        return []
    return [l.split('\t') for l in path.read_text(encoding='utf-8').splitlines() if l.strip() and not l.startswith('#')]


def shooter(home, src):
    """(model, card name) shooters.tsv gives this demo's own player, each None when not given."""
    for f in read_tsv(home / 'shooters.tsv'):
        if src.name.startswith(f[0]):
            model = f[1].strip() if len(f) > 1 else ''
            name = f[2].strip() if len(f) > 2 else ''
            return model or None, name or None
    return None, None


def same_name(a, b):
    """Names equal ignoring case; demo archives often cut names at 24 characters, so a 24-character one matches as a
    prefix."""
    a, b = a.strip().lower(), b.strip().lower()
    return a == b or (len(b) >= 24 and a.startswith(b)) or (len(a) >= 24 and b.startswith(a))


def victim_pins(home, src, text):
    """'#N = model' for each victim of the viewed player in a log pass (cg_movieKillLog's "movie victim: N name"),
    from victims.tsv: a row for this demo first, then the '*' rows."""
    rows = read_tsv(home / 'victims.tsv')
    pins = {}
    for n, name in re.findall(r'movie victim: (\d+) ([^\r\n]*)', text):
        for scope in ('clip', '*'):
            hit = [r for r in rows if len(r) > 2 and (src.name.startswith(r[0]) if scope == 'clip' else r[0] == '*')
                   and same_name(name, r[1])]
            if hit:
                pins[int(n)] = hit[0][2].strip()
                break
    return ['#%d = %s' % (n, m) for n, m in sorted(pins.items())]


def known_names(home):
    """'name = model' for every '*' row of victims.tsv, so a known player wears their model in any demo."""
    return ['%s = %s' % (r[1].strip(), r[2].strip()) for r in read_tsv(home / 'victims.tsv')
            if len(r) > 2 and r[0] == '*' and '=' not in r[1]]


def kills(text):
    """cg_movieKills from a log pass: time:victim:air per kill by the viewed player, plus :missile:fired when a
    projectile hit that victim within 100 ms (the kill cam rides it); whole entries, at most 255 characters."""
    hits = [tuple(map(int, m)) for m in re.findall(r'movie hit: (\d+) (\d+) (\d+) (-?\d+)', text)]
    out = []
    for m in re.findall(r'movie kill: (\d+) (\d+) (\d+) (\d+) (\d)', text):
        tm, v, _att, _mod, air = map(int, m)
        e = '%d:%d:%d' % (tm, v, air)
        h = [x for x in hits if x[1] == v and abs(x[0] - tm) <= 100]
        if h:
            e += ':%d:%d' % (h[-1][2], h[-1][3])
        if len(' '.join(out + [e])) > 255:
            break
        out.append(e)
    return ' '.join(out)


class Recorder:
    def __init__(self, a):
        self.a = a
        self.home = a.home
        self.base = a.home / 'base'
        self.s = settings(a.home)

    def play(self, src, short, size, cfg_lines, pins=()):
        """One launch of the demo with cfg_lines run after movie.cfg, recorded at size: (error or None, video, log)."""
        a, base, s = self.a, self.base, self.s
        w, h = size.split('x')
        model, _ = shooter(self.home, src)
        fixed = (['@pov = %s' % model] if model else []) + list(pins) + known_names(self.home)
        if fixed:   # the pool plus this demo's own people: "@pov" (the demo's player), "#N" (client N), "name"
            pool = base / 'movie_models.txt'
            (base / 'clip_models.txt').write_text((pool.read_text(encoding='utf-8') if pool.exists() else '')
                                                  + '\n' + ''.join(l + '\n' for l in fixed), encoding='utf-8')
            cfg_lines = ['set cg_movieModels "clip_models.txt"'] + list(cfg_lines)
        link = base / 'demos' / (short + src.suffix)
        link.unlink(missing_ok=True)
        try:
            os.link(src, link)                    # demo names may hold spaces and quotes the console cannot pass
        except OSError:
            shutil.copy2(src, link)
        vid = base / 'videos' / (short + '.mp4')
        vid.unlink(missing_ok=True)
        # s_mute after openjk.cfg too, so the speakers stay silent whatever that sets
        (base / 'rec.cfg').write_text('exec movie.cfg\nset s_mute 1\nset s_musicvolume 0\n%swait 30\ndemo %s\nvideo %s\n'
                                      % (''.join(l + '\n' for l in cfg_lines), short, short), encoding='utf-8')
        (base / 'openjk.cfg').unlink(missing_ok=True)   # read <gamedata>/base/openjk.cfg, not a copy left here
        log = base / 'qconsole.log'
        log.unlink(missing_ok=True)
        crashes = set(a.exe.parent.glob('crashlog-*.txt'))
        args = [str(a.exe), '+set', 'fs_basepath', str(a.gamedata), '+set', 'fs_homepath', str(self.home),
                '+set', 'fs_game', 'base', '+set', 'logfile', '2', '+set', 'cl_renderer', 'rd-vulkan',
                '+set', 'net_enabled', '0', '+set', 'r_fullscreen', '0', '+set', 'r_mode', '-1',
                '+set', 'r_customwidth', str(s['window'][0]), '+set', 'r_customheight', str(s['window'][1]),
                '+set', 'r_renderScale', '3', '+set', 'r_renderWidth', w, '+set', 'r_renderHeight', h,
                '+set', 'in_mouse', '0', '+set', 'in_nograb', '1',
                '+set', 's_volume', str(s['s_volume']), '+set', 's_mute', '1', '+set', 's_musicvolume', '0'] \
            + sum([['+set', k, str(v)] for k, v in s['latched'].items()], []) + ['+exec', 'rec.cfg']
        t = time.time()
        fg = foreground()
        si = None
        if hasattr(subprocess, 'STARTUPINFO') and not a.show:
            si = subprocess.STARTUPINFO()
            si.dwFlags |= subprocess.STARTF_USESHOWWINDOW
            si.wShowWindow = 4   # SW_SHOWNOACTIVATE: never takes the focus
        proc = subprocess.Popen(args, cwd=str(a.exe.parent), startupinfo=si)
        res = 'timed out'
        while time.time() - t < s['timeout_s'] and proc.poll() is None:
            if os.name == 'nt' and not a.show:
                hide_windows(proc.pid, fg)
            time.sleep(0.5)
            if set(a.exe.parent.glob('crashlog-*.txt')) - crashes:
                res = 'the game crashed (see crashlog-*.txt beside the exe)'
                break
            if log.exists() and re.search(r'Wrote (\d+) frames to videos/%s\.' % short,
                                          log.read_text(encoding='utf-8', errors='replace')):
                time.sleep(2)
                res = None
                break
        proc.kill()
        proc.wait()
        text = log.read_text(encoding='utf-8', errors='replace') if log.exists() else ''
        link.unlink(missing_ok=True)
        if res is None and not vid.exists():
            res = 'no video written'
        return res, vid, text

    def name_card(self, w, h, name):
        """A dark rounded box with a coloured bar at the lower left: the small label over the name; an RGBA image the
        size of the frame."""
        from PIL import Image, ImageDraw, ImageFont
        c = self.s['card']
        color = tuple(c['color'])

        def font(px, weight):
            f = ImageFont.truetype(c['font'], max(8, int(px)))
            try:
                f.set_variation_by_name(weight)
            except Exception:
                pass
            return f
        card = Image.new('RGBA', (w, h), (0, 0, 0, 0))
        cap = h * c['cap']
        small, big = font(cap * 0.42 / 0.72, c['label_weight']), font(cap * 1.05 / 0.72, c['name_weight'])
        d = ImageDraw.Draw(card)
        track = cap * 0.12
        label = c['label']
        tw = max(d.textlength(name, font=big), sum(d.textlength(ch, font=small) + track for ch in label) - track)
        pad, bar, gap = cap * 0.55, max(3, h // 270), cap * 0.42
        x0, y1 = w * c['left'], h * c['bottom']
        y0 = y1 - 2 * pad - cap * 0.42 - gap - cap * 1.05
        d.rounded_rectangle((x0, y0, x0 + bar + 2 * pad + tw, y1), radius=cap * 0.18, fill=tuple(c['box']))
        d.rectangle((x0, y0, x0 + bar, y1), fill=color + (255,))
        x, y = x0 + bar + pad, y0 + pad + cap * 0.42
        for ch in label:
            d.text((x, y), ch, font=small, fill=color + (255,), anchor='ls')
            x += d.textlength(ch, font=small) + track
        d.text((x0 + bar + pad, y1 - pad), name, font=big, fill=(255, 255, 255, 245), anchor='ls')
        return card

    def label_video(self, vid, name):
        """The name card laid over vid (fading in), re-encoded, sound copied; vid replaced. None, or why not."""
        try:
            import PIL  # noqa: F401
        except ImportError:
            return 'no card (Python has no PIL: pip install pillow)'
        if not shutil.which('ffmpeg') or not shutil.which('ffprobe'):
            return 'no card (ffmpeg/ffprobe not on PATH)'
        probe = subprocess.run(['ffprobe', '-v', 'error', '-select_streams', 'v:0', '-show_entries',
                                'stream=width,height', '-of', 'csv=p=0', str(vid)], capture_output=True, text=True)
        try:
            w, h = map(int, probe.stdout.strip().split(',')[:2])
        except ValueError:
            return 'no card (ffprobe could not read the video)'
        png, tmp = vid.with_suffix('.card.png'), vid.with_suffix('.card.mp4')
        self.name_card(w, h, name).save(png)
        st, ln = self.s['card']['fade_in']
        r = subprocess.run(['ffmpeg', '-v', 'error', '-y', '-i', str(vid), '-loop', '1', '-i', str(png),
                            '-filter_complex', '[1]format=rgba,fade=in:st=%g:d=%g:alpha=1[c];'
                            '[0][c]overlay=0:0:shortest=1,format=yuv420p' % (st, ln)]
                           + list(self.s['card']['encode']) + ['-c:a', 'copy', '-movflags', '+faststart', str(tmp)],
                           capture_output=True, text=True)
        png.unlink(missing_ok=True)
        if r.returncode or not tmp.exists():
            tmp.unlink(missing_ok=True)
            return 'no card (ffmpeg: %s)' % (r.stderr.strip().splitlines() or ['failed'])[-1]
        os.replace(tmp, vid)
        return None

    def run(self):
        a, s = self.a, self.s
        kc_suffix = s['killcam_suffix']

        def done(p, suffix):
            return (a.out / (p.stem + suffix + '.mp4')).exists() or (a.out / (p.stem + suffix + '.none')).exists()

        if not (self.base / 'movie.cfg').exists():
            sys.exit('no %s: copy tools/movie/example_home there first (see tools/movie/README.md)'
                     % (self.base / 'movie.cfg'))
        if not a.exe.exists():
            sys.exit('no client at %s (--exe)' % a.exe)
        clips = sorted(p for p in a.clips_dir.glob('*.dm_2[56]'))
        if a.clips:
            clips = [p for p in clips if any(p.name.startswith(c) for c in a.clips)]
        a.out.mkdir(parents=True, exist_ok=True)
        (self.base / 'demos').mkdir(parents=True, exist_ok=True)
        want_plain = a.killcam in ('both', 'off')
        want_kc = a.killcam in ('both', 'on')
        todo = [p for p in clips if a.redo or (want_plain and not done(p, '')) or (want_kc and not done(p, kc_suffix))]
        print('%d demos in %s, %d to record -> %s' % (len(clips), a.clips_dir, len(todo), a.out))
        for i, src in enumerate(todo):
            for d in (self.base, a.out):
                free = shutil.disk_usage(d).free / 2**30
                if free < s['min_free_gb']:
                    sys.exit('stopped: only %.1f GB free on %s' % (free, Path(d).anchor))
            short = 'clip%04d' % i
            t = time.time()
            notes = []
            card = None if a.no_card else shooter(self.home, src)[1]
            do_plain = want_plain and (a.redo or not done(src, ''))
            do_kc = want_kc and (a.redo or not done(src, kc_suffix))
            # a small log pass first: the kills (for the kill cam) and who the victims are (their models in both takes)
            lres, vid, text = self.play(src, short, '640x360',
                                        ['set cg_movieKillLog 1', 'set cg_movieKillCam 0', 'set cg_movieKills ""'])
            vid.unlink(missing_ok=True)
            pins = victim_pins(self.home, src, text) if lres is None else []
            if pins:
                notes.append('victims ' + ', '.join(p.split(' = ')[1] for p in pins))
            takes = []
            if do_plain:
                takes.append(('', 'plain', ['set cg_movieKillCam 0', 'set cg_movieKills ""']))
            if do_kc:
                k = kills(text) if lres is None else ''
                if lres is not None:
                    notes.append('kill cam FAILED finding the kills, ' + lres)
                elif not k:
                    (a.out / (src.stem + kc_suffix + '.none')).write_text('no kill by the viewed player\n',
                                                                         encoding='utf-8')
                    notes.append('no kill for a kill cam')
                else:
                    takes.append((kc_suffix, 'kill cam, %d kill(s)' % len(k.split()),
                                  ['set cg_movieKillCam 1', 'set cg_movieKills "%s"' % k]))
            for suffix, what, lines in takes:
                res, vid, _ = self.play(src, short, a.size, lines, pins)
                if res is not None:
                    notes.append('%s FAILED, %s' % (what, res))
                    continue
                dst = a.out / (src.stem + suffix + '.mp4')
                shutil.move(str(vid), str(dst))
                notes.append(what)
                if card:
                    notes += [x for x in [self.label_video(dst, card)] if x]
            print('[%d/%d] %s: %s, %.0f s' % (i + 1, len(todo), src.stem, '; '.join(notes), time.time() - t),
                  flush=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('clips', nargs='*', help='demo name prefixes (default: all)')
    ap.add_argument('--gamedata', type=Path, help='game folder (fs_basepath)')
    ap.add_argument('--home', type=Path, help='movie home (default <gamedata>/movie)')
    ap.add_argument('--clips-dir', type=Path, help='the demos (default <gamedata>/base/demos/good_clips)')
    ap.add_argument('--exe', type=Path, help='the client (default <gamedata>/bin64/xenjk.x86_64.exe)')
    ap.add_argument('--out', type=Path, help='folder for the videos (default <home>/videos)')
    ap.add_argument('--size', default='3840x2160')
    ap.add_argument('--redo', action='store_true')
    ap.add_argument('--killcam', choices=('both', 'on', 'off'), default='both')
    ap.add_argument('--no-card', action='store_true', help='no name card')
    ap.add_argument('--show', action='store_true', help='keep the game window on screen (default: moved off-screen)')
    a = ap.parse_args()
    if a.gamedata is None:
        env = os.environ.get('XENJK_GAMEDATA')
        if env:
            a.gamedata = Path(env)
        else:
            try:
                import xenjk_paths
                a.gamedata = Path(xenjk_paths.gamedata())
            except Exception:
                sys.exit('no game folder: pass --gamedata or set XENJK_GAMEDATA')
    a.home = (a.home or a.gamedata / 'movie').resolve()
    a.clips_dir = a.clips_dir or a.gamedata / 'base' / 'demos' / 'good_clips'
    a.exe = a.exe or a.gamedata / 'bin64' / 'xenjk.x86_64.exe'
    a.out = a.out or a.home / 'videos'
    Recorder(a).run()


if __name__ == '__main__':
    main()
