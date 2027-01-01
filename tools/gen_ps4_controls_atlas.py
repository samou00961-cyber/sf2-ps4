#!/usr/bin/env python3
"""
Generate all 3 PS4 DualShock 4 UI texture atlases for Shadow Fight 2 PS4:
  1. SwitchControls_ps4.bc3      (1024x1024 BC3) — button hints, D-Pad arrows, L1/R1/L2/R2
  2. SwitchControllers_ps4.bc3   (2048x2048 BC3) — Real DualShock 4 front & top controller diagrams
  3. switch_joycons_icon_ps4.bc3 (300x300   BC3) — DualShock 4 monochrome icon

Controller diagrams sourced from Wikimedia Commons:
  - File:Dualshock 4 Layout.svg (front)
  - File:Dualshock 4 Layout 2.svg (top / shoulder triggers)
Vectorized numpy BC3/DXT5 encoder outputs Unity bottom-up raw BC3.
"""
import json
import math
import os
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageOps

SCRIPT_DIR = Path(__file__).resolve().parent
REPO_ROOT = SCRIPT_DIR.parent
ASSETS_DIR = SCRIPT_DIR / "assets"

ORIG_ATLAS = Path(os.environ.get("SF2_ORIG_ATLAS", ""))
SPRITES_JSON = Path(os.environ.get("SF2_SPRITES_JSON", ""))
OUT_PNG_DIR = Path(os.environ.get("SF2_PS4_PNG_OUT", str(REPO_ROOT / "out" / "ps4_icons_preview")))
OUT_BC3_DIR = Path(os.environ.get("SF2_PS4_BC3_OUT", str(REPO_ROOT / "ps4")))

COL_HINT_INK  = (44, 36, 24, 255)      # #2c2418
COL_LIGHT_BG  = (224, 204, 164, 255)   # #e0cca4
COL_DARK_BG   = (112, 80, 68, 255)     # #705044
COL_ARROW_BG  = (68, 56, 40, 255)      # #443828
COL_ARROW_FG  = (252, 252, 252, 255)   # #fcfcfc
COL_ARROW_OUT = (24, 20, 16, 255)      # #181410

FONT_PATH = os.environ.get("SF2_FONT_PATH", "")
if not FONT_PATH or not Path(FONT_PATH).exists():
    for _cand in (
        "C:/Windows/Fonts/segoeuib.ttf",
        "C:/Windows/Fonts/arialbd.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
    ):
        if Path(_cand).exists():
            FONT_PATH = _cand
            break

SS = 4


def draw_cross(w, h, color, radius, stroke):
    img = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    cx, cy = w * SS / 2.0, h * SS / 2.0
    r = radius * SS
    t = stroke * SS / 2.0
    for ang_deg in (45.0, -45.0):
        a = math.radians(ang_deg)
        ca, sa = math.cos(a), math.sin(a)
        pts = [(cx + lx * ca - ly * sa, cy + lx * sa + ly * ca)
               for lx, ly in ((-r, -t), (r, -t), (r, t), (-r, t))]
        d.polygon(pts, fill=color)
    return img.resize((w, h), Image.Resampling.LANCZOS)


def draw_circle(w, h, color, radius, stroke):
    img = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    cx, cy = w * SS / 2.0, h * SS / 2.0
    ro = radius * SS
    ri = (radius - stroke) * SS
    d.ellipse((cx - ro, cy - ro, cx + ro, cy + ro), fill=color)
    d.ellipse((cx - ri, cy - ri, cx + ri, cy + ri), fill=(0, 0, 0, 0))
    return img.resize((w, h), Image.Resampling.LANCZOS)


def draw_square(w, h, color, half_side, stroke):
    img = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    cx, cy = w * SS / 2.0, h * SS / 2.0
    ro = half_side * SS
    ri = (half_side - stroke) * SS
    d.rectangle((cx - ro, cy - ro, cx + ro, cy + ro), fill=color)
    d.rectangle((cx - ri, cy - ri, cx + ri, cy + ri), fill=(0, 0, 0, 0))
    return img.resize((w, h), Image.Resampling.LANCZOS)


