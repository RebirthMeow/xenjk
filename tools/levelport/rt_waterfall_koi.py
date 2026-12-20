"""Articulated koi for the garden pond. Quake units, +X forward and +Y left.

Each fish has a single skin atlas including fin rays and the small facial
details. The four pieces use a common coordinate system at rest.
"""
import math

import numpy as np

import rt_waterfall_art as A


JOINTS = {'body': (0, 0, 0), 'tail': (-9, 0, 0),
          'left': (6.3, 2.35, -.8), 'right': (6.3, -2.35, -.8)}

# Stations from the base of the caudal fin to the lower lip. The high
# shoulder falls away towards the nose, with a flatter belly below.
_PROFILE = np.array([
    # x, half breadth, belly, back
    (-9.82, .14, -.29, .30), (-9.45, .52, -.85, .87), (-8.9, .74, -1.0, 1.1),
    (-7.8, .93, -1.21, 1.38), (-6.2, 1.29, -1.54, 1.79), (-4.6, 1.7, -1.98, 2.3),
    (-2.6, 2.23, -2.48, 2.98), (-.5, 2.66, -2.89, 3.51), (1.6, 2.95, -3.11, 3.87),
    (3.7, 3.02, -3.19, 3.95), (5.1, 2.91, -3.10, 3.77), (6.1, 2.79, -2.97, 3.43),
    (7.15, 2.64, -2.74, 3.04), (8.3, 2.51, -2.47, 2.53), (9.4, 2.26, -2.21, 2.07),
    (10.45, 1.90, -1.88, 1.55), (11.48, 1.46, -1.43, .97), (12.26, 1.09, -1.01, .29),
    (12.60, .86, -.85, .05), (12.79, .54, -.70, -.27)])


def _skin(kind):
    """Ivory with red saddles, tricolour, and a golden metallic carp."""
    v, u = (np.mgrid[:512, :512]+.5)/512
    x = (u-.02)*23/.96 - 10
    a = ((v-.02)/.66-.5)*math.tau   # seam under the belly
    back = np.cos(a)
    grain = A.tex_fbm(x.shape, 67, 281)
    fleck = A.tex_fbm(x.shape, 11, 901+kind)

    def islands(blotches):
        f = np.full_like(x, -10)
        for cx, ca, w, h in blotches:
            f = np.maximum(f, 1-np.hypot((x-cx)/w, (a-ca)/h))
        return A.sstep(-.05, .05, f+.65*(fleck-.5)+.18*(grain-.5))

    ivory = A.lerp(A.C(184, 176, 163), A.C(255, 252, 234), .64+.26*back+.21*(grain-.5))
    red = A.lerp(A.C(194, 25, 6), A.C(255, 83, 15), .4*back+.6*fleck)
    if kind == 0:
        patch = islands([(9.1,.08,2.55,1.04), (5.1,-.48,2.66,1.13),
                         (3.46,.45,2.07,.97), (-1.58,.28,2.24,1.52), (-6.15,-.27,1.56,.99)])
        col = A.lerp(ivory, red, patch)
    elif kind == 1:
        patch = islands([(9.57,0,2.2,.93), (6.1,.54,2.22,.93), (2.82,-.4,2.1,1.22),
                         (.32,-1.1,2.1,.7), (-3.61,.26,2.32,1.12)])
        ink = islands([(5.62,-.61,1.03,.57), (3.13,.72,1.44,.65), (.53,.38,1.28,.58),
                       (-2.2,-.57,1.37,.77), (-5.61,.18,1.03,.44), (-6.5,1,.74,.43)])
        col = A.lerp(A.lerp(ivory, red, patch), A.C(19, 23, 32), ink)
    else:
        gold = A.lerp(A.C(251, 120, 12), A.C(255, 228, 94), .33+.46*fleck+.48*(grain-.5))
        col = A.lerp(ivory, gold, A.sstep(-.87, -.1, back))

    # Stagger rows of overlapping cycloid scales. The posterior rim is brighter
    # than the groove behind it. Stop the rows under the smooth operculum.
    gill = 5.6 + 2.25*back**2
    scales = A.sstep(.2, .94, gill-x)*A.sstep(-.93, -.1, back)*A.sstep(-9.7, -8, x)
    row = a*14/math.pi
    ring = (row+.5) % 1 - .5
    edge = (1.51*x + .5*np.round(row) - 1.08*ring**2 + .12*grain) % 1
    rim = np.exp(-((edge-.24)/.115)**2)
    groove = np.exp(-((edge-.055)/.105)**2)
    sparkle = (.6*grain+.4*fleck-.48)
    gain = (.25*rim - (.36 if kind == 2 else .23)*groove + .59*sparkle)
    col *= (1 + scales*gain)[...,None]
    operculum = np.exp(-((x-gill)/.11)**2)*A.sstep(.36, .83, abs(a))*A.sstep(2.42,1.9,abs(a))
    col *= (1-.52*operculum)[...,None]
    height = .45 + scales*(.23*rim-.21*groove+.08*grain) - .26*operculum
    rough = .31 + scales*(.15*groove-.11*rim) + .1*(grain-.5)
    metal = scales*(.33 if kind == 2 else .08)

    # Fine rays fan out from warm fin roots. Pale edges sell the thin membrane
    # even in the ray path where alpha-blended surfaces would be invisible.
    t = A.sstep(.72, .91, v)
    ray = np.exp(-((u*22 % 1-.5)/.115)**2)
    split = np.exp(-((u*44 % 1-.5)/.09)**2)
    base = A.C(246, 131, 33) if kind == 2 else A.C(245, 122, 84) if not kind else A.C(126, 103, 84)
    fin = A.lerp(base, A.C(255, 240, 200), .19+.74*t)
    fin *= (.66+.28*ray+.11*split*t+.11*grain)[..., None]
    col[v>.70] = fin[v>.70]
    height[v>.70] = (.32+.24*ray+.06*split*t)[v>.70]
    rough[v>.70] = .36
    metal[v>.70] = 0
    # Swatches for pupils, iris, catchlight, lips, and barbels.
    for k,c in enumerate([(9,9,14), (235,167,69), (255,255,255), (222,103,72), (247,200,150)]):
        mask = (v>.935) & (u >= k*.2) & (u < (k+1)*.2)
        col[mask], height[mask], rough[mask] = c, .5, .12 if k==0 else .31
    return A.TexSet(col, height, 1.48, rough, metal)


