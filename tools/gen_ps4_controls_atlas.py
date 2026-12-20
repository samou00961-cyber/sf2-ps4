#!/usr/bin/env python3
"""
Generate PS4 DualShock 4 button prompt atlas matching Shadow Fight 2's exact
SwitchControls.png art direction using pure 4x supersampled geometric shapes
and exact sampled palette colors (zero AI generation).
"""
import json
import math
import os
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ORIG_ATLAS = Path(os.environ.get("SF2_ORIG_ATLAS", "switch_orig/sharedassets0.assets__SwitchControls.png"))
SPRITES_JSON = Path(os.environ.get("SF2_SPRITES_JSON", "switch_orig/all_switch_sprites.json"))
OUT_DIR = Path(os.environ.get("SF2_PS4_ICONS_OUT", "ps4_icons"))
OUT_DIR.mkdir(parents=True, exist_ok=True)

# Exact palette sampled from SwitchControls.png
COL_HINT_INK  = (44, 36, 24, 255)      # #2c2418
COL_LIGHT_BG  = (224, 204, 164, 255)   # #e0cca4
COL_DARK_BG   = (112, 80, 68, 255)     # #705044
COL_ARROW_BG  = (68, 56, 40, 255)      # #443828
COL_ARROW_FG  = (252, 252, 252, 255)   # #fcfcfc
COL_ARROW_OUT = (24, 20, 16, 255)      # #181410

FONT_PATH = os.environ.get("SF2_FONT_PATH", "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf")
if not Path(FONT_PATH).exists():
    for _cand in (
        "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
        "C:/Windows/Fonts/segoeuib.ttf",
    ):
        if Path(_cand).exists():
            FONT_PATH = _cand
            break

SS = 4  # 4x supersampling for razor-sharp anti-aliased vector geometry


def draw_cross(w, h, color, radius, stroke):
    """Crisp geometric X (PS4 Cross) centered in (w, h)."""
    img = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    cx, cy = w * SS / 2.0, h * SS / 2.0
    r = radius * SS
    t = stroke * SS / 2.0
    # Draw two exact rotated rectangles at +/- 45 deg for razor-sharp flat ends
    for ang_deg in (45.0, -45.0):
        a = math.radians(ang_deg)
        ca, sa = math.cos(a), math.sin(a)
        # Half-length = r, half-width = t
        pts = []
        for lx, ly in ((-r, -t), (r, -t), (r, t), (-r, t)):
            px = cx + lx * ca - ly * sa
            py = cy + lx * sa + ly * ca
            pts.append((px, py))
        d.polygon(pts, fill=color)
    return img.resize((w, h), Image.Resampling.LANCZOS)


def draw_circle(w, h, color, radius, stroke):
    """Crisp geometric O (PS4 Circle) ring centered in (w, h)."""
    img = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    cx, cy = w * SS / 2.0, h * SS / 2.0
    ro = radius * SS
    ri = (radius - stroke) * SS
    d.ellipse((cx - ro, cy - ro, cx + ro, cy + ro), fill=color)
    d.ellipse((cx - ri, cy - ri, cx + ri, cy + ri), fill=(0, 0, 0, 0))
    return img.resize((w, h), Image.Resampling.LANCZOS)


def draw_square(w, h, color, half_side, stroke):
    """Crisp geometric Square (PS4 Square) hollow frame centered in (w, h)."""
    img = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    cx, cy = w * SS / 2.0, h * SS / 2.0
    ro = half_side * SS
    ri = (half_side - stroke) * SS
    d.rectangle((cx - ro, cy - ro, cx + ro, cy + ro), fill=color)
    d.rectangle((cx - ri, cy - ri, cx + ri, cy + ri), fill=(0, 0, 0, 0))
    return img.resize((w, h), Image.Resampling.LANCZOS)


