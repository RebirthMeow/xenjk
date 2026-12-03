"""tools/hair/build_bonamik_chains.py: the space-fitting pieces (no source data needed)."""
import os
import sys
import unittest

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'hair'))
import build_bonamik_chains as bb  # noqa: E402


def rot_z(a):
    c, s = np.cos(a), np.sin(a)
    return np.array([[c, -s, 0], [s, c, 0], [0, 0, 1.0]])


class BonamikChainsTest(unittest.TestCase):
    def test_similarity_recovers_a_known_transform(self):
        rng = np.random.default_rng(1)
        A = rng.normal(size=(200, 3))
        R = rot_z(0.7) @ np.array([[1, 0, 0], [0, 0, -1], [0, 1, 0.0]])
        B = (37.0 * (R @ A.T)).T + [1, 2, 3]
        B[:20] += rng.normal(scale=5, size=(20, 3))   # outliers the robust fit trims
        s, R2, t, r = bb.robust_similarity(A, B)
        self.assertAlmostEqual(s, 37.0, places=6)
        self.assertTrue(np.allclose(R2, R, atol=1e-8))
        self.assertTrue(np.allclose(t, [1, 2, 3], atol=1e-6))

    def test_offset_axes_unreal_to_gltf(self):
        m = bb.offset_matrix(['x', 'z', '-y'])
        self.assertTrue(np.allclose(m @ [1, 2, 3], [1, 3, -2]))

    def test_rigid_bind_strips_scale(self):
        fit = dict(s=37.0, R=rot_z(0.3), t=np.array([0, 0, 5.0]))
        m = np.eye(4)
        m[:3, :3] = rot_z(0.2) * 0.9999999
        m[:3, 3] = [0.1, 0.2, 1.6]
        b = bb.rigid_bind(fit, m)
        self.assertTrue(np.allclose(b[:3, :3] @ b[:3, :3].T, np.eye(3), atol=1e-9))
        self.assertTrue(np.allclose(b[:3, 3], 37.0 * rot_z(0.3) @ [0.1, 0.2, 1.6] + [0, 0, 5]))

    def test_fit_bones_borrows_and_skips_unfittable_helpers(self):
        # root -> hip (skinned) -> skirt (too few vertices: borrows hip); root -> kdi (no skinned bone above it)
        names = ['root', 'hip', 'skirt', 'kdi']
        parent = {'root': None, 'hip': 'root', 'skirt': 'hip', 'kdi': 'root'}
        rng = np.random.default_rng(2)
        P = rng.normal(size=(40, 3))
        BI = np.zeros((40, 4), int)
        BI[:, 0] = 1
        BI[:4, 0] = 2
        BW = np.zeros((40, 4))
        BW[:, 0] = 1.0
        src = dict(names=names, parent=parent, P=P, BI=BI, BW=BW)
        R = rot_z(0.4)
        pairs = dict(src=np.arange(40), glm_co=(40.0 * (R @ P.T)).T + [0, 0, 3], glm_dom=np.array(['pelvis'] * 40))
        fits = bb.fit_bones(src, pairs, ['hip', 'skirt', 'kdi'], 'hip', strict=False)
        self.assertAlmostEqual(fits['hip']['s'], 40.0, places=6)
        self.assertEqual(fits['skirt']['borrowed_from'], 'hip')
        self.assertNotIn('kdi', fits)
        with self.assertRaises(SystemExit):
            bb.fit_bones(src, pairs, ['kdi'], 'hip')


if __name__ == '__main__':
    unittest.main()
