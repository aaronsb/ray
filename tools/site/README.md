# Ray documentation site

The [Pages workflow](../../.github/workflows/pages.yml) builds Zensical from
the existing Markdown and tests local links on pull requests. A successful
build on `main` publishes the site. The workflow copies the prebuilt SPZ
after a checksum check. Only the visitor's browser renders the scene.

To preview locally, use Python 3.13 in a virtual environment, Node 24 and the
GitHub CLI. Run these commands at the repository root.

```sh
python -m pip install -r tools/site/requirements.txt
npm ci --prefix tools/site --ignore-scripts
gh release download splat-basic-v1 --pattern basic.spz --dir build/pages
python tools/site/build.py
python tools/site/check_links.py
python -m http.server 8000 --bind 127.0.0.1 --directory build/site
```

## Updating the example

Create a new PLY in Ray locally. The current example uses
[the 24-view sweep](../../docs/splats/round-trip.md#capture-the-back-and-the-sky).
The following offline conversion retains the sky inside the SPZ v3 coordinate
range. The viewer scales the result back by five.

```sh
npx --yes @playcanvas/splat-transform@3.13.1 --spz-version 3 build/sweep/basic.ply --scale 0.2 build/pages/basic.spz
sha256sum build/pages/basic.spz
```

Use a new release tag for a new pair of assets. Update the workflow tag,
the checksum and tag in `build.py`, and the download link and description in
`index.md`. Verify the camera presets in `viewer.js` against the new capture.
