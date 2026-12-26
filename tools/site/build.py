"""Build the Pages artifact from the same Markdown readers see on GitHub."""
from hashlib import sha256
import os
from pathlib import Path
import re
import shutil
from subprocess import run
import sys

root = Path(__file__).resolve().parents[2]
os.chdir(root)
tools = Path("tools/site")
packages = tools / "node_modules"
stage = Path("build/pages/docs")
source = Path("docs")
spz = Path("build/pages/basic.spz")
with spz.open("rb") as stream:
    digest = sha256(stream.read()).hexdigest()
if digest != "15356e6b14b8bc2deea540df830068d917c59cfa4470b08bb3f9db4363e54d19":
    sys.exit("Expected basic.spz from the splat-basic-v1 release")

# Keep repository links useful on both GitHub and the Pages project subpath.
extra = {Path("README.md"): Path("start.md"), Path("scenes/assets/README.md"): Path("assets.md")}


def rewrite(page, target, match):
    link = match[1]
    if ":" in link or link.startswith("#"):
        return match[0]
    file, sep, anchor = link.partition("#")
    path = Path(os.path.normpath(page.parent / file))
    if path in extra or path.is_relative_to(source):
        local = extra[path] if path in extra else path.relative_to(source)
        url = os.path.relpath(local, target.parent)
    else:
        if not path.exists():
            sys.exit(f"Broken repository link in {page} to {path}")
        kind = "tree" if path.is_dir() else "blob"
        url = f"https://github.com/splativerse/ray/{kind}/main/{path}"
    return f"]({url}{sep}{anchor})"


if stage.exists():
    shutil.rmtree(stage)
shutil.copytree(source, stage)
for page in [*source.rglob("*.md"), *extra]:
    target = extra[page] if page in extra else page.relative_to(source)
    text = re.sub(r"\]\(([^)]+)\)", lambda m: rewrite(page, target, m), page.read_text())
    if page.name == "rays-and-splats.md":
        text += '\n<link rel="stylesheet" href="katex/katex.min.css">\n<script type="module" src="math.js"></script>\n'
    (stage / target).write_text(text)
for name in ["index.md", "launch.js", "ray.css", "ray.svg"]:
    shutil.copy(tools / name, stage)
run(["zensical", "build", "--clean", "--strict"], check=True)

site = Path("build/site")
run([packages / ".bin/esbuild", tools / "viewer.js", tools / "math.js", "--bundle",
     "--format=esm", "--minify", "--outdir=build/site"], check=True)
katex = packages / "katex/dist"
shutil.copytree(katex / "fonts", site / "katex/fonts", dirs_exist_ok=True)
shutil.copy(katex / "katex.min.css", site / "katex")
with (site / "licenses.txt").open("w") as out:
    for name in ["@sparkjsdev/spark", "three", "katex"]:
        print(name, (packages / name / "LICENSE").read_text(), sep="\n\n", file=out)

shutil.copy(spz, site)
