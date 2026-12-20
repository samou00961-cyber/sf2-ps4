#!/usr/bin/env python3
"""Upload Shadow Fight 2 PS4 PKG and /data/sf2/ assets to GoldHEN FTP (from Windows)."""
import argparse
import ftplib
import os
import sys
from pathlib import Path

def ftp_mkdirs(ftp: ftplib.FTP, remote_dir: str) -> None:
    cur = ""
    for part in remote_dir.strip("/").split("/"):
        if not part:
            continue
        cur += "/" + part
        try:
            ftp.mkd(cur)
        except ftplib.error_perm:
            pass

def ftp_upload_file(ftp: ftplib.FTP, local_path: Path, remote_path: str) -> None:
    remote_dir = remote_path.rsplit("/", 1)[0]
    ftp_mkdirs(ftp, remote_dir)
    size = local_path.stat().st_size
    try:
        rsize = ftp.size(remote_path)
        if rsize == size:
            print(f"SKIP (same size {size:,} B): {remote_path}")
            return
    except Exception:
        pass
    sent = 0
    last_pct = -1

    def cb(chunk: bytes) -> None:
        nonlocal sent, last_pct
        sent += len(chunk)
        if size > 0:
            pct = int(sent * 100 / size)
            if pct >= last_pct + 10 or pct == 100:
                print(f"  {pct:3d}% ({sent / 1048576:.1f}/{size / 1048576:.1f} MiB)", flush=True)
                last_pct = pct

    print(f"PUT {local_path.name} -> {remote_path} ({size / 1048576:.1f} MiB)")
    with local_path.open("rb") as f:
        ftp.storbinary(f"STOR {remote_path}", f, blocksize=262144, callback=cb)
    rsize = ftp.size(remote_path)
    if rsize != size:
        raise RuntimeError(f"Size mismatch for {remote_path}: local={size} remote={rsize}")

def main() -> int:
    repo_root = Path(__file__).resolve().parent.parent
    ap = argparse.ArgumentParser(description="Upload Shadow Fight 2 PS4 PKG and /data/sf2/ assets via GoldHEN FTP.")
    ap.add_argument("--host", default=os.environ.get("PS4_HOST"), required=not os.environ.get("PS4_HOST"),
                    help="PS4 LAN IP address (or set PS4_HOST env var)")
    ap.add_argument("--port", type=int, default=int(os.environ.get("PS4_FTP_PORT", "2121")))
    ap.add_argument("--pkg", default=str(repo_root / "out" / "IV0000-SFTW00001_00-SF2RECOMPS400000.pkg"))
    ap.add_argument("--ini", default=str(repo_root / "ps4" / "sf2recomp_ps4.ini"))
    ap.add_argument("--ps4-icons", default=str(repo_root / "ps4" / "SwitchControls_ps4.bc3"))
    ap.add_argument("--extracted", default=str(repo_root / "game" / "extracted" / "update"))
    ap.add_argument("--skip-romfs", action="store_true")
    args = ap.parse_args()

    ext = Path(args.extracted)
    if not ext.is_dir():
        print(f"ERROR: extracted dir not found: {ext}", file=sys.stderr)
        return 1

    uploads: list[tuple[Path, str]] = [
        (Path(args.pkg), f"/data/pkg/{Path(args.pkg).name}"),
        (Path(args.ini), "/data/sf2/sf2recomp.ini"),
    ]
    ps4_icons = Path(args.ps4_icons)
    if ps4_icons.is_file():
        uploads.append((ps4_icons, "/data/sf2/ps4_icons/SwitchControls_ps4.bc3"))
    for fn in ("game-info.json", "control.nacp", "icon.png"):
        p = ext / fn
        if p.is_file():
            uploads.append((p, f"/data/sf2/extracted/{fn}"))
    for fn in ("main", "main.npdm", "rtld", "sdk", "subsdk0"):
        p = ext / "exefs" / fn
        if p.is_file():
            uploads.append((p, f"/data/sf2/extracted/exefs/{fn}"))
    if not args.skip_romfs:
        uploads.append((ext / "romfs.img", "/data/sf2/extracted/romfs.img"))

    ftp = ftplib.FTP()
    ftp.connect(args.host, args.port, timeout=30)
    ftp.login()
    ftp.set_pasv(True)
    ftp_mkdirs(ftp, "/data/sf2/save")
    ftp_mkdirs(ftp, "/data/sf2/logs")
    ftp_mkdirs(ftp, "/data/sf2/cache")
    for lp, rp in uploads:
        ftp_upload_file(ftp, lp, rp)
    ftp.quit()
    print("DEPLOY_COMPLETE")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
