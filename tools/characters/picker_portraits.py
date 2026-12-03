"""The character picker's stage stills: cooker and scripted checks (docs/character-loading-plan.md, 5.3).

    python -I tools/characters/picker_portraits.py cook --out DIR [--batch 20] [--from 0] [--count N] [--res 3840x2160]
    python -I tools/characters/picker_portraits.py time --out DIR --variants 3,17,40
    python -I tools/characters/picker_portraits.py pop --out DIR --home DIR --variants 3,17,40
    python -I tools/characters/picker_portraits.py browse --out DIR --home DIR --variants 3,17,40,...
    python -I tools/characters/picker_portraits.py change --out DIR --home DIR --variant 17
    python -I tools/characters/picker_portraits.py stage --out DIR      # copy the built modules for a run

Every run launches the installed 64-bit client (GameData\\bin64\\xenjk.x86_64.exe, reached through the main
checkout's game_directory junction) hidden and muted, on localhost with networking off, from a private home under
--out. The renderer is the one named by --renderer (a frozen copy of a build: cl_renderer points at it relative to
bin64); the UI module (--ui) is copied into the home's base folder, where the engine looks first. Nothing is written
into the installed game. Wrap the call in the shared game lock when other sessions run clients:

    python -I .codex-research/anime-batch-20261030/scripts/game_lock.py python -I tools/characters/picker_portraits.py ...

The cook walks the stage (the player screen, --open) through every outfit with ui_portraitCook: each outfit's live model is held
at its idle's first frame until its textures are sharp, then the renderer takes the still (rd-vulkan tr_portrait.cpp).
It runs in batches (one client per --batch outfits: nothing frees a model mid-session), skips stills that are still
valid, and leaves the stills in <home>/base/cache/portraits/. The game's own cache is <its home>/base/cache/portraits/:
copy the files there to install them.

Steps are driven through numbered cfg files the client runs in a loop (s1.cfg, s2.cfg, ...): each sets the next.
"""
import argparse, hashlib, json, os, re, shutil, subprocess, sys, time, zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
sys.path.insert(0, str(REPO / 'tools'))
import renderer_bench as rb   # noqa: E402  (hide_client_windows)


def main_checkout():
    p = REPO
    if p.parent.name == 'worktrees' and p.parent.parent.name == '.claude':
        return p.parents[2]
    return p


MAIN = main_checkout()
GD = Path(os.environ.get('XENJK_GAMEDATA', str(MAIN / 'game_directory' / 'Jedi Academy' / 'GameData')))
EXE = GD / 'bin64' / 'xenjk.x86_64.exe'
BUILD = REPO / 'build' / 'x64' / 'Release'


def sha(p):
    h = hashlib.sha256()
    with open(p, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''):
            h.update(b)
    return h.hexdigest()


def relpath_from_bin64(target):
    """cl_renderer value reaching target (without _x86_64.dll) from bin64, through the junction path."""
    rel = os.path.relpath(str(target), str(EXE.parent))
    return rel.replace('\\', '/')


LIVE = []  # clients started: main() closes any a failure left running