def draw_triangle(w, h, color, radius, stroke):
    """Crisp geometric equilateral Triangle (PS4 Triangle) hollow frame centered optically."""
    img = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    # Optical center of equilateral triangle sits slightly below centroid
    cx = w * SS / 2.0
    cy = h * SS / 2.0 + radius * SS * 0.12
    ro = radius * SS
    # Outer vertices (pointing straight up)
    outer = []
    for deg in (-90, 30, 150):
        a = math.radians(deg)
        outer.append((cx + ro * math.cos(a), cy + ro * math.sin(a)))
    # Inner triangle inset by perpendicular distance `stroke` -> circumradius shrinks by 2*stroke
    ri = ro - 2.0 * stroke * SS
    inner = []
    for deg in (-90, 30, 150):
        a = math.radians(deg)
        inner.append((cx + ri * math.cos(a), cy + ri * math.sin(a)))
    d.polygon(outer, fill=color)
    d.polygon(inner, fill=(0, 0, 0, 0))
    return img.resize((w, h), Image.Resampling.LANCZOS)


def draw_label(w, h, text, color, font_px, y_offset=0.0, outline_color=None, outline_px=0.0):
    """Crisp 4x supersampled centered bold label."""
    img = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    font = ImageFont.truetype(FONT_PATH, int(round(font_px * SS)))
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
    """Preserve exact original alpha mask of a button silhouette, filled with solid bg_color."""
    w, h = orig_crop.size
    _, _, _, a = orig_crop.split()
    out = Image.new("RGBA", (w, h), bg_color)
    out.putalpha(a)
    return out


def clean_pill_gradient(orig_crop):
    """
    Reconstruct a spotless metallic gradient for SL+SR / ZL+ZR pills by
    replacing each pill's interior with its smooth row-by-row metallic sheen
    (preserving exact original alpha silhouette, rim, and the center '+' sign).
    Returns (cleaned_image, (lx0, lx1), (rx0, rx1)).
    """
    w, h = orig_crop.size
    out = orig_crop.copy()
    px = out.load()
    mid_x0, mid_x1 = int(w * 0.42), int(w * 0.58)

    # Find exact opaque bounds of left pill and right pill
    lx0, lx1 = w, 0
    rx0, rx1 = w, 0
    for y in range(h):
        for x in range(w):
            a = px[x, y][3]
            if a > 128:
                if x < mid_x0:
                    lx0 = min(lx0, x)
                    lx1 = max(lx1, x)
                elif x > mid_x1:
                    rx0 = min(rx0, x)
                    rx1 = max(rx1, x)

    # Sample clean metallic color per row (88th percentile luminance inside pills)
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

    # 3-row box smooth of the vertical gradient so zero letter-row banding remains
    smooth_col = {}
    ys = sorted(row_col.keys())
    for y in ys:
        nb = [row_col[yy] for yy in (y - 1, y, y + 1) if yy in row_col]
        smooth_col[y] = (
            sum(c[0] for c in nb) // len(nb),
            sum(c[1] for c in nb) // len(nb),
            sum(c[2] for c in nb) // len(nb),
        )

    # Fill pill interiors cleanly while preserving outer 2px rim/bevel and exact alpha
    for y in ys:
        mr, mg, mb = smooth_col[y]
        for x in range(w):
            if mid_x0 <= x <= mid_x1:
                continue
            r, g, b, a = px[x, y]
            if a > 140:
                # Check if strictly inside the pill (not the 2px outer bevel)
                in_left = (lx0 + 2 <= x <= lx1 - 2)
                in_right = (rx0 + 2 <= x <= rx1 - 2)
                if (in_left or in_right) and (y >= ys[0] + 2 and y <= ys[-1] - 2):
                    px[x, y] = (mr, mg, mb, a)
    return out, (lx0, lx1), (rx0, rx1)


