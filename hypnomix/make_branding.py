"""Draw Hypnomix's placeholder branding for the Ardour fork: window icons, splash, small splash,
the macOS .icns and the Windows .ico. The icon is the hypnomix app's (macapp/icon.py: a fader on a
paper-pink tile). Needs Pillow (the hypnomix app's .venv has it).

    ~/hypnomix-app/.venv/bin/python -I hypnomix/make_branding.py    (run from the fork's top directory)

Writes (the names the code looks for with --program-name=Hypnomix):
    gtk2_ardour/resources/Hypnomix-icon_{16,22,32,48,256,512}px.png   window/app icons
    gtk2_ardour/resources/Hypnomix-splash.png        400x348, loading text is drawn white at the bottom left
    gtk2_ardour/resources/Hypnomix-small-splash.png  100x87, session dialog
    gtk2_ardour/icons/Hypnomix.ico                   Windows build (wscript create_resource_file)
    tools/osx_packaging/Hypnomix.icns                osx_build --hypnomix
"""
import subprocess, sys, tempfile
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

TOP = Path(__file__).resolve().parent.parent
PINK, INK, PAPER = (233, 180, 176, 255), (59, 47, 43, 255), (251, 248, 241, 255)


def icon(n):
    s = 4
    N = n * s
    im = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    m = int(N * 0.09)
    d.rounded_rectangle([m, m, N - m, N - m], radius=int(N * 0.2), fill=PINK)
    for x, y in ((0.32, 0.58), (0.5, 0.36), (0.68, 0.66)):
        cx = int(N * x)
        d.rounded_rectangle([cx - int(N * 0.018), int(N * 0.24), cx + int(N * 0.018), int(N * 0.76)],
                            radius=int(N * 0.018), fill=INK)
        cy = int(N * y)
        d.rounded_rectangle([cx - int(N * 0.07), cy - int(N * 0.04), cx + int(N * 0.07), cy + int(N * 0.04)],
                            radius=int(N * 0.02), fill=PAPER, outline=INK, width=max(1, int(N * 0.008)))
    return im.resize((n, n), Image.LANCZOS)


def font(size):
    for f in ("/System/Library/Fonts/Avenir Next.ttc", "/System/Library/Fonts/Supplemental/Futura.ttc",
              "/System/Library/Fonts/Helvetica.ttc"):
        try:
            return ImageFont.truetype(f, size)
        except OSError:
            pass
    return ImageFont.load_default()


def centred(d, w, y, text, f, fill):
    tw = d.textlength(text, font=f)
    d.text(((w - tw) / 2, y), text, font=f, fill=fill)


def splash(w, h, small):
    im = Image.new("RGBA", (w, h), INK)
    d = ImageDraw.Draw(im)
    if small:
        ic = icon(52)
        im.alpha_composite(ic, ((w - 52) // 2, 6))
        centred(d, w, 62, "Hypnomix", font(15), PAPER)
    else:
        ic = icon(150)
        im.alpha_composite(ic, ((w - 150) // 2, 34))
        centred(d, w, 192, "Hypnomix", font(46), PAPER)
        centred(d, w, 252, "built on Ardour", font(15), PINK)
    return im.convert("RGB")


res = TOP / "gtk2_ardour" / "resources"
for n in (16, 22, 32, 48, 256, 512):
    icon(n).save(res / f"Hypnomix-icon_{n}px.png")
splash(400, 348, False).save(res / "Hypnomix-splash.png")
splash(100, 87, True).save(res / "Hypnomix-small-splash.png")
icon(256).save(TOP / "gtk2_ardour" / "icons" / "Hypnomix.ico",
               sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
if sys.platform == "darwin":
    with tempfile.TemporaryDirectory() as td:
        iconset = Path(td) / "Hypnomix.iconset"
        iconset.mkdir()
        for n in (16, 32, 128, 256, 512):
            icon(n).save(iconset / f"icon_{n}x{n}.png")
            icon(n * 2).save(iconset / f"icon_{n}x{n}@2x.png")
        subprocess.run(["iconutil", "-c", "icns", str(iconset), "-o",
                        str(TOP / "tools" / "osx_packaging" / "Hypnomix.icns")], check=True)
print("branding written")
