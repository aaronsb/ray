"""Run with python3 tests/wind_fetch.py BUILD_DIR. The sampler only needs the CPU."""
import json
import math
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest


build = Path(sys.argv.pop(1)).resolve() if len(sys.argv) > 1 else Path("build").resolve()
sampler = build / "wind_fetch"
tool = Path(__file__).resolve().parents[1] / "tools/liquid/fetch.py"
ocean = "1-plates-sea1@0,0,100,0,0"
coast = "1-plates-sea0.11@27.6936909,-86.8752053,194.65,58.95,-11.30"


def sample(address, *args):
    return json.loads(subprocess.check_output([sampler, address, *map(str, args)], timeout=30))


class Fetch(unittest.TestCase):
    def test_selected_point(self):
        terrain = coast.split("@")[0]
        dry = sample("--point", terrain, 27.6936909, -86.8752053, 2)
        # This point lies 900 m along the saved camera's bearing. A point
        # query must never move a dry selection to this nearby patch of sea.
        wet = sample("--point", terrain, 27.697865396337683, -86.86737370363295, 2)
        for point in (dry, wet):
            self.assertEqual((point["provider"], point["revision"], point["terrain"]), ("ray.terrain", 1, terrain))
            self.assertEqual((point["radiusM"], point["cellM"], point["referenceRadiusM"]), (0, 2, 6371000))
            self.assertEqual(point["seaFraction"], .11)
            self.assertNotIn("map", point)
        self.assertEqual((dry["latitudeDeg"], dry["longitudeDeg"]), (27.6936909, -86.8752053))
        self.assertIs(dry["seaCovered"], False)
        self.assertEqual(dry["depthM"], 0)
        self.assertGreater(dry["groundM"], dry["seaLevelM"])
        self.assertEqual(dry["seaLevelM"], wet["seaLevelM"])
        self.assertIs(wet["seaCovered"], True)
        self.assertGreater(wet["depthM"], 0)
        self.assertAlmostEqual(wet["depthM"], wet["seaLevelM"] - wet["groundM"])

    def test_uniform_and_invalid_points(self):
        land = sample("--point", "1", 0, 0)
        self.assertIsNone(land["seaLevelM"])
        self.assertIs(land["seaCovered"], False)
        self.assertEqual(land["cellM"], 16)
        sea = sample("--point", "1-plates-sea1", 90, 180)
        self.assertEqual(sea["seaLevelM"], 0)
        self.assertIs(sea["seaCovered"], True)
        self.assertEqual(sea["depthM"], sea["assumedDepthM"])
        for args in [("--point", "1-map-unknown", 0, 0), ("--point", "1", 91, 0),
                     ("--point", "1", 0, -181), ("--point", "1", 0, "nan"),
                     ("--point", "1", 0, 0, 0), ("--point", "1", 0), ("1@0,0,0", 9)]:
            result = subprocess.run([sampler, *map(str, args)], capture_output=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertFalse(result.stdout)

    def test_legacy_and_extended(self):
        before = sample(ocean, 9)
        after = sample(ocean, 9, 9.81, 1000, .0728, 0)
        self.assertEqual({key: after[key] for key in before}, before)
        self.assertNotIn("seaFraction", before)
        self.assertEqual(after["seaFraction"], 1)
        self.assertNotIn("contrast", before)
        self.assertEqual(after["contrast"]["status"], "unavailable")
        self.assertIn("edge", after["contrast"]["reason"])
        point = after["probe"]
        self.assertTrue(point["valid"] and point["edge"] and point["directEdge"])
        self.assertEqual((point["eastM"], point["northM"]), (0, 900))
        # Northbound wind traces south across the camera to the map boundary.
        self.assertEqual(point["directFetchM"], 6000)
        south = sample(ocean, 9, 9.81, 1000, .0728, 180)["probe"]
        self.assertLess(south["directFetchM"], point["directFetchM"])

    def test_one_input_at_a_time(self):
        base = sample(ocean, 9, 9.81, 1000, .0728, 65)
        for gravity, density, tension in [(2, 1000, .0728), (9.81, 600, .0728), (9.81, 1000, .03)]:
            other = sample(ocean, 9, gravity, density, tension, 65)
            self.assertEqual(base["map"], other["map"])
            self.assertEqual(base["probe"]["fetchM"], other["probe"]["fetchM"])
            self.assertNotEqual(base["probe"]["heightRmsM"], other["probe"]["heightRmsM"])
            self.assertEqual(other["model"]["gravityMps2"], gravity)
            self.assertEqual(other["model"]["densityKgM3"], density)
            self.assertAlmostEqual(other["model"]["tensionNPerM"], tension)
        calm = sample(ocean, 0, 2, 600, .03, 65)["probe"]
        self.assertTrue(calm["valid"])
        for metric in ("heightRmsM", "totalSlopeVariance", "longWaveSlopeVariance"):
            self.assertEqual(calm[metric], 0)

    def test_visible_coast(self):
        with TemporaryDirectory() as tmp:
            page = Path(tmp) / "coast.html"
            subprocess.check_call([sys.executable, tool, coast, "--build", build, "-o", page,
                                   "--gravity", "2", "--density", "600", "--tension", ".03", "--toward", "65"])
            data, _ = json.JSONDecoder().raw_decode(page.read_text().split("const data = ", 1)[1])
        self.assertEqual(data["seaFraction"], .11)
        self.assertEqual(data["model"]["gravityMps2"], 2)
        point = data["probe"]
        self.assertTrue(point["valid"])
        self.assertFalse(point["edge"])
        self.assertAlmostEqual(math.hypot(point["eastM"], point["northM"]), 900)
        self.assertEqual(point["directFetchM"], 496)
        self.assertAlmostEqual(point["fetchM"], 572.20433929)
        self.assertGreater(point["heightRmsM"], 0)
        self.assertEqual(data["contrast"]["status"], "available")
        short, long = (data["contrast"][name] for name in ("sheltered", "open"))
        for p in (short, long):
            self.assertTrue(p["valid"])
            self.assertFalse(p["edge"] or p["directEdge"])
            self.assertGreater(p["heightRmsM"], 0)
            self.assertAlmostEqual(math.degrees(math.atan2(p["eastM"] - point["eastM"],
                                                          p["northM"] - point["northM"])) % 180, 65)
        for key in ("fetchM", "directFetchM"):
            self.assertGreaterEqual(long[key], 2 * short[key])

    def test_dry_grid(self):
        dry = sample("1-plates-sea0.03@0,0,100,0,0", 9, 1, 600, .02, 0)
        self.assertEqual(dry["probe"], {"valid": False})
        self.assertEqual(dry["contrast"]["status"], "unavailable")

    def test_replay_applied_tension(self):
        minimum = sample(ocean, 9, 9.81, 1000, .0001, 65)
        replay = sample(ocean, 9, 9.81, 1000, minimum["model"]["tensionNPerM"], 65)
        self.assertEqual(replay, minimum)

    def test_invalid_inputs(self):
        for args in [("nan", 1, 100, .03, 0), (9, 0, 100, .03, 0), (9, 10, 9, .03, 0),
                     (9, 10, 500, 0, 0), (9, 10, 500, .03, 360), (9, 10, 500)]:
            result = subprocess.run([sampler, ocean, *map(str, args)], capture_output=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertFalse(result.stdout)


if __name__ == "__main__":
    unittest.main()
