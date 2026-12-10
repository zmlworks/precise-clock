# Generates src/app.ico: a silver desk-clock face with the dark LCD and the 10-wedge
# second pie (7 lit). 16/24/32/48 px, each stored as PNG to keep the exe small. Requires Pillow.
import io, math, struct
from PIL import Image, ImageDraw

SIZES = (16, 24, 32, 48)
LCD, INK, OFF = (146, 156, 130), (20, 24, 18), (128, 138, 112)

def frame(s):
    k = 8  # supersample
    S = s * k
    im = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((0, 0, S - 1, S - 1), radius=S * 0.2, fill=(206, 209, 214), outline=(128, 131, 138), width=max(k, S // 32))
    m = S * 0.12
    d.rounded_rectangle((m, m, S - m, S - m), radius=S * 0.1, fill=(46, 47, 50))
    m2 = S * 0.17
    d.rounded_rectangle((m2, m2, S - m2, S - m2), radius=S * 0.07, fill=LCD)
    c, r = S / 2, S * 0.27
    box = (c - r, c - r, c + r, c + r)
    for i in range(10):
        a0 = -90 + i * 36 + 3
        d.pieslice(box, a0, a0 + 30, fill=INK if i < 7 else OFF)
    h = r * 0.34
    d.ellipse((c - h, c - h, c + h, c + h), fill=LCD)
    return im.resize((s, s), Image.Resampling.LANCZOS)

def main():
    pngs = []
    for s in SIZES:
        b = io.BytesIO()
        frame(s).save(b, "PNG", optimize=True)
        pngs.append(b.getvalue())
    out = struct.pack("<HHH", 0, 1, len(SIZES))
    off = 6 + 16 * len(SIZES)
    for s, p in zip(SIZES, pngs):
        out += struct.pack("<BBBBHHII", s, s, 0, 0, 1, 32, len(p), off)
        off += len(p)
    out += b"".join(pngs)
    open("src/app.ico", "wb").write(out)
    frame(256).save("docs/icon-256.png")
    print(len(out), "bytes")

if __name__ == "__main__":
    main()
