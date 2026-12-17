"""Run with python3 experiments/splats/test_surface.py, no downloaded data needed."""
import unittest

import numpy as np

from surface import density, extract


class Reconstruction(unittest.TestCase):
    def test_separate_slats(self):
        x, z = np.mgrid[4:24, 4:24]
        x, z = x.ravel(), z.ravel()
        centers = np.column_stack([x, np.full(x.size, 6), z, np.where((z < 11) | (z > 16), .95, .01)])
        covariance = np.tile([1., 0., 0., .02, 0., .1], (len(x), 1))
        field = density(centers, covariance, np.zeros(3), (28, 12, 28), 1.)
        v, f = extract(field, np.zeros(3), 1., ground=False)
        self.assertTrue((v[:, 2] < 11).any() and (v[:, 2] > 16).any())
        # No triangle should bridge the gap, even with elongated footprints.
        self.assertTrue(((v[f, 2].max(axis=1) < 13) | (v[f, 2].min(axis=1) > 14)).all())
        self.assertTrue(np.isfinite(v).all())

    def test_ground_under_occlusion(self):
        field = np.zeros((30, 32, 30), dtype=np.float32)
        field[:, 4, :] = 1.
        field[12:18, 4, 12:18] = 0.
        field[9:21, 23, 9:21] = 1.
        v, f = extract(field, np.zeros(3), .1)
        central = v[(abs(v[:, 0]-1.5) < .15) & (abs(v[:, 2]-1.5) < .15)]
        self.assertTrue((central[:, 1] < .5).any() and (central[:, 1] > 2.).any())
        self.assertFalse(((central[:, 1] > .55) & (central[:, 1] < 2.)).any())
        a, b, c = v[f].transpose(1, 0, 2)
        normals = np.cross(b-a, c-a)
        self.assertTrue((normals[a[:, 1] < .5, 1] > 0).all())

    def test_empty_region(self):
        with self.assertRaisesRegex(ValueError, 'No supported surfaces'):
            extract(np.zeros((10, 10, 10)), np.zeros(3), .1)


if __name__ == '__main__':
    unittest.main()