class Client:
    """One hidden, muted client from a private home, driven by numbered step cfgs."""

    def __init__(self, run_dir, renderer, ui, res=(3840, 2160), sets=None, packs=(), cfg=None, plus=()):
        self.run = Path(run_dir).resolve()
        self.home = self.run / 'home'
        self.base = self.home / 'base'
        self.base.mkdir(parents=True, exist_ok=True)
        self.log = self.base / 'qconsole.log'
        self.renderer = Path(renderer)
        self.ui = Path(ui) if ui else None
        self.res = res
        self.sets = dict(sets or {})
        self.packs = list(packs)
        self.cfg = Path(cfg) if cfg else None   # the owner's archive (openjk.cfg): the stage looks as it does for them
        self.plus = list(plus)                  # +set pairs of the owner's launcher
        self.step_no = 0
        self.proc = None
        self.read_pos = 0

    def start(self, timeout=180):
        for p in self.base.glob('s*.cfg'):
            p.unlink()
        if self.log.exists():
            self.log.unlink()
        if self.ui:
            shutil.copy2(self.ui, self.base / 'uix86_64.dll')
        for p in self.packs:
            shutil.copy2(p, self.base / Path(p).name)
        if self.cfg:
            shutil.copy2(self.cfg, self.base / 'openjk.cfg')
        sets = {
            'r_mode': '-1', 'r_customwidth': str(self.res[0]), 'r_customheight': str(self.res[1]), 'r_fullscreen': '0',
            'r_noborder': '1', 'vid_xpos': '0', 'vid_ypos': '0', 'com_maxfps': '125', 'com_maxfpsUnfocused': '0',
            'r_swapInterval': '0', 's_volume': '0', 's_musicvolume': '0', 's_mute': '1', 'cl_motd': '0',
            'in_nograb': '1', 'in_mouse': '0', 'con_notifytime': '0', 'ui_portraitLog': '1', 'r_portrait': '2',
        }
        sets.update(self.sets)
        # a launcher's +sets: on the command line while few; past 8 into autoexec.cfg (run before the renderer starts),
        # since the engine keeps only 32 command-line commands and drops the rest (the loop that drives the steps)
        self.cmdline_plus = self.plus if len(self.plus) <= 8 else []
        if not self.cmdline_plus:
            sets.update(dict(self.plus))
        (self.base / 'autoexec.cfg').write_text(''.join('seta %s "%s"\n' % kv for kv in sets.items()), encoding='utf-8')
        (self.base / 's1.cfg').write_text('echo HSTEP 0\nset step "exec s2.cfg"\n', encoding='utf-8')
        cmd = [str(EXE), '+set', 'fs_basepath', str(GD), '+set', 'fs_homepath', str(self.home), '+set', 'fs_game', 'base',
               '+set', 'cl_renderer', relpath_from_bin64(self.renderer.with_name(self.renderer.name.replace('_x86_64.dll', ''))),
               '+set', 'net_enabled', '0', '+set', 'net_ip', '127.0.0.1', '+set', 'logfile', '2', '+set', 'developer', '0',
               '+set', 's_volume', '0', '+set', 's_musicvolume', '0', '+set', 's_mute', '1', '+set', 'com_unfocused', '0',
               *[a for k, v in self.cmdline_plus for a in ('+set', k, v)],
               '+set', 'step', 'exec s1.cfg', '+set', 'loop', 'vstr step; wait 20; vstr loop', '+vstr', 'loop']
        self.fg = rb.foreground_window()
        LIVE.append(self)
        self.t0 = time.time()
        self.proc = subprocess.Popen(cmd, cwd=str(EXE.parent))
        self.step_no = 1
        self.wait_for(r'HSTEP 0\b', timeout)

    def text(self):
        try:
            return self.log.read_text(encoding='latin-1', errors='replace')
        except OSError:
            return ''

    def pump(self):
        rb.hide_client_windows(self.proc.pid, self.fg)
        if self.proc.poll() is not None:
            raise RuntimeError('client exited %s' % self.proc.returncode)

    def wait_for(self, pattern, timeout=60, since=0):
        rx = re.compile(pattern)
        end = time.time() + timeout
        while time.time() < end:
            self.pump()
            t = self.text()
            m = rx.search(t, since)
            if m:
                return m, t
            time.sleep(0.05)
        raise TimeoutError('no %r in %d s' % (pattern, timeout))

    def step(self, *cmds, timeout=120):
        """Runs the commands once; returns the log offset where the step began."""
        n = self.step_no
        since = len(self.text())
        body = '\n'.join(cmds) + '\necho HSTEP %d\nset step "exec s%d.cfg"\n' % (n, n + 2)
        (self.base / ('s%d.cfg' % (n + 1))).write_text(body, encoding='utf-8')
        self.step_no += 1
        self.wait_for(r'HSTEP %d\b' % n, timeout, since)
        return since

    def sleep(self, sec):
        end = time.time() + sec
        while time.time() < end:
            self.pump()
            time.sleep(0.05)

    def shot(self, name, timeout=30):
        p = self.base / 'screenshots' / (name + '.png')
        if p.exists():
            p.unlink()
        self.step('screenshot_png %s' % name)
        from PIL import Image
        end = time.time() + timeout
        last = -1
        while time.time() < end:
            self.pump()
            size = p.stat().st_size if p.exists() else 0
            if size > 0 and size == last:   # unchanged for a poll: the writer is done if it reads whole
                try:
                    with Image.open(p) as im:
                        im.load()
                    return p
                except OSError:
                    pass
            last = size
            time.sleep(0.25)
        raise TimeoutError('screenshot %s' % name)

    def quit(self):
        if self.proc and self.proc.poll() is None:
            try:
                (self.base / ('s%d.cfg' % (self.step_no + 1))).write_text('quit\n', encoding='utf-8')
                self.proc.wait(30)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait(10)
        return time.time() - self.t0


OWNER_CFG = GD / 'base' / 'openjk.cfg'


def client(args, run_dir, sets=None, packs=()):
    renderer, ui = modules(args)
    res = tuple(int(x) for x in args.res.split('x'))
    plus = [tuple(x.split('=', 1)) for x in args.plus] if args.plus else []
    return Client(run_dir, renderer, ui, res, sets, packs, cfg=None if args.no_owner_cfg else OWNER_CFG, plus=plus)


