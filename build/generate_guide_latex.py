"""Regenerate the offline Computer Modern display equations using LaTeX and dvisvgm."""
import os
from pathlib import Path
import re
from itertools import groupby
import shutil
import subprocess
import tempfile
import xml.etree.ElementTree as ET


EQUATIONS = [
    r"|I_{\mathrm{D}}|^{1/2} = m V_{\mathrm{GS}} + b \qquad V_{\mathrm{TH}} = -\dfrac{b}{m} \qquad \mu_{\mathrm{sat}} = \dfrac{2m^2}{C_{\mathrm{ox}}(W/L)}",
    r"|I_{\mathrm{D}}| = m V_{\mathrm{GS}} + b \qquad V_{\mathrm{TH}} = -\dfrac{b}{m} \mp \dfrac{|V_{\mathrm{DS}}|}{2} \qquad \mu_{\mathrm{lin}} = \dfrac{|m|}{C_{\mathrm{ox}}(W/L)|V_{\mathrm{DS}}|}",
    r"\log_{10}|I_{\mathrm{D}}| = s V_{\mathrm{GS}} + c \qquad \mathrm{SS} = \dfrac{1000}{|s|}\;\mathrm{mV/dec} \qquad |I_{\mathrm{D}}| \ge 3|I_{\mathrm{G}}|",
    r"\Delta V_{\mathrm{TH}} = \operatorname{median}_{\log I}\!\left[V_{\mathrm{GS}}^{\mathrm{rev}} - V_{\mathrm{GS}}^{\mathrm{fwd}}\right]",
    r"C_{\mathrm{ox}}^{-1} = \sum_i \dfrac{t_i}{\varepsilon_0 \varepsilon_{\mathrm{r},i}}",
    r"|I_{\mathrm{D}}| = g_{\mathrm{ohmic}}|V_{\mathrm{DS}}| + I_0 \qquad |V_{\mathrm{DS}}| \le 0.2\;\mathrm{V} \qquad R_{\mathrm{on}} = \dfrac{1}{g_{\mathrm{ohmic}}}",
    r"|I_{\mathrm{D}}| = g_{\mathrm{ds}}|V_{\mathrm{DS}}| + I_0 \qquad r_{\mathrm{o}} = \dfrac{1}{|g_{\mathrm{ds}}|} \qquad V_{\mathrm{A}} = \dfrac{I_0}{g_{\mathrm{ds}}} \qquad \lambda = \dfrac{g_{\mathrm{ds}}}{I_0}",
    r"R_{\mathrm{tot}}\cdot W = m L + b \qquad R_{\mathrm{sh}} = 10^{4}\,m \qquad R_{\mathrm{c}}\cdot W = \dfrac{b}{2}",
    r"L_{\mathrm{T}}\;[\mu\mathrm{m}] = \dfrac{10^{4}\,R_{\mathrm{c}}\cdot W}{R_{\mathrm{sh}}}",
    r"\mu_0 = \dfrac{1}{C_{\mathrm{ox}}}\left|\dfrac{\mathrm{d}(1/R_{\mathrm{sh}})}{\mathrm{d}V_{\mathrm{GS}}}\right|",
    r"r_{\mathrm{lin}} = 100\,\dfrac{I_{\mathrm{on}}-I_0}{|V_{\mathrm{pk}}\,m_{\mathrm{lin}}|}\qquad r_{\mathrm{sat}} = 100\left(\dfrac{\sqrt{I_{\mathrm{on}}}-\sqrt{I_0}}{|V_{\mathrm{pk}}\,m_{\mathrm{sat}}|}\right)^2",
    r"\mathrm{SD} = \sqrt{\dfrac{\sum_i(x_i-\bar x)^2}{n-1}} \qquad \mathrm{CoV} = 100\,\dfrac{\mathrm{SD}}{\bar x} \qquad \mathrm{GSD} = \exp\!\left(\mathrm{SD}(\ln x)\right)",
]
ROOT = Path(__file__).resolve().parents[1]
SVG = "{http://www.w3.org/2000/svg}"
HREF = "{http://www.w3.org/1999/xlink}href"
UNITS = 32


def resolve_tool(tool):
    tex_bin = os.environ.get("TEX_BIN")
    if tex_bin:
        for name in (tool + ".exe", tool):
            candidate = Path(tex_bin) / name
            if candidate.is_file():
                return str(candidate)
    found = shutil.which(tool)
    if found:
        return found
    raise FileNotFoundError(f"{tool} not found on PATH (or set TEX_BIN to the TeX bin directory)")


def run(tool, args, work):
    subprocess.run([resolve_tool(tool), *args], cwd=work, check=True,
                   stdin=subprocess.DEVNULL, timeout=90)


def typeset(work):
    pages = "\n\\newpage\n".join(r"\noindent$\displaystyle " + eq + "$" for eq in EQUATIONS)
    preamble = r"""\documentclass{article}
\usepackage{amsmath}
\pagestyle{empty}
\begin{document}
"""
    (work / "math.tex").write_text(preamble + pages + "\n\\end{document}\n", encoding="ascii")
    run("latex", ["-interaction=nonstopmode", "-halt-on-error", "math.tex"], work)
    run("dvisvgm", ["--no-fonts", "--exact", "--page=1-", "--output=row-%p.svg", "math.dvi"], work)


def quantize(value):
    return round(value * UNITS)


