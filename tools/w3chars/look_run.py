"""In-game look shots of converted player models: the installed 64-bit client, hidden, muted, localhost, private home.

python -I tools/w3chars/look_run.py <run dir> <model>[/<skin>] --packs a.pk3;b.pk3 [--map xenjk_showcase]
    [--timeout 600]

Copies the packs into <run dir>/home/base (nothing is written into the installed game), spawns the model as the player
on the map (saber holstered) and takes third-person shots: front, front34, side, back, face (--shots name:angle:range:
vertoffset,...). One model a launch: a respawn to change model needs a death, which leaves the camera on the body. Screenshots land
in <run dir>/home/base/screenshots/<model>_<shot>.jpg. Wrap the call in the shared game lock (game_lock.py) when other
sessions run clients. Needs tools/renderer_bench.py (hide_client_windows) from this checkout.
"""
import os, sys, shutil, subprocess, time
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
MAP = opt('--map', 'xenjk_showcase'); TIMEOUT = int(opt('--timeout', 600))
SHOTS = opt('--shots', 'front:180:110:-14,front34:150:110:-14,side:90:110:-14,back:0:110:-14,face:180:35:12')
RD = Path(args[0]).resolve(); MODELS = args[1:]
def main_checkout():
    p = HERE.parents[1]
    if p.parent.name == 'worktrees' and p.parent.parent.name == '.claude': return p.parents[2]
    return p
GD = Path(os.environ.get('XENJK_GAMEDATA', str(main_checkout() / 'game_directory' / 'Jedi Academy' / 'GameData')))
EXE = GD / 'bin64' / 'xenjk.x86_64.exe'

def W(sec): return 'wait %d' % round(sec * 240)   # command-buffer passes, ~240 a second on a listen server

MODEL = MODELS[0]; tag = MODEL.replace('/', '_')
L = ['set model ' + MODEL, 'devmap ' + MAP, 'wait 2500', 'togglemenu', 'wait 200', 'team free', 'wait 900',
     'set model ' + MODEL, 'wait 600', 'notarget', 'god', 'exec ' + MAP, 'wait 300', 'set com_unfocused 0', 'clear',
     'setviewpos -200 0 40 0', W(1.0), 'sv_saberswitch', W(1.5), 'cg_thirdPerson 1', 'cg_thirdPersonPitchOffset 0']
for s_ in SHOTS.split(','):
    name, ang, rng, vo = s_.split(':')
    L += ['set cg_thirdPersonAngle ' + ang, 'set cg_thirdPersonRange ' + rng, 'set cg_thirdPersonVertOffset ' + vo,
          W(1.0), 'screenshot %s_%s' % (tag, name), W(0.4)]
L += ['echo BENCHSCENE done', 'wait 30', 'quit']

SETS = {'r_mode': '-1', 'r_customwidth': '1280', 'r_customheight': '720', 'r_fullscreen': '0', 'r_noborder': '1',
        'vid_xpos': '0', 'vid_ypos': '0', 'com_maxfps': '125', 'com_maxfpsUnfocused': '0', 'r_swapInterval': '0',
        's_volume': '0', 's_musicvolume': '0', 's_mute': '1', 'cl_motd': '0', 'cl_autoRecordDemo': '0', 'cg_draw2D': '0',
        'cg_drawGun': '0', 'cg_fov': '80', 'g_gametype': '0', 'bot_enable': '0', 'in_nograb': '1', 'in_mouse': '0',
        'con_notifytime': '0', 'cg_chatBox': '0', 'sv_pure': '0', 'r_lodbias': '-2', 'r_picmip': '0'}

if RD.exists(): shutil.rmtree(RD)
H = RD / 'home' / 'base'; H.mkdir(parents=True)
for p in PACKS: shutil.copy2(p, H / p.name)
(H / 'bench.cfg').write_text('\n'.join(L) + '\n', encoding='utf-8')
(H / 'autoexec.cfg').write_text(''.join('seta %s "%s"\n' % kv for kv in SETS.items()), encoding='utf-8')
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
print('look_run: %s in %d s, %d screenshots' % (status, time.time() - t0, len(shots)))
sys.exit(0 if shots else 1)