def open_stage(c, args):
    """Opens the stage the stills are for (the player screen by default) and waits for its first frames."""
    c.step(args.open)
    c.sleep(2.0)


def modules(args):
    r = Path(args.renderer) if args.renderer else BUILD / 'rd-vulkan_x86_64.dll'
    u = Path(args.ui) if args.ui else BUILD / 'uix86_64.dll'
    return r, u


def cmd_stage(args):
    """Freezes the built modules for runs: <out>/rd-vulkan_x86_64.dll, uix86_64.dll and their hashes."""
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    rec = {}
    for n in ('rd-vulkan_x86_64.dll', 'uix86_64.dll'):
        shutil.copy2(BUILD / n, out / n)
        rec[n] = sha(out / n)
    rec['source'] = subprocess.run(['git', '-C', str(REPO), 'rev-parse', 'HEAD'], capture_output=True, text=True).stdout.strip()
    rec['dirty'] = bool(subprocess.run(['git', '-C', str(REPO), 'status', '--porcelain', 'codemp'], capture_output=True, text=True).stdout.strip())
    (out / 'modules.json').write_text(json.dumps(rec, indent=1), encoding='utf-8')
    print(json.dumps(rec, indent=1))


def owner_playing():
    """A game client the owner started: one without a private home (+set fs_homepath), as every research client has."""
    ps = ("Get-CimInstance Win32_Process -Filter \"Name like 'xenjk%'\" | "
          "ForEach-Object { if ($_.CommandLine -notmatch 'fs_homepath') { $_.ProcessId } }")
    out = subprocess.run(['powershell', '-NoProfile', '-Command', ps], capture_output=True, text=True).stdout
    return [int(x) for x in out.split() if x.isdigit()]


def wait_owner_idle():
    """The cook runs only while the owner is not playing: it waits between batches."""
    shown = False
    while True:
        pids = owner_playing()
        if not pids:
            return
        if not shown:
            print('the owner is playing (pid %s): waiting' % ','.join(map(str, pids)), flush=True)
            shown = True
        time.sleep(60)


def parse_cook(text):
    rows = re.findall(r'PORTRAIT_COOK (\d+)/(\d+) (\S+) (\S+) (\d+)', text)
    total = re.search(r'PORTRAIT_COOK total (\d+)', text)
    return [dict(index=int(a), total=int(b), model=c, outcome=d, ms=int(e)) for a, b, c, d, e in rows], (int(total.group(1)) if total else None)


def cmd_cook(args):
    renderer, ui = modules(args)
    out = Path(args.out).resolve()
    home_run = out / 'cook'
    res = tuple(int(x) for x in args.res.split('x'))
    start, total = args.start, None
    results = []
    t_all = time.time()
    batch_no = 0
    while total is None or start < min(total, args.start + args.count if args.count else total):
        n = args.batch if not args.count else min(args.batch, args.start + args.count - start)
        wait_owner_idle()
        c = client(args, home_run, {'ui_portraitCook': '3' if args.verify else '2',
                   'ui_portraitCookFrom': str(start), 'ui_portraitCookCount': str(n)})
        t0 = time.time()
        c.start()
        log_from = c.step(args.open)
        try:
            m, text = c.wait_for(r'PORTRAIT_COOK done[^\n]*', timeout=60 + n * 45, since=log_from)
            c.sleep(1.0)	# the last still is written two frames on
        except (TimeoutError, RuntimeError) as e:
            print('batch at %d: %s' % (start, e))
        text = c.text()
        secs = c.quit()
        rows, total_seen = parse_cook(text[log_from:])
        total = total_seen if total_seen is not None else total
        (out / ('cook_batch%02d.log' % batch_no)).write_text(text, encoding='latin-1')
        batch_no += 1
        for r in rows:
            print('%3d/%d %-40s %-8s %6d ms' % (r['index'], r['total'], r['model'], r['outcome'], r['ms']), flush=True)
        results += rows
        done = max((r['index'] for r in rows), default=start - 1) + 1
        print('batch %d..%d: %d outfits in %.0f s (client %.0f s)' % (start, done, len(rows), time.time() - t0, secs))
        if done <= start:
            print('no progress at %d: stopping' % start)
            break
        start = done
        if total is None:
            break
    cache = home_run / 'home' / 'base' / 'cache' / 'portraits'
    pngs = sorted(cache.glob('*.png')) if cache.exists() else []
    sizes = [p.stat().st_size for p in pngs]
    summary = {
        'outfits': len(results), 'total': total, 'seconds': round(time.time() - t_all, 1),
        'outcomes': {k: sum(1 for r in results if r['outcome'] == k) for k in sorted({r['outcome'] for r in results})},
        'stills': len(pngs), 'bytes': sum(sizes), 'kb_mean': round(sum(sizes) / len(sizes) / 1024, 1) if sizes else 0,
        'kb_min': round(min(sizes) / 1024, 1) if sizes else 0, 'kb_max': round(max(sizes) / 1024, 1) if sizes else 0,
        'cache': str(cache), 'renderer': sha(renderer), 'ui': sha(ui), 'res': args.res,
    }
    (out / 'cook.json').write_text(json.dumps({'summary': summary, 'rows': results}, indent=1), encoding='utf-8')
    print(json.dumps(summary, indent=1))


