"""In-game check of appended W3 clips (w3_clips.py): the installed 64-bit client, hidden, muted, localhost, private home.

python -I tools/w3chars/clip_run.py <run dir> --packs a.pk3;b.pk3 [--rounds 6] [--map xenjk_showcase]
    [--timeout 900] <model>=<clips.frames>[@name,name...] [...]

Each clip gets its own misc_model_ghoul2 (cgame/cg_miscg2.c: the clip's frame range, looping at 20 fps) in a row on
the showcase studio floor (neutral light), facing the camera, added to the map's own entities in a private copy of
the map, maps/w3clipcheck.bsp (the cgame reads entities through the renderer's BSP, so an external .ent does not
reach it; at most 16 models: MAX_MISC_G2_MODELS). The player, a spectator (no body in view), moves in front
of each model in turn and takes a screenshot, --rounds times, so each clip is caught at several moments:
<run dir>/home/base/screenshots/m<NN>_r<k>.jpg; <run dir>/clip_run.json lists which clip each model plays.
The installed client's cgame has no director (2026-11-25), which is why this uses map models. Packs are copied into
the private home; nothing is written into the installed game. Wrap the call in the shared game lock (game_lock.py).
"""
import os, sys, shutil, subprocess, time, json, zipfile, struct
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import renderer_bench as rb   # noqa: E402

args = sys.argv[1:]
def opt(n, d=None):
    if n in args:
        i = args.index(n); v = args[i + 1]; del args[i:i + 2]; return v
    return d
PACKS = [Path(p) for p in opt('--packs', '').split(';') if p]
MAP = opt('--map', 'xenjk_showcase'); TIMEOUT = int(opt('--timeout', 900)); ROUNDS = int(opt('--rounds', 6))
RD = Path(args[0]).resolve()
def main_checkout():
    p = HERE.parents[1]
    if p.parent.name == 'worktrees' and p.parent.parent.name == '.claude': return p.parents[2]
    return p
GD = Path(os.environ.get('XENJK_GAMEDATA', str(main_checkout() / 'game_directory' / 'Jedi Academy' / 'GameData')))
EXE = GD / 'bin64' / 'xenjk.x86_64.exe'
def W(sec): return 'wait %d' % round(sec * 240)

clips = []
for spec in args[1:]:
    model, rest = spec.split('=', 1); path, _, only = rest.partition('@')
    want = [s for s in only.split(',') if s]
    for line in open(path):
        if line.startswith('//') or not line.strip(): continue
        n, first, end, nfr, loops, sec = line.split()
        if want and n not in want: continue
        clips.append(dict(model=model, name=n, first=int(first), end=int(end), seconds=float(sec)))
if len(clips) > 11: raise SystemExit('%d clips: at most 11 models a run (the studio row)' % len(clips))

# the studio (floor z -1640; a model origin, like a player's, stands 24 above it), models in a row along y facing -x
FLOOR = -1640.0; X0 = 250.0; STEP = 120.0   # x 250: clear of the stage disc; 11 models fit the studio's 1360 u
ents = []
for i, c in enumerate(clips):
    c['origin'] = [X0, round((i - (len(clips) - 1) / 2) * STEP, 1), FLOOR + 24]
    ents.append('{\n"classname" "misc_model_ghoul2"\n"model" "models/players/%s/model.glm"\n'
                '"skin" "models/players/%s/model_default.skin"\n"origin" "%g %g %g"\n"angle" "180"\n'
                '"startframe" "%d"\n"endframe" "%d"\n}\n' % (c['model'], c['model'], *c['origin'], c['first'], c['end']))
bsp = None
for p in sorted((GD / 'base').glob('*.pk3')):
    try:
        with zipfile.ZipFile(p) as z:
            if 'maps/%s.bsp' % MAP in z.namelist(): bsp = z.read('maps/%s.bsp' % MAP)
    except zipfile.BadZipFile: pass   # the engine skips these too
