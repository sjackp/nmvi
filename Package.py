"""Package the drop-in release from the local build outputs."""
import hashlib
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

root = Path(__file__).resolve().parent
archive = root / "dist" / "NMVI-Native-Menus-VI-1794606036.1-drop-in.zip"
files = {
    "NMVI-README.md": root / "README.md",
    "mods/NMVI.asi": root / "build/NMVI.asi",
    "plugins/vise-vfs.asi": root / "build/vise-vfs.asi",
    "vise-vfs.ini": root / "installer/files/vise-vfs.ini",
    "licenses/NMVI/LICENSE.txt": root / "LICENSE",
}
for license_file in (root / "licenses").iterdir():
    files[f"licenses/NMVI/{license_file.name}"] = license_file

if __name__ == "__main__":
    payload = {name: path.read_bytes() for name, path in files.items()}
    archive.parent.mkdir(exist_ok=True)
    with ZipFile(archive, "w", ZIP_DEFLATED, compresslevel=9) as package:
        for name, content in sorted(payload.items()):
            entry = ZipInfo(name, (2026, 12, 17, 0, 0, 0))
            entry.compress_type = ZIP_DEFLATED
            entry.external_attr = 0o644 << 16
            package.writestr(entry, content)
    with ZipFile(archive) as package:
        if package.testzip() is not None:
            raise SystemExit(f"Invalid ZIP: {archive}")
    print(f"{hashlib.sha256(archive.read_bytes()).hexdigest()}  {archive.name}")
