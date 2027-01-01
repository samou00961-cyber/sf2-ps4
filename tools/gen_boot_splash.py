#!/usr/bin/env python3
"""
Generate the PS4 native boot loading screen pack (boot_splash.bin) directly
from the user's own legally dumped Shadow Fight 2 Switch RomFS (BYOD).

Reads either:
  - --extracted <dir>   (folder containing romfs.img or romfs/Data/)
  - --romfs <romfs.img> (Switch RomFS image, parsed directly with zero extraction)
  - --data <romfs/Data> (already unpacked Unity Data/ directory)

Extracts startLoading_left, startLoading_right, loading_circle,
TopPanel.Level_bar_Empty, TopPanel.Level_bar, and majallab.ttf from the user's
own files and writes a compact ~150 KB SF2S v1 pack ready for
/data/sf2/boot_splash/splash.bin on PS4.
"""
from __future__ import annotations

import argparse
import configparser
import io
import os
import struct
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont
import UnityPy

MAGIC = b"SF2S"
VERSION = 1
W, H = 960, 540
GLYPHS = "0123456789%"

LOADING_LABELS = {
    "fr": "Chargement...",
    "en": "Loading...",
    "de": "Wird geladen...",
    "es": "Cargando...",
    "it": "Caricamento...",
    "pt": "Carregando...",
    "ru": "Loading...",
}


class RomFsSliceReader:
    """Zero-copy seekable slice view into romfs.img compatible with UnityPy ResourceReader."""

    def __init__(self, fp, base_off: int, length: int):
        self._fp = fp
        self._base = base_off
        self._len = length
        self.Position = 0

    def read_bytes(self, size: int) -> bytes:
        pos = self.Position
        if pos < 0 or pos >= self._len:
            return b""
        n = min(size, self._len - pos)
        self._fp.seek(self._base + pos)
        data = self._fp.read(n)
        self.Position = pos + len(data)
        return data


def index_switch_romfs(romfs_path: Path) -> dict[str, tuple[int, int]]:
    """Parse Nintendo Switch RomFS header and return {rel_path: (offset, size)}."""
    with romfs_path.open("rb") as f:
        hdr = struct.unpack("<10Q", f.read(0x50))
        if hdr[0] != 0x50:
            raise ValueError(f"Unsupported RomFS header size: 0x{hdr[0]:x}")
        dir_meta_off, dir_meta_sz = hdr[3], hdr[4]
        file_meta_off, file_meta_sz = hdr[7], hdr[8]
        data_off = hdr[9]
        f.seek(dir_meta_off)
        dmeta = f.read(dir_meta_sz)
        f.seek(file_meta_off)
        fmeta = f.read(file_meta_sz)

    invalid = 0xFFFFFFFF
    files: dict[str, tuple[int, int]] = {}

    def walk(off: int, prefix: str) -> None:
        _, _, child_dir, child_file, _, nlen = struct.unpack_from("<6I", dmeta, off)
        name = dmeta[off + 24 : off + 24 + nlen].decode("utf-8", "replace")
        cur = f"{prefix}/{name}" if name else prefix
        fo = child_file
        while fo != invalid:
            _, fsib, foff, fsz, _, fnlen = struct.unpack_from("<IIQQII", fmeta, fo)
            fname = fmeta[fo + 32 : fo + 32 + fnlen].decode("utf-8", "replace")
            files[f"{cur}/{fname}".lstrip("/")] = (data_off + foff, fsz)
            fo = fsib
        cd = child_dir
        while cd != invalid:
            walk(cd, cur)
            cd = struct.unpack_from("<I", dmeta, cd + 4)[0]

    walk(0, "")
    return files


