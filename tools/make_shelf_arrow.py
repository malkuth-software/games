#!/usr/bin/env python3
"""Write controls/shelf-arrow.control, the shelf's candy scroll arrow, from its drawing.

    python3 tools/make_shelf_arrow.py          rewrite controls/shelf-arrow.control
    python3 tools/make_shelf_arrow.py --check  exit 1 if it is out of date

The arrow used to be painted by ShelfArrow::on_paint (src/shelf.cpp) row by row: two
drop shadows, a bevelled rim and a gloss with a light over it, each a polygon lowered
from one candy outline. It is now a GUI.Forms composite (owner ruling, 2026-12-04: the
overlay arrows are GUI.Forms native): four face parts the theme engine draws, each a
material clipped to the outline by `clip-path: polygon()`. This script lowers the outline
exactly as the painter did, places it in the arrow's box for each state and direction,
and writes the gradients' stops where the painter's rows had their colours.

The arrow's box is 64 by 62 units (ShelfRows::arrange: 64 * scale by 62 * scale), so the
candy is 60 units square, centred across and one unit above the middle, two units lower
while pressed. Everything is written in percentages of the box, so it scales with it.

The painter mixed its gradients on the sRGB-encoded values, straight, each of its four
stops at a fraction of the candy's height. The look writes the same four stops `in srgb`
(the layer keeps them and its space, and GUI.Forms' material kernel mixes them in sRGB,
exactly), so the colours are the painter's by construction.
Every stop of one gradient has one alpha, or one colour, so straight and premultiplied
mixing agree.
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TARGET = ROOT / "controls" / "shelf-arrow.control"

Colour = tuple[int, int, int, int]

# The candy outline on a 60-unit square, pointing up (src/shelf.cpp's candy_path):
# M 24 7 Q 30 1 36 7 L 53 23 Q 60 31 50 32 L 44 32 L 44 48 Q 44 57 35 57 L 25 57
# Q 16 57 16 48 L 16 32 L 10 32 Q 0 31 7 23 Z
START = (24.0, 7.0)
PATH = [
    ((30, 1), (36, 7)), (None, (53, 23)), ((60, 31), (50, 32)), (None, (44, 32)),
    (None, (44, 48)), ((44, 57), (35, 57)), (None, (25, 57)), ((16, 57), (16, 48)),
    (None, (16, 32)), (None, (10, 32)), ((0, 31), (7, 23)),
]
BOX_WIDTH, BOX_HEIGHT, CANDY = 64.0, 62.0, 60.0


def hex_colour(value: int, alpha: int = 255) -> Colour:
    return ((value >> 16) & 255, (value >> 8) & 255, value & 255, alpha)


def outline(centre: tuple[float, float], up: bool, scale: float) -> list[tuple[float, float]]:
    """The outline about `centre` (box units), shrunk by `scale`; a down arrow is mirrored.
    Each quadratic is lowered to ten steps, as the painter lowered it."""
    unit = CANDY / 60.0 * scale

    def place(q: tuple[float, float]) -> tuple[float, float]:
        y = q[1] if up else 60.0 - q[1]
        return (centre[0] + (q[0] - 30.0) * unit, centre[1] + (y - 30.0) * unit)

    points = [place(START)]
    start = START
    for control, end in PATH:
        if control is None:
            points.append(place(end))
        else:
            for step in range(1, 11):
                t = step / 10.0
                u = 1.0 - t
                points.append(place((u * u * start[0] + 2 * u * t * control[0] + t * t * end[0],
                                     u * u * start[1] + 2 * u * t * control[1] + t * t * end[1])))
        start = (float(end[0]), float(end[1]))
    return points


def number(value: float) -> str:
    text = f"{value:.3f}".rstrip("0").rstrip(".")
    return "0" if text in ("-0", "") else text


def percent(value: float, extent: float) -> str:
    # The control clips its parts to its box, so an outline point past the box (the
    # shadow's foot, a unit below it) is drawn as if on its edge.
    return number(min(max(value / extent * 100, 0.0), 100.0)) + "%"


def polygon(points: list[tuple[float, float]]) -> str:
    pairs = ", ".join(f"{percent(x, BOX_WIDTH)} {percent(y, BOX_HEIGHT)}" for x, y in points)
    return f"polygon({pairs})"


def round_half_away(value: float) -> float:
    return float(int(value + 0.5)) if value >= 0 else -float(int(-value + 0.5))


def faded(colour: Colour, opacity: float) -> Colour:
    return (colour[0], colour[1], colour[2], int(round_half_away(colour[3] * opacity)))


def css_colour(colour: Colour) -> str:
    text = "#" + "".join(f"{c:02x}" for c in colour[:3])
    return text if colour[3] == 255 else text + f"{colour[3]:02x}"


def gradient(stops: list[Colour], at: list[float], top: float, opacity: float) -> str:
    """The painter's shade as a top-to-bottom gradient over the box: its own four stops, at
    the places it put them over the candy (which runs from `top`, in box units, for the
    candy's 60 units), mixed `in srgb` as the painter mixed them."""
    parts = []
    for colour, t in zip(stops, at):
        position = (top + t * CANDY) / BOX_HEIGHT * 100
        parts.append(f"{css_colour(faded(colour, opacity))} {number(position)}%")
    return "linear-gradient(to bottom in srgb, " + ", ".join(parts) + ")"


RIM = [hex_colour(0xc4cbd7), hex_colour(0x8390a6), hex_colour(0x424d65), hex_colour(0x1d2538)]
RIM_AT = [0.0, 0.35, 0.75, 1.0]
GLOSS = {
    "rest": [hex_colour(0x586480), hex_colour(0x3a445c), hex_colour(0x283044), hex_colour(0x343e54)],
    "hot": [hex_colour(0x707e9e), hex_colour(0x4c5874), hex_colour(0x364058), hex_colour(0x46526c)],
    "down": [hex_colour(0x283044), hex_colour(0x283044), hex_colour(0x3a445c), hex_colour(0x586480)],
}
GLOSS_AT = [0.0, 0.48, 0.52, 1.0]
LIGHT = [hex_colour(0xedf2ff, 0x40), hex_colour(0xedf2ff, 0x0a), hex_colour(0xedf2ff, 0), hex_colour(0xedf2ff, 0)]
LIGHT_AT = [0.0, 0.37, 0.55, 1.0]
SHADOW = 0x0a1228
SHADOW_ALPHA = {"rest": 0x46, "hot": 0x70, "down": 0x40}
DISABLED_OPACITY = 0.36


def look_of(state: str) -> tuple[str, float]:
    """The painter's state (rest, hot or down) and opacity for an appearance."""
    if state == "disabled":
        return "rest", DISABLED_OPACITY
    return state, 1.0


def candy_top_of(down: bool) -> float:
    return 2.0 if down else 0.0


def candy_centre_of(down: bool) -> tuple[float, float]:
    return (BOX_WIDTH * 0.5, candy_top_of(down) + CANDY * 0.5)


# The shadow falls 3 units below the candy at rest and 1 unit below it pressed, so it stays
# where it is while the candy sinks onto it: one outline for every state.
SHADOW_CENTRE = (BOX_WIDTH * 0.5, CANDY * 0.5 + 3.0)


def outline_rules(direction: str) -> list[str]:
    """The outlines of one direction: the shadows' for every state, the rim's and the
    body's at rest and pressed (a disabled arrow is never pressed)."""
    up = direction == "up"
    base = f"shelf-arrow.{direction}"
    # The base theme's button keylines too: clipped to an outline, the rest state's
    # bottom keyline (#b9b9b7) showed at 2x as a light line under the up arrow's stem.
    plain = "border: none; box-shadow: none; keylines: none"
    rest, pressed = candy_centre_of(False), candy_centre_of(True)
    return [
        f"{base}::part(shadow-wide) {{ {plain}; clip-path: {polygon(outline(SHADOW_CENTRE, up, 1.04))}; }}",
        f"{base}::part(shadow) {{ {plain}; clip-path: {polygon(outline(SHADOW_CENTRE, up, 1.0))}; }}",
        f"{base}::part(rim) {{ {plain}; clip-path: {polygon(outline(rest, up, 1.0))}; }}",
        f"{base}::part(body) {{ {plain}; clip-path: {polygon(outline(rest, up, 0.956))}; }}",
        f"{base}:active::part(rim) {{ clip-path: {polygon(outline(pressed, up, 1.0))}; }}",
        f"{base}:active::part(body) {{ clip-path: {polygon(outline(pressed, up, 0.956))}; }}",
        f"{base}:active:disabled::part(rim) {{ clip-path: {polygon(outline(rest, up, 1.0))}; }}",
        f"{base}:active:disabled::part(body) {{ clip-path: {polygon(outline(rest, up, 0.956))}; }}",
    ]


def colour_rules(selector: str, state: str) -> list[str]:
    """The colours of one combination of states, for both directions."""
    look, opacity = look_of(state)
    top = candy_top_of(look == "down")
    shadow = int(SHADOW_ALPHA[look] * opacity)
    base = f"shelf-arrow{selector}"
    return [
        f"{base}::part(shadow-wide) {{ background: {css_colour(hex_colour(SHADOW, shadow // 2))}; }}",
        f"{base}::part(shadow) {{ background: {css_colour(hex_colour(SHADOW, shadow))}; }}",
        f"{base}::part(rim) {{ background: {gradient(RIM, RIM_AT, top, opacity)}; }}",
        f"{base}::part(body) {{ background: {gradient(LIGHT, LIGHT_AT, top, opacity)}, "
        f"{gradient(GLOSS[look], GLOSS_AT, top, opacity)}; }}",
    ]


# Every combination of the control's states, each given the look the painter drew in it:
# a disabled arrow is neither hot nor pressed (ShelfArrow judged both with enabled).
COMBINATIONS = [
    ("", "rest"), (":hover", "hot"), (":active", "down"), (":hover:active", "down"),
    (":disabled", "disabled"), (":hover:disabled", "disabled"), (":active:disabled", "disabled"),
    (":hover:active:disabled", "disabled"),
]

HEADER = """<?xml version="1.0" encoding="UTF-8"?>
<!-- shelf-arrow.control: one of the shelf's scroll arrows, a plump candy arrow in the game
     bar's smoky blue with a pale bevelled rim, lit from above (the October 1 shelf proposal).
     Written by tools/make_shelf_arrow.py; edit the script, not this file.

     A GUI.Forms composite (owner ruling, 2026-12-04: the overlay arrows are GUI.Forms
     native): the theme engine draws four face parts, each clipped to the candy outline,
     the two shadows, the rim and the body (the gloss under a soft light). The control
     carries its direction as a class, up or down; games::ShelfArrow (src/shelf.*) derives
     from the generated class. -->
<control xmlns="urn:gui-forms:control:1" name="shelf-arrow" version="1.0"
         base="user-control" family="button">

  <event name="clicked"/>
  <command name="click" enabled="enabled(self)" run="raise(clicked)" semantic-action="press"/>

  <!-- Drawn in this order, each over the whole box; the look clips each to its outline. -->
  <part name="shadow-wide" role="face" box="inset(region, 0)"/>
  <part name="shadow" role="face" box="inset(region, 0)"/>
  <part name="rim" role="face" box="inset(region, 0)"/>
  <part name="body" role="face" box="inset(region, 0)"/>
  <!-- The whole box takes the press, as the button did. -->
  <part name="hit-area" role="region" box="inset(region, 0)" hit="box" press="click" activates="click"/>

  <!-- The keyboard already moves through the shelves; the arrows are for the pointer. -->
  <focus target="none"/>

  <semantics role="button" name="property(accessible-name)" actions="press(click)" children="hidden"/>

  <look>
"""

FOOTER = """  </look>
</control>
"""


def build() -> str:
    lines = []
    for selector, state in COMBINATIONS:
        lines.extend("    " + rule for rule in colour_rules(selector, state))
    for direction in ("up", "down"):
        lines.extend("    " + rule for rule in outline_rules(direction))
    return HEADER + "\n".join(lines) + "\n" + FOOTER


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true", help="fail if the control is out of date")
    arguments = parser.parse_args()
    text = build()
    current = TARGET.read_text(encoding="utf-8") if TARGET.exists() else None
    if current == text:
        return 0
    if arguments.check:
        print("controls/shelf-arrow.control is out of date: run python3 tools/make_shelf_arrow.py")
        return 1
    TARGET.write_bytes(text.encode("utf-8"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
