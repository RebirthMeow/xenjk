# ===========================================================================
# Copyright (C) 2026, xenjk contributors
#
# This file is part of xenjk, an OpenJK derivative.
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of the GNU General Public License version 2 as
# published by the Free Software Foundation.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program; if not, see <http://www.gnu.org/licenses/>.
# ===========================================================================
"""rt_waterfall_fetch_cc0.py -- fetch the waterfall garden's CC0 texture sets from Poly Haven (2k jpg: diffuse, OpenGL
normal, roughness), md5-checked against Poly Haven's API, each into its own folder; writes credits.tsv (id, name,
authors, page url, file urls, licence). rt_waterfall_scans.py turns them into rt_waterfall.py's WF_ASSETS.

    python -I tools/levelport/rt_waterfall_fetch_cc0.py <cc0 dir>
"""
import hashlib, json, sys, urllib.request
from pathlib import Path
IDS = ['rock_face_03', 'lichen_rock', 'mossy_rock', 'rock_boulder_dry', 'river_small_rocks', 'ganges_river_pebbles',
       'trident_maple_bark', 'pine_bark']
root = Path(sys.argv[1])
UA = {'User-Agent': 'xenjk-asset-fetch'}
def get(url):
    return urllib.request.urlopen(urllib.request.Request(url, headers=UA), timeout=120).read()
rows = []
for aid in IDS:
    d = root / aid
    d.mkdir(parents=True, exist_ok=True)
    files = json.loads(get('https://api.polyhaven.com/files/' + aid))
    info = json.loads(get('https://api.polyhaven.com/info/' + aid))
    urls = []
    for key, short in (('Diffuse', 'diff'), ('nor_gl', 'nor_gl'), ('Rough', 'rough')):
        f = files[key]['2k']['jpg']
        out = d / ('%s.jpg' % short)
        if not out.exists() or hashlib.md5(out.read_bytes()).hexdigest() != f['md5']:
            b = get(f['url'])
            if hashlib.md5(b).hexdigest() != f['md5']:   # (not an assert: python -O drops those)
                raise SystemExit('md5 mismatch for %s %s (%s): nothing written' % (aid, key, f['url']))
            out.write_bytes(b)
        urls.append(f['url'])
    rows.append('\t'.join([aid, info.get('name', aid), ', '.join(info.get('authors', {})), 'https://polyhaven.com/a/' + aid,
                           ' '.join(urls), 'CC0 1.0']))
    print(aid, 'ok')
(root / 'credits.tsv').write_text('id\tname\tauthors\tpage\tfiles\tlicence\n' + '\n'.join(rows) + '\n', encoding='utf-8')