def _body():
    x, width, low, high = _PROFILE.T
    off, h = (low+high)/2, (high-low)/2
    angle, X = np.meshgrid(np.linspace(-math.pi, math.pi, 25), x)
    Y = width[:,None]*np.sin(angle)
    Z = off[:,None]+h[:,None]*np.cos(angle)
    p, uv, tri = A.grid_mesh(X, Y, Z, .02+.96*(X+10)/23, .35+.66*angle/math.tau)
    # Differentiate the profile along x and the ellipse around it so normals
    # meet at the seam. Cap both ends inside the lips and fin root.
    drift = np.gradient(Y, x, axis=0)
    slope = np.gradient(Z, x, axis=0)
    ny, nz = Y/width[:,None]**2, (Z-off[:,None])/h[:,None]**2
    n = np.stack([-(ny*drift+nz*slope), ny, nz], axis=-1).reshape(-1,3)
    for i,sg in [(0,-1),(-1,1)]:
        ring = np.arange(24)+i%len(x)*25
        tri = np.vstack([tri, np.c_[ring,ring+1,np.full(24,len(p))]])
        p = np.vstack([p,[x[i]+sg*.035,0,off[i]]])
        n = np.vstack([n,[sg*5,0,0]])
        uv = np.vstack([uv,[.02+.96*(x[i]+10)/23,.35]])
    return A.mesh(p,n,uv,tri)


def _solid(g, swatch):
    p, n, uv, tri = g
    # Tiny UV span avoids singular tangent frames on details.
    return p,n,uv*.009+[swatch*.2+.096,.96],tri


def _face():
    lip_axis = np.array([[0,0,1], [1,0,0], [0,1,0]])
    lip = (12.62,0,-.465)
    parts = [_solid(A.lathe(lip, [(1.02,-.3),(.92,.17),(.76,.38),(.62,.35),(.49,.13)],
                            seg=16, axis=lip_axis, squash=(1,.47)), 3),
             _solid(A.lathe(lip, [(.55,.18),(.03,.19)], seg=14, axis=lip_axis, squash=(1,.44)),0)]
    for sign in (-1,1):
        # Gold eye with deep pupil and a specular bead set high on the cheek.
        out = np.array([.36,sign*.84,.45])
        out /= np.linalg.norm(out)
        side = np.cross([0,0,1], out)
        side /= np.linalg.norm(side)
        axis = np.c_[side, np.cross(out,side), out]
        eye = np.array([9.74, sign*1.87, .75])
        for prof,color in [([(.55,-.22),(.48,.11)],0), ([(.48,.11),(.4,.21),(.31,.25)],1),
                           ([(.315,.249),(.23,.31),(.02,.35)],0)]:
            parts.append(_solid(A.lathe(eye, prof, seg=14, axis=axis),color))
        parts.append(_solid(A.lathe(eye+.306*out+.13*axis[:,1], [(.1,0),(.02,.08)], seg=7, axis=axis), 2))
        parts.append(_solid(A.tube([(12.32,sign*.82,-.5),(12.19,sign*1.22,-.74),
                                    (11.62,sign*1.63,-1.02),(10.68,sign*2.0,-1.11)],
                                   [.103,.089,.057,.012],seg=5),4))
    return A.merge(*parts)


