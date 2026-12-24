"""Shared Vulkan checks for the GPU test scripts."""
import os
import re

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


def written(path):
    """Whether a PNG is there to its last byte. The program makes the file first and fills it then."""
    return path.exists() and path.read_bytes()[-8:-4] == b"IEND"
