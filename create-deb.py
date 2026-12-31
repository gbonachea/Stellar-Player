#!/usr/bin/env python3
"""Empaqueta la distribución portátil existente para Debian/Ubuntu."""

import platform
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent
PORTABLE = ROOT / "StellarPlayer-Portable"
OUTPUT = ROOT / "dist"
VERSION = "2.0"


def main():
    arch = subprocess.check_output(["dpkg", "--print-architecture"], text=True).strip()
    if arch != "amd64" or platform.machine() != "x86_64":
        raise SystemExit("Esta distribución portátil requiere Linux amd64.")

    binary = PORTABLE / "StellarPlayer"
    if not binary.is_file() or not (PORTABLE / "runtime/libmpv.so.2").is_file():
        raise SystemExit("Falta el ejecutable portátil o su biblioteca libmpv.")
    if (ROOT / "build/StellarPlayer").read_bytes() != binary.read_bytes():
        raise SystemExit("El ejecutable portátil no coincide con build/StellarPlayer.")

    # Record the system libraries actually used by this build. The remaining
    # libraries are shipped inside the portable bundle.
    result = subprocess.run(["ldd", str(binary)], text=True, capture_output=True, check=True)
    if "not found" in result.stdout:
        raise SystemExit("Faltan bibliotecas:\n" + result.stdout)
    dependencies = {
        "libqt6waylandclient6", "qt6-wayland", "python3",
    }
    for line in result.stdout.splitlines():
        match = re.search(r"=>\s+(/usr/lib/.*?)\s+\(0x", line)
        if not match:
            continue
        query = subprocess.run(["dpkg-query", "-S", match.group(1)],
                               capture_output=True, text=True)
        if query.returncode:
            query = subprocess.run(["dpkg-query", "-S", str(Path(match.group(1)).resolve())],
                                   capture_output=True, text=True)
        if query.returncode:
            raise SystemExit(f"No se encontró el paquete de {match.group(1)}")
        for entry in query.stdout.splitlines():
            package = entry.split(": ", 1)[0].split(":")[0]
            dependencies.add(package)

    pinned = []
    for package in sorted(dependencies):
        version = subprocess.check_output(
            ["dpkg-query", "-W", "-f=${Version}", package], text=True).strip()
        if not version:
            raise SystemExit(f"No está instalada la dependencia {package}")
        pinned.append(f"{package} (>= {version})")

    OUTPUT.mkdir(exist_ok=True)
    destination = OUTPUT / f"stellar-player_{VERSION}_{arch}.deb"
    if destination.exists():
        raise SystemExit(f"El paquete ya existe; no se sobrescribirá: {destination}")

    with tempfile.TemporaryDirectory(prefix="stellar-deb-") as temporary:
        stage = Path(temporary)
        app = stage / "opt/stellar-player"
        shutil.copytree(PORTABLE, app, symlinks=True)
        (stage / "DEBIAN").mkdir()
        installed_size = sum(p.stat().st_size for p in stage.rglob("*")
                             if p.is_file() and not p.is_symlink()) // 1024
        (stage / "DEBIAN/control").write_text(
            f"Package: stellar-player\nVersion: {VERSION}\nSection: video\n"
            f"Priority: optional\nArchitecture: {arch}\n"
            "Maintainer: StellarSoft\n"
            f"Installed-Size: {installed_size}\n"
            f"Depends: {', '.join(pinned)}\n"
            "Recommends: nodejs (>= 22)\n"
            "Description: Reproductor de video Stellar Player\n"
            " Reproductor para archivos locales y videos en linea con Qt y libmpv.\n",
            encoding="utf-8")
        bindir = stage / "usr/bin"
        bindir.mkdir(parents=True)
        launcher = bindir / "stellar-player"
        launcher.write_text('#!/bin/sh\nexec /opt/stellar-player/StellarPlayer.sh "$@"\n')
        launcher.chmod(0o755)
        applications = stage / "usr/share/applications"
        applications.mkdir(parents=True)
        desktop = (ROOT / "StellarPlayer.desktop").read_text()
        desktop = desktop.replace("Exec=/usr/local/bin/StellarPlayer %F",
                                  "Exec=/usr/bin/stellar-player %F")
        (applications / "StellarPlayer.desktop").write_text(desktop)
        icons = stage / "usr/share/icons/hicolor/512x512/apps"
        icons.mkdir(parents=True)
        shutil.copy2(ROOT / "icons/stellarpalyer.png", icons / "stellarpalyer.png")
        subprocess.run(["dpkg-deb", "--build", "--root-owner-group",
                        str(stage), str(destination)], check=True)
    print(f"Paquete creado: {destination}")


if __name__ == "__main__":
    main()
