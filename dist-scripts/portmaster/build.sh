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
PORTMASTER_EOS="${PORTMASTER_EOS:-0}"
PORTMASTER_EOS_SDK_ROOT="${PORTMASTER_EOS_SDK_ROOT:-${REPO_ROOT}/data/eos/SDK}"
PORTMASTER_EOS_CONFIG_FILE="${PORTMASTER_EOS_CONFIG_FILE:-${REPO_ROOT}/data/eos/eos.cfg}"
EOS_CONTEXT_DIR="${REPO_ROOT}/.portmaster-eos-context"
CONTAINER_CREATED=0

case "${PORTMASTER_EOS}" in
    0|1) ;;
    *) echo "ERROR: PORTMASTER_EOS must be 0 or 1." >&2; exit 1 ;;
esac

if command -v docker >/dev/null 2>&1; then
    CONTAINER_ENGINE=docker
elif command -v podman >/dev/null 2>&1; then
    CONTAINER_ENGINE=podman
else
    echo "ERROR: Docker or Podman is required to build the PortMaster package."
    exit 1
fi

cleanup() {
    if [ "${CONTAINER_CREATED}" = "1" ]; then
        "${CONTAINER_ENGINE}" rm -f "${CONTAINER_NAME}" >/dev/null 2>&1 || true
    fi
    rm -rf "${EOS_CONTEXT_DIR}"
}
trap cleanup EXIT

mkdir -p "${BUILD_DIR}"
rm -rf "${EOS_CONTEXT_DIR}"
if [ "${PORTMASTER_EOS}" = "1" ]; then
    EOS_RUNTIME="${PORTMASTER_EOS_SDK_ROOT}/Bin/libEOSSDK-LinuxArm64-Shipping.so"
    EOS_NOTICE="${PORTMASTER_EOS_SDK_ROOT%/SDK}/ThirdPartyNotices/ThirdPartySoftwareNotice.txt"
    for file in "${PORTMASTER_EOS_SDK_ROOT}/Include/eos_sdk.h" "${EOS_RUNTIME}" "${EOS_NOTICE}" "${PORTMASTER_EOS_CONFIG_FILE}"; do
        if [ ! -s "${file}" ]; then
            echo "ERROR: PortMaster EOS build input is missing or empty: ${file}" >&2
            exit 1
        fi
    done
    mkdir -p "${EOS_CONTEXT_DIR}/SDK/Include" "${EOS_CONTEXT_DIR}/SDK/Bin"
    cp -a "${PORTMASTER_EOS_SDK_ROOT}/Include/." "${EOS_CONTEXT_DIR}/SDK/Include/"
    cp "${EOS_RUNTIME}" "${EOS_CONTEXT_DIR}/SDK/Bin/"
    cp "${EOS_NOTICE}" "${EOS_CONTEXT_DIR}/ThirdPartySoftwareNotice.txt"
    cp "${PORTMASTER_EOS_CONFIG_FILE}" "${EOS_CONTEXT_DIR}/eos.cfg"
    chmod 700 "${EOS_CONTEXT_DIR}"
    chmod 600 "${EOS_CONTEXT_DIR}/eos.cfg"
fi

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
        --build-arg "PORTMASTER_EOS=${PORTMASTER_EOS}" \
        -f "${SCRIPT_DIR}/Dockerfile" \
        -t "${IMAGE_NAME}" \
        "${REPO_ROOT}"
else
    podman build \
        --platform linux/arm64 \
        --build-arg "BUNDLE_FFMPEG_LIBS=${BUNDLE_FFMPEG_LIBS}" \
        --build-arg "PORTMASTER_EOS=${PORTMASTER_EOS}" \
        -f "${SCRIPT_DIR}/Dockerfile" \
        -t "${IMAGE_NAME}" \
        "${REPO_ROOT}"
fi

"${CONTAINER_ENGINE}" rm -f "${CONTAINER_NAME}" >/dev/null 2>&1 || true

"${CONTAINER_ENGINE}" create \
    --name "${CONTAINER_NAME}" \
    "${IMAGE_NAME}" >/dev/null
CONTAINER_CREATED=1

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
