"""Shared Vulkan checks for the GPU test scripts."""
import os
import re

# QVulkanWindow reuses a swapchain semaphore early (GitHub issue #1).
KNOWN = {"VUID-vkQueueSubmit-pSignalSemaphores-00067"}


def environment(**extra):
    # Without this, Qt may send validation errors to the system journal,
    # where a test cannot see them.
    return {**os.environ, "QT_FORCE_STDERR_LOGGING": "1", **extra}


def check(run, output):
    reports = set(re.findall(r"VUID-[\w-]+", run.stdout)) - KNOWN
    assert run.returncode == 0 and output.exists() and not reports, (sorted(reports), run.stdout)
