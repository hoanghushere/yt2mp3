#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"

VERSION=""
BUILD_DIR="${REPO_ROOT}/build"
ARTEFACTS_DIR=""
ARM64_ARTEFACTS=""
X86_64_ARTEFACTS=""
OUT_DIR="${REPO_ROOT}/dist"

usage() {
    cat <<EOF
Usage: $(basename "$0") [options]

Options:
  --version <ver>           Package version (default: parsed from CMakeLists.txt or 1.0.0)
  --build-dir <dir>         Single-arch CMake build directory (default: <repo>/build)
  --artefacts-dir <dir>     Explicit Release artefacts directory (<build>/YT2MP3_artefacts/Release)
  --arm64-artefacts <dir>   arm64 Release artefacts directory (enables Universal lipo merge)
  --x86_64-artefacts <dir>  x86_64 Release artefacts directory (enables Universal lipo merge)
  --out-dir <dir>           Output directory for .pkg and .dmg (default: <repo>/dist)
  -h, --help                Show help
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --version)
            VERSION="${2:?Missing --version value}"
            shift 2
            ;;
        --build-dir)
            BUILD_DIR="${2:?Missing --build-dir value}"
            shift 2
            ;;
        --artefacts-dir)
            ARTEFACTS_DIR="${2:?Missing --artefacts-dir value}"
            shift 2
            ;;
        --arm64-artefacts)
            ARM64_ARTEFACTS="${2:?Missing --arm64-artefacts value}"
            shift 2
            ;;
        --x86_64-artefacts)
            X86_64_ARTEFACTS="${2:?Missing --x86_64-artefacts value}"
            shift 2
            ;;
        --out-dir)
            OUT_DIR="${2:?Missing --out-dir value}"
            shift 2
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "Unknown option: $1" >&2
            usage >&2
            exit 1
            ;;
    esac
done

if [[ -z "${VERSION}" ]]; then
    VERSION="$(sed -nE 's/^project\(YT2MP3 VERSION ([0-9]+\.[0-9]+\.[0-9]+).*/\1/p' "${REPO_ROOT}/CMakeLists.txt" | head -n 1)"
    VERSION="${VERSION:-1.0.0}"
fi

STAGE_DIR="$(mktemp -d "${TMPDIR:-/tmp}/yt2mp3_pkg_stage.XXXXXX")"
cleanup() {
    rm -rf "${STAGE_DIR}"
}
trap cleanup EXIT

BUNDLE_STAGE="${STAGE_DIR}/bundles"
PKG_STAGE="${STAGE_DIR}/pkgs"
DMG_STAGE="${STAGE_DIR}/dmg"
mkdir -p "${BUNDLE_STAGE}" "${PKG_STAGE}" "${DMG_STAGE}" "${OUT_DIR}"

sign_bundle() {
    local target="$1"
    local identity="${APPLE_SIGN_IDENTITY:--}"
    codesign --force --deep --sign "${identity}" "${target}"
}

merge_macho_bundle() {
    local rel_bundle="$1"
    local arm_bundle="${ARM64_ARTEFACTS}/${rel_bundle}"
    local x86_bundle="${X86_64_ARTEFACTS}/${rel_bundle}"
    local dst_bundle="${BUNDLE_STAGE}/$(basename "${rel_bundle}")"

    if [[ ! -d "${arm_bundle}" ]]; then
        echo "Error: missing arm64 bundle: ${arm_bundle}" >&2
        exit 1
    fi
    if [[ ! -d "${x86_bundle}" ]]; then
        echo "Error: missing x86_64 bundle: ${x86_bundle}" >&2
        exit 1
    fi

    ditto "${arm_bundle}" "${dst_bundle}"
    local arm_bin="${arm_bundle}/Contents/MacOS/YT2MP3"
    local x86_bin="${x86_bundle}/Contents/MacOS/YT2MP3"
    local dst_bin="${dst_bundle}/Contents/MacOS/YT2MP3"

    lipo -create "${arm_bin}" "${x86_bin}" -output "${dst_bin}"
    sign_bundle "${dst_bundle}"
}

ARCH_LABEL=""
if [[ -n "${ARM64_ARTEFACTS}" || -n "${X86_64_ARTEFACTS}" ]]; then
    if [[ -z "${ARM64_ARTEFACTS}" || -z "${X86_64_ARTEFACTS}" ]]; then
        echo "Error: both --arm64-artefacts and --x86_64-artefacts must be provided together." >&2
        exit 1
    fi
    ARCH_LABEL="Universal"
    merge_macho_bundle "VST3/YT2MP3.vst3"
    merge_macho_bundle "AU/YT2MP3.component"
    merge_macho_bundle "Standalone/YT2MP3.app"
else
    if [[ -z "${ARTEFACTS_DIR}" ]]; then
        ARTEFACTS_DIR="${BUILD_DIR}/YT2MP3_artefacts/Release"
    fi
    for rel in "VST3/YT2MP3.vst3" "AU/YT2MP3.component" "Standalone/YT2MP3.app"; do
        if [[ ! -d "${ARTEFACTS_DIR}/${rel}" ]]; then
            echo "Error: missing bundle: ${ARTEFACTS_DIR}/${rel}" >&2
            exit 1
        fi
        ditto "${ARTEFACTS_DIR}/${rel}" "${BUNDLE_STAGE}/$(basename "${rel}")"
        sign_bundle "${BUNDLE_STAGE}/$(basename "${rel}")"
    done

    local_archs="$(lipo -archs "${BUNDLE_STAGE}/YT2MP3.app/Contents/MacOS/YT2MP3")"
    if [[ "${local_archs}" == *"arm64"* && "${local_archs}" == *"x86_64"* ]]; then
        ARCH_LABEL="Universal"
    elif [[ "${local_archs}" == *"arm64"* ]]; then
        ARCH_LABEL="arm64"
    elif [[ "${local_archs}" == *"x86_64"* ]]; then
        ARCH_LABEL="x86_64"
    else
        ARCH_LABEL="$(uname -m)"
    fi
