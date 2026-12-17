"""Check the generated pages, including local media, navigation and anchors."""
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import unquote, urljoin, urlparse


class Page(HTMLParser):
    def __init__(self, path):
        super().__init__()
        self.ids = set()
        self.links = []
        self.feed(path.read_text())
        self.close()

    def handle_starttag(self, tag, attrs):
        for key, value in attrs:
            if key == "id":
                self.ids.add(value)
            if key in ("href", "src") and value:
                self.links.append(value)


site = Path("build/site").resolve()
pages = {p: Page(p) for p in site.rglob("*.html") if p.name != "404.html"}
errors = []
for page, content in pages.items():
    for target in content.links:
        url = urlparse(urljoin(page.as_uri(), target))
        if url.scheme != "file":
            continue
        path = Path(unquote(url.path))
        if path.is_dir():
            path /= "index.html"
        if not path.is_relative_to(site) or not path.is_file() or (
            path in pages and url.fragment and unquote(url.fragment) not in pages[path].ids
        ):
            errors.append(f"{page.relative_to(site)} links to missing {target}")

if errors:
    raise SystemExit("\n".join(errors))
print(f"Checked {len(pages)} pages and their local links.")
