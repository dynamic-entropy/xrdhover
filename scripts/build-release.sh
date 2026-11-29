#!/usr/bin/env bash
# Build one release tarball via Containerfile.
#
# Defaults are the tckestrel grid artifact: AlmaLinux 9, linux/amd64,
# asset suffix linux-amd64, BUILD_OS el9-amd64.
#
#   ALMA_VERSION=9  PLATFORM=linux/amd64  → linux-amd64       (el9-amd64)
#   ALMA_VERSION=9  PLATFORM=linux/arm64  → linux-aarch64     (el9-aarch64)
#   ALMA_VERSION=10 PLATFORM=linux/amd64  → linux-amd64-el10  (el10-amd64)
#   ALMA_VERSION=10 PLATFORM=linux/arm64  → linux-aarch64-el10 (el10-aarch64)
#
# linux-amd64 and linux-aarch64 are only the el9 builds. An el10 build
# always takes the -el10 suffix.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

MISSING=()
HINTS=()

add_missing() {
  MISSING+=("$1")
  shift
  if [[ $# -gt 0 ]]; then
    HINTS+=("$*")
  fi
}

have_cmd() { command -v "$1" >/dev/null 2>&1; }

echo "==> checking build prerequisites"

[[ -f Containerfile ]] || add_missing "Containerfile" "run from the repo root (missing ./Containerfile)"
[[ -d packaging/share/xrdhover ]] || add_missing "packaging/share/xrdhover" \
  "restore packaging/share examples used in the release tarball"
[[ -f scripts/install.sh ]] || add_missing "scripts/install.sh" "restore the install script"
[[ -f CMakeLists.txt ]] || add_missing "CMakeLists.txt" "run from the xrdhover repo root"

ENGINE=""
if have_cmd podman; then
  ENGINE=podman
elif have_cmd docker; then
  ENGINE=docker
else
  add_missing "container engine (podman or docker)" \
    "sudo dnf install -y podman   # or install Docker"
fi

have_cmd tar || add_missing "command 'tar'" "sudo dnf install -y tar"
if ! have_cmd sha256sum && ! have_cmd shasum; then
  add_missing "command 'sha256sum' (or shasum)" "sudo dnf install -y coreutils"
fi

if [[ ${#MISSING[@]} -gt 0 ]]; then
  echo "error: missing build prerequisites:" >&2
  i=0
  for m in "${MISSING[@]}"; do
    echo "  - ${m}" >&2
    if [[ $i -lt ${#HINTS[@]} && -n "${HINTS[$i]}" ]]; then
      echo "      fix: ${HINTS[$i]}" >&2
    fi
    i=$((i + 1))
  done
  exit 1
fi

VERSION="${VERSION:-}"
if [[ -z "$VERSION" ]]; then
  VERSION="$(sed -n 's/^[[:space:]]*set(XRDHOVER_VERSION[[:space:]]*"\([0-9.]*\)").*/\1/p' CMakeLists.txt | head -1)"
fi
if [[ -z "$VERSION" ]]; then
  echo "error: could not determine VERSION from CMakeLists.txt" >&2
  echo "  fix: set VERSION=0.1.0 explicitly" >&2
  exit 1
fi

PLATFORM="${PLATFORM:-linux/amd64}"
ALMA_VERSION="${ALMA_VERSION:-9}"

case "$PLATFORM" in
  linux/amd64) CPU=amd64 ;;
  linux/arm64) CPU=aarch64 ;;
  *)
    echo "error: PLATFORM must be linux/amd64 or linux/arm64 (got ${PLATFORM})" >&2
    exit 1
    ;;
esac

case "$ALMA_VERSION" in
  9) ARCH_DEFAULT="linux-${CPU}" ;;
  10) ARCH_DEFAULT="linux-${CPU}-el10" ;;
  *)
    echo "error: ALMA_VERSION must be 9 or 10 (got ${ALMA_VERSION})" >&2
    exit 1
    ;;
esac

ARCH="${ARCH:-$ARCH_DEFAULT}"
if [[ "$ARCH" != "$ARCH_DEFAULT" ]]; then
  echo "error: ARCH=${ARCH} does not match ALMA_VERSION=${ALMA_VERSION} PLATFORM=${PLATFORM}" >&2
  echo "  expected ARCH=${ARCH_DEFAULT}" >&2
  echo "  linux-amd64 and linux-aarch64 are the el9 artifacts" >&2
  exit 1
fi

IMAGE_TAG="${IMAGE_TAG:-xrdhover-build:${VERSION}-el${ALMA_VERSION}-${CPU}}"
DIST_DIR="${DIST_DIR:-${ROOT}/dist}"
STAGE="${DIST_DIR}/stage/xrdhover-${VERSION}-${ARCH}"
TARBALL="${DIST_DIR}/xrdhover-${VERSION}-${ARCH}.tar.gz"

echo "  ok: engine=${ENGINE}, version=${VERSION}, arch=${ARCH}, alma=${ALMA_VERSION}, platform=${PLATFORM}"
host_machine="$(uname -m)"
case "$host_machine" in
  x86_64|amd64) host_platform=linux/amd64 ;;
  aarch64|arm64) host_platform=linux/arm64 ;;
  *) host_platform="" ;;