def picker_lines(text, since=0):
    return re.findall(r'PICKER_T (\w+) (\d+) ([^\n]*)', text[since:])


def cmd_time(args):
    """Select → live → sharp per outfit (first visit, then a revisit), stills off: today's gap."""
    renderer, ui = modules(args)
    out = Path(args.out).resolve()
    res = tuple(int(x) for x in args.res.split('x'))
    c = client(args, out / 'time', {'r_portrait': '0' if not args.stills else '2'})
    c.start()
    open_stage(c, args)
    c.sleep(1.0)
    rows = []
    for rnd in ('first', 'again'):
        for v in [int(x) for x in args.variants.split(',')]:
            since = c.step('ui_pickerselect %d' % v)
            try:
                c.wait_for(r'PICKER_T (sharp|done) %d ' % v, 40, since)
            except TimeoutError:
                pass
            c.sleep(1.0)
            ev = {k: int(rest.split()[0]) for k, vv, rest in picker_lines(c.text(), since) if int(vv) == v and k in ('live', 'sharp')}
            rows.append(dict(round=rnd, variant=v, **ev))
            print(rnd, v, ev)
            # elsewhere for a moment so the revisit is a new selection
            c.step('ui_pickerselect %d' % (0 if v else 1))
            c.sleep(0.8)
    c.quit()
    (out / 'time.json').write_text(json.dumps(rows, indent=1), encoding='utf-8')


def read_dep(path):
    d = {}
    for ln in Path(path).read_text(encoding='latin-1').splitlines():
        k, _, v = ln.partition(' ')
        if k in ('size', 'crop'):
            d[k] = [int(x) for x in v.split()]
    return d


STAGES = {  # the stage item's rect (640x480) per menu: the grab is its pixels, inset 1 (ui_picker.c Picker_ViewPixels)
    'player': (0, 0, 330, 480),        # tools/ui/make_xen_player_menu.py: owner('stage', 401, '0 0 330 480')
    'picker': (190, 36, 260, 364),     # tools/characters/xen_character.menu
}


def still_box(res, stage, dep):
    """Where the still's crop lands on the screen, in pixels (x, y, w, h), as the UI draws it."""
    xs, ys = res[0] / 640.0, res[1] / 480.0
    sx, sy, sw, sh = STAGES[stage]
    gx, gy, gw, gh = int((sx + 1) * xs), int((sy + 1) * ys), int((sw - 2) * xs), int((sh - 2) * ys)
    cx, cy, cw, ch, grw, grh = dep['crop']
    kx, ky = gw / grw, gh / grh
    return (gx + cx * kx, gy + cy * ky, cw * kx, ch * ky)


def compare(a, b, still_png, box):
    """Screen diff inside the still's coverage (alpha > 0): at screen resolution and at the still's own."""
    import numpy as np
    from PIL import Image
    x, y, w, h = box
    A = Image.open(a).convert('RGB').crop((round(x), round(y), round(x + w), round(y + h)))
    B = Image.open(b).convert('RGB').crop((round(x), round(y), round(x + w), round(y + h)))
    S = Image.open(still_png)
    alpha = np.asarray(S.split()[3].resize(A.size, Image.BILINEAR)) > 0
    out = {}
    for tag, size in (('screen', A.size), ('still', S.size)):
        a_, b_ = (np.asarray(I.resize(size, Image.BOX) if I.size != size else I, dtype=np.int16) for I in (A, B))
        m = alpha if size == A.size else (np.asarray(S.split()[3]) > 0)
        d = np.abs(a_ - b_).max(axis=2)[m]
        out[tag] = {'mean': round(float(d.mean()), 3), 'p99': int(np.percentile(d, 99)), 'p999': int(np.percentile(d, 99.9)),
                    'max': int(d.max()), 'over16': round(float((d > 16).mean() * 100), 3), 'px': int(m.sum())}
    full = np.abs(np.asarray(A, dtype=np.int16) - np.asarray(B, dtype=np.int16)).max(axis=2) * alpha
    return out, full


