"""Build the Windows font from make.py's four static faces (fonttools 4.69.1)."""
from io import BytesIO
from pathlib import Path

from fontTools import varLib
from fontTools.designspaceLib import DesignSpaceDocument
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

HERE = Path(__file__).resolve().parent
FAMILY = "Bloodify Geist"
# DirectWrite asks for 400, 500, 600 and 700. Each location gets exactly the
# shapes of the corresponding static file (including the original tracking).
FACES = (("regular", 400, "Regular"), ("medium", 500, "Medium"),
         ("half", 600, "SemiBold"), ("bold", 700, "Bold"))


def build():
    doc = DesignSpaceDocument()
    # All coordinates are exactly representable after axis normalization.
    doc.addAxisDescriptor(name="Weight", tag="wght", minimum=400, default=500, maximum=700)
    for file, weight, style in FACES:
        path = str(HERE / f"geist-{file}.ttf")
        loc = {"Weight": weight}
        doc.addSourceDescriptor(name=file, path=path, location=loc, familyName=FAMILY, styleName=style)
        doc.addInstanceDescriptor(name=f"{FAMILY} {style}", location=loc,
                                  familyName=FAMILY, styleName=style)

    # Omit a point only when the font can reconstruct its delta exactly.
    # The default half-unit tolerance changes some of the original outlines.
    font, _, _ = varLib.build(doc, optimize=False)
    for name, variations in font["gvar"].variations.items():
        coords, shape = font["glyf"]._getCoordinatesAndControls(name, font["hmtx"].metrics)
        for variation in variations:
            variation.optimize(coords, shape.endPts, tolerance=0)
    for key, text in [(1, FAMILY), (2, "Regular"), (3, FAMILY + " variable"),
                      (4, FAMILY), (6, FAMILY.replace(" ", ""))]:
        font["name"].setName(text, key, 3, 1, 0x409)
    font.recalcTimestamp = False
    data = BytesIO()
    font.save(data)
    return data.getvalue()


def verify(data):
    for file, weight, _ in FACES:
        src = TTFont(HERE / f"geist-{file}.ttf")
        got = instancer.instantiateVariableFont(TTFont(BytesIO(data)), {"wght": weight})
        if src.getBestCmap() != got.getBestCmap() or src.getGlyphOrder() != got.getGlyphOrder():
            raise ValueError(f"Character set changed in {file}")
        if src["hmtx"].metrics != got["hmtx"].metrics:
            raise ValueError(f"Spacing changed in {file}")
        for name in src.getGlyphOrder():
            a, b = src["glyf"], got["glyf"]
            if a[name].getCoordinates(a) != b[name].getCoordinates(b):
                raise ValueError(f"Outline changed for {file} {name}")


if __name__ == "__main__":
    result = build()
    verify(result)
    (HERE / "geist-variable.ttf").write_bytes(result)
