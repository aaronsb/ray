"""Shared Vulkan checks for the GPU test scripts."""
import os
from pathlib import Path
import re

# The program to test. A build in another place is named by RAY_BIN.
RAY = str(Path(os.environ.get("RAY_BIN", "build/ray")).resolve())

# QVulkanWindow reuses a swapchain semaphore early (GitHub issue #1).
KNOWN = {"VUID-vkQueueSubmit-pSignalSemaphores-00067"}


def environment(**extra):
    # Without this, Qt may send validation errors to the system journal,
    # where a test cannot see them.
    return {**os.environ, "QT_FORCE_STDERR_LOGGING": "1", **extra}


def reports(text):
    return sorted(set(re.findall(r"VUID-[\w-]+", text)) - KNOWN)


def check(run, output):
    found = reports(run.stdout)
    assert run.returncode == 0 and output.exists() and not found, (found, run.stdout)


def land_complete(log):
    """Whether no tile of the land is on its way, by the newest figures of --stats log that tell it.

    A complete view at rest is not drawn any more, and then the figures leave it out."""
    for line in reversed(log.splitlines()):
        if line.startswith("stats ") and " waiting " in line:
            words = line.split()
            waiting, busy, forest = (float(words[words.index(name) + 1]) for name in ("waiting", "busy", "forest"))
            return not waiting and not busy and forest > 0
    return False
