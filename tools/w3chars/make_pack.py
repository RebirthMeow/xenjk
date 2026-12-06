"""W3 convert -> look pack (PNG textures; run tools/characters/pack_dds_convert.py on it for BC7).

python -I tools/w3chars/make_pack.py <export dir> <build dir> <model> <out.pk3> [--gla <model.gla>] [--icon <img>]
    [--sound male|female] [--max-size 2048] [--png-only] [--critter [--clips-pack <out.pk3>]]
--critter (build_rig.py output): textures, shaders, skin and GLM in the GLM's own folder (models/w3critters/<model>/
for birds, models/players/<model>/ for the town animals: build_rig.py --root), the GLA at the path the GLM names, and
for birds the clip table <model>.frames beside the GLM; no player files (sounds, icons, menu). --clips-pack <out.pk3>
(town animals) writes the build's clips.frames to <out.pk3> as <model folder>/clips.frames, like the townsfolk.

Writes <out>.png.pk3 (PNG textures), then runs tools/characters/pack_dds_convert.py (BC7 beside each PNG, with its
proofs) and writes <out.pk3> with every PNG that has a DDS beside it dropped (the renderer loads <name>.dds first).
--max-size caps texture sides (townsfolk: 2048; a 4096 body map only shows at the hands).

Per material key (build dir skin.json): <key>.png albedo (the baked base colour; alpha from the source diffuse where the
material is cut out), <key>_n.png (baked tangent normal, OpenGL green), <key>_orms.png (R occlusion 1, G baked roughness,
B metal 0, A specular 0.5 = F0 0.04). Writes shaders/<model>.shader (stock stages, the fallback) and .mtr (PBR stages),
model_default/red/blue.skin, sounds.cfg, icon_default.jpg, the model directory entry, and the GLA at
models/players/_humanoid/<model>.gla.

Families (from the W3 material graph / instance name): skin (base_skin*, skin__*, pbr_skin: subsurface through a
materialMask), hair (pbr_hair, *eyelashes*: alpha test, two-sided, hair anisotropy for hair), eye / teeth (plain,
one-sided), everything else cloth (two-sided; W3 garments are single sheets).
"""
import sys, os, json, zipfile, io
import numpy as np
from PIL import Image

args = sys.argv[1:]
def opt(n, d=None):
    if n in args:
        i = args.index(n); v = args[i + 1]; del args[i:i + 2]; return v
    return d
GLA = opt('--gla'); ICON = opt('--icon'); SOUND = opt('--sound'); MAXS = int(opt('--max-size', 2048))
PNG_ONLY = '--png-only' in args
if PNG_ONLY: args.remove('--png-only')
CLIPSPK3 = opt('--clips-pack')
CRITTER = '--critter' in args
if CRITTER: args.remove('--critter')
EXP, BUILD, MODEL, OUTPK3 = args[:4]
meta = json.load(open(os.path.join(EXP, 'mesh.json')))
skin = json.load(open(os.path.join(BUILD, 'skin.json')))
if SOUND is None: SOUND = 'female' if 'woman' in meta.get('rig', '').lower() else 'male'
D = 'models/players/%s/' % MODEL
if CRITTER:   # the GLM's own name and GLA name (build_rig.py --root)
    _h = open(os.path.join(BUILD, 'model.glm'), 'rb').read(136)
    GLMNAME = _h[8:72].split(b'\0')[0].decode(); GLANAME = _h[72:136].split(b'\0')[0].decode()
    D = GLMNAME.rsplit('/', 1)[0] + '/'

def family(m):
    b = m['base'].lower()
    if 'pbr_hair' in b: return 'hair'
    if 'eyelash' in b: return 'lash'
    if 'eye_shadow' in b or 'eyeshadow' in b: return 'lash'
    if 'base_eye' in b or 'pbr_eye' in b or b.split(chr(92))[-1].startswith('eye_'): return 'eye'
    if 'teeth' in b: return 'teeth'
    if 'skin' in b: return 'skin'
    return 'cloth'

def pow2(n): return min(MAXS, 1 << max(2, int(round(np.log2(n)))))
def load(fn):
    return Image.open(os.path.join(EXP, 'tex', fn))

files = {}
def put(name, img, fmt='PNG'):
    b = io.BytesIO(); img.save(b, fmt, **({'quality': 92} if fmt == 'JPEG' else {})); files[name] = b.getvalue()

