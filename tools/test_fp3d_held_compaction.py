"""Regression checks for lossless HPM1 compaction; run with Python and Pillow."""
import struct
import unittest

from fp3d_pack_held_models import compact_held_geometry


def v(x, y, z=0, normal=32767, red=120, tag=0):
    return struct.pack("<3h3h4B", x, y, z, 0, 0, normal, red, 90, 80, tag)


class HeldCompactionTest(unittest.TestCase):
    def test_only_exact_records_weld(self):
        verts = [v(0, 0), v(2, 0), v(0, 1), v(0, 0), v(0, 0, red=121),
                 v(0, 0, normal=-32767), v(0, 0, tag=2)]
        packed, indices = compact_held_geometry(b"".join(verts), [3, 1, 2, 4, 2, 1, 5, 1, 2])
        self.assertEqual(bytes(packed), b"".join(dict.fromkeys(verts)))
        self.assertEqual(indices, [0, 1, 2, 3, 2, 1, 4, 1, 2])

    def test_degenerates_but_not_thin_or_animated_faces(self):
        verts = [v(0, 0), v(15000, 1), v(30000, 2), v(29999, 2), v(0, 0, tag=1)]
        packed, indices = compact_held_geometry(b"".join(verts), [0, 1, 2, 0, 0, 1, 0, 1, 3, 4, 1, 2])
        self.assertEqual(indices, [0, 1, 2, 0, 1, 3, 4, 1, 2])
        self.assertEqual(bytes(packed), b"".join(verts))

    def test_order_and_all_motion_bounds_samples_preserved(self):
        verts = [v(0, 0), v(2, 0), v(0, 1), v(0, 0, tag=3), v(2, 0, tag=3),
                 v(0, 1, tag=3), v(-32000, 0, tag=3), v(0, 0, tag=4)]
        source = [0, 2, 1, 0, 1, 2, 3, 4, 5, 6, 6, 5]
        packed, idx = compact_held_geometry(b"".join(verts), source)
        self.assertEqual(packed, b"".join(verts))
        self.assertEqual(idx, source[:-3])

    def test_empty_mesh_refused(self):
        with self.assertRaises(ValueError):
            compact_held_geometry(v(0, 0), [0, 0, 0])


if __name__ == "__main__":
    unittest.main()