esac
if [[ -n "$host_platform" && "$host_platform" != "$PLATFORM" ]]; then
  echo "note: host is ${host_machine}; build uses --platform=${PLATFORM} (needs qemu/binfmt)" >&2
fi

echo "==> building image ${IMAGE_TAG} with ${ENGINE} (platform ${PLATFORM})"
if ! "$ENGINE" build \
    --platform="${PLATFORM}" \
    --build-arg "VERSION=${VERSION}" \
    --build-arg "ALMA_VERSION=${ALMA_VERSION}" \
    -t "$IMAGE_TAG" \
    -f Containerfile \
    .; then
  echo "error: container build failed" >&2
  echo "  common fixes:" >&2
  echo "    - on a ${host_machine} host, build ${PLATFORM} with qemu-user-static / binfmt" >&2
  echo "    - check network access to pull almalinux:${ALMA_VERSION} and XRootD 6 packages" >&2
  exit 1
fi

echo "==> extracting binary"
rm -rf "${DIST_DIR}/stage"
mkdir -p "${STAGE}/bin" "${STAGE}/share"
cid="$("$ENGINE" create --platform="${PLATFORM}" "$IMAGE_TAG")"
cleanup() { "$ENGINE" rm -f "$cid" >/dev/null 2>&1 || true; }
trap cleanup EXIT
"$ENGINE" cp "${cid}:/out/xrdhover" "${STAGE}/bin/xrdhover"
chmod 0755 "${STAGE}/bin/xrdhover"
printf 'el%s-%s\n' "${ALMA_VERSION}" "${CPU}" >"${STAGE}/BUILD_OS"
# Version match is checked inside the Containerfile build; do not re-exec the
# staged binary here — the host may be a different arch than PLATFORM.
cp -a packaging/share/xrdhover "${STAGE}/share/"

echo "==> packing ${TARBALL}"
mkdir -p "$DIST_DIR"
tar -C "${DIST_DIR}/stage" -czf "$TARBALL" "xrdhover-${VERSION}-${ARCH}"

(
  cd "$DIST_DIR"
  if have_cmd sha256sum; then
    sha256sum "xrdhover-${VERSION}-${ARCH}.tar.gz" > SHA256SUMS
  else
    shasum -a 256 "xrdhover-${VERSION}-${ARCH}.tar.gz" > SHA256SUMS
  fi
)

cp -f "${ROOT}/scripts/install.sh" "${DIST_DIR}/install.sh"
chmod 0755 "${DIST_DIR}/install.sh"

echo "Built:"
echo "  ${TARBALL}"
echo "  ${DIST_DIR}/SHA256SUMS"
echo "  ${DIST_DIR}/install.sh"
