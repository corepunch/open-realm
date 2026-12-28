#!/usr/bin/env bash
set -euo pipefail

# May need this once on x86:
# docker run --privileged --rm tonistiigi/binfmt --install arm64

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/../.." && pwd)"
BUILD_DIR="${REPO_ROOT}/build"

IMAGE_NAME="openrealm-portmaster"
CONTAINER_NAME="openrealm-portmaster-extract"
ZIP_NAME="openrealmwc3.zip"
BUNDLE_FFMPEG_LIBS="${BUNDLE_FFMPEG_LIBS:-1}"

if command -v docker >/dev/null 2>&1; then
    CONTAINER_ENGINE=docker
elif command -v podman >/dev/null 2>&1; then
    CONTAINER_ENGINE=podman
else
    echo "ERROR: Docker or Podman is required to build the PortMaster package."
    exit 1
fi

mkdir -p "${BUILD_DIR}"

# Linux x86_64 hosts need ARM64 emulation.
if [ "$(uname -m)" != "aarch64" ]; then
    if ! "${CONTAINER_ENGINE}" run --rm --platform linux/arm64 ubuntu:22.04 true >/dev/null 2>&1; then
        echo "ARM64 container emulation is not installed for ${CONTAINER_ENGINE}."
        echo
        echo "Run once:"
        echo "  ${CONTAINER_ENGINE} run --privileged --rm tonistiigi/binfmt --install arm64"
        exit 1
    fi
fi

command -v zip >/dev/null || {
    echo "ERROR: zip is required."
    exit 1
}

command -v unzip >/dev/null || {
    echo "ERROR: unzip is required."
    exit 1
}

echo "Building ARM64 PortMaster image with ${CONTAINER_ENGINE}..."

if [ "${CONTAINER_ENGINE}" = docker ]; then
    docker buildx build \
        --platform linux/arm64 \
        --load \
        --build-arg "BUNDLE_FFMPEG_LIBS=${BUNDLE_FFMPEG_LIBS}" \
        -f "${SCRIPT_DIR}/Dockerfile" \
        -t "${IMAGE_NAME}" \
        "${REPO_ROOT}"
else
    podman build \
        --platform linux/arm64 \
        --build-arg "BUNDLE_FFMPEG_LIBS=${BUNDLE_FFMPEG_LIBS}" \
        -f "${SCRIPT_DIR}/Dockerfile" \
        -t "${IMAGE_NAME}" \
        "${REPO_ROOT}"
fi

"${CONTAINER_ENGINE}" rm -f "${CONTAINER_NAME}" >/dev/null 2>&1 || true

"${CONTAINER_ENGINE}" create \
    --name "${CONTAINER_NAME}" \
    "${IMAGE_NAME}" >/dev/null

cleanup() {
    "${CONTAINER_ENGINE}" rm -f "${CONTAINER_NAME}" >/dev/null 2>&1 || true
}
trap cleanup EXIT

echo "Copying PortMaster zip..."

rm -f "${BUILD_DIR}/${ZIP_NAME}"

"${CONTAINER_ENGINE}" cp \
    "${CONTAINER_NAME}:/src/release/${ZIP_NAME}" \
    "${BUILD_DIR}/${ZIP_NAME}"

if [ ! -s "${BUILD_DIR}/${ZIP_NAME}" ]; then
    echo "ERROR: PortMaster zip was not created:"
    echo "  ${BUILD_DIR}/${ZIP_NAME}"
    exit 1
fi

echo
echo "Created:"
echo "  ${BUILD_DIR}/${ZIP_NAME}"