def _fin(kind, side=1):
    """A fan with a tapered cross section on both faces and curled ray tips."""
    rays, steps = {'tail':(22,8), 'pectoral':(13,6), 'ventral':(8,4), 'dorsal':(15,4)}[kind]
    q,t = np.meshgrid(np.linspace(0,1,rays+1),np.linspace(0,1,steps+1))
    f = 2*q-1
    scallop = np.sin(math.pi*q)**.54
    fold = np.cos(q*math.pi*rays)
    if kind == 'tail':
        # Lobes flare above and below the peduncle, with a deep central notch.
        # The two lobes sweep back from a rounded centre and curve in at
        # their tips. The outer edge of a ray is longer than its neighbours.
        lobe = A.sstep(.01,.96,abs(f))
        x = -8.36 - t*(5.63+4.65*lobe+.32*f+.084*fold*scallop)
        y = t*t*(1.15*f+.085*fold)-.23*t
        z = f*(.78+3.38*t) + .19*t
        axis, thickness = 1, .52
    elif kind == 'dorsal':
        x = 3.0 - 10.1*q - (1.35+.53*scallop)*t
        y = .17*t*scallop+.04*t*fold
        z = np.interp(x,_PROFILE[:,0],_PROFILE[:,3])-.51 + t*(.63+1.32*scallop+.28*(1-q)+.10*fold)
        axis, thickness = 1, .23
    else:
        x = 6.3+.63*f - t*(3.68-2.55*f+.66*scallop+.07*fold)
        y = side*(2.35 + t*(2.99+1.05*f+.79*scallop) + .31*t*(1-t))
        z = -.8+t*(-1.36+.65*f+.11*fold)+1.28*t**3
        if kind == 'ventral':
            x, y, z = .56*x-5.55, .50*y, .72*z-2.04
        axis, thickness = 2, .17
    p = np.stack([x,y,z], -1)
    a = np.arange((rays+1)*(steps+1)).reshape(q.shape)
    i = a[:-1,:-1].ravel()
    j = i+rays+1
    tri = np.vstack([np.c_[i,i+1,j],np.c_[j,i+1,j+1]])
    # Duplicate the shared rim so normals do not cancel along the thin edge.
    # The crown is thick at the buried hinge and tapers to a knife edge.
    front, rear = p.copy(), p.copy()
    offset = thickness*scallop*(1-t)**.76
    offset[[0,-1],:] = 0
    offset[:,[0,-1]] = 0
    front[:,:,axis] += offset
    rear[:,:,axis] -= offset
    # At a corner the diagonal must include an interior point, otherwise
    # the two faces would share an entire triangle instead of just the rim.
    for k in [0,len(i)-1]:
        tri[k] = [i[k],i[k]+1,j[k]+1]
        tri[k+len(i)] = [j[k],i[k],j[k]+1]
    if np.cross(p[0,1]-p[0,0],p[1,0]-p[0,0])[axis] < 0:
        tri = tri[:,::-1]
    uv = np.c_[.045+q.ravel()*rays/22*.9,.72+.19*t.ravel()]
    front, rear = front.reshape(-1,3), rear.reshape(-1,3)
    return A.merge(A.mesh(front,A.smooth_normals(front,tri),uv,tri),
                   A.mesh(rear,-A.smooth_normals(rear,tri),uv,tri[:,::-1]))


def create_koi(M):
    """Three variations. Each part is a list of (material, geometry) pairs."""
    body = A.merge(_body(), _face(), _fin('dorsal'), _fin('ventral',1), _fin('ventral',-1))
    pieces = {'body':body,'tail':_fin('tail'),'left':_fin('pectoral',1),'right':_fin('pectoral',-1)}
    school = []
    for k, name in enumerate(('kohaku','sanke','yamabuki')):
        mat = M.pbr('wf_'+name, name+'_512_v1', lambda: _skin(k))
        # Keep the pigmentation visible through the pond's dark water.
        M.L.w.doc['materials'][mat]['emissiveFactor'] = [.085,.066,.041]
        school.append({part:[(mat,g)] for part,g in pieces.items()})
    return school
