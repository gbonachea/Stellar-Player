#!/usr/bin/env bash
set -euo pipefail

APP_NAME="Stellar Player"
APP_DIR="$(cd "$(dirname "$0")" && pwd)"
BUILD_DIR="${APP_DIR}/build"

RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
CYAN='\033[0;36m'
NC='\033[0m'

log()   { echo -e "${GREEN}[✓]${NC} $1"; }
warn()  { echo -e "${YELLOW}[!]${NC} $1"; }
error() { echo -e "${RED}[✗]${NC} $1"; }
info()  { echo -e "${CYAN}[i]${NC} $1"; }

detect_distro() {
    if [ -f /etc/os-release ]; then
        . /etc/os-release
        DISTRO="$ID"
        DISTRO_LIKE="$ID_LIKE"
    elif [ -f /etc/debian_version ]; then
        DISTRO="debian"
    elif [ -f /etc/arch-release ]; then
        DISTRO="arch"
    elif [ -f /etc/fedora-release ]; then
        DISTRO="fedora"
    else
        DISTRO="unknown"
    fi
}

check_command() {
    command -v "$1" &>/dev/null
}

install_packages_debian() {
    info "Detected Debian/Ubuntu-based system"
    info "Updating package lists..."
    sudo apt-get update -qq || true

    local packages=(
        build-essential
        cmake
        pkg-config
        qt6-base-dev
        qt6-base-dev-tools
        qt6-svg-dev
        libmpv-dev
        libgl1-mesa-dev
        yt-dlp
    )

    info "Installing build dependencies..."
    sudo apt-get install -y "${packages[@]}"
}

install_packages_fedora() {
    info "Detected Fedora-based system"

    local packages=(
        gcc-c++
        cmake
        pkgconf-pkg-config
        qt6-qtbase-devel
        qt6-qtsvg-devel
        mpv-libs-devel
        libglvnd-devel
        yt-dlp
    )

    info "Installing build dependencies..."
    sudo dnf install -y "${packages[@]}"
}

install_packages_arch() {
    info "Detected Arch-based system"

    local packages=(
        base-devel
        cmake
        qt6-base
        qt6-svg
        mpv
        yt-dlp
    )

    info "Installing build dependencies..."
    sudo pacman -Sy --noconfirm "${packages[@]}"
}

install_packages_opensuse() {
    info "Detected openSUSE-based system"

    local packages=(
        gcc-c++
        cmake
        pkg-config
        qt6-base-devel
        qt6-svg-devel
        mpv-devel
        Mesa-libGL-devel
        yt-dlp
    )

    info "Installing build dependencies..."
    sudo zypper install -y "${packages[@]}"
}

build_app() {
    info "Configuring build with CMake..."
    mkdir -p "$BUILD_DIR"
    cd "$BUILD_DIR"

    cmake "$APP_DIR" -DCMAKE_BUILD_TYPE=Release

    info "Building ${APP_NAME}..."
    cmake --build . -j"$(nproc)"

    log "Build complete!"
}

install_app() {
    info "Installing ${APP_NAME} to /usr/local/bin/..."
    sudo cp "$BUILD_DIR/StellarPlayer" /usr/local/bin/

    info "Installing icon..."
    sudo mkdir -p /usr/local/share/icons/hicolor/256x256/apps
    sudo cp "$APP_DIR/icons/stellarpalyer.png" /usr/local/share/icons/hicolor/256x256/apps/stellarpalyer.png

    info "Installing desktop entry..."
    sudo mkdir -p /usr/local/share/applications
    sudo cp "$APP_DIR/StellarPlayer.desktop" /usr/local/share/applications/

    info "Updating desktop database..."
    sudo update-desktop-database /usr/local/share/applications 2>/dev/null || true
    sudo gtk-update-icon-cache /usr/local/share/icons/hicolor 2>/dev/null || true

    log "${APP_NAME} installed successfully!"
    info "You can run it with: StellarPlayer"
    info "It will appear in 'Open with...' for video files."
}

user_install() {
    info "Installing for current user only..."

    mkdir -p "$HOME/.local/bin"
    cp "$BUILD_DIR/StellarPlayer" "$HOME/.local/bin/"

    mkdir -p "$HOME/.local/share/icons/hicolor/256x256/apps"
    cp "$APP_DIR/icons/stellarpalyer.png" "$HOME/.local/share/icons/hicolor/256x256/apps/stellarpalyer.png"

    mkdir -p "$HOME/.local/share/applications"
    cp "$APP_DIR/StellarPlayer.desktop" "$HOME/.local/share/applications/"
    # Fix Exec path for user install
    sed -i "s|Exec=/usr/local/bin/StellarPlayer|Exec=$HOME/.local/bin/StellarPlayer|g" \
        "$HOME/.local/share/applications/StellarPlayer.desktop"

    update-desktop-database "$HOME/.local/share/applications" 2>/dev/null || true
    gtk-update-icon-cache "$HOME/.local/share/icons/hicolor" 2>/dev/null || true

    log "${APP_NAME} installed for user!"
    info "Make sure $HOME/.local/bin is in your PATH."
    info "It will appear in 'Open with...' for video files."
}

# --- Main ---

echo ""
echo -e "${CYAN}========================================${NC}"
echo -e "${CYAN}  ${APP_NAME} - Dependency Installer${NC}"
echo -e "${CYAN}========================================${NC}"
echo ""

detect_distro

case "$DISTRO" in
    debian|ubuntu|linuxmint|neon|pop|elementary|zorin)
        install_packages_debian
        ;;
    fedora|rhel|centos)
        install_packages_fedora
        ;;
    arch|manjaro|endeavouros|artix|garuda)
        install_packages_arch
        ;;
    opensuse*|suse)
        install_packages_opensuse
        ;;
    *)
        error "Unsupported distribution: $DISTRO"
        error "Please install the required packages manually:"
        echo "  - cmake, g++, pkg-config"
        echo "  - Qt6 (Base, SVG, OpenGLWidgets)"
        echo "  - libmpv (development)"
        echo "  - libgl1-mesa-dev"
        echo "  - yt-dlp"
        exit 1
        ;;
esac

echo ""
build_app

echo ""
if [[ "${1:-}" == "--user" ]]; then
    user_install
else
    install_app
fi

echo ""
log "All done! Enjoy ${APP_NAME}."
echo ""
info "Tip: Run './install.sh --user' to install only for your user (no sudo)."
