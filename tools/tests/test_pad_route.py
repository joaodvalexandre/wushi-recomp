import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import pad_route  # noqa: E402


class PadRouteTest(unittest.TestCase):
    def write(self, text):
        f = tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False, encoding="utf-8")
        f.write(text)
        f.close()
        self.addCleanup(os.unlink, f.name)
        return pad_route.load_routes(f.name)

    def test_includes_and_extra_presses(self):
        routes = self.write("a = 1:start  # first\nb = @a,2:lright:1.5,3:cross@2\n")
        self.assertEqual(pad_route.build(pad_route.expand(routes, "b") + ["4:r2"]), "1:start,2:lright:1.5,3:cross@2,4:r2")

    def test_delay(self):
        self.assertEqual(pad_route.build(["22:start", "26.6:down"], 2.5), "24.5:start,29.1:down")

    def test_errors(self):
        routes = self.write("a = @b\nb = @a\nc = 1:start,x\n")
        with self.assertRaises(ValueError):
            pad_route.expand(routes, "a")
        with self.assertRaises(ValueError):
            pad_route.expand(routes, "c")
        with self.assertRaises(KeyError):
            pad_route.expand(routes, "d")
        with self.assertRaises(ValueError):
            pad_route.build(["5:start", "4:cross"])

    def test_the_routes_file(self):
        routes = pad_route.load_routes()
        for name in routes:
            pad_route.build(pad_route.expand(routes, name))  # every route expands, in time order
        self.assertEqual(
            pad_route.build(pad_route.expand(routes, "tutorial_band")),
            "22:start,26:down,27:cross,31:cross,35:cross,39:cross,43:cross,62:start,66:lright:1.7,67.8:ldown:0.5,"
            "68.4:lright:0.6,69.2:ldown:0.4,69.8:lleft:0.6")


if __name__ == "__main__":
    unittest.main()
