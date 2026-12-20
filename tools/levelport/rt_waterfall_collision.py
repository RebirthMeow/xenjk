"""Convex collision for the waterfall garden, in the render mesh's game units."""
import numpy as np
from scipy.spatial import ConvexHull, Delaunay


# Each triangular patch extends below the lowest part of the basin. Adjacent
# brushes share the same edge and bottom, including across changes in density.
_PRISM = np.array([(0,1,2), (3,5,4), (0,3,4), (0,4,1), (1,4,5), (1,5,2),
                   (2,5,3), (2,3,0)])


def terrain(level, mesh, lo, hi, floor, tolerance=1.35):
    """Refine a conforming heightfield where the rendered bank bends.

    Check every terrain vertex against the current triangles. Insert the
    largest residual per failing triangle. On the flat approach and deep
    bed this takes a fraction of the brushes of the full 16-unit grid.
    """
    xy = mesh[:, :2]
    points = mesh[((xy >= lo) & (xy <= hi)).all(axis=1)].copy()
    points[:, 2] = np.round(points[:, 2]*4)/4
    # Start with the boundary (including all four corners) and a sparse
    # interior grid. Break ties on regular grids consistently across builds.
    xy, z = points[:, :2], points[:, 2]
    grid = (xy - xy.min(axis=0)) % 128 == 0
    edge = (xy == xy.min(axis=0)) | (xy == xy.max(axis=0))
    active = (grid | edge).all(axis=1)
    while True:
        surface = points[active]
        dt = Delaunay(surface[:, :2])
        face = dt.find_simplex(xy)
        if face.min() < 0:
            raise ValueError('Terrain sample outside collision boundary')
        tr = dt.transform[face]
        bary = np.einsum('ijk,ik->ij', tr[:, :2], xy-tr[:, 2])
        h = surface[dt.simplices[face], 2]
        error = np.abs(z-h[:, 2]-np.sum(bary*(h[:, :2]-h[:, 2:]), axis=1))
        failed = np.flatnonzero(error > tolerance)
        if not len(failed):
            break
        order = failed[np.argsort(-error[failed], kind='stable')]
        _, first = np.unique(face[order], return_index=True)
        active[order[first]] = True

    for i, tri in enumerate(dt.simplices):
        top = surface[tri]
        base = top.copy()
        base[:, 2] = floor
        level.collide('bank_%04d' % i, (np.vstack([top,base]), None, None, _PRISM))


def boulder(level, name, body, cap):
    """Keep the stone's actual high points, shoulders, footprint and underside.

    Use extreme vertices in a small set of directions instead of feeding
    thousands of nearly coplanar triangles to the BSP brush compiler.
    """
    p = np.vstack([body[0], cap[0]]) if cap is not None else body[0]
    theta = np.arange(8)*np.pi/4
    ring = np.column_stack((np.cos(theta), np.sin(theta)))
    dirs = np.vstack([np.c_[ring, np.full(8, rise)] for rise in (0., 1.25, -1.)]
                     + [np.array([[0,0,1], [0,0,-1]])])
    vertices = np.unique(np.round(p[(p @ dirs.T).argmax(axis=0)]), axis=0)
    hull = ConvexHull(vertices)
    tri = hull.simplices.copy()
    a, b, c = vertices[tri].transpose(1, 0, 2)
    inward = (np.cross(b-a, c-a)*hull.equations[:, :3]).sum(axis=1) < 0
    tri[inward] = tri[inward, ::-1]
    level.collide(name, (vertices, None, None, tri))
