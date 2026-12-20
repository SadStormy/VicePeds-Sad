#!/usr/bin/env bash
# Idempotent, non-interactive environment setup for VicePeds-Sad on Linux cloud VMs.
# Mirrors the pinned external repos and importer/Rust dependencies from tools/build.ps1.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

# Allow non-interactive BASH_ENV shells to source ~/.bashrc exports.
if [ -f "$HOME/.bashrc" ]; then
  sed -i '/case \$- in/,/esac/d' "$HOME/.bashrc" 2>/dev/null || true
fi

# Ensure Python Pillow is available for tools/zdd and tools/characters scripts.
if ! python3 -c "import PIL" >/dev/null 2>&1; then
  python3 -m pip install --quiet --no-input pillow
fi

# Fetch and patch pinned external repositories (matching tools/build.ps1).
get_source() {
  local folder="$1" url="$2" commit="$3" patch="$4"
  local dest="$ROOT/external/$folder"
  if [ -d "$dest/.git" ]; then
    return 0
  fi
  rm -rf "$dest"
  git -c core.autocrlf=false clone --quiet "$url" "$dest"
  git -C "$dest" config core.autocrlf false
  git -C "$dest" -c advice.detachedHead=false checkout --quiet "$commit"
  if [ -n "$patch" ]; then
    git -C "$dest" apply --whitespace=nowarn "$ROOT/patches/$patch"
  fi
}

mkdir -p "$ROOT/external"
get_source "vicehook" "https://github.com/0x000NULL/vicehook" "baeb45c9808c0c88f282f239c06ed4e7868732cb" ""
get_source "vicerpf" "https://github.com/0x000NULL/vicerpf" "96f762cb0251befcc72c52c0fc0913248b900155" "vicerpf.patch"
get_source "vicerpf-carve" "https://github.com/0x000NULL/vicerpf" "96f762cb0251befcc72c52c0fc0913248b900155" "vicerpf-carve.patch"

# Install importer dependencies, bundle app.js, and generate test models.
npm --prefix "$ROOT/importer" ci --no-audit --no-fund < /dev/null
npm --prefix "$ROOT/importer" run build
if [ ! -d "$ROOT/importer/test-assets" ]; then
  npm --prefix "$ROOT/importer" run test-models
fi

# Build the CustomCharacters Rust loader and prefetch vicerpf crates.
cargo build --release --locked --quiet \
  --manifest-path "$ROOT/tools/characters/loader/Cargo.toml" \
  --target-dir "$ROOT/tools/characters/loader/target"
cargo fetch --locked --quiet --manifest-path "$ROOT/external/vicerpf/Cargo.toml"
cargo fetch --locked --quiet --manifest-path "$ROOT/external/vicerpf-carve/Cargo.toml"