fi

VST3_BUNDLE="${BUNDLE_STAGE}/YT2MP3.vst3"
AU_BUNDLE="${BUNDLE_STAGE}/YT2MP3.component"
APP_BUNDLE="${BUNDLE_STAGE}/YT2MP3.app"

build_component_pkg() {
    local bundle_path="$1"
    local identifier="$2"
    local install_loc="$3"
    local out_pkg="$4"
    local bundle_name
    bundle_name="$(basename "${bundle_path}")"

    local comp_root="${STAGE_DIR}/root_${identifier}"
    local comp_plist="${STAGE_DIR}/plist_${identifier}.plist"
    mkdir -p "${comp_root}"
    ditto "${bundle_path}" "${comp_root}/${bundle_name}"

    pkgbuild --analyze --root "${comp_root}" "${comp_plist}" >/dev/null
    # Prevent Installer.app from relocating plugins onto an existing dev copy in ~/Library or build/.
    /usr/libexec/PlistBuddy -c "Set :0:BundleIsRelocatable false" "${comp_plist}" 2>/dev/null || true

    pkgbuild \
        --root "${comp_root}" \
        --component-plist "${comp_plist}" \
        --identifier "${identifier}" \
        --version "${VERSION}" \
        --install-location "${install_loc}" \
        "${out_pkg}" >/dev/null
}

build_component_pkg "${VST3_BUNDLE}" "com.yt2mp3.pkg.vst3" "/Library/Audio/Plug-Ins/VST3" "${PKG_STAGE}/YT2MP3-VST3.pkg"
build_component_pkg "${AU_BUNDLE}" "com.yt2mp3.pkg.au" "/Library/Audio/Plug-Ins/Components" "${PKG_STAGE}/YT2MP3-AU.pkg"
build_component_pkg "${APP_BUNDLE}" "com.yt2mp3.pkg.standalone" "/Applications" "${PKG_STAGE}/YT2MP3-Standalone.pkg"

sed "s/@VERSION@/${VERSION}/g" "${SCRIPT_DIR}/Distribution.xml.in" > "${PKG_STAGE}/Distribution.xml"

PKG_NAME="YT2MP3-${VERSION}-macOS-${ARCH_LABEL}.pkg"
DMG_NAME="YT2MP3-${VERSION}-macOS-${ARCH_LABEL}.dmg"
OUT_PKG="${OUT_DIR}/${PKG_NAME}"
OUT_DMG="${OUT_DIR}/${DMG_NAME}"

PRODUCTBUILD_ARGS=(
    --distribution "${PKG_STAGE}/Distribution.xml"
    --package-path "${PKG_STAGE}"
)
if [[ -n "${INSTALLER_SIGN_IDENTITY:-}" ]]; then
    PRODUCTBUILD_ARGS+=(--sign "${INSTALLER_SIGN_IDENTITY}")
fi
productbuild "${PRODUCTBUILD_ARGS[@]}" "${OUT_PKG}" >/dev/null

# Stage DMG contents
cp "${OUT_PKG}" "${DMG_STAGE}/YT2MP3 Installer.pkg"
ditto "${APP_BUNDLE}" "${DMG_STAGE}/YT2MP3.app"
ln -s "/Applications" "${DMG_STAGE}/Applications"
cp "${REPO_ROOT}/LICENSE" "${DMG_STAGE}/LICENSE" 2>/dev/null || true
cp "${REPO_ROOT}/THIRD_PARTY_NOTICES.md" "${DMG_STAGE}/THIRD_PARTY_NOTICES.md" 2>/dev/null || true

cat > "${DMG_STAGE}/README.txt" <<EOF
YT2MP3 v${VERSION} (${ARCH_LABEL}) — macOS Installation
======================================================

Recommended:
1. Double-click "YT2MP3 Installer.pkg" to install:
   - VST3 Plugin: /Library/Audio/Plug-Ins/VST3/YT2MP3.vst3
   - AU Plugin:   /Library/Audio/Plug-Ins/Components/YT2MP3.component
   - Standalone:  /Applications/YT2MP3.app

Manual Standalone install:
- Drag "YT2MP3.app" into "Applications".

Runtime tools required for downloading YouTube URLs:
  brew install yt-dlp ffmpeg

If macOS reports an unidentified developer warning for unsigned builds:
  xattr -dr com.apple.quarantine "/Library/Audio/Plug-Ins/VST3/YT2MP3.vst3" \
    "/Library/Audio/Plug-Ins/Components/YT2MP3.component" \
    "/Applications/YT2MP3.app"
EOF

rm -f "${OUT_DMG}"
hdiutil create \
    -volname "YT2MP3 ${VERSION}" \
    -srcfolder "${DMG_STAGE}" \
    -ov \
    -format UDZO \
    "${OUT_DMG}" >/dev/null

echo "Created macOS installer: ${OUT_PKG}"
echo "Created macOS disk image: ${OUT_DMG}"
