"""Writes src/plugin/gauge_fonts.hpp: the gauge's three weights of Roboto Condensed,
cut down to the characters it shows. Needs fonttools and the variable font from
https://github.com/google/fonts/tree/main/ofl/robotocondensed

    python tools/make_gauge_fonts.py RobotoCondensed[wght].ttf
"""
import io
import pathlib
import sys

from fontTools.subset import Options, Subsetter
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

FONTS = [("kGearFont", 700, "0123456789RNPD ?."), ("kSpeedFont", 400, "0123456789 ?."), ("kUnitFont", 300, "01kmph/ ?.")]

out = ["// Made by tools/make_gauge_fonts.py: Roboto Condensed, cut down to the gauge's",
       "// characters. Copyright 2011 The Roboto Project Authors, SIL Open Font License 1.1",
       "// (licenses/RobotoCondensed-OFL.txt; the notice is also inside each font).",
       "#pragma once", "", "namespace mt::plugin {", ""]
for name, weight, chars in FONTS:
    font = instantiateVariableFont(TTFont(sys.argv[1]), {"wght": weight})
    o = Options()
    o.layout_features, o.hinting, o.notdef_outline = [], False, True
    o.name_IDs, o.name_languages = [0, 1, 2, 4, 5, 6, 13, 14], [0x409]
    s = Subsetter(o)
    s.populate(text=chars)
    s.subset(font)
    f = io.BytesIO()
    font.save(f)
    data = f.getvalue()
    out.append(f"inline constexpr unsigned char {name}[] = {{  // weight {weight}, {len(data)} bytes")
    out += ["    " + ",".join(str(b) for b in data[i:i + 28]) + "," for i in range(0, len(data), 28)]
    out += ["};", ""]
out.append("}  // namespace mt::plugin")
pathlib.Path(__file__).parent.parent.joinpath("src/plugin/gauge_fonts.hpp").write_text("\n".join(out) + "\n", newline="\n")
