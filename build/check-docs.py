"""Verify the checkout, tagged history and gallery against a clean Studio preview build."""
from functools import reduce
from itertools import zip_longest
from pathlib import Path
import argparse
import csv
import math
import posixpath
import re
import subprocess
import tempfile

from PIL import Image, ImageChops, ImageStat


ROOT = Path(__file__).resolve().parents[1]


def require(ok, message):
    if not ok:
        raise ValueError(message)


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT, encoding="utf-8").splitlines()


def releases(docs):
    header = (ROOT / "src/core/version.h").read_text()
    version = ".".join(re.search(r"format\((\d+), (\d+), (\d+)\)", header).groups())
    for path in ("README.md", "ARCHITECTURE.md", "UI_DESIGN.md", "docs/manual.md"):
        require(re.match(rf"# ParamEx {re.escape(version)}(?:\s|$)", docs[path]), f"Wrong version in {path}")
    tags = git("for-each-ref", "--sort=-version:refname", "refs/tags/v*",
               "--format=%(refname:short) %(creatordate:short)")
    notes = re.findall(r"^## \[([\d.]+)\] - (\d{4}-\d\d-\d\d)$", docs["CHANGELOG.md"], re.M)
    require(notes and notes[0][0] == version, "Missing release entry")
    require(tags, "No release tags found. Fetch the published tags.")
    expected = [f"v{v} {day}" for v, day in notes]
    if expected[0] not in tags:
        require(not tags[0].startswith(f"v{version} "), f"Git tag {tags[0]} disagrees with changelog {expected[0]}")
        expected = expected[1:]  # The version on the branch may still be awaiting its tag.
    # Published tags form a contiguous prefix. Older local tags may be absent.
    for tag, entry in zip_longest(tags, expected[:len(tags)], fillvalue="<no entry>"):
        require(tag == entry, f"Git tag {tag} disagrees with changelog {entry}")
    print(f"PASS ParamEx {version}, {len(tags)} tagged releases, {len(notes)} entries")


def references(docs, files, previews):
    sources = "\n".join((ROOT / p).read_text(encoding="utf-8") for p in files
                        if p.endswith((".cpp", ".h")) and p.startswith(("src/", "tests/")))
    urls, paths, symbols, images = set(), set(), set(), set()
    for path, text in docs.items():
        prose = re.sub(r"^```.*?^```", "", text, flags=re.M | re.S)
        for link in re.findall(r"\]\(([^)]+)\)", prose):
            if link.startswith("https://"):
                urls.add(link)
                continue
            name, _, anchor = link.partition("#")
            dest = posixpath.normpath(posixpath.join(posixpath.dirname(path), name)) if name else path
            require(dest in files, f"{path} has a broken link to {link}")
            if anchor:
                titles = re.findall(r"^#+ (.+)$", docs[dest], re.M)
                slugs = {re.sub(r"[^\w\- ]", "", title.lower()).replace(" ", "-") for title in titles}
                require(anchor in slugs, f"{path} has a broken anchor in {link}")
            if dest.startswith("docs/images/"):
                images.add(dest)
            paths.add(dest)
        for p in re.findall(r"(?<![\w/])(?:src|tests|build|resources|dist)/(?:[\w./-]+)", text.replace("\\", "/")):
            p = p.rstrip("./")
            require(p in files or any(f.startswith(p + "/") for f in files) or
                    (p.startswith("dist/") and (ROOT / p).is_file()), f"{path} cites missing {p}")
            paths.add(p)
        for token in re.findall(r"`([^`\n]+)`", prose):
            if token.startswith("preview-"):
                require((previews / token).is_file(), f"Missing {token}")
            elif re.fullmatch(r"[\w:]+", token) and token not in {"LICENSE", "amsfonts"}:
                if token == "IFileDialog::Show":
                    require("IFileDialog" in sources and "dialog->Show(owner)" in sources, "Wrong picker owner")
                else:
                    require(re.search(rf"\b{re.escape(token)}\b", sources), f"{path} cites missing {token}")
                symbols.add(token)
    print(f"PASS {len(docs)} documents, {len(paths)} paths and all local anchors")
    print("Checked symbols and fields:", ", ".join(sorted(symbols)))
    print("External sources for separate network verification:", ", ".join(sorted(urls)))
    return images


