"""Run with unittest or directly. Only the last test uses optional NumPy."""
import gc
import math
import os
import tempfile
import unittest
from array import array
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import paint_by_relaxation as pbr


class BindingTests(unittest.TestCase):
    def setUp(self):
        self.cfg = pbr.Settings(
            radii=[3, 1], passes=1, max_radius=4, max_points=6, seed=123
        )
        self.image = pbr.Image(17, 13, (244, 201, 98))
        view = memoryview(self.image)
        for y in range(13):
            for x in range(17):
                if x + y < 14:
                    view[y, x, 0] = 12
                    view[y, x, 1] = 55

    def test_buffer_and_io(self):
        image = pbr.Image.from_bytes(17, 13, self.image.tobytes())
        self.assertEqual(image.shape, (13, 17, 3))
        self.assertEqual(memoryview(image).format, "B")
        self.assertEqual(memoryview(image).strides, (51, 3, 1))
        with tempfile.TemporaryDirectory() as tmp:
            path = os.fspath(Path(tmp) / "demo.ppm")
            image.save(path)
            self.assertEqual(pbr.read_ppm(path).tobytes(), self.image.tobytes())
            pbr.write_ppm(memoryview(image), path)
            self.assertEqual(pbr.read_ppm(path).tobytes(), self.image.tobytes())
        data = memoryview(image)
        del image
        gc.collect()
        self.assertEqual(data[0, 0, 0], 12)

    def test_script(self):
        painter = pbr.Painter(self.image, self.cfg)
        before = painter.energy().total
        painter.run()
        e = painter.energy()
        self.assertLess(e.total, before)
        self.assertAlmostEqual(
            e.total, e.appearance + e.area + e.stroke + e.membrane + e.coverage + e.curvature
        )
        stats = painter.stats()
        self.assertEqual(stats.accepted, stats.added + stats.modified + stats.deleted)
        self.assertEqual(len(painter.ids()), stats.added - stats.deleted)
        expected = painter.render().tobytes()
        self.assertEqual(expected, pbr.paint(memoryview(self.image), self.cfg).tobytes())
        with ThreadPoolExecutor(max_workers=2) as workers:
            results = [workers.submit(pbr.paint, self.image, self.cfg) for _ in range(3)]
            self.assertTrue(all(f.result().tobytes() == expected for f in results))
        options = pbr.RenderOptions(bristles=0.4, softness=0.3, relief=0.5)
        self.assertNotEqual(painter.render(options).tobytes(), expected)
        self.assertEqual(painter.energy().total, e.total)

    def test_render_sampling(self):
        p = pbr.Painter(pbr.Image(68, 67))
        p.insert(pbr.Stroke([(64.0, 63.0)], 4, (0, 0, 0)))
        before = p.energy().total
        self.assertEqual(pbr.RenderOptions().supersample, 4)
        for n in (1, 2, 4, 8):
            sample = p.render(pbr.RenderOptions(supersample=n))
            view = memoryview(sample)
            self.assertEqual(view[63, 64, 0], 0)
            # At the disc's leftmost point, the pixel center is on the
            # boundary but half the subpixel samples lie outside the disc.
            self.assertEqual(view[63, 60, 0], 0 if n == 1 else 128)
            self.assertEqual(p.energy().total, before)
        with self.assertRaises(ValueError):
            p.render(pbr.RenderOptions(supersample=3))

    def test_fractional_geometry(self):
        cfg = pbr.Settings(
            subpixel_levels=2, prevent_reversals=True,
            weights=pbr.Weights(curvature=6.5),
        )
        p = pbr.Painter(self.image, cfg)
        points = [[4.25, 2.5], [5.25, 2.5], [5.25, 3.5]]
        sid = p.insert(pbr.Stroke(points, 1, (40, 60, 20)), locked=True)
        self.assertEqual(p.stroke(sid).points, points)
        self.assertAlmostEqual(p.energy().curvature, 13.0)
        p.advance(self.image, [(0.25, 0.125)] * 221)
        self.assertEqual(p.stroke(sid).points[0], [4.5, 2.625])
        p.set_weights(pbr.Weights(curvature=0))
        self.assertEqual(p.energy().curvature, 0)
        with self.assertRaises(ValueError):
            p.insert(pbr.Stroke([(math.nan, 1)], 1, (0, 0, 0)))
        with self.assertRaises(ValueError):
            pbr.Painter(self.image, pbr.Settings(subpixel_levels=-1))
        with self.assertRaises(ValueError):
            p.set_weights(pbr.Weights(curvature=-1))

    def test_automatic_strokes(self):
        self.assertEqual(pbr.Settings.one_layer().radii, [8])
        cfg = pbr.Settings.two_layer()
        self.assertEqual(cfg.radii, [8, 4])
        self.assertTrue(cfg.prevent_reversals)
        p = pbr.Painter(self.image, cfg)
        p.run()
        self.assertTrue(p.ids())
        for sid in p.ids():
            q = p.stroke(sid).points
            steps = [(b[0] - a[0], b[1] - a[1]) for a, b in zip(q, q[1:])]
            self.assertNotIn((0, 0), steps)
            for u, v in zip(steps, steps[1:]):
                self.assertGreaterEqual(u[0] * v[0] + u[1] * v[1], 0)
        cfg.subpixel_levels = 0
        cfg.prevent_reversals = False
        cfg.weights.curvature = 0
        old = pbr.Painter(self.image, cfg)
        old.run()
        for sid in old.ids():
            for x, y in old.stroke(sid).points:
                self.assertEqual((x, y), (round(x), round(y)))

    def test_edit(self):
        painter = pbr.Painter(self.image, self.cfg, [[1.0] * 17 for _ in range(13)])
        stroke = pbr.Stroke([(3, 2), (5, 2), (6, 3)], 2, [25, 40, 80])
        sid = painter.insert(stroke, locked=True)
        self.assertEqual(painter.pick(3, 2), sid)
        self.assertTrue(painter.locked(sid))
        self.assertFalse(painter.reactivate(sid))
        self.assertEqual(painter.stroke(sid).color, [25, 40, 80])
        painter.set_weights(pbr.Weights(appearance=3))
        self.assertEqual(painter.appearance_weights(), [3.0] * 221)
        painter.set_weight_map([0] * 221)
        self.assertEqual(painter.energy().appearance, 0)
        painter.set_weight_map()
        self.assertGreater(painter.energy().appearance, 0)
        painter.set_canvas(self.image)
        painter.erase(sid)
        self.assertAlmostEqual(painter.energy().appearance, 0)
        with self.assertRaises(IndexError):
            painter.stroke(sid)

    def test_video(self):
        d = pbr.estimate_flow(self.image, self.image)
        self.assertEqual(d.shape, (13, 17, 2))
        self.assertEqual(memoryview(d).format, "f")
        self.assertFalse(any(dv for row in memoryview(d).tolist() for v in row for dv in v))
        p = pbr.Painter(self.image, self.cfg)
        sid = p.insert(pbr.Stroke([[8, 8]], 1, (255, 0, 0)), True)
        memoryview(d)[8, 8, 0] = 2.0
        p.advance(self.image, flow=d)
        self.assertEqual(p.stroke(sid).points, [[10, 8]])
        p.run(video=True)
        self.assertGreater(p.stats().proposals, 0)
        self.assertTrue(p.locked(sid))

    def test_validation(self):
        for bad in (
            b"invalid",
            memoryview(bytearray(20)).cast("B", (2, 10)),
            memoryview(bytearray(16)).cast("B", (2, 2, 4)),
            memoryview(array("f", [0.0] * 12)).cast("B").cast("f", (2, 2, 3)),
        ):
            with self.assertRaises(ValueError):
                pbr.paint(bad)
        with self.assertRaises(ValueError):
            pbr.Image.from_bytes(2, 2, b"too short")
        with self.assertRaises(ValueError):
            pbr.Painter(self.image, pbr.Settings(window=4))
        with self.assertRaises(ValueError):
            pbr.Painter(self.image, weight_map=[[1.0] * 13 for _ in range(17)])
        p = pbr.Painter(self.image)
        with self.assertRaises(ValueError):
            p.set_weights(pbr.Weights(membrane=math.nan))
        with self.assertRaises(ValueError):
            p.advance(self.image, [(math.inf, 0)] * 221)
        with self.assertRaises(ValueError):
            p.set_canvas(pbr.Image(1, 1))

    def test_optional_numpy(self):
        try:
            import numpy as np
        except ImportError:
            self.skipTest("NumPy is optional")
        source = np.asarray(self.image)[::-1, ::2, ::-1]
        view = pbr.Image.from_buffer(source)
        self.assertTrue(np.array_equal(np.asarray(view), source))
        weights = np.ones((13, 9), dtype=np.float32)[:, ::-1]
        p = pbr.Painter(source, self.cfg, weights)
        p.run()
        result = np.asarray(p.render())
        self.assertEqual(result.dtype, np.uint8)
        self.assertEqual(result.shape, source.shape)
        self.assertTrue(np.array_equal(result, np.asarray(pbr.paint(
            source.copy(), self.cfg, weights.astype(np.float64)
        ))))
        p.advance(source, np.zeros((13, 9, 2), dtype=np.float32)[:, ::-1])
        with self.assertRaises(ValueError):
            pbr.paint(source.astype(np.float32))


if __name__ == "__main__":
    unittest.main()