def main():
    orig = Image.open(ORIG_ATLAS).convert("RGBA")
    atlas = orig.copy()
    sprites = json.loads(SPRITES_JSON.read_text())
    by_name = {s["name"]: tuple(s["pil_rect"]) for s in sprites if s["tex"] == "SwitchControls"}

    # Empty HintCircle ring (transparent center, dark brown ring)
    hc_x, hc_y, hc_w, hc_h = by_name["SwitchControls.HintCircle"]
    hint_ring = orig.crop((hc_x, hc_y, hc_x + hc_w, hc_y + hc_h))

    # 1. HintCircle face buttons (77x77): B->Cross, A->Circle, Y->Square, X->Triangle
    hint_map = {
        "SwitchControls.HintCircle_B": lambda w, h: draw_cross(w, h, COL_HINT_INK, radius=19.5, stroke=7.2),
        "SwitchControls.HintCircle_A": lambda w, h: draw_circle(w, h, COL_HINT_INK, radius=18.5, stroke=6.8),
        "SwitchControls.HintCircle_Y": lambda w, h: draw_square(w, h, COL_HINT_INK, half_side=16.0, stroke=6.6),
        "SwitchControls.HintCircle_X": lambda w, h: draw_triangle(w, h, COL_HINT_INK, radius=20.0, stroke=6.2),
    }
    for name, fn in hint_map.items():
        x, y, w, h = by_name[name]
        tile = hint_ring.copy()
        sym = fn(w, h)
        tile.alpha_composite(sym)
        atlas.paste(tile, (x, y))

    # 2. Light & Dark circular face buttons (106x106): B->Cross, A->Circle, Y->Square, X->Triangle
    face_map = [
        ("SwitchControls.ButtonB_light", COL_LIGHT_BG, COL_DARK_BG,  lambda w, h, c: draw_cross(w, h, c, radius=28.0, stroke=11.0)),
        ("SwitchControls.ButtonB_dark",  COL_DARK_BG,  COL_LIGHT_BG, lambda w, h, c: draw_cross(w, h, c, radius=28.0, stroke=11.0)),
        ("SwitchControls.ButtonA_light", COL_LIGHT_BG, COL_DARK_BG,  lambda w, h, c: draw_circle(w, h, c, radius=27.0, stroke=10.5)),
        ("SwitchControls.ButtonA_dark",  COL_DARK_BG,  COL_LIGHT_BG, lambda w, h, c: draw_circle(w, h, c, radius=27.0, stroke=10.5)),
        ("SwitchControls.ButtonY_light", COL_LIGHT_BG, COL_DARK_BG,  lambda w, h, c: draw_square(w, h, c, half_side=23.5, stroke=10.0)),
        ("SwitchControls.ButtonY_dark",  COL_DARK_BG,  COL_LIGHT_BG, lambda w, h, c: draw_square(w, h, c, half_side=23.5, stroke=10.0)),
        ("SwitchControls.ButtonX_light", COL_LIGHT_BG, COL_DARK_BG,  lambda w, h, c: draw_triangle(w, h, c, radius=29.0, stroke=9.2)),
        ("SwitchControls.ButtonX_dark",  COL_DARK_BG,  COL_LIGHT_BG, lambda w, h, c: draw_triangle(w, h, c, radius=29.0, stroke=9.2)),
    ]
    for name, bg, fg, fn in face_map:
        x, y, w, h = by_name[name]
        crop = orig.crop((x, y, x + w, y + h))
        tile = recolor_silhouette(crop, bg)
        tile.alpha_composite(fn(w, h, fg))
        atlas.paste(tile, (x, y))

    # 3. Shoulder & Trigger buttons (Light & Dark): L->L1, R->R1, ZL->L2, ZR->R2, SL->L1, SR->R1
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
        crop = orig.crop((x, y, x + w, y + h))
        tile = recolor_silhouette(crop, bg)
        tile.alpha_composite(draw_label(w, h, label, fg, fpx, y_offset=yoff))
        atlas.paste(tile, (x, y))

    # 4. Big navigation arrows (ZLArrow->L2, SLArrow->L1, SRArrow->R1, ZRArrow->R2)
    arrow_map = [
        ("SwitchControls.ZLArrow", "L2", +14.0),
        ("SwitchControls.SLArrow", "L1", +14.0),
        ("SwitchControls.SRArrow", "R1", -14.0),
        ("SwitchControls.ZRArrow", "R2", -14.0),
    ]
    for name, label, x_shift in arrow_map:
        x, y, w, h = by_name[name]
        crop = orig.crop((x, y, x + w, y + h))
        tile = recolor_silhouette(crop, COL_ARROW_BG)
        lbl = draw_label(w, h, label, COL_ARROW_FG, 58, y_offset=0.0,
                         outline_color=COL_ARROW_OUT, outline_px=4.0)
        shifted = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        shifted.paste(lbl, (int(round(x_shift)), 0))
        tile.alpha_composite(shifted)
        atlas.paste(tile, (x, y))

    # 5. Metallic combo pills (SL+SR -> L1 + R1, ZL+ZR -> L2 + R2)
    pill_ink = (86, 102, 108, 255)  # exact dark steel-slate ink from original pills
    for name, left_lbl, right_lbl in [
        ("SwitchControls.SL+SR", "L1", "R1"),
        ("SwitchControls.ZL+ZR", "L2", "R2"),
    ]:
        x, y, w, h = by_name[name]
        crop = orig.crop((x, y, x + w, y + h))
        tile, (lx0, lx1), (rx0, rx1) = clean_pill_gradient(crop)
        lw = lx1 - lx0 + 1
        rw = rx1 - rx0 + 1
        l_img = draw_label(lw, h, left_lbl, pill_ink, 30, y_offset=1.0)
        r_img = draw_label(rw, h, right_lbl, pill_ink, 30, y_offset=1.0)
        tile.alpha_composite(l_img, (lx0, 0))
        tile.alpha_composite(r_img, (rx0, 0))
        atlas.paste(tile, (x, y))

    out_atlas = OUT_DIR / "SwitchControls_ps4.png"
    atlas.save(out_atlas)
    print(f"Saved {out_atlas} ({atlas.size})")

    # Build a crisp dark-slate comparison board (Original Switch vs New PS4) for user validation
    board_w, board_h = 1140, 880
    board = Image.new("RGBA", (board_w, board_h), (34, 30, 28, 255))
    bd = ImageDraw.Draw(board)
    f_hdr = ImageFont.truetype(FONT_PATH, 24)
    f_sub = ImageFont.truetype(FONT_PATH, 16)
    f_tiny = ImageFont.truetype(FONT_PATH, 13)

    bd.text((24, 16), "SHADOW FIGHT 2 — PS4 GEOMETRIC BUTTON PROMPTS (VALIDATION)", fill=(235, 220, 190, 255), font=f_hdr)
    bd.text((24, 46), "100% formes geometriques vectorielles (4x supersampling) — palette & silhouettes exactes du jeu original", fill=(165, 152, 132, 255), font=f_tiny)

    rows = [
        ("HintCircle (Dialogue / HUD) — Gauche: Original Switch   |   Droite: PS4", [
            "SwitchControls.HintCircle_B", "SwitchControls.HintCircle_A",
            "SwitchControls.HintCircle_Y", "SwitchControls.HintCircle_X",
        ], True),
        ("Light Style (Menus / Parchemin)", [
            "SwitchControls.ButtonB_light", "SwitchControls.ButtonA_light",
            "SwitchControls.ButtonY_light", "SwitchControls.ButtonX_light",
            "SwitchControls.ButtonL_light", "SwitchControls.ButtonR_light",
            "SwitchControls.ButtonZL_light", "SwitchControls.ButtonZR_light",
        ], False),
        ("Dark Style (Appuye / Actif)", [
            "SwitchControls.ButtonB_dark", "SwitchControls.ButtonA_dark",
            "SwitchControls.ButtonY_dark", "SwitchControls.ButtonX_dark",
            "SwitchControls.ButtonL_dark", "SwitchControls.ButtonR_dark",
            "SwitchControls.ButtonZL_dark", "SwitchControls.ButtonZR_dark",
        ], False),
        ("Combos & Fleches laterals (L1/R1/L2/R2)", [
            "SwitchControls.SL+SR", "SwitchControls.ZL+ZR",
        ], False),
    ]

    cur_y = 74
    for title, names, compare_orig in rows:
        bd.text((24, cur_y), title, fill=(195, 180, 155, 255), font=f_sub)
        cur_y += 24
        is_hint = "HintCircle" in title
        strip_h = 96 if is_hint else (106 if "Combos" in title else 118)
        if is_hint:
            bd.rounded_rectangle((20, cur_y - 4, board_w - 20, cur_y + strip_h), radius=10, fill=(232, 220, 196, 255))
        else:
            bd.rounded_rectangle((20, cur_y - 4, board_w - 20, cur_y + strip_h), radius=10, fill=(48, 43, 39, 255))

        cx = 38
        if compare_orig:
            for n in names:
                sx, sy, sw, sh = by_name[n]
                old_tile = orig.crop((sx, sy, sx + sw, sy + sh))
                board.alpha_composite(old_tile, (cx, cur_y + (strip_h - old_tile.height) // 2 - 2))
                cx += old_tile.width + 18
            # Separator arrow
            bd.text((cx + 12, cur_y + 30), "-->", fill=(112, 80, 68, 255), font=f_hdr)
            cx += 82

        for n in names:
            sx, sy, sw, sh = by_name[n]
            new_tile = atlas.crop((sx, sy, sx + sw, sy + sh))
            scale = min(1.0, 96.0 / max(sh, 1))
            if scale < 1.0:
                new_tile = new_tile.resize((int(sw * scale), int(sh * scale)), Image.Resampling.LANCZOS)
            board.alpha_composite(new_tile, (cx, cur_y + (strip_h - new_tile.height) // 2 - 2))
            cx += new_tile.width + 20
        cur_y += strip_h + 18

    # Show all 4 arrows (L2, L1, R1, R2) on the right of the Combos row
    ax = 620
    ay = cur_y - 118
    for aname in ("SwitchControls.ZLArrow", "SwitchControls.SLArrow", "SwitchControls.SRArrow", "SwitchControls.ZRArrow"):
        sx, sy, sw, sh = by_name[aname]
        t = atlas.crop((sx, sy, sx + sw, sy + sh))
        t = t.resize((int(sw * 0.34), int(sh * 0.34)), Image.Resampling.LANCZOS)
        board.alpha_composite(t, (ax, ay))
        ax += t.width + 16

    # Also show original Light Switch face buttons at bottom for direct DA comparison
    bd.text((24, cur_y), "Reference DA — Original Switch (Light) vs PS4", fill=(195, 180, 155, 255), font=f_sub)
    cur_y += 24
    bd.rounded_rectangle((20, cur_y - 4, board_w - 20, cur_y + 114), radius=10, fill=(48, 43, 39, 255))
    cx = 38
    ref_names = ["SwitchControls.ButtonB_light", "SwitchControls.ButtonA_light",
                 "SwitchControls.ButtonY_light", "SwitchControls.ButtonX_light"]
    for n in ref_names:
        sx, sy, sw, sh = by_name[n]
        t = orig.crop((sx, sy, sx + sw, sy + sh)).resize((92, 92), Image.Resampling.LANCZOS)
        board.alpha_composite(t, (cx, cur_y + 9))
        cx += 108
    bd.text((cx + 6, cur_y + 38), "-->", fill=(224, 204, 164, 255), font=f_hdr)
    cx += 66
    for n in ref_names:
        sx, sy, sw, sh = by_name[n]
        t = atlas.crop((sx, sy, sx + sw, sy + sh)).resize((92, 92), Image.Resampling.LANCZOS)
        board.alpha_composite(t, (cx, cur_y + 9))
        cx += 108

    preview_path = OUT_DIR / "ps4_controls_preview.png"
    board.save(preview_path)
    print(f"Saved {preview_path} ({board.size})")


if __name__ == "__main__":
    main()