def layer_graph(text):
    rules = (ROOT / "build/check-source.ps1").read_text()
    graph = text.split("```mermaid\n", 1)[1].split("```", 1)[0]
    allowed = {(layer, dep) for layer, group in re.findall(r"^    (\w+) = @\((.*)\)$", rules, re.M)
               if layer != "tests" for dep in re.findall(r"'(\w+)'", group)}
    edges = re.findall(r"^    (\w+)(?:\[.*?\])? --> (\w+)", graph.lower(), re.M)
    require(allowed and set(edges) == allowed, f"Layer diagram disagrees with build rules: {allowed ^ set(edges)}")
    print(f"PASS layer diagram matches {len(allowed)} permitted production edges")


def palette(text, all_docs):
    header = (ROOT / "src/ui/studio_impl.h").read_text(encoding="utf-8")
    names = header.split("enum Ink : uint8_t {", 1)[1].split("inkCount,", 1)[0]
    keys = re.findall(r"\w+", names)
    cpp = (ROOT / "src/ui/studio.cpp").read_text(encoding="utf-8")
    table = cpp.split("themeColors[2][inkCount] = {", 1)[1].split("};", 1)[0]
    colors = re.findall(r"0x([a-f0-9]+)", table)
    require(len(colors) == len(keys) * 2, "Expected two complete ink tables")
    tokens = set(re.findall(r"#([a-f0-9]{6})\b", all_docs.lower()))
    require(tokens and tokens <= set(colors), f"Unknown palette tokens: {tokens - set(colors)}")

    def luminance(rgb):
        channels = [int(rgb[i:i+2], 16) / 255 for i in (0, 2, 4)]
        linear = [v / 12.92 if v <= .04045 else ((v + .055) / 1.055) ** 2.4 for v in channels]
        return sum(v * w for v, w in zip(linear, (.2126, .7152, .0722)))

    def floor(c, pairs):
        def ratio(a, b):
            lo, hi = sorted((luminance(c[a]), luminance(c[b])))
            return (hi + .05) / (lo + .05)
        return min(ratio(*pair) for pair in pairs)

    pairs = [
        [(a, b) for a in ("primary", "muted", "shade") for b in ("bg", "railBg", "surface", "raised", "selectedFill")],
        [("okInk", "okFill"), ("warnInk", "warnFill"), ("rose", "errorFill"), ("infoInk", "infoFill")],
        [("actionInk", "accent"), ("actionInk", "shade")],
        [(a, "surface") for a in ("primary", "muted", "warnInk", "errorInk")],
        [(a, "surface") for a in ("seriesOne", "cyan", "okInk", "rose", "violet", "warnInk")],
    ]
    for group in pairs:
        light, dark = (floor(dict(zip(keys, colors[i:])), group) for i in (0, len(keys)))
        minimum = 3 if group == pairs[-1] else 4.5
        require(min(light, dark) >= minimum, f"Contrast violation in {group}")
        require(f"| {light:.2f} | {dark:.2f} |" in text, f"Contrast changed to {light:.2f} / {dark:.2f}")
        print(f"PASS contrast for {group[0]} and peers: Light {light:.2f}, Dark {dark:.2f}")
    print(f"PASS {len(tokens)} distinct RGB tokens")