def load_unity_pair(data_dir: Path | None, romfs_path: Path | None):
    """Return (shared0_env, resources_env, cleanup_fn)."""
    if data_dir is not None:
        s0 = UnityPy.load(str(data_dir / "sharedassets0.assets"))
        res = UnityPy.load(str(data_dir / "resources.assets"))
        return s0, res, (lambda: None)

    assert romfs_path is not None
    toc = index_switch_romfs(romfs_path)
    fp = romfs_path.open("rb")

    def read_entry(rel: str) -> bytes:
        off, sz = toc[rel]
        fp.seek(off)
        return fp.read(sz)

    s0 = UnityPy.load(read_entry("Data/sharedassets0.assets"))
    s0_off, s0_sz = toc["Data/sharedassets0.assets.resS"]
    s0.register_cab("sharedassets0.assets.resS", RomFsSliceReader(fp, s0_off, s0_sz))

    res = UnityPy.load(read_entry("Data/resources.assets"))
    r_off, r_sz = toc["Data/resources.assets.resS"]
    res.register_cab("resources.assets.resS", RomFsSliceReader(fp, r_off, r_sz))

    return s0, res, fp.close


def extract_sf2_splash_assets(data_dir: Path | None, romfs_path: Path | None):
    s0, res, cleanup = load_unity_pair(data_dir, romfs_path)
    try:
        left = right = spinner = bar_empty = bar_fill = None
        font_bytes: bytes | None = None

        for o in s0.objects:
            tname = o.type.name
            if tname not in ("Texture2D", "Font"):
                continue
            try:
                d = o.read()
                nm = d.m_Name or ""
            except Exception:
                continue
            if tname == "Texture2D" and nm == "startLoading_left":
                left = d.image.convert("RGBA")
            elif tname == "Texture2D" and nm == "startLoading_right":
                right = d.image.convert("RGBA")
            elif tname == "Font" and "majallab" in nm.lower():
                raw = getattr(d, "m_FontData", None)
                if raw:
                    font_bytes = bytes(raw)

        for o in res.objects:
            tname = o.type.name
            if tname not in ("Sprite", "Texture2D"):
                continue
            try:
                d = o.read()
                nm = d.m_Name or ""
            except Exception:
                continue
            if nm == "loading_circle" and (spinner is None or tname == "Sprite"):
                spinner = d.image.convert("RGBA")
            elif tname == "Sprite" and nm == "TopPanel.Level_bar_Empty":
                bar_empty = d.image.convert("RGBA")
            elif tname == "Sprite" and nm == "TopPanel.Level_bar":
                bar_fill = d.image.convert("RGBA")

        missing = [
            k for k, v in (
                ("startLoading_left", left),
                ("startLoading_right", right),
                ("loading_circle", spinner),
                ("TopPanel.Level_bar_Empty", bar_empty),
                ("TopPanel.Level_bar", bar_fill),
            ) if v is None
        ]
        if missing:
            raise RuntimeError(f"Missing SF2 splash assets in RomFS: {', '.join(missing)}")

        return left, right, spinner, bar_empty, bar_fill, font_bytes
    finally:
        cleanup()


def detect_language(ini_path: Path | None) -> str:
    if ini_path and ini_path.is_file():
        cp = configparser.ConfigParser()
        try:
            cp.read(ini_path, encoding="utf-8")
            lang = cp.get("general", "language", fallback="en").strip().lower()
            if lang:
                return lang
        except Exception:
            pass
    return "en"


def load_font(font_bytes: bytes | None, size: int) -> ImageFont.FreeTypeFont | ImageFont.ImageFont:
    if font_bytes:
        try:
            return ImageFont.truetype(io.BytesIO(font_bytes), size)
        except Exception:
            pass
    for cand in (
        "/usr/share/fonts/truetype/dejavu/DejaVuSerif-Bold.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSerif-Bold.ttf",
        "C:/Windows/Fonts/georgia.ttf",
        "C:/Windows/Fonts/segoeuib.ttf",
    ):
        if os.path.exists(cand):
            return ImageFont.truetype(cand, size)
    return ImageFont.load_default()


