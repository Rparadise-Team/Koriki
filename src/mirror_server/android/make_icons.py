#!/usr/bin/env python3
"""make_icons.py: draws the app art into res/ (run after changing it; the PNG/JPG are committed).
  drawable-nodpi/background.jpg   menu background: MM+ DMG mirroring to a TV (1920x1080)
  drawable-{xhdpi,xxxhdpi}/banner.png  TV launcher banner (320x180 / 640x360)
  drawable-{xhdpi,xxxhdpi}/icon.png    launcher icon (96 / 192, transparent background)
The handheld is a Miyoo Mini Plus in the DMG shell, proportions measured on a product photo."""
import math, os, random, sys
from PIL import Image, ImageDraw, ImageFilter, ImageFont


# DMG palette
BODY, BODY_D, BODY_L = (160, 153, 135), (126, 120, 104), (184, 178, 162)   # warm DMG grey (photo)
GLASS = (14, 13, 14)
BTN, BTN_L, BTN_D = (122, 16, 92), (188, 92, 160), (64, 4, 46)          # purple-magenta A/B (DMG photo)
KEY, KEY_L, KEY_D = (24, 22, 24), (80, 76, 78), (6, 6, 6)                # black X/Y
DPAD, DPAD_O, DPAD_D, MENU = (62, 62, 62), (28, 28, 28), (42, 42, 42), (66, 58, 56)
PILL, PILL_O, SLIT = (96, 92, 86), (36, 34, 32), (40, 38, 34)
WAVE = (255, 214, 214)
FONT_B = '/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf'
FONT = '/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf'

def lerp(a, b, t): return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(len(a)))

