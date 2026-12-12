"""Check the local instruction entries for the supplied checkouts (no build required)."""
import argparse
import re
from pathlib import Path
from urllib.parse import unquote, urlsplit


def check(root):
    entry = root / "AGENTS.md"
    if not entry.is_file():
        yield f"missing {entry}"
        return

    roles = set(root.glob(".codex/agents/*.toml"))
    skills = set(root.glob(".agents/skills/*/SKILL.md"))
    listed = set()
    for source in [entry, *sorted(roles), *sorted(skills)]:
        for link in re.findall(r"\[[^\]\n]+\]\(([^)\n]+)\)", source.read_text()):
            url = urlsplit(link.strip("<>"))
            if url.scheme or url.netloc:
                continue
            target = (source.parent / unquote(url.path)).resolve() if url.path else source
            if source == entry:
                listed.add(target)
            if not target.is_file():
                yield f"{source}: missing {link}"
            elif url.fragment:
                titles = re.findall(r"^#{1,6}\s+(.+)$", target.read_text(), re.MULTILINE)
                anchors = {re.sub(r"[^\w -]", "", title.lower()).replace(" ", "-") for title in titles}
                if unquote(url.fragment) not in anchors:
                    yield f"{source}: missing heading {link}"
    for path in sorted((roles | skills) - listed):
        yield f"{entry}: missing link to {path.relative_to(root)}"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkout", type=Path, nargs="+")
    errors = [error for root in parser.parse_args().checkout for error in check(root.resolve())]
    for error in errors:
        print(error)
    raise SystemExit(bool(errors))