def cmd_pop(args):
    """Still over the held live model, then the live model alone, same frame state: the swap's difference."""
    import numpy as np
    from PIL import Image
    renderer, ui = modules(args)
    out = Path(args.out).resolve()
    res = tuple(int(x) for x in args.res.split('x'))
    run = Path(args.home).resolve().parent if args.home else out / 'pop'
    c = client(args, run, {'ui_portraitHoldTest': '1'})
    c.start()
    open_stage(c, args)
    rows = []
    for v in [int(x) for x in args.variants.split(',')]:
        since = c.step('set ui_portraitHide 0', 'ui_pickerselect %d' % v)
        try:
            c.wait_for(r'PICKER_T sharp %d ' % v, 40, since)
        except TimeoutError:
            print(v, 'never sharp')
        c.sleep(1.5)
        text = c.text()[since:]
        sel = [x for x in picker_lines(text, since=0) if x[0] in ('sel', 'find') and int(x[1]) == v]
        name = re.findall(r'portrait: (?:wrote |found )?(cache/portraits/\S+?)(?:\.png)? ', text)
        a = c.shot('pop_%d_still' % v)
        c.step('set ui_portraitHide 1')
        c.sleep(0.5)
        b = c.shot('pop_%d_live' % v)
        cache = c.base / 'cache' / 'portraits'
        # the still on the stage: the one this selection found or wrote (newest .dep of the outfit otherwise)
        stem = Path(name[-1]).name if name else None
        dep = cache / (stem + '.dep') if stem else max(cache.glob('*.dep'), key=lambda p: p.stat().st_mtime)
        box = still_box(res, args.stage, read_dep(dep))
        st, d = compare(a, b, dep.with_suffix('.png'), box)
        st.update(variant=v, lookup=sel, name=dep.stem, box=[round(x) for x in box])
        rows.append(st)
        print(v, st)
        bx = (round(box[0]), round(box[1]), round(box[0] + box[2]), round(box[1] + box[3]))
        A = Image.open(a).convert('RGB').crop(bx)
        B = Image.open(b).convert('RGB').crop(bx)
        D = Image.fromarray(np.clip(d * 8, 0, 255).astype('uint8')).convert('RGB')
        sheet = Image.new('RGB', (A.width * 3, A.height))
        sheet.paste(A, (0, 0)); sheet.paste(B, (A.width, 0)); sheet.paste(D, (A.width * 2, 0))
        sheet.thumbnail((1800, 1000))
        sheet.save(out / ('pop_%d.jpg' % v), quality=90)
    c.step('set ui_portraitHide 0', 'set ui_portraitHoldTest 0')
    c.quit()
    (out / 'pop.json').write_text(json.dumps(rows, indent=1), encoding='utf-8')


def swap_check(c, args, v, res, tag):
    """The selected outfit under the hold test: a shot with its still over the held live model, one of the model alone;
    the diff inside the still's coverage. The outfit must already have a still."""
    since = c.step('set ui_portraitHide 0', 'ui_pickerselect %d' % v)
    try:
        c.wait_for(r'PICKER_T sharp %d ' % v, 60, since)
    except TimeoutError:
        pass
    c.sleep(1.5)
    text = c.text()[since:]
    a = c.shot('%s_%d_still' % (tag, v))
    c.step('set ui_portraitHide 1')
    c.sleep(0.5)
    b = c.shot('%s_%d_live' % (tag, v))
    c.step('set ui_portraitHide 0')
    cache = c.base / 'cache' / 'portraits'
    names = re.findall(r'portrait: (?:wrote |found )?(cache/portraits/\S+?)(?:\.png)? ', text)
    found = [rest for k, vv, rest in picker_lines(text) if k == 'find' and int(vv) == v]
    dep = cache / (Path(names[-1]).name + '.dep') if names else max(cache.glob('*.dep'), key=lambda p: p.stat().st_mtime)
    st, _ = compare(a, b, dep.with_suffix('.png'), still_box(res, args.stage, read_dep(dep)))
    return dict(variant=v, find=found, changed='changed since its still' in text, wrote=bool(re.search(r'portrait: wrote', text)),
                name=dep.stem, diff=st['screen'])


