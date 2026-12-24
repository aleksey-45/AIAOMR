# -*- coding: utf-8 -*-
"""Rebuild the full AIAOMR logo set from the user-edited mark and the wordmark.

Source geometry (unchanged):
  source/AIAOMR-mark-user-edit.svg   user's latest Inkscape edit of the mark;
                                      A, clef and both dots are taken as-is
  source/AIAOMR-wordmark.svg         wordmark-only outline (154 cubic segments)
"""
from __future__ import annotations

import shutil
import subprocess
from pathlib import Path

from lxml import etree

ROOT = Path(__file__).resolve().parent
SVG = ROOT / "svg"
PNG = ROOT / "png"
SRC = ROOT / "source"
NS = "http://www.w3.org/2000/svg"
WNS = f"{{{NS}}}"
BLACK = "#000000"
PAPER = "#FAF9F6"

def root(viewbox: str, w: str, h: str, title: str, desc: str) -> etree._Element:
    r = etree.Element(WNS + "svg", nsmap={None: NS})
    r.set("version", "1.1")
    r.set("viewBox", viewbox)
    r.set("width", w)
    r.set("height", h)
    r.set("role", "img")
    r.set("aria-labelledby", "logo-title logo-desc")
    t = etree.SubElement(r, WNS + "title")
    t.set("id", "logo-title")
    t.text = title
    d = etree.SubElement(r, WNS + "desc")
    d.set("id", "logo-desc")
    d.text = desc
    return r


def write(r, path: Path):
    etree.ElementTree(r).write(str(path), encoding="utf-8", xml_declaration=True,
                              pretty_print=True)


def add_path(g, d, fill_rule="evenodd"):
    p = etree.SubElement(g, WNS + "path")
    p.set("d", d)
    p.set("fill-rule", fill_rule)


def add_circle(g, cx, cy, r):
    c = etree.SubElement(g, WNS + "circle")
    c.set("cx", f"{cx:.2f}")
    c.set("cy", f"{cy:.2f}")
    c.set("r", f"{r:.2f}")


def read_mark():
    tree = etree.parse(str(SRC / "AIAOMR-mark-user-edit.svg"))
    root = tree.getroot()
    by_id = {p.get("id"): p for p in root.findall(f".//{WNS}path")}
    dots = [(float(c.get("cx")), float(c.get("cy")), float(c.get("r")))
            for c in root.findall(f".//{WNS}circle")]
    return by_id["path1"].get("d"), by_id["path2"].get("d"), dots


def read_wordmark():
    tree = etree.parse(str(SRC / "AIAOMR-wordmark.svg"))
    return [(p.get("d"), p.get("fill-rule") or "evenodd")
            for p in tree.getroot().findall(f".//{WNS}path")]


def mark(color, a, clef, dots, title, desc):
    fill = BLACK if color == "black" else PAPER
    r = root("0 0 1548 1335", "1548", "1335", title, desc)
    g = etree.SubElement(r, WNS + "g")
    g.set("fill", fill)
    add_path(g, a)
    add_path(g, clef)
    for cx, cy, rr in dots:
        add_circle(g, cx, cy, rr)
    write(r, SVG / f"AIAOMR-mark-{color}.svg")


def wordmark(title, desc):
    r = root("0 0 2028 360", "2028", "360", title, desc)
    g = etree.SubElement(r, WNS + "g")
    g.set("fill", BLACK)
    for d, fr in read_wordmark():
        add_path(g, d, fr)
    write(r, SVG / "AIAOMR-wordmark-black.svg")


def full(color, a, clef, dots, title, desc):
    fill = BLACK if color == "black" else PAPER
    r = root("0 0 2028 1773", "2028", "1773", title, desc)
    g = etree.SubElement(r, WNS + "g")
    g.set("fill", fill)
    gm = etree.SubElement(g, WNS + "g")
    gm.set("transform", "translate(144 0)")
    add_path(gm, a)
    add_path(gm, clef)
    for cx, cy, rr in dots:
        add_circle(gm, cx, cy, rr)
    gw = etree.SubElement(g, WNS + "g")
    gw.set("transform", "translate(0 1413)")
    for d, fr in read_wordmark():
        add_path(gw, d, fr)
    write(r, SVG / f"AIAOMR-logo-{color}.svg")


def horizontal(color, a, clef, dots, title, desc):
    fill = BLACK if color == "black" else PAPER
    r = root("0 0 982.865 360", "982.865", "360", title, desc)
    g = etree.SubElement(r, WNS + "g")
    g.set("fill", fill)
    gm = etree.SubElement(g, WNS + "g")
    gm.set("transform", "translate(32 30) scale(0.224719)")
    add_path(gm, a)
    add_path(gm, clef)
    for cx, cy, rr in dots:
        add_circle(gm, cx, cy, rr)
    gw = etree.SubElement(g, WNS + "g")
    gw.set("transform", "translate(443.865 135.000) scale(0.250000)")
    for d, fr in read_wordmark():
        add_path(gw, d, fr)
    write(r, SVG / f"AIAOMR-lockup-horizontal-{color}.svg")


def main():
    SVG.mkdir(exist_ok=True)
    PNG.mkdir(exist_ok=True)
    a, clef, dots = read_mark()
    for color in ("black", "paper"):
        suffix = "Pure black on transparent." if color == "black" else "Paper white for dark backgrounds."
        mark(color, a, clef, dots, "AIAOMR mark",
             "AIAOMR mark only: a bass clef inside the letter A. " + suffix)
        full(color, a, clef, dots, "AIAOMR",
             "AIAOMR primary logo: a bass clef inside the letter A, with wordmark. " + suffix)
        horizontal(color, a, clef, dots, "AIAOMR horizontal lockup",
                   "AIAOMR horizontal lockup: bass-clef A mark followed by the wordmark. " + suffix)
    wordmark("AIAOMR wordmark", "AIAOMR wordmark only. Pure black on transparent.")

    rsvg = shutil.which("rsvg-convert")
    if rsvg:
        jobs = [
            ("AIAOMR-logo-black.svg", "AIAOMR-logo-black.png", ["-w", "1600"]),
            ("AIAOMR-logo-paper.svg", "AIAOMR-logo-paper.png", ["-w", "1600"]),
            ("AIAOMR-mark-black.svg", "AIAOMR-mark-black.png", ["-w", "1200"]),
            ("AIAOMR-mark-paper.svg", "AIAOMR-mark-paper.png", ["-w", "1200"]),
            ("AIAOMR-lockup-horizontal-black.svg", "AIAOMR-lockup-horizontal-black.png", ["-w", "1966"]),
            ("AIAOMR-lockup-horizontal-paper.svg", "AIAOMR-lockup-horizontal-paper.png", ["-w", "1966"]),
            ("AIAOMR-wordmark-black.svg", "AIAOMR-wordmark-black.png", ["-w", "1600"]),
            ("AIAOMR-mark-black.svg", "AIAOMR-mark-black-512.png", ["-w", "512"]),
            ("AIAOMR-mark-black.svg", "AIAOMR-mark-black-64.png", ["-w", "64"]),
            ("AIAOMR-mark-black.svg", "AIAOMR-mark-black-32.png", ["-w", "32"]),
        ]
        for src, dst, args in jobs:
            subprocess.run([rsvg, *args, "-o", str(PNG / dst), str(SVG / src)],
                           check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    print("rebuilt from user-edited mark")
    print("dots:", [(round(cx, 2), round(cy, 2), round(r, 2)) for cx, cy, r in dots])


if __name__ == "__main__":
    main()