def draw_triangle(w, h, color, radius, stroke):
    img = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    cx = w * SS / 2.0
    cy = h * SS / 2.0 + radius * SS * 0.12
    ro = radius * SS
    outer = [(cx + ro * math.cos(math.radians(deg)), cy + ro * math.sin(math.radians(deg)))
             for deg in (-90, 30, 150)]
    ri = ro - 2.0 * stroke * SS
    inner = [(cx + ri * math.cos(math.radians(deg)), cy + ri * math.sin(math.radians(deg)))
             for deg in (-90, 30, 150)]
    d.polygon(outer, fill=color)
    d.polygon(inner, fill=(0, 0, 0, 0))
    return img.resize((w, h), Image.Resampling.LANCZOS)


def draw_dpad_arrow_up(w, h, color, scale=1.0):
    img = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    cx, cy = w * SS / 2.0, h * SS / 2.0
    s = min(w, h) * SS * 0.30 * scale
    pts = [
        (cx,           cy - s * 1.05),
        (cx + s * 0.92, cy - s * 0.05),
        (cx + s * 0.36, cy - s * 0.05),
        (cx + s * 0.36, cy + s * 0.95),
        (cx - s * 0.36, cy + s * 0.95),
        (cx - s * 0.36, cy - s * 0.05),
        (cx - s * 0.92, cy - s * 0.05),
    ]
    d.polygon(pts, fill=color)
    return img.resize((w, h), Image.Resampling.LANCZOS)


def draw_label(w, h, text, color, font_px, y_offset=0.0, outline_color=None, outline_px=0.0):
    img = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    font = ImageFont.truetype(FONT_PATH, max(8, int(round(font_px * SS))))
    bbox = d.textbbox((0, 0), text, font=font, stroke_width=int(round(outline_px * SS)))
    tw = bbox[2] - bbox[0]
    th = bbox[3] - bbox[1]
    tx = (w * SS - tw) / 2.0 - bbox[0]
    ty = (h * SS - th) / 2.0 - bbox[1] + y_offset * SS
    if outline_color and outline_px > 0:
        d.text((tx, ty), text, font=font, fill=color,
               stroke_width=int(round(outline_px * SS)), stroke_fill=outline_color)
    else:
        d.text((tx, ty), text, font=font, fill=color)
    return img.resize((w, h), Image.Resampling.LANCZOS)


def recolor_silhouette(orig_crop, bg_color):
    w, h = orig_crop.size
    _, _, _, a = orig_crop.split()
    out = Image.new("RGBA", (w, h), bg_color)
    out.putalpha(a)
    return out