def cmd_ingame(args):
    """Stills taken at the main menu, then found, checked and compared on the player screen in game (a local devmap),
    and one taken in game (--fresh: an outfit with no still yet)."""
    out = Path(args.out).resolve()
    res = tuple(int(x) for x in args.res.split('x'))
    c = client(args, out / ('ingame_' + re.sub(r'\W', '_', args.map)), {'ui_portraitHoldTest': '0'})
    c.start()
    open_stage(c, args)
    variants = [int(x) for x in args.variants.split(',')]
    for v in variants:      # the menu's stills
        since = c.step('ui_pickerselect %d' % v)
        try:
            c.wait_for(r'PICKER_T done %d ' % v, 60, since)
        except TimeoutError:
            print('menu: no done for', v)
        c.sleep(2.5)        # (written on the worker)
    c.step('set ui_portraitHoldTest 1')
    menu = [swap_check(c, args, v, res, 'menu') for v in variants]
    since = c.step('set ui_portraitHoldTest 0', 'devmap %s' % args.map)
    c.wait_for(r'CL_InitCGame', 300, since)
    c.sleep(5.0)
    c.step('set ui_portraitHoldTest 1', args.open_ingame)
    c.sleep(3.0)
    c.shot('ingame_open')
    game = [swap_check(c, args, v, res, 'game') for v in variants]
    fresh = None
    if args.fresh is not None:  # a still taken in game, then its coverage
        since = c.step('set ui_portraitHoldTest 0', 'ui_pickerselect %d' % args.fresh)
        try:
            c.wait_for(r'portrait: wrote (\S+)', 60, since)
        except TimeoutError:
            pass
        c.sleep(1.0)
        text = c.text()[since:]
        m = re.findall(r'portrait: wrote (cache/portraits/\S+)\.png', text)
        fresh = {'variant': args.fresh, 'wrote': m, 'failed': 'failed (render pass)' in text}
        if m:
            import numpy as np
            from PIL import Image
            al = np.asarray(Image.open(c.base / (m[-1] + '.png')))[..., 3]
            fresh.update(alpha0=round(float((al == 0).mean()), 3), alpha255=round(float((al == 255).mean()), 3),
                         partial=round(float(((al > 0) & (al < 255)).mean()), 4))
    c.quit()
    rec = {'map': args.map, 'menu': menu, 'game': game, 'fresh': fresh}
    (out / ('ingame_%s.json' % re.sub(r'\W', '_', args.map))).write_text(json.dumps(rec, indent=1), encoding='utf-8')
    print(json.dumps(rec, indent=1))


def cmd_leak(args):
    """A capture's draws every frame (ui_portraitPrepassTest 1) against normal frames: the menu must hide them all. Two
    normal shots give the frame-to-frame noise (grain, motion) the test shot is held to; at the menu, and in game with
    --map."""
    import numpy as np
    from PIL import Image
    out = Path(args.out).resolve()
    res = tuple(int(x) for x in args.res.split('x'))
    c = client(args, out / 'leak', {'ui_portraitHoldTest': '1'})
    c.start()
    rows = []

    def one(tag):
        v = int(args.variant)
        since = c.step('ui_pickerselect %d' % v)
        try:
            c.wait_for(r'PICKER_T sharp %d ' % v, 60, since)
        except TimeoutError:
            pass
        c.sleep(2.0)
        shots = [c.shot('%s_normal_a' % tag), c.shot('%s_normal_b' % tag)]
        c.step('set ui_portraitPrepassTest 1')
        c.sleep(0.5)
        shots.append(c.shot('%s_test' % tag))
        c.step('set ui_portraitPrepassTest 0')
        A, B, T = (np.asarray(Image.open(p).convert('RGB'), dtype=np.int16) for p in shots)
        xs, ys = res[0] / 640.0, res[1] / 480.0
        sx, sy, sw, sh = STAGES[args.stage]
        box = (slice(int(sy * ys), int((sy + sh) * ys)), slice(int(sx * xs), int((sx + sw) * xs)))
        def st(d):
            d = d[box].max(axis=2)
            return {'mean': round(float(d.mean()), 3), 'p99': int(np.percentile(d, 99)), 'max': int(d.max())}
        r = {'where': tag, 'normal_vs_normal': st(np.abs(A - B)), 'test_vs_normal': st(np.abs(T - A))}
        print(r)
        rows.append(r)

    open_stage(c, args)
    one('menu')
    if args.map:
        since = c.step('devmap %s' % args.map)
        c.wait_for(r'CL_InitCGame', 300, since)
        c.sleep(5.0)
        c.step(args.open_ingame)
        c.sleep(3.0)
        one('game')
    c.quit()
    (out / 'leak.json').write_text(json.dumps(rows, indent=1), encoding='utf-8')