def game_screen(w=80, h=60, seed=7):
    """Generic pixel-art scene: banded sky, sea of clouds, floating island with a waterfall."""
    r = random.Random(seed)
    im = Image.new('RGB', (w, h)); px = im.load()
    sky = [(28, 36, 110), (38, 56, 150), (52, 84, 190), (74, 116, 220), (104, 150, 236), (140, 184, 246)]
    for y in range(h):
        for x in range(w):
            px[x, y] = sky[min(5, y * 6 // int(h * 0.75))]
    d = ImageDraw.Draw(im)
    for _ in range(26):                                   # sea of clouds
        cx, cy, rr = r.randint(-4, w + 4), r.randint(int(h * .62), h + 2), r.randint(4, 8)
        d.ellipse((cx - rr - 1, cy - rr + 1, cx + rr + 1, cy + rr + 1), fill=(150, 170, 220))
        d.ellipse((cx - rr, cy - rr, cx + rr, cy + rr), fill=(236, 242, 252))
    for _ in range(4):                                    # high clouds
        cx, cy = r.randint(0, w), r.randint(4, 20)
        d.rectangle((cx - 6, cy, cx + 6, cy + 1), fill=(170, 196, 246))
        d.rectangle((cx - 3, cy - 1, cx + 4, cy), fill=(200, 220, 250))
    ix, iy = int(w * .30), int(h * .40)                    # island
    d.polygon([(ix, iy), (ix + 34, iy), (ix + 28, iy + 14), (ix + 20, iy + 24), (ix + 12, iy + 22), (ix + 4, iy + 12)], fill=(122, 74, 40))
    for k in range(5):
        yy = iy + 3 + k * 4
        d.line((ix + 3 + k, yy, ix + 31 - k * 2, yy), fill=(90, 52, 30))
    d.rectangle((ix - 1, iy - 3, ix + 35, iy + 1), fill=(60, 150, 50))
    d.rectangle((ix + 2, iy - 5, ix + 30, iy - 3), fill=(80, 180, 60))
    d.rectangle((ix + 22, iy - 13, ix + 25, iy - 5), fill=(220, 220, 210))   # tower
    d.rectangle((ix + 21, iy - 15, ix + 26, iy - 13), fill=(150, 60, 60))
    d.rectangle((ix + 9, iy + 1, ix + 10, iy + 28), fill=(120, 190, 250))  # waterfall
    d.point((ix + 9, iy + 6), fill=(255, 255, 255)); d.point((ix + 10, iy + 15), fill=(255, 255, 255))
    return im

def rr_mask(size, r, big_br=None):
    m = Image.new('L', size, 0); ImageDraw.Draw(m).rounded_rectangle((0, 0, size[0] - 1, size[1] - 1), r, fill=255)
    if big_br:
        m2 = Image.new('L', size, 0); ImageDraw.Draw(m2).rounded_rectangle((0, 0, size[0] - 1, size[1] - 1), big_br, fill=255)
        box = (size[0] - big_br, size[1] - big_br, size[0], size[1]); m.paste(m2.crop(box), box)
    return m

def handheld(w, screen):
    """Miyoo Mini Plus, DMG shell. Units: body width = 100 (measured on the shop photo, 94x128 px)."""
    h = int(w * 1.362); s = w / 100
    im = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    mask = rr_mask((w, h), int(2.2 * s), big_br=int(15 * s))
    body = Image.new('RGBA', (w, h), BODY); g = ImageDraw.Draw(body)
    for i in range(int(1.6 * s)):                         # edge shading: light top-left, dark bottom-right
        g.line((i, 0, i, h), fill=BODY_L); g.line((0, i, w, i), fill=BODY_L)
        g.line((w - 1 - i, 0, w - 1 - i, h), fill=BODY_D); g.line((0, h - 1 - i, w, h - 1 - i), fill=BODY_D)
    im.paste(body, (0, 0), mask)
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((1.8 * s, 2.4 * s, 97.8 * s, 75.4 * s), int(1.5 * s), fill=GLASS)  # black glass
    sx0, sx1, sy0 = 6.5 * s, 93.1 * s, 6.2 * s; sy1 = sy0 + (sx1 - sx0) * 3 / 4           # 4:3 panel
    scr = screen.resize((int(sx1 - sx0), int(sy1 - sy0)), Image.NEAREST)
    im.paste(scr, (int(sx0), int(sy0)))
    glare = Image.new('RGBA', (int(96 * s), int(73 * s)), (0, 0, 0, 0)); gd = ImageDraw.Draw(glare)
    gd.polygon([(0, 0), (glare.width * .42, 0), (glare.width * .12, glare.height), (0, glare.height)], fill=(255, 255, 255, 20))
    im.alpha_composite(glare, (int(1.8 * s), int(2.4 * s)))
    cx, cy, a, t = 25.9 * s, 99.8 * s, 14 * s, 4.6 * s     # d-pad
    for o, col in ((1.2, DPAD_O), (0, DPAD)):
        e = o * s
        d.rounded_rectangle((cx - a - e, cy - t - e, cx + a + e, cy + t + e), int(1.4 * s), fill=col)
        d.rounded_rectangle((cx - t - e, cy - a - e, cx + t + e, cy + a + e), int(1.4 * s), fill=col)
    d.ellipse((cx - 1.8 * s, cy - 1.2 * s, cx - .4 * s, cy + .2 * s), fill=DPAD_D)
    d.ellipse((cx + .4 * s, cy - 1.2 * s, cx + 1.8 * s, cy + .2 * s), fill=DPAD_D)
    d.ellipse((46.8 * s, 84.2 * s, 53.2 * s, 90.6 * s), fill=MENU)                    # menu button
    for bx, by, red in ((73.6, 89.2, 0), (63.3, 99.6, 0), (84.2, 99.6, 1), (73.6, 110, 1)):  # X Y A B
        r = 5.6 * s; bx *= s; by *= s
        c, cl, cd = (BTN, BTN_L, BTN_D) if red else (KEY, KEY_L, KEY_D)
        d.ellipse((bx - r, by - r + .8 * s, bx + r, by + r + .8 * s), fill=cd)
        d.ellipse((bx - r, by - r, bx + r, by + r), fill=c)
        d.ellipse((bx - r * .5, by - r * .6, bx + r * .05, by - r * .1), fill=cl)
    for pcx, pcy in ((39.4, 125), (53.2, 124.2)):           # select / start
        pill = Image.new('RGBA', (int(11 * s), int(4.6 * s)), (0, 0, 0, 0)); pd = ImageDraw.Draw(pill)
        pd.rounded_rectangle((0, 0, pill.width - 1, pill.height - 1), int(2.3 * s), fill=PILL_O)
        pd.rounded_rectangle((s, s, pill.width - 1 - s, pill.height - 1 - s), int(1.5 * s), fill=PILL)
        pill = pill.rotate(28, expand=True, resample=Image.BICUBIC)
        im.alpha_composite(pill, (int(pcx * s - pill.width / 2), int(pcy * s - pill.height / 2)))
    for k in range(5):                                     # speaker slits: "\\" stepped along the round corner
        x0, y0 = (89.4 - k * 2.65) * s, (116.1 + k * 2.65) * s
        d.line((x0, y0, x0 + 6.4 * s, y0 + 6.4 * s), fill=SLIT, width=max(1, int(1.4 * s)))
    return im

def shadow(img, blur, alpha=150, off=(0, 0)):
    a = img.split()[3].point(lambda v: v * alpha // 255)
    pad = blur * 3
    sh = Image.new('RGBA', (img.width + pad * 2, img.height + pad * 2), (0, 0, 0, 0))
    m = Image.new('L', sh.size, 0); m.paste(a, (pad, pad))
    sh.putalpha(m.filter(ImageFilter.GaussianBlur(blur)))
    return sh, (off[0] - pad, off[1] - pad)

def place(canvas, img, x, y, sh_blur=0, sh_alpha=150, sh_off=(0, 0)):
    if sh_blur:
        s, o = shadow(img, sh_blur, sh_alpha, sh_off)
        canvas.alpha_composite(s, (x + o[0], y + o[1]))
    canvas.alpha_composite(img, (x, y))

def waves(canvas, cx, cy, r0, n, step, ang0, ang1, width, col, fade=50):
    lay = Image.new('RGBA', canvas.size, (0, 0, 0, 0)); d = ImageDraw.Draw(lay)
    for i in range(n):
        r = r0 + i * step
        d.arc((cx - r, cy - r, cx + r, cy + r), ang0, ang1, fill=col + (int(220 - i * fade),), width=width)
    canvas.alpha_composite(lay)

def room_gradient(W, H, glow_xy, glow_r):
    """Near-black wall with a red glow behind the TV."""
    small = Image.new('RGB', (W // 8, H // 8)); px = small.load()
    gx, gy, gr = glow_xy[0] / 8, glow_xy[1] / 8, glow_r / 8
    for y in range(small.height):
        for x in range(small.width):
            base = lerp((20, 8, 10), (8, 6, 7), y / small.height)
            dd = math.hypot((x - gx) * .8, y - gy) / gr
            g = max(0.0, 1 - dd) ** 1.6
            glow = lerp((120, 10, 22), (176, 20, 34), min(1, x / small.width))
            px[x, y] = lerp(base, glow, g * .75)
    return small.resize((W, H), Image.BICUBIC).convert('RGBA')

def background(W=1920, H=1080):
    scr = game_screen()
    tvx, tvy, tvw = 1000, 110, 880; tvh = tvw * 9 // 16
    bg = room_gradient(W, H, (tvx + tvw // 2, tvy + tvh // 2), 760)
    d = ImageDraw.Draw(bg)
    fy = tvy + tvh + 110                                   # floating unit: top edge
    ux0, ux1, uh = 760, W + 40, 120
    glow = Image.new('RGBA', (W, H), (0, 0, 0, 0))          # red LED strip under the unit
    ImageDraw.Draw(glow).rectangle((ux0 + 40, fy + uh, ux1 - 40, fy + uh + 26), fill=(230, 30, 44, 200))
    bg.alpha_composite(glow.filter(ImageFilter.GaussianBlur(38)))
    d.rectangle((0, H - 90, W, H), fill=(10, 7, 8))         # floor
    d.rectangle((ux0, fy, ux1, fy + uh), fill=(22, 20, 21))
    d.rectangle((ux0, fy, ux1, fy + 8), fill=(52, 48, 50))  # top slab edge
    for x in range(ux0 + 14, ux1, 16):                      # fluted front
        d.rectangle((x, fy + 16, x + 7, fy + uh - 8), fill=(30, 27, 28))
    d.rectangle((ux0, fy + uh - 4, ux1, fy + uh), fill=(12, 10, 11))
    d.rectangle((ux0 + 60, fy + uh + 2, ux1 - 60, fy + uh + 5), fill=(255, 70, 80))
    tv = Image.new('RGBA', (tvw, tvh + 70), (0, 0, 0, 0)); t = ImageDraw.Draw(tv)
    t.rounded_rectangle((0, 0, tvw - 1, tvh - 1), 8, fill=(10, 10, 12), outline=(44, 42, 44), width=3)
    sw = int((tvh - 20) * 4 / 3); sh_ = tvh - 20
    tv.paste(scr.resize((sw, sh_), Image.NEAREST).point(lambda v: int(v * .82)), ((tvw - sw) // 2, 10))
    gl = Image.new('RGBA', (tvw, tvh), (0, 0, 0, 0))
    ImageDraw.Draw(gl).polygon([(10, 10), (tvw * .55, 10), (tvw * .25, tvh - 10), (10, tvh - 10)], fill=(255, 255, 255, 12))
    tv.alpha_composite(gl)
    place(bg, tv, tvx, tvy, sh_blur=40, sh_alpha=160, sh_off=(0, 20))
    hh = handheld(330, scr).rotate(9, expand=True, resample=Image.BICUBIC)
    hx, hy = 900, H - int(hh.height * .97)
    place(bg, hh, hx, hy, sh_blur=30, sh_alpha=190, sh_off=(14, 24))
    waves(bg, hx + hh.width - 50, hy + 30, 70, 3, 50, 285, 340, 12, WAVE)
    # left side: darken for the menu (smooth ramp)
    ov = Image.new('L', (W, 1));
    for x in range(W): ov.putpixel((x, 0), int(225 * max(0, min(1, (880 - x) / 420)) ** 1.2))
    dark = Image.new('RGBA', (W, H), (8, 6, 7, 255)); dark.putalpha(ov.resize((W, H)))
    bg.alpha_composite(dark)
    return bg.convert('RGB')

def banner(W=320, H=180, ss=4):
    W2, H2 = W * ss, H * ss; ss = ss * W // 320
    bg = room_gradient(W2, H2, (W2 * .25, H2 * .55), H2 * .9)
    scr = game_screen()
    hh = handheld(int(118 * ss), scr).rotate(7, expand=True, resample=Image.BICUBIC)
    place(bg, hh, int(8 * ss), int((H2 - hh.height) / 2 + 2 * ss), sh_blur=6 * ss, sh_alpha=200, sh_off=(3 * ss, 5 * ss))
    d = ImageDraw.Draw(bg)
    f1 = ImageFont.truetype(FONT_B, 42 * ss); f2 = ImageFont.truetype(FONT_B, 34 * ss)
    x = 150 * ss
    d.text((x, 40 * ss), 'Koriki', font=f1, fill=(245, 242, 250))
    d.text((x + 2 * ss, 92 * ss), 'Mirror', font=f2, fill=(226, 44, 56))
    waves(bg, int(x + 134 * ss), int(116 * ss), 10 * ss, 3, 9 * ss, 300, 360, 3 * ss, WAVE)
    return bg.resize((W, H), Image.LANCZOS)

def icon(S=96, ss=4):
    """Transparent background, art filling ~94 % of the canvas (like Kodi / Ace Stream): Fire OS draws
    sideloaded apps' icons on its own uniform grey tile, so any background of ours shows as a box."""
    S2 = S * ss
    bg = Image.new('RGBA', (S2, S2), (0, 0, 0, 0))
    hh = handheld(int(S2 * .66), game_screen()).rotate(6, expand=True, resample=Image.BICUBIC)
    k = S2 * .94 / hh.height; hh = hh.resize((int(hh.width * k), int(hh.height * k)), Image.LANCZOS)
    place(bg, hh, int(S2 * .03), (S2 - hh.height) // 2)
    u = S2 / 96
    waves(bg, int(S2 * .80), int(S2 * .20), int(5 * u), 3, int(6 * u), 285, 355, max(1, int(3 * u)), (226, 44, 56), fade=0)
    return bg.resize((S, S), Image.LANCZOS)

if __name__ == '__main__':
    res = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'res')
    def out(d, f):
        os.makedirs(os.path.join(res, d), exist_ok=True); return os.path.join(res, d, f)
    background().save(out('drawable-nodpi', 'background.jpg'), quality=86, optimize=True, progressive=True)
    banner().save(out('drawable-xhdpi', 'banner.png'), optimize=True)
    banner(640, 360, 3).save(out('drawable-xxxhdpi', 'banner.png'), optimize=True)
    icon().save(out('drawable-xhdpi', 'icon.png'), optimize=True)
    icon(192, 3).save(out('drawable-xxxhdpi', 'icon.png'), optimize=True)
