"""Regression checks for shared-key thinning with arbitrary frame spacing."""
import unittest
from simplify_keyframes import simplify, LINEAR


class LinearKeys(unittest.TestCase):
    def setUp(self):
        self.obj = (
            "[0]\r\nlayer=4\r\nframe=3,5,8,10,13,17\r\n[0.0]\r\n"
            "effect.name=標準描画\r\nX=0,2,5,7,10,0" + LINEAR + "\r\n"
            "Y=0,0,0,4,10,0" + LINEAR + "\r\n"
        )

    def test_shared_frame_times(self):
        header = "\ufeff[project]\r\n[scene.0]\r\n"
        raw, result = simplify(header + self.obj)
        self.assertEqual(result["removed"], 2)
        self.assertIn("frame=3,8,13,17\r\n", raw)
        self.assertIn("X=0,5,10,0" + LINEAR, raw)
        self.assertIn("Y=0,0,10,0" + LINEAR, raw)
        self.assertTrue(raw.startswith(header))
        self.assertEqual(simplify(raw)[0], raw)

    def test_unsupported_properties(self):
        for old, new in ((LINEAR, ",連続ベジェ@Aul2Box_Ease,0|0,0,0"),
                         ("Y=", "Other="), ("標準描画", "Unknown"),
                         ("3,5,8", "3,5,5"), ("X=0,", "X="), ("X=0,", "X=nan,")):
            original = self.obj.replace(old, new, 1)
            self.assertEqual(simplify(original)[0], original)

    def test_scale(self):
        for scale in (0, -1, float("nan"), 11):
            with self.assertRaises(ValueError):
                simplify(self.obj, scale)


if __name__ == "__main__":
    unittest.main()