def cmd_fallback(args):
    """Outfits in another configuration than their stills' (other stage cvars, saber, team colour, renderer build): each
    selection shows the closest still at once (find 1, no icon), the held live model under it (shots), then lets it go
    (done: retaken where one can be taken); a second visit finds the outfit's own. --variants v or v:team."""
    out = Path(args.out).resolve()
    c = client(args, Path(args.home).resolve().parent, {'ui_portraitHoldTest': '1'})
    c.start()
    open_stage(c, args)
    rows = []
    for spec in args.variants.split(','):
        v, _, t = spec.partition(':')
        v, t = int(v), int(t or 0)
        since = c.step('set ui_portraitHoldTest 1', 'set ui_portraitHide 0', 'ui_pickerselect %d %d' % (v, t))
        try:
            c.wait_for(r'PICKER_T sharp %d ' % v, 60, since)
        except TimeoutError:
            pass
        c.sleep(1.5)
        a = c.shot('fb_%d_%d_still' % (v, t))
        c.step('set ui_portraitHide 1')
        c.sleep(0.5)
        b = c.shot('fb_%d_%d_live' % (v, t))
        c.step('set ui_portraitHide 0', 'set ui_portraitHoldTest 0')
        try:
            c.wait_for(r'PICKER_T done %d ' % v, 30, since)
        except TimeoutError:
            pass
        text = c.text()[since:]
        lines = picker_lines(text)
        row = dict(variant=v, team=t, find=[r for k, vv, r in lines if k == 'find' and int(vv) == v],
                   done=[r for k, vv, r in lines if k == 'done' and int(vv) == v],
                   found=re.findall(r'portrait: found ([^\n]*)', text), wrote=re.findall(r'portrait: wrote (\S+)', text),
                   shots=[str(a), str(b)])
        # elsewhere, then back: the outfit's own still now (taken where it can be)
        c.step('ui_pickerselect %d' % (0 if v else 1))
        c.sleep(0.8)
        since = c.step('set ui_portraitHoldTest 1', 'ui_pickerselect %d %d' % (v, t))
        c.sleep(1.0)
        text = c.text()[since:]
        row['again'] = re.findall(r'portrait: found ([^\n]*)', text)
        c.step('set ui_portraitHoldTest 0')
        try:
            c.wait_for(r'PICKER_T done %d ' % v, 30, since)
        except TimeoutError:
            pass
        rows.append(row)
        print(row, flush=True)
    c.quit()
    (out / 'fallback.json').write_text(json.dumps(rows, indent=1), encoding='utf-8')


def cmd_browse(args):
    """A fresh client browsing fast: each outfit's still is found on its first painted frame (no dwell, no load)."""
    renderer, ui = modules(args)
    out = Path(args.out).resolve()
    res = tuple(int(x) for x in args.res.split('x'))
    c = client(args, Path(args.home).resolve().parent)
    c.start()
    open_stage(c, args)
    rows = []
    for i, v in enumerate(int(x) for x in args.variants.split(',')):
        since = c.step('ui_pickerselect %d' % v)
        c.sleep(0.15)	# under the 0.5 s dwell: no model is asked for
        lines = picker_lines(c.text(), since)
        found = [rest for k, vv, rest in lines if k == 'find' and int(vv) == v]
        sel = [rest for k, vv, rest in lines if k == 'sel' and int(vv) == v]
        row = dict(variant=v, find=found, sel=sel)
        if i < args.shots:
            row['shot'] = str(c.shot('browse_%d' % v))
        rows.append(row)
        print(row)
    c.quit()
    (out / 'browse.json').write_text(json.dumps(rows, indent=1), encoding='utf-8')