ofs, ln = struct.unpack_from('<ii', bsp, 8)
entstr = bsp[ofs:ofs + ln].rstrip(b'\0').decode('latin-1') + '\n' + ''.join(ents)
# a copy of the map with the models in its own entity lump (the cgame reads entities through the renderer's BSP,
# which takes no external .ent), the lump appended after the others
eb = entstr.encode('latin-1') + b'\0'
pad = b'\0' * (-len(bsp) % 4)
newbsp = bytearray(bsp + pad + eb + b'\0' * (-len(eb) % 4))
struct.pack_into('<ii', newbsp, 8, len(bsp) + len(pad), len(eb))
MAPNAME = 'w3clipcheck'

L = ['set model kyle', 'devmap ' + MAPNAME, 'wait 2500', 'togglemenu', 'wait 200', 'team spectator', 'wait 900',
     'set cg_thirdPerson 0', 'cg_drawGun 0', 'clear', W(1.0)]   # a spectator: first person, no body
for k in range(ROUNDS):
    for i, c in enumerate(clips):
        x, y, z = c['origin']
        L += ['setviewpos %g %g %g 0' % (x - 115, y, z - 4), W(0.35), 'viewpos', 'screenshot m%02d_r%d' % (i, k), W(0.15)]
L += ['echo BENCHSCENE done', 'wait 30', 'quit']
SETS = {'r_mode': '-1', 'r_customwidth': '1280', 'r_customheight': '720', 'r_fullscreen': '0', 'r_noborder': '1',
        'vid_xpos': '0', 'vid_ypos': '0', 'com_maxfps': '125', 'com_maxfpsUnfocused': '0', 'r_swapInterval': '0',
        's_volume': '0', 's_musicvolume': '0', 's_mute': '1', 'cl_motd': '0', 'cl_autoRecordDemo': '0', 'cg_draw2D': '0',
        'cg_drawGun': '0', 'cg_fov': '80', 'g_gametype': '0', 'bot_enable': '0', 'in_nograb': '1', 'in_mouse': '0',
        'con_notifytime': '0', 'cg_chatBox': '0', 'sv_pure': '0', 'r_lodbias': '-2', 'r_picmip': '0'}

if RD.exists(): shutil.rmtree(RD)
H = RD / 'home' / 'base'; H.mkdir(parents=True)
for p in PACKS: shutil.copy2(p, H / p.name)
with zipfile.ZipFile(H / 'zzz_w3clipcheck.pk3', 'w') as z:
    z.writestr('maps/%s.bsp' % MAPNAME, bytes(newbsp))
(H / 'bench.cfg').write_text('\n'.join(L) + '\n', encoding='utf-8')
(H / 'autoexec.cfg').write_text(''.join('seta %s "%s"\n' % kv for kv in SETS.items()), encoding='utf-8')
json.dump(dict(clips=clips, rounds=ROUNDS), open(RD / 'clip_run.json', 'w'), indent=1)
cmd = [str(EXE), '+set', 'fs_basepath', str(GD), '+set', 'fs_homepath', str(RD / 'home'), '+set', 'fs_game', 'base',
       '+set', 'cl_renderer', 'rd-vulkan', '+set', 'net_ip', '127.0.0.1', '+set', 'logfile', '1', '+set', 'sv_cheats', '1',
       '+set', 's_volume', '0', '+set', 's_musicvolume', '0', '+set', 's_mute', '1', '+exec', 'bench.cfg']
fg = rb.foreground_window()
t0 = time.time()
proc = subprocess.Popen(cmd, cwd=str(EXE.parent))
log = H / 'qconsole.log'; status = 'timeout'
while time.time() - t0 < TIMEOUT:
    rb.hide_client_windows(proc.pid, fg)
    if proc.poll() is not None: status = 'exited %d' % proc.returncode; break
    try:
        if 'BENCHSCENE done' in log.read_text(encoding='latin-1', errors='replace'): status = 'done'
    except OSError: pass
    time.sleep(0.1)
if proc.poll() is None:
    try: proc.wait(30)
    except subprocess.TimeoutExpired: proc.kill(); status += ' (killed)'
shots = sorted((H / 'screenshots').glob('*.*')) if (H / 'screenshots').exists() else []
want = ROUNDS * len(clips)
print('clip_run: %s in %d s, %d of %d screenshots' % (status, time.time() - t0, len(shots), want))
sys.exit(0 if len(shots) == want else 1)