def build_splash_pack(
    data_dir: Path | None,
    romfs_path: Path | None,
    out_path: Path,
    lang: str,
    preview_path: Path | None = None,
) -> None:
    left, right, spinner_img, track_orig, fill_orig, font_bytes = extract_sf2_splash_assets(data_dir, romfs_path)

    full = Image.new("RGBA", (left.width + right.width, left.height), (0, 0, 0, 255))
    full.paste(left, (0, 0))
    full.paste(right, (left.width, 0))
    bg = full.resize((W, H), Image.Resampling.LANCZOS)

    overlay = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    od = ImageDraw.Draw(overlay)
    for y in range(422, H):
        t = (y - 422) / float(H - 422)
        alpha = int(195 * (t ** 1.3))
        od.line([(0, y), (W, y)], fill=(12, 8, 6, alpha))
    bg = Image.alpha_composite(bg, overlay)

    f_load = load_font(font_bytes, 34)
    f_pct = load_font(font_bytes, 26)

    tmp_d = ImageDraw.Draw(Image.new("RGBA", (128, 64), (0, 0, 0, 0)))
    glyph_boxes = []
    min_top, max_bot, max_gw = 999, -999, 0
    for ch in GLYPHS:
        bb = tmp_d.textbbox((0, 0), ch, font=f_pct)
        adv = int(round(tmp_d.textlength(ch, font=f_pct)))
        glyph_boxes.append((bb, adv))
        max_gw = max(max_gw, bb[2] - bb[0])
        min_top = min(min_top, bb[1])
        max_bot = max(max_bot, bb[3])
    cell_w = max_gw + 4
    cell_h = (max_bot - min_top) + 4

    atlas = Image.new("RGBA", (cell_w * len(GLYPHS), cell_h), (0, 0, 0, 0))
    ad = ImageDraw.Draw(atlas)
    glyph_adv = []
    for idx, (ch, (bb, adv)) in enumerate(zip(GLYPHS, glyph_boxes)):
        gx = idx * cell_w + 1 - bb[0]
        gy = 1 - min_top
        ad.text((gx + 1, gy + 1), ch, font=f_pct, fill=(10, 6, 4, 230))
        ad.text((gx, gy), ch, font=f_pct, fill=(246, 232, 202, 252))
        glyph_adv.append(max(6, min(255, adv)))

    draw = ImageDraw.Draw(bg)
    spin_sz = 32
    gap = 10
    label = LOADING_LABELS.get(lang, "Loading...")
    tb = draw.textbbox((0, 0), label, font=f_load)
    tw, th = tb[2] - tb[0], tb[3] - tb[1]
    total_w = spin_sz + gap + tw
    spin_x = (W - total_w) // 2
    spin_y = 446
    text_x = spin_x + spin_sz + gap
    text_y = spin_y + (spin_sz - th) // 2 - tb[1] - 1
    draw.text((text_x + 2, text_y + 2), label, font=f_load, fill=(10, 6, 4, 225))
    draw.text((text_x, text_y), label, font=f_load, fill=(246, 232, 202, 250))

    bar_w, bar_h = 440, 26
    fill_inset_x, fill_inset_y = 8, 4
    fill_w = bar_w - 2 * fill_inset_x
    fill_h = bar_h - 2 * fill_inset_y
    bar_x = (W - bar_w) // 2
    bar_y = 490
    fill_x = bar_x + fill_inset_x
    fill_y = bar_y + fill_inset_y
    pct_x = bar_x + bar_w + 12
    pct_y = bar_y + (bar_h - cell_h) // 2 + 1
    pct_max_w = glyph_adv[1] + glyph_adv[0] * 2 + cell_w + 4

    track = track_orig.resize((bar_w, bar_h), Image.Resampling.LANCZOS)
    fill_im = fill_orig.resize((fill_w, fill_h), Image.Resampling.LANCZOS)

    sh = Image.new("RGBA", (bar_w + 6, bar_h + 6), (0, 0, 0, 0))
    sh_a = track.getchannel("A").point(lambda a: int(a * 0.55))
    sh.paste((8, 4, 2, 255), (3, 4), sh_a)
    bg.alpha_composite(sh, (bar_x - 3, bar_y - 2))
    bg.alpha_composite(track, (bar_x, bar_y))

    bg_buf = io.BytesIO()
    bg.convert("RGB").save(bg_buf, format="JPEG", quality=92, optimize=True)
    bg_bytes = bg_buf.getvalue()

    spin = spinner_img.resize((spin_sz, spin_sz), Image.Resampling.LANCZOS)
    spin_buf = io.BytesIO()
    spin.save(spin_buf, format="PNG", optimize=True)
    spin_bytes = spin_buf.getvalue()

    fill_buf = io.BytesIO()
    fill_im.save(fill_buf, format="PNG", optimize=True)
    fill_bytes = fill_buf.getvalue()

    atlas_buf = io.BytesIO()
    atlas.save(atlas_buf, format="PNG", optimize=True)
    atlas_bytes = atlas_buf.getvalue()

    adv_padded = bytes(glyph_adv) + bytes(16 - len(glyph_adv))
    header = struct.pack(
        "<4s16I16s4I",
        MAGIC,
        VERSION,
        W,
        H,
        spin_x,
        spin_y,
        spin_sz,
        fill_x,
        fill_y,
        fill_w,
        fill_h,
        pct_x,
        pct_y,
        pct_max_w,
        cell_w,
        cell_h,
        len(GLYPHS),
        adv_padded,
        len(bg_bytes),
        len(spin_bytes),
        len(fill_bytes),
        len(atlas_bytes),
    )

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(header + bg_bytes + spin_bytes + fill_bytes + atlas_bytes)
    print(f"Wrote {out_path} ({out_path.stat().st_size:,} B, lang={lang})")

    if preview_path is not None:
        prev = bg.copy()
        prev.alpha_composite(spin, (spin_x, spin_y))
        fw = int(round(fill_w * 0.64))
        prev.alpha_composite(fill_im.crop((0, 0, fw, fill_h)), (fill_x, fill_y))
        cx = pct_x
        for ch in "64%":
            gi = GLYPHS.index(ch)
            prev.alpha_composite(atlas.crop((gi * cell_w, 0, (gi + 1) * cell_w, cell_h)), (cx, pct_y))
            cx += glyph_adv[gi]
        preview_path.parent.mkdir(parents=True, exist_ok=True)
        prev.save(preview_path)
        print(f"Saved preview: {preview_path}")