def cmd_change(args):
    """A changed texture (same length, other bytes) in a test pack: the still is found by name, then the loaded model's
    content fails its check and a new still is taken."""
    renderer, ui = modules(args)
    out = Path(args.out).resolve()
    res = tuple(int(x) for x in args.res.split('x'))
    home = Path(args.home).resolve()
    dep = sorted((home / 'base' / 'cache' / 'portraits').glob('*.dep'))
    target = None
    for d in dep:
        lines = d.read_text(encoding='latin-1').splitlines()
        if args.folder and ('/%s/' % args.folder) not in d.read_text(encoding='latin-1'):
            continue
        for ln in lines:
            m = re.match(r'f (\d+) ([0-9a-f]+) (models/players/[^\n]+\.(dds|png|jpg|tga))$', ln)
            if m and int(m.group(1)) > 65536 and m.group(2) != '0':
                target = (d, m.group(3), int(m.group(1)))
                break
        if target:
            break
    if not target:
        raise SystemExit('no hashed texture dependency found')
    d, path, length = target
    print('changing', path, length, 'of', d.name)
    # the original bytes, read through the installed packs (last pack in sort order wins, as the game's search does)
    data = None
    for pk in sorted(GD.joinpath('base').glob('*.pk3'), key=lambda p: p.name.lower(), reverse=True):
        try:
            with zipfile.ZipFile(pk) as z:
                for n in z.namelist():
                    if n.lower() == path.lower():
                        data = bytearray(z.read(n))
                        break
        except zipfile.BadZipFile:
            continue
        if data is not None:
            break
    if data is None or len(data) != length:  # (checked before any change)
        raise SystemExit('could not read %s (%s)' % (path, None if data is None else len(data)))
    hdr = 148 if data[84:88] == b'DX10' else 128
    if args.grow:
        data += b'\0' * 16      # a longer file: the still is refused by name and length, before any load
    else:
        for i in range(hdr, len(data), 997):
            data[i] ^= 0x5A	# same length, every block row changes, the tail mips too
    pack = out / 'zzzz_portrait_change_test.pk3'
    with zipfile.ZipFile(pack, 'w', zipfile.ZIP_STORED) as z:
        z.writestr(path, bytes(data))
    png = d.with_suffix('.png')
    before = sha(png)
    c = client(args, home.parent, packs=[pack])
    c.start()
    open_stage(c, args)
    variant = int(args.variant)
    since = c.step('ui_pickerselect %d' % variant)
    try:
        c.wait_for(r'PICKER_T done %d [^\n]*' % variant, 60, since)
    except TimeoutError:
        pass
    c.sleep(2.0)
    text = c.text()[since:]
    c.quit()
    (home / 'base' / pack.name).unlink(missing_ok=True)
    after = sha(png)
    res_ = {'mode': 'grow' if args.grow else 'same length', 'path': path, 'dep': d.name, 'lines': picker_lines(text),
            'stale_at_find': bool(re.search(r'portrait: \S+ stale', text)), 'changed_msg': 'changed since its still' in text,
            'png_before': before[:16], 'png_after': after[:16], 'retaken': before != after}
    print(json.dumps(res_, indent=1))
    (out / ('change_%s.json' % ('grow' if args.grow else 'same'))).write_text(json.dumps(res_, indent=1), encoding='utf-8')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('what', choices=['cook', 'time', 'pop', 'browse', 'change', 'stage', 'ingame', 'leak', 'fallback'])
    ap.add_argument('--out', required=True)
    ap.add_argument('--home', help='an earlier run home (its home/ folder) holding the stills')
    ap.add_argument('--renderer')
    ap.add_argument('--ui')
    ap.add_argument('--res', default='3840x2160')
    ap.add_argument('--batch', type=int, default=20)
    ap.add_argument('--from', dest='start', type=int, default=0)
    ap.add_argument('--count', type=int, default=0)
    ap.add_argument('--verify', action='store_true', help='cook: load every outfit and check its still, not only names')
    ap.add_argument('--variants', default='0')
    ap.add_argument('--variant', default='0')
    ap.add_argument('--folder')
    ap.add_argument('--grow', action='store_true', help='change: a longer file instead of same-length bytes')
    ap.add_argument('--map', default='', help='ingame / leak: the map a local devmap loads (mp/ffa3, cp_kabuki, ...)')
    ap.add_argument('--open-ingame', default='ui_openmenu ingame_player', help='how the stage opens in game')
    ap.add_argument('--fresh', type=int, help='ingame: an outfit with no still, taken in game')
    ap.add_argument('--shots', type=int, default=3)
    ap.add_argument('--stills', action='store_true', help='time: with stills on')
    ap.add_argument('--open', default='ui_openmenu playerMenu', help='how the stage opens (the player screen by default)')
    ap.add_argument('--stage', default='player', choices=sorted(STAGES), help='which stage rect the stills are drawn in')
    ap.add_argument('--no-owner-cfg', action='store_true', help="not the owner's openjk.cfg (GameData/base) in the run home")
    ap.add_argument('--plus', action='append', help='name=value: a +set of the owner\'s launcher (Play_*.bat), repeatable')
    args = ap.parse_args()
    Path(args.out).mkdir(parents=True, exist_ok=True)
    try:
        {'cook': cmd_cook, 'time': cmd_time, 'pop': cmd_pop, 'browse': cmd_browse, 'change': cmd_change, 'stage': cmd_stage,
         'ingame': cmd_ingame, 'leak': cmd_leak, 'fallback': cmd_fallback}[args.what](args)
    finally:
        for c in LIVE:
            if c.proc and c.proc.poll() is None:
                c.proc.kill()
                c.proc.wait(10)


if __name__ == '__main__':
    main()