shader_txt = []; mtr_txt = []; report = {}
need_mask = False
for key, m in sorted(skin['materials'].items()):
    fam = family(m); bk = m.get('baked', {})
    d = load(bk['d']).convert('RGB'); w, h = pow2(d.size[0]), pow2(d.size[1])
    if d.size != (w, h): d = d.resize((w, h), Image.LANCZOS)
    alpha = None
    if 'a' in bk and fam in ('hair', 'lash') or ('a' in bk and m.get('alpha_min', 1) < 0.5 and fam == 'cloth'):
        alpha = load(bk['a']).convert('L').resize((w, h), Image.LANCZOS)   # one channel: no premultiply
    if alpha is not None:
        d = d.copy(); d.putalpha(alpha)
    put(D + key + '.png', d)
    n = load(bk['n']).convert('RGB')
    if n.size != (w, h): n = n.resize((w, h), Image.LANCZOS)
    put(D + key + '_n.png', n)
    r = np.asarray(load(bk['r']).convert('L').resize((w, h), Image.LANCZOS))
    orms = np.stack([np.full_like(r, 255), r, np.zeros_like(r), np.full_like(r, 128)], -1)
    put(D + key + '_orms.png', Image.fromarray(orms))
    cut = alpha is not None and fam in ('hair', 'lash', 'cloth')
    two = fam in ('hair', 'lash', 'cloth')
    head = '%s%s\n{\n' % (D, key) + ('\tcull none\n' if two else '')
    base = '\t\tmap %s%s\n' % (D, key) + ('\t\talphaFunc GE128\n\t\tdepthWrite\n' if cut else '')
    shader_txt.append(head + '\t{\n' + base + '\t\trgbGen lightingDiffuse\n\t}\n}\n')
    pbr = '\t\tnormalMap %s%s_n\n\t\tormsMap %s%s_orms\n' % (D, key, D, key)
    if fam == 'skin':
        pbr += '\t\tmaterialMask %sskinmask\n\t\tsubsurface 1.0 0.55 0.40 0.6\n' % D; need_mask = True
    if fam == 'hair': pbr += '\t\thairAnisotropy 1 0.0 60 16\n'
    mtr_txt.append(head + '\t{\n' + base + pbr + '\t\trgbGen lightingDiffuse\n\t}\n}\n')
    report[key] = dict(family=fam, size=[w, h], alpha=alpha is not None, source=m['name'], graph=m['base'])
if need_mask:   # materialMask R = subsurface weight
    put(D + 'skinmask.png', Image.new('RGBA', (4, 4), (255, 0, 0, 0)))

skin_lines = ''.join('%s,%s%s\n' % (s, D, k) for s, k in skin['surfaces'].items())
files[D + 'model.glm'] = open(os.path.join(BUILD, 'model.glm'), 'rb').read()
files['shaders/%s.shader' % MODEL] = '\n'.join(shader_txt).encode()
files['shaders/%s.mtr' % MODEL] = '\n'.join(mtr_txt).encode()
if CRITTER:
    files[D + 'model_default.skin'] = skin_lines.encode()
    if GLA: files[GLANAME + '.gla'] = open(GLA, 'rb').read()
    fr = os.path.join(BUILD, MODEL + '.frames')
    if os.path.exists(fr) and not CLIPSPK3: files[D + MODEL + '.frames'] = open(fr, 'rb').read()
else:
    for sk in ('default', 'red', 'blue'): files[D + 'model_%s.skin' % sk] = skin_lines.encode()
    files[D + 'sounds.cfg'] = (b'mp_generic_female\nf\n' if SOUND == 'female' else b'mp_generic_male\nm\n')
    if GLA: files['models/players/_humanoid/%s.gla' % MODEL] = open(GLA, 'rb').read()
    if ICON: icon = Image.open(ICON).convert('RGB')
    else:   # placeholder: the face albedo's centre
        hk = next((k for k, m in skin['materials'].items() if family(m) == 'skin' and 'body' not in m['name']), None)
        icon = Image.open(io.BytesIO(files[D + hk + '.png'])).convert('RGB') if hk else Image.new('RGB', (128, 128), (90, 90, 90))
        w, h = icon.size; icon = icon.crop((w // 4, h // 8, 3 * w // 4, 5 * h // 8))
    icon = icon.resize((128, 128), Image.LANCZOS)
    for sk in ('default', 'red', 'blue'): put(D + 'icon_%s.jpg' % sk, icon, 'JPEG')

os.makedirs(os.path.dirname(os.path.abspath(OUTPK3)), exist_ok=True)
PNGPK3 = os.path.splitext(OUTPK3)[0] + '.png.pk3'
with zipfile.ZipFile(PNGPK3, 'w') as z:
    z.writestr(zipfile.ZipInfo(D), b'')   # the stock model grid lists a folder only through its directory entry
    for n in sorted(files):
        z.writestr(n, files[n], compress_type=zipfile.ZIP_DEFLATED)
if not PNG_ONLY:
    import subprocess
    tools = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'characters', 'pack_dds_convert.py')
    ddspk3 = os.path.splitext(OUTPK3)[0] + '.dds.pk3'
    subprocess.run([sys.executable, '-I', tools, PNGPK3, ddspk3, '--report', os.path.splitext(OUTPK3)[0] + '.dds.json'], check=True)
    with zipfile.ZipFile(ddspk3) as zi, zipfile.ZipFile(OUTPK3, 'w') as zo:
        names = set(zi.namelist())
        for info in zi.infolist():
            n = info.filename
            if n.lower().endswith('.png') and os.path.splitext(n)[0] + '.dds' in names: continue
            zo.writestr(info, zi.read(n))   # keeps each entry's compression (DDS stored, so it range-reads)
    os.remove(ddspk3)
if CLIPSPK3:
    with zipfile.ZipFile(CLIPSPK3, 'w') as z:
        z.write(os.path.join(BUILD, 'clips.frames'), D + 'clips.frames', compress_type=zipfile.ZIP_DEFLATED)
    print('%s: %s' % (CLIPSPK3, D + 'clips.frames'))
out = OUTPK3 if not PNG_ONLY else PNGPK3
json.dump(dict(model=MODEL, pack=os.path.abspath(out), sound=SOUND, max_size=MAXS, materials=report,
               bytes=os.path.getsize(out)), open(os.path.splitext(OUTPK3)[0] + '.json', 'w'), indent=1)
print('%s: %.1f MB' % (out, os.path.getsize(out) / 1e6))