def main() -> int:
    repo_root = Path(__file__).resolve().parent.parent
    ap = argparse.ArgumentParser(description="Build PS4 native boot splash pack from user's Shadow Fight 2 RomFS.")
    ap.add_argument("--extracted", type=Path, help="Extracted Switch update dir containing romfs.img or romfs/Data/")
    ap.add_argument("--romfs", type=Path, help="Path to Switch romfs.img")
    ap.add_argument("--data", type=Path, help="Path to unpacked romfs/Data directory")
    ap.add_argument("--ini", type=Path, default=repo_root / "ps4" / "sf2recomp_ps4.ini")
    ap.add_argument("--lang", default=None, help="Label language override (en, fr, de, es, it, pt)")
    ap.add_argument("--out", type=Path, default=repo_root / "out" / "boot_splash.bin")
    ap.add_argument("--preview", type=Path, default=None)
    args = ap.parse_args()

    data_dir: Path | None = None
    romfs_path: Path | None = None

    if args.data and (args.data / "sharedassets0.assets").is_file():
        data_dir = args.data
    elif args.romfs and args.romfs.is_file():
        romfs_path = args.romfs
    elif args.extracted:
        cand_data = args.extracted / "romfs" / "Data"
        cand_img = args.extracted / "romfs.img"
        if (cand_data / "sharedassets0.assets").is_file():
            data_dir = cand_data
        elif cand_img.is_file():
            romfs_path = cand_img
        else:
            print(f"ERROR: Neither romfs/Data nor romfs.img found in {args.extracted}", file=sys.stderr)
            return 1
    else:
        print("ERROR: Pass --extracted, --romfs, or --data.", file=sys.stderr)
        return 2

    lang = (args.lang or detect_language(args.ini)).lower()
    build_splash_pack(data_dir, romfs_path, args.out, lang, args.preview)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