def gallery(previews, links, text, allow_font_drift=False):
    shots = {"transfer": "light-transfer", "dark": "dark-transfer", "output": "light-output",
             "tlm": "light-tlm", "welcome": "light-welcome"}
    expected = {f"docs/images/{key}.png" for key in shots}
    actual = {p.relative_to(ROOT).as_posix() for p in (ROOT / "docs/images").glob("*.png")}
    require(expected == links == actual, "Missing, unreferenced or unexpected gallery PNG")

    def pixels(path):
        with Image.open(path) as img:
            dpi = img.info.get("dpi")
            require(img.format == "PNG" and img.size == (2560, 1600), f"Wrong format or size in {path}")
            require(dpi and all(abs(d - 192) < .02 for d in dpi), f"Wrong PNG density in {path}: {dpi}")
            return img.convert("RGBA")

    for key, stem in shots.items():
        name = f"preview-qa-{stem}-192.png"
        image = f"docs/images/{key}.png"
        require(f"]({image}) | `{name}`" in text, f"Wrong gallery mapping for {key}")
        diff = ImageChops.difference(pixels(ROOT / image), pixels(previews / name))
        total = math.prod(diff.size)
        bands = diff.split()
        # Count a pixel once even when several channels differ. Alpha must match exactly.
        changed = total - reduce(ImageChops.lighter, bands).histogram()[0]
        mae = sum(ImageStat.Stat(diff).sum[:3]) / (3 * total)
        stats = f"{changed}/{total} differing pixels, RGB MAE {mae}"
        require(not bands[3].getbbox(), f"Preview alpha differs for {image}, {stats}")
        require(changed == 0 or (allow_font_drift and changed * 100 <= total and mae <= 0.5),
                f"Preview pixels differ for {image}, {stats}")
        print(f"PASS {image} vs {name}, 2560 x 1600, 192 DPI, {stats}")


def example(manual, readme):
    args = ["--extract", "output.csv", "--out", "report"]
    command = 'start /wait "" ParamEx.exe ' + " ".join(args)
    require(command in readme and command in manual, "Worked example and quick start disagree")
    data = re.search(r"```csv\n(.*?)```", manual, re.S).group(1)
    with tempfile.TemporaryDirectory(prefix="ParamEx example ") as directory:
        root = Path(directory)
        (root / "output.csv").write_text(data, encoding="utf-8")
        subprocess.run([ROOT / "dist/ParamEx.exe", *args], cwd=root, check=True, timeout=30)
        report = root / "report"
        require({p.name for p in report.iterdir()} ==
                {"results.xlsx", "Results.csv", "Summary.csv", "Diagnostics.csv", "session.paramex"},
                "Unexpected bundle contents")
        with (report / "Results.csv").open(encoding="utf-8-sig", newline="") as stream:
            rows = {row["Metric"]: row for row in csv.DictReader(stream)}
        scale = {"µS": 1e-6, "nS": 1e-9, "Ω": 1, "V": 1}
        for key, expected in {"g_ohmic": 20e-6, "gds": 1e-6, "Ron": 50e3, "ro": 1e6, "VA": 7}.items():
            row = rows[key]
            value = float(row["Value"]) * scale[row["Unit"]]
            require(math.isclose(value, expected, rel_tol=1e-10), f"{key} = {value}, expected {expected}")
        print("PASS manual example: five bundle files, 20 µS, 1 µS, 50 kΩ, 1 MΩ and 7 V")


def main(previews, allow_font_drift=False):
    files = set(git("ls-files"))
    docs = {p: (ROOT / p).read_text(encoding="utf-8") for p in files if p.endswith(".md")}
    releases(docs)
    links = references(docs, files, previews)
    layer_graph(docs["ARCHITECTURE.md"])
    palette(docs["UI_DESIGN.md"], "\n".join(docs.values()))
    gallery(previews, links, docs["UI_DESIGN.md"], allow_font_drift)
    example(docs["docs/manual.md"], docs["README.md"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("previews", type=Path)
    parser.add_argument("--allow-font-drift", action="store_true",
                        help="Allow Windows font rasterization differences up to 1%% of pixels and 0.5 RGB MAE.")
    args = parser.parse_args()
    main(args.previews.resolve(), args.allow_font_drift)
