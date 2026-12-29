"""Vulkan rollback test. Run from the Ray checkout with an empty evidence directory.

Requires a device normally able to fit the outer grid. Only the staging map
call is refused. The buffers, display mapping, rollback and retries are real.
"""
import argparse
from pathlib import Path
import re

import gpu
from live_splats import Viewer, difference


REFUSED = "land shadow simulated staging map refusal"
MAP = re.compile(r"shadow radius (\d+) m, (\d+) pages, horizon \d+ ms, (\d+) m, (\d+) pages")
SIZE = re.compile(r"Vulkan swapchain (\d+) x (\d+)")


def exercise(folder):
    folder.mkdir(parents=True, exist_ok=True)
    assert not any(folder.iterdir()), f"Use an empty directory for evidence: {folder}"
    scene = folder / "trial.scene"
    sentinel = folder / "refuse"
    sentinel.touch()

    def select(name):
        source = Path("scenes/planet", name + ".scene").resolve(strict=True)
        scene.write_text(f'(include "{source}")\n')

    select("forest")
    with Viewer(scene, "--stats", "log", RAY_LOG_DEVICE="1", RAY_LOG_LAND="1", RAY_LOG_FRAMES="1",
                RAY_TEST_RESIZE="1", RAY_RETAIN_DEVICE="1", RAY_TEST_REFUSE_WIDE_MAP=str(sentinel)) as ray:
        def capture(name, start, wide=False):
            def log():
                # A last map may finish while the previous scene drains.
                return ray.output()[start:].partition("attempt wide")[2]

            def populated():
                for values in reversed(MAP.findall(log())):
                    radius, pages, outer, distant = map(int, values)
                    if radius > 100 and pages and (not wide or (outer > radius and distant)):
                        return radius, pages, outer, distant

            ray.wait(log, 60)
            # The first uploaded shadow grid can predate the detailed trees.
            ray.wait(lambda: gpu.land_complete(log()), 300)
            ray.wait(populated, 120)
            image = ray.save(folder / (name + ".png"))
            assert log().count(REFUSED) == (0 if wide else 1), "Unexpected staging map path"
            if not wide:
                assert all(int(v[2]) == int(v[3]) == 0 for v in MAP.findall(log()))
            print(name, image.size, "local and outer radii (m) and page counts", populated())
            return image.resize((128, 96))

        # Confirm an actual size change on the same device before changing scenes.
        ray.wait(lambda: len(set(SIZE.findall(ray.output()))) >= 2, 60)
        print("Swapchain sizes", SIZE.findall(ray.output()))
        first = capture("forest", 0)
        start = len(ray.output())
        select("ridge")
        ray.send("reload")
        second = capture("ridge", start)
        assert difference(first, second) > 1, "Scene change kept the old picture"

        sentinel.unlink()
        start = len(ray.output())
        select("forest")
        ray.send("reload")
        third = capture("recovered", start, wide=True)
        assert difference(first, third) < difference(second, third), "Return did not recover the forest"
        assert ray.output().count("Vulkan device retained") == 2
        assert "Vulkan device released" not in ray.output()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    exercise(parser.parse_args().directory.resolve())
