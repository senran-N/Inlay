#!/bin/sh
# Inlay CLI installer for macOS (arm64) and Linux (x86_64).
# Usage:
#   curl -fsSL https://raw.githubusercontent.com/senran-N/Inlay/main/scripts/install.sh | sh
#   curl -fsSL https://raw.githubusercontent.com/senran-N/Inlay/main/scripts/install.sh | sh -s -- --version v0.2.1
set -eu

REPO="${INLAY_REPO:-senran-N/Inlay}"
INSTALL_DIR="${INLAY_INSTALL_DIR:-$HOME/.inlay}"
VERSION="${INLAY_VERSION:-latest}"
NO_MODIFY_PATH="${INLAY_NO_MODIFY_PATH:-0}"

while [ "$#" -gt 0 ]; do
  case "$1" in
    --version)
      shift
      VERSION="${1:?missing value for --version}"
      ;;
    --dir)
      shift
      INSTALL_DIR="${1:?missing value for --dir}"
      ;;
    --no-modify-path)
      NO_MODIFY_PATH=1
      ;;
    -h|--help)
      cat <<'EOF'
Install prebuilt inlay-dev CLI and native runtime templates.

Options:
  --version <tag>    Release tag to install (default: latest)
  --dir <path>       Install prefix (default: $HOME/.inlay)
  --no-modify-path   Do not modify shell rc files
EOF
      exit 0
      ;;
    *)
      printf 'inlay install: unknown option: %s\n' "$1" >&2
      exit 1
      ;;
  esac
  shift
done

OS="$(uname -s)"
ARCH="$(uname -m)"
case "$OS/$ARCH" in
  Darwin/arm64)
    ASSET="inlay-macos-arm64.tar.gz"
    ;;
  Linux/x86_64|Linux/amd64)
    ASSET="inlay-linux-x64.tar.gz"
    ;;
  *)
    printf 'inlay install: no prebuilt binary for %s/%s.\n' "$OS" "$ARCH" >&2
    printf 'Build from source: https://github.com/%s#build--verify\n' "$REPO" >&2
    exit 1
    ;;
esac

if ! command -v curl >/dev/null 2>&1; then
  printf 'inlay install: curl is required.\n' >&2
  exit 1
fi

if [ "$VERSION" = "latest" ]; then
  BASE_URL="https://github.com/${REPO}/releases/latest/download"
else
  BASE_URL="https://github.com/${REPO}/releases/download/${VERSION}"
fi

TMP_DIR="$(mktemp -d "${TMPDIR:-/tmp}/inlay-install.XXXXXX")"
cleanup() { rm -rf "$TMP_DIR"; }
trap cleanup EXIT INT TERM

ARCHIVE="$TMP_DIR/$ASSET"
SUMS="$TMP_DIR/SHA256SUMS.txt"

printf 'Downloading %s (%s)...\n' "$ASSET" "$VERSION"
curl -fL --retry 3 --proto '=https' --tlsv1.2 -o "$ARCHIVE" "${BASE_URL}/${ASSET}"
curl -fL --retry 3 --proto '=https' --tlsv1.2 -o "$SUMS" "${BASE_URL}/SHA256SUMS.txt"

EXPECTED="$(awk -v f="$ASSET" '$2 == f || $2 == ("*" f) { print $1; exit }' "$SUMS")"
if [ -z "$EXPECTED" ]; then
  printf 'inlay install: %s not listed in SHA256SUMS.txt\n' "$ASSET" >&2
  exit 1
fi

if command -v sha256sum >/dev/null 2>&1; then
  ACTUAL="$(sha256sum "$ARCHIVE" | awk '{ print $1 }')"
elif command -v shasum >/dev/null 2>&1; then
  ACTUAL="$(shasum -a 256 "$ARCHIVE" | awk '{ print $1 }')"
else
  printf 'inlay install: sha256sum or shasum is required to verify download.\n' >&2
  exit 1
fi

if [ "$ACTUAL" != "$EXPECTED" ]; then
  printf 'inlay install: SHA-256 mismatch for %s\n  expected: %s\n  actual:   %s\n' "$ASSET" "$EXPECTED" "$ACTUAL" >&2
  exit 1
fi

STAGE="$TMP_DIR/extract"
mkdir -p "$STAGE"
tar -xzf "$ARCHIVE" -C "$STAGE"

mkdir -p "$INSTALL_DIR"
rm -rf "$INSTALL_DIR/bin" "$INSTALL_DIR/lib" "$INSTALL_DIR/share"
cp -R "$STAGE/"* "$INSTALL_DIR/"
chmod +x "$INSTALL_DIR/bin/inlay-dev"

if [ "$OS" = "Darwin" ] && command -v xattr >/dev/null 2>&1; then
  xattr -dr com.apple.quarantine "$INSTALL_DIR" 2>/dev/null || true
fi

BIN_DIR="$INSTALL_DIR/bin"
EXPORT_LINE="export PATH=\"${BIN_DIR}:\$PATH\""

if [ "$NO_MODIFY_PATH" != "1" ]; then
  PROFILE=""
  case "${SHELL:-}" in
    */zsh)  PROFILE="$HOME/.zshrc" ;;
    */bash) PROFILE="$HOME/.bashrc" ;;
  esac
  if [ -n "$PROFILE" ] && [ -w "$(dirname "$PROFILE")" ]; then
    if ! [ -f "$PROFILE" ] || ! grep -F "$BIN_DIR" "$PROFILE" >/dev/null 2>&1; then
      printf '\n# Inlay CLI\n%s\n' "$EXPORT_LINE" >> "$PROFILE"
      printf 'Added %s to %s\n' "$BIN_DIR" "$PROFILE"
    fi
  fi
fi

printf '\nInstalled: '
"$BIN_DIR/inlay-dev" --version
printf '\nGet started:\n'
case ":${PATH:-}:" in
  *":${BIN_DIR}:"*) ;;
  *) printf '  %s\n' "$EXPORT_LINE" ;;
esac
printf '  inlay-dev init my-app\n'
printf '  inlay-dev run my-app\n'