def outline(path):
    # dvisvgm's absolute SVG commands. Convert smooth curves to explicit controls.
    tokens = re.findall(r"[A-Za-z]|-?(?:\d*\.\d+|\d+)", path)
    if "".join(tokens) != "".join(path.split()):
        raise ValueError(f"Unrecognized SVG path: {path}")
    tokens = iter(tokens)
    pen = control = 0j

    def point():
        return complex(float(next(tokens)), float(next(tokens)))

    commands = []
    for op in tokens:
        if op == "Z":
            continue  # Every glyph contour is closed by the renderer.
        if op == "M" or op == "L":
            pts = [point()]
        elif op == "H" or op == "V":
            axis = float(next(tokens))
            pts = [complex(axis, pen.imag) if op == "H" else complex(pen.real, axis)]
            op = "L"
        elif op == "C" or op == "S":
            a = point() if op == "C" else 2 * pen - control
            b, end = point(), point()
            control = b
            # Degree reduction. For this quadratic the cubic error is
            # 3*t*(1-t)*(1-2*t)*d, whose peak magnitude is |d| / sqrt(12).
            q = (3 * (a + b) - pen - end) / 4
            d = a - (pen + 2 * q) / 3
            if abs(d) < .13:  # less than 0.04 pt deviation from the original cubic
                op, pts = "Q", [q, end]
            else:
                op, pts = "C", [a, b, end]
        else:
            raise ValueError(f"Unsupported dvisvgm command {op}")
        commands.append((op, pts))
        pen = pts[-1]
        if op in ("L", "M"):
            control = pen

    # A run header encodes the operation in two high bits and the count in six.
    # Delta-code successive control/end points in 1/32 pt, using a signed byte
    # for small deltas and a 0x80 escape plus a little-endian int16 otherwise.
    data = bytearray()
    x = y = 0
    for op, run in groupby(commands, key=lambda item: item[0]):
        points = list(run)
        for start in range(0, len(points), 63):
            chunk = points[start:start + 63]
            data.append(("MLQC".index(op) << 6) + len(chunk))
            for _, pts in chunk:
                for p in pts:
                    u, v = quantize(p.real), quantize(p.imag)
                    for delta in (u - x, v - y):
                        if -127 <= delta <= 127:
                            data.append(delta & 255)
                        else:
                            data.append(128)
                            data.extend(delta.to_bytes(2, "little", signed=True))
                    x, y = u, v
    return bytes(data)


def generate(work):
    glyphs, placements, rules, rows = {}, [], [], []
    for file in sorted(work.glob("row-*.svg"), key=lambda p: int(p.stem[4:])):
        root = ET.parse(file).getroot()
        x, y, width, height = map(float, root.attrib["viewBox"].split())
        defs = {p.attrib["id"]: p.attrib["d"] for p in root.find(SVG + "defs")}
        first, first_rule = len(placements), len(rules)
        for el in root.find(SVG + "g"):
            if "transform" in el.attrib:
                raise ValueError("Unsupported transformed glyph or rule")
            u, v = quantize(float(el.attrib["x"]) - x), quantize(float(el.attrib["y"]) - y)
            if el.tag == SVG + "use":
                path = defs[el.attrib[HREF][1:]]
                glyph = glyphs.setdefault(path, len(glyphs))
                placements.append((u, v, glyph))
            elif el.tag == SVG + "rect":
                rules.append((u, v, quantize(float(el.attrib["width"])), quantize(float(el.attrib["height"]))))
            else:
                raise ValueError(f"Unsupported dvisvgm element {el.tag}")
        rows.append((quantize(width), quantize(height), first, len(placements) - first,
                     first_rule, len(rules) - first_rule))
    if len(rows) != len(EQUATIONS):
        raise ValueError("Missing TeX output pages")

    paths, offsets = bytearray(), [0]
    for path in glyphs:
        paths.extend(outline(path))
        offsets.append(len(paths))

    lines = ["// Generated by build/generate_guide_latex.py from AMS Computer Modern Type 1 outlines (SIL OFL 1.1; see THIRD_PARTY_NOTICES.md).",
             "#pragma once", '#include "platform/paint.h"', "", "namespace px::latex {",
             "struct Rule { int16_t x, y, w, h; };",
             "struct Row { uint16_t w, h, firstGlyph, glyphCount, firstRule, ruleCount; };",
             "inline constexpr float units = 32;", ""]

    def array(name, values, per_line):
        lines.append(f"inline constexpr {name}[] = {{")
        for i in range(0, len(values), per_line):
            lines.append("    " + ", ".join(values[i:i + per_line]) + ",")
        lines.append("};")

    def records(values):
        return ["{" + ", ".join(map(str, row)) + "}" for row in values]

    array("uint8_t paths", [str(i) for i in paths], 24)
    array("uint16_t offsets", [str(i) for i in offsets], 12)
    array("GlyphPlacement placements", records(placements), 5)
    array("Rule rules", records(rules), 4)
    array("Row rows", records(rows), 2)
    lines.extend(["static_assert(sizeof(paths) + sizeof(offsets) + sizeof(placements) +",
                  "              sizeof(rules) + sizeof(rows) < 16384);", "} // namespace px::latex", ""])
    size = len(paths) + 2 * len(offsets) + 6 * len(placements) + 8 * len(rules) + 12 * len(rows)
    print(f"{len(rows)} rows, {len(glyphs)} glyphs, {len(placements)} placements, {len(rules)} rules, {size} bytes")
    if size >= 16384:
        raise ValueError("Guide equation data exceeds its budget")
    header = ROOT / "src/ui/guide_latex.h"
    formatted = subprocess.run(["clang-format", f"--assume-filename={header}"], check=True,
                               input="\n".join(lines).encode("ascii"), stdout=subprocess.PIPE)
    header.write_bytes(formatted.stdout)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        typeset(work)
        generate(work)