def clean_pill_gradient(orig_crop):
    w, h = orig_crop.size
    out = orig_crop.copy()
    px = out.load()
    mid_x0, mid_x1 = int(w * 0.42), int(w * 0.58)
    lx0, lx1, rx0, rx1 = w, 0, w, 0
    for y in range(h):
        for x in range(w):
            if px[x, y][3] > 128:
                if x < mid_x0:
                    lx0, lx1 = min(lx0, x), max(lx1, x)
                elif x > mid_x1:
                    rx0, rx1 = min(rx0, x), max(rx1, x)
    row_col = {}
    for y in range(h):
        samples = []
        for x in range(w):
            if mid_x0 <= x <= mid_x1:
                continue
            r, g, b, a = px[x, y]
            if a > 150:
                samples.append((r + g + b, r, g, b))
        if samples:
            samples.sort()
            _, mr, mg, mb = samples[int(len(samples) * 0.88)]
            row_col[y] = (mr, mg, mb)
    smooth_col = {}
    ys = sorted(row_col.keys())
    for y in ys:
        nb = [row_col[yy] for yy in (y - 1, y, y + 1) if yy in row_col]
        smooth_col[y] = tuple(sum(c[i] for c in nb) // len(nb) for i in range(3))
    for y in ys:
        mr, mg, mb = smooth_col[y]
        for x in range(w):
            if mid_x0 <= x <= mid_x1:
                continue
            _, _, _, a = px[x, y]
            if a > 140:
                in_left = (lx0 + 2 <= x <= lx1 - 2)
                in_right = (rx0 + 2 <= x <= rx1 - 2)
                if (in_left or in_right) and (ys[0] + 2 <= y <= ys[-1] - 2):
                    px[x, y] = (mr, mg, mb, a)
    return out, (lx0, lx1), (rx0, rx1)


def fit_centered(src: Image.Image, w: int, h: int, margin: float = 0.03) -> Image.Image:
    """Trim transparent bounds and fit cleanly centered into (w, h) preserving aspect ratio."""
    bbox = src.getbbox()
    if bbox:
        src = src.crop(bbox)
    mw = max(2, int(w * (1.0 - 2.0 * margin)))
    mh = max(2, int(h * (1.0 - 2.0 * margin)))
    scale = min(mw / src.width, mh / src.height)
    nw = max(1, int(round(src.width * scale)))
    nh = max(1, int(round(src.height * scale)))
    resized = src.resize((nw, nh), Image.Resampling.LANCZOS)
    canvas = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    canvas.alpha_composite(resized, ((w - nw) // 2, (h - nh) // 2))
    return canvas


def tint_ds4_charcoal(src: Image.Image) -> Image.Image:
    """Give the light-grey Wikimedia DualShock 4 diagram a sleek PS4 matte-charcoal finish
    matching Shadow Fight 2's SwitchControllers studio dark-grey tone while keeping the blue
    light bar vivid and linework super crisp."""
    arr = np.asarray(src.convert("RGBA"), dtype=np.float32)
    r, g, b, a = arr[:, :, 0], arr[:, :, 1], arr[:, :, 2], arr[:, :, 3]
    # Preserve cyan/blue light bar pixels (high B relative to R)
    is_blue = (b - r) > 35.0
    # Map light-grey body (~208) -> matte charcoal (~112) while keeping black lines dark (~18)
    lum = 0.299 * r + 0.587 * g + 0.114 * b
    # Gamma + linear remap: preserves detail/shading/outlines crisply
    dark = np.clip((lum / 255.0) ** 1.15 * 142.0 + 10.0, 0.0, 255.0)
    # Slight cool slate tint matching original SwitchControllers (#5a6066)
    nr = np.where(is_blue, r, dark * 0.96)
    ng = np.where(is_blue, g, dark * 0.99)
    nb = np.where(is_blue, b, np.clip(dark * 1.05, 0.0, 255.0))
    out = np.stack([nr, ng, nb, a], axis=-1).astype(np.uint8)
    return Image.fromarray(out, "RGBA")


def make_ds4_black_icon(ds4_front: Image.Image, size: int = 300) -> Image.Image:
    """Create a crisp monochrome black-on-transparent DualShock 4 icon from the real
    Wikimedia DualShock 4 front outline (matches switch_joycons_icon's bold dark icon look)."""
    arr = np.asarray(ds4_front.convert("RGBA"), dtype=np.uint8)
    r, g, b, a = arr[:, :, 0], arr[:, :, 1], arr[:, :, 2], arr[:, :, 3]
    # Keep dark lines solid black, body dark charcoal-black, inner details slightly transparent for crisp silhouette
    lum = (0.299 * r + 0.587 * g + 0.114 * b)
    # Invert interior lightness slightly: lines (lum < 90) -> full black, light body -> deep ink with clear white-cutout contrast
    # Actually keep lines solid black (alpha=255) and light body transparent-ish? Wait: on light parchment, bold dark icon looks best!
    # Make dark linework pure black (0,0,0,255) and body fill dark solid charcoal (28,28,28,235) or pure crisp lineart:
    # Let's thicken outlines slightly via min filter on luminance so it reads super boldly at 64px HUD scale!
    gray = Image.fromarray(lum.astype(np.uint8), "L")
    from PIL import ImageFilter
    bold_lines = np.asarray(gray.filter(ImageFilter.MinFilter(7)), dtype=np.float32)
    out = np.zeros_like(arr)
    # Bold black outlines & dark features; transparent background outside controller; subtle translucent dark fill inside
    inside = a > 32
    line_mask = inside & (bold_lines < 120)
    # Body stays crisp dark ink on edges + clear cutouts for interior so every PS4 feature reads at small size
    out[:, :, 0] = 18
    out[:, :, 1] = 18
    out[:, :, 2] = 18
    out[:, :, 3] = np.where(line_mask, 255, np.where(inside, 55, 0)).astype(np.uint8)
    icon_src = Image.fromarray(out, "RGBA")
    return fit_centered(icon_src, size, size, margin=0.06)


def encode_bc3_unity(img: Image.Image) -> bytes:
    """Encode RGBA PIL Image to Unity bottom-up raw BC3/DXT5 bytes."""
    rgba = np.asarray(img.convert("RGBA"), dtype=np.uint8)
    rgba = rgba[::-1, :, :]
    h, w, _ = rgba.shape
    assert w % 4 == 0 and h % 4 == 0
    bw, bh = w // 4, h // 4
    blocks = rgba.reshape(bh, 4, bw, 4, 4).transpose(0, 2, 1, 3, 4).reshape(-1, 16, 4)
    n = blocks.shape[0]
    out = np.zeros((n, 16), dtype=np.uint8)

    alpha = blocks[:, :, 3].astype(np.int32)
    a0 = alpha.max(axis=1)
    a1 = alpha.min(axis=1)
    same_a = (a0 == a1)
    out[:, 0] = a0.astype(np.uint8)
    out[:, 1] = a1.astype(np.uint8)
    span_a = np.maximum(a0 - a1, 1)[:, None]
    lvl = np.clip(np.round((a0[:, None] - alpha) * 7.0 / span_a).astype(np.int32), 0, 7)
    lut_a = np.array([0, 2, 3, 4, 5, 6, 7, 1], dtype=np.uint64)
    a_idx = lut_a[lvl]
    a_idx[same_a] = 0
    a_bits = np.zeros(n, dtype=np.uint64)
    for i in range(16):
        a_bits |= (a_idx[:, i] << np.uint64(3 * i))
    for b in range(6):
        out[:, 2 + b] = ((a_bits >> np.uint64(8 * b)) & np.uint64(0xFF)).astype(np.uint8)

    rgb = blocks[:, :, :3].astype(np.float32)
    vis = blocks[:, :, 3] > 8
    any_vis = vis.any(axis=1)
    cmin = np.where(any_vis[:, None], np.where(vis[:, :, None], rgb, 255.0).min(axis=1), 0.0)
    cmax = np.where(any_vis[:, None], np.where(vis[:, :, None], rgb, 0.0).max(axis=1), 0.0)
    inset = (cmax - cmin) * (1.0 / 16.0)
    cmax = np.clip(cmax - inset, 0.0, 255.0)
    cmin = np.clip(cmin + inset, 0.0, 255.0)

    def to_565(c):
        r = np.clip(np.round(c[:, 0] * 31.0 / 255.0), 0, 31).astype(np.uint16)
        g = np.clip(np.round(c[:, 1] * 63.0 / 255.0), 0, 63).astype(np.uint16)
        b = np.clip(np.round(c[:, 2] * 31.0 / 255.0), 0, 31).astype(np.uint16)
        return (r << np.uint16(11)) | (g << np.uint16(5)) | b

    def from_565(u16):
        r = ((u16 >> np.uint16(11)) & np.uint16(31)).astype(np.float32) * (255.0 / 31.0)
        g = ((u16 >> np.uint16(5)) & np.uint16(63)).astype(np.float32) * (255.0 / 63.0)
        b = (u16 & np.uint16(31)).astype(np.float32) * (255.0 / 31.0)
        return np.stack([r, g, b], axis=-1)

    u0, u1 = to_565(cmax), to_565(cmin)
    swap = u0 < u1
    c0_u = np.where(swap, u1, u0)
    c1_u = np.where(swap, u0, u1)
    out[:, 8] = (c0_u & 0xFF).astype(np.uint8)
    out[:, 9] = (c0_u >> 8).astype(np.uint8)
    out[:, 10] = (c1_u & 0xFF).astype(np.uint8)
    out[:, 11] = (c1_u >> 8).astype(np.uint8)

    p0, p1 = from_565(c0_u), from_565(c1_u)
    pal = np.stack([p0, p1, (2.0 * p0 + p1) / 3.0, (p0 + 2.0 * p1) / 3.0], axis=1)
    diff = rgb[:, :, None, :] - pal[:, None, :, :]
    c_idx = np.argmin(np.sum(diff * diff, axis=-1), axis=-1).astype(np.uint32)
    c_idx[c0_u == c1_u] = 0
    c_bits = np.zeros(n, dtype=np.uint32)
    for i in range(16):
        c_bits |= (c_idx[:, i] << np.uint32(2 * i))
    out[:, 12] = (c_bits & 0xFF).astype(np.uint8)
    out[:, 13] = ((c_bits >> 8) & 0xFF).astype(np.uint8)
    out[:, 14] = ((c_bits >> 16) & 0xFF).astype(np.uint8)
    out[:, 15] = ((c_bits >> 24) & 0xFF).astype(np.uint8)
    return out.tobytes()


def build_switch_controls(orig: Image.Image, by_name: dict) -> Image.Image:
    atlas = orig.copy()
    hc_x, hc_y, hc_w, hc_h = by_name["SwitchControls.HintCircle"]
    hint_ring = orig.crop((hc_x, hc_y, hc_x + hc_w, hc_y + hc_h))

    hint_map = {
        "SwitchControls.HintCircle_B": lambda w, h: draw_cross(w, h, COL_HINT_INK, radius=19.5, stroke=7.2),
        "SwitchControls.HintCircle_A": lambda w, h: draw_circle(w, h, COL_HINT_INK, radius=18.5, stroke=6.8),
        "SwitchControls.HintCircle_Y": lambda w, h: draw_square(w, h, COL_HINT_INK, half_side=16.0, stroke=6.6),
        "SwitchControls.HintCircle_X": lambda w, h: draw_triangle(w, h, COL_HINT_INK, radius=20.0, stroke=6.2),
        "SwitchControls.HintCircle_DPad": lambda w, h: draw_dpad_arrow_up(w, h, COL_HINT_INK, scale=0.88),
    }
    for name, fn in hint_map.items():
        x, y, w, h = by_name[name]
        tile = hint_ring.copy()
        tile.alpha_composite(fn(w, h))
        atlas.paste(tile, (x, y))

    face_map = [
        ("SwitchControls.ButtonB_light", COL_LIGHT_BG, COL_DARK_BG,  lambda w, h, c: draw_cross(w, h, c, radius=28.0, stroke=11.0)),
        ("SwitchControls.ButtonB_dark",  COL_DARK_BG,  COL_LIGHT_BG, lambda w, h, c: draw_cross(w, h, c, radius=28.0, stroke=11.0)),
        ("SwitchControls.ButtonA_light", COL_LIGHT_BG, COL_DARK_BG,  lambda w, h, c: draw_circle(w, h, c, radius=27.0, stroke=10.5)),
        ("SwitchControls.ButtonA_dark",  COL_DARK_BG,  COL_LIGHT_BG, lambda w, h, c: draw_circle(w, h, c, radius=27.0, stroke=10.5)),
        ("SwitchControls.ButtonY_light", COL_LIGHT_BG, COL_DARK_BG,  lambda w, h, c: draw_square(w, h, c, half_side=23.5, stroke=10.0)),
        ("SwitchControls.ButtonY_dark",  COL_DARK_BG,  COL_LIGHT_BG, lambda w, h, c: draw_square(w, h, c, half_side=23.5, stroke=10.0)),
        ("SwitchControls.ButtonX_light", COL_LIGHT_BG, COL_DARK_BG,  lambda w, h, c: draw_triangle(w, h, c, radius=29.0, stroke=9.2)),
        ("SwitchControls.ButtonX_dark",  COL_DARK_BG,  COL_LIGHT_BG, lambda w, h, c: draw_triangle(w, h, c, radius=29.0, stroke=9.2)),
        ("SwitchControls.DPad_light",    COL_LIGHT_BG, COL_DARK_BG,  lambda w, h, c: draw_dpad_arrow_up(w, h, c, scale=0.95)),
        ("SwitchControls.DPad_dark",     COL_DARK_BG,  COL_LIGHT_BG, lambda w, h, c: draw_dpad_arrow_up(w, h, c, scale=0.95)),
    ]
    for name, bg, fg, fn in face_map:
        x, y, w, h = by_name[name]
        tile = recolor_silhouette(orig.crop((x, y, x + w, y + h)), bg)
        tile.alpha_composite(fn(w, h, fg))
        atlas.paste(tile, (x, y))

    shoulder_map = [
        ("SwitchControls.ButtonL_light",  COL_LIGHT_BG, COL_DARK_BG,  "L1", 50, 3.0),
        ("SwitchControls.ButtonL_dark",   COL_DARK_BG,  COL_LIGHT_BG, "L1", 50, 3.0),
        ("SwitchControls.ButtonR_light",  COL_LIGHT_BG, COL_DARK_BG,  "R1", 50, 3.0),
        ("SwitchControls.ButtonR_dark",   COL_DARK_BG,  COL_LIGHT_BG, "R1", 50, 3.0),
        ("SwitchControls.ButtonZL_light", COL_LIGHT_BG, COL_DARK_BG,  "L2", 52, 4.0),
        ("SwitchControls.ButtonZL_dark",  COL_DARK_BG,  COL_LIGHT_BG, "L2", 52, 4.0),
        ("SwitchControls.ButtonZR_light", COL_LIGHT_BG, COL_DARK_BG,  "R2", 52, 4.0),
        ("SwitchControls.ButtonZR_dark",  COL_DARK_BG,  COL_LIGHT_BG, "R2", 52, 4.0),
        ("SwitchControls.ButtonSL_light", COL_LIGHT_BG, COL_DARK_BG,  "L1", 46, 0.0),
        ("SwitchControls.ButtonSL_dark",  COL_DARK_BG,  COL_LIGHT_BG, "L1", 46, 0.0),
        ("SwitchControls.ButtonSR_light", COL_LIGHT_BG, COL_DARK_BG,  "R1", 46, 0.0),
        ("SwitchControls.ButtonSR_dark",  COL_DARK_BG,  COL_LIGHT_BG, "R1", 46, 0.0),
    ]
    for name, bg, fg, label, fpx, yoff in shoulder_map:
        x, y, w, h = by_name[name]
        tile = recolor_silhouette(orig.crop((x, y, x + w, y + h)), bg)
        tile.alpha_composite(draw_label(w, h, label, fg, fpx, y_offset=yoff))
        atlas.paste(tile, (x, y))

    for name, label, x_shift in [
        ("SwitchControls.ZLArrow", "L2", +14.0),
        ("SwitchControls.SLArrow", "L1", +14.0),
        ("SwitchControls.SRArrow", "R1", -14.0),
        ("SwitchControls.ZRArrow", "R2", -14.0),
    ]:
        x, y, w, h = by_name[name]
        tile = recolor_silhouette(orig.crop((x, y, x + w, y + h)), COL_ARROW_BG)
        lbl = draw_label(w, h, label, COL_ARROW_FG, 58, y_offset=0.0,
                         outline_color=COL_ARROW_OUT, outline_px=4.0)
        shifted = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        shifted.paste(lbl, (int(round(x_shift)), 0))
        tile.alpha_composite(shifted)
        atlas.paste(tile, (x, y))

    pill_ink = (86, 102, 108, 255)
    for name, left_lbl, right_lbl in [
        ("SwitchControls.SL+SR", "L1", "R1"),
        ("SwitchControls.ZL+ZR", "L2", "R2"),
    ]:
        x, y, w, h = by_name[name]
        tile, (lx0, lx1), (rx0, rx1) = clean_pill_gradient(orig.crop((x, y, x + w, y + h)))
        tile.alpha_composite(draw_label(lx1 - lx0 + 1, h, left_lbl, pill_ink, 30, y_offset=1.0), (lx0, 0))
        tile.alpha_composite(draw_label(rx1 - rx0 + 1, h, right_lbl, pill_ink, 30, y_offset=1.0), (rx0, 0))
        atlas.paste(tile, (x, y))

    return atlas


def build_switch_controllers(sprites: list, ds4_front: Image.Image, ds4_top: Image.Image) -> Image.Image:
    atlas = Image.new("RGBA", (2048, 2048), (0, 0, 0, 0))
    by_name = {s["name"]: tuple(s["pil_rect"]) for s in sprites if s["tex"] == "SwitchControllers"}

    front_styled = tint_ds4_charcoal(ds4_front)
    # Rotate ds4_top 180 deg so L1/L2 are on the left, R1/R2 on the right, SONY & labels right-side up!
    top_styled = tint_ds4_charcoal(ds4_top.rotate(180, expand=True))

    x, y, w, h = by_name["SwitchControllers.Handheld"]
    atlas.paste(fit_centered(front_styled, w, h, margin=0.02), (x, y))

    for name in ("SwitchControllers.JoyCon(L)_front", "SwitchControllers.JoyCon(R)_front"):
        x, y, w, h = by_name[name]
        atlas.paste(fit_centered(front_styled, w, h, margin=0.03), (x, y))

    for name in ("SwitchControllers.JoyCon(L)_top", "SwitchControllers.JoyCon(R)_top"):
        x, y, w, h = by_name[name]
        atlas.paste(fit_centered(top_styled, w, h, margin=0.03), (x, y))

    return atlas


def main():
    OUT_PNG_DIR.mkdir(parents=True, exist_ok=True)
    OUT_BC3_DIR.mkdir(parents=True, exist_ok=True)

    sprites = json.loads(SPRITES_JSON.read_text())
    sc_map = {s["name"]: tuple(s["pil_rect"]) for s in sprites if s["tex"] == "SwitchControls"}

    ds4_front = Image.open(ASSETS_DIR / "ds4_front.png").convert("RGBA")
    ds4_top = Image.open(ASSETS_DIR / "ds4_top.png").convert("RGBA")

    # 1. SwitchControls (1024x1024)
    orig = Image.open(ORIG_ATLAS).convert("RGBA")
    img_controls = build_switch_controls(orig, sc_map)
    img_controls.save(OUT_PNG_DIR / "SwitchControls_ps4.png")
    bc3_controls = encode_bc3_unity(img_controls)
    assert len(bc3_controls) == 1048576
    (OUT_BC3_DIR / "SwitchControls_ps4.bc3").write_bytes(bc3_controls)
    print(f"Wrote SwitchControls_ps4.bc3 ({len(bc3_controls):,} B)")

    # 2. SwitchControllers (2048x2048) — real Wikimedia DualShock 4 front & top renders
    img_controllers = build_switch_controllers(sprites, ds4_front, ds4_top)
    img_controllers.save(OUT_PNG_DIR / "SwitchControllers_ps4.png")
    bc3_controllers = encode_bc3_unity(img_controllers)
    assert len(bc3_controllers) == 4194304
    (OUT_BC3_DIR / "SwitchControllers_ps4.bc3").write_bytes(bc3_controllers)
    print(f"Wrote SwitchControllers_ps4.bc3 ({len(bc3_controllers):,} B)")

    # 3. switch_joycons_icon (300x300) — monochrome icon from real DualShock 4 layout
    img_icon = make_ds4_black_icon(ds4_front, 300)
    img_icon.save(OUT_PNG_DIR / "switch_joycons_icon_ps4.png")
    bc3_icon = encode_bc3_unity(img_icon)
    assert len(bc3_icon) == 90000
    (OUT_BC3_DIR / "switch_joycons_icon_ps4.bc3").write_bytes(bc3_icon)
    print(f"Wrote switch_joycons_icon_ps4.bc3 ({len(bc3_icon):,} B)")


if __name__ == "__main__":
    main()
