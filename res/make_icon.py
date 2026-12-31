"""Generate res/app.ico - a rounded blue tile with an amber folder and a paper sheet."""
import os
from PIL import Image, ImageDraw

S = 256


def lerp(a, b, t):
    return tuple(int(round(a[i] + (b[i] - a[i]) * t)) for i in range(3))


def make_master():
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)

    # vertical gradient tile
    grad = Image.new("RGBA", (S, S))
    gd = ImageDraw.Draw(grad)
    top, bot = (0x46, 0x8A, 0xFF), (0x1E, 0x4F, 0xD8)
    for y in range(S):
        gd.line([(0, y), (S, y)], fill=lerp(top, bot, y / (S - 1)))
    mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle([10, 10, S - 10, S - 10], radius=58, fill=255)
    img.paste(grad, (0, 0), mask)
    d = ImageDraw.Draw(img)

    # soft highlight on the tile
    hl = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(hl).rounded_rectangle([28, 24, S - 28, 120], radius=40, fill=(255, 255, 255, 26))
    img = Image.alpha_composite(img, hl)
    d = ImageDraw.Draw(img)

    # paper sheet behind the folder
    d.rounded_rectangle([74, 54, 182, 160], radius=12, fill=(255, 255, 255, 255))
    d.rounded_rectangle([74, 54, 182, 160], radius=12, outline=(0xC9, 0xD8, 0xF5, 255), width=2)
    for y, w in ((78, 74), (94, 58), (110, 70)):
        d.rounded_rectangle([90, y, 90 + w, y + 7], radius=3, fill=(0xBF, 0xD3, 0xFA, 255))

    # folder: tab + body
    d.polygon([(46, 96), (46, 86), (88, 86), (102, 100), (46, 100)], fill=(0xE8, 0x9B, 0x14, 255))
    d.rounded_rectangle([46, 98, 210, 196], radius=16, fill=(0xFF, 0xC2, 0x4D, 255))
    d.rounded_rectangle([46, 98, 210, 132], radius=16, fill=(0xFF, 0xD1, 0x6E, 255))
    d.rounded_rectangle([46, 116, 210, 124], radius=4, fill=(0xFF, 0xD1, 0x6E, 255))
    # subtle bottom shade
    d.rounded_rectangle([46, 172, 210, 196], radius=16, fill=(0xF2, 0xAE, 0x38, 255))
    d.rounded_rectangle([46, 116, 210, 196], radius=16, fill=None, outline=(0xE0, 0x93, 0x1A, 255), width=3)
    return img


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    master = make_master()
    sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]
    out = os.path.join(here, "app.ico")
    master.save(out, format="ICO", sizes=[(s, s) for s in sizes])
    # also save a preview PNG for the README / docs
    master.resize((128, 128), Image.LANCZOS).save(os.path.join(here, "..", "shots", "icon_preview.png"))
    print("wrote", out, os.path.getsize(out), "bytes")


if __name__ == "__main__":
    main()
