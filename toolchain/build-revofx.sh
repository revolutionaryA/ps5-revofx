#!/bin/bash
# Build RevoFX (ps5-revofx.elf): PS5 / PS5 Slim 12.20 GTA VI 01.003.001 pure 30fps native ultra-quality payload.
# Strips all frame-generation pipelines (MOTION / FSR3 / LSFG / dxbc2spv), keeps FSR4 (FSR 4.1.2 + FSR4-SOLIZ),
# recovers +512 MiB VRAM on Base PS5, and unlocks the full 99-row graphics engine for 2K@30fps and 4K@30fps.
#
# Prerequisites:
#   - bash toolchain/setup.sh
#   - PS5SX2=/path/to/PS5SX2 (or cloned at toolchain/PS5SX2)
#   - clang/clang++/ld.lld/llvm-objcopy/llvm-ar/llvm-nm/llvm-config (LLVM 18 recommended)
#   - glslangValidator (glslang-tools), spirv-val (optional, spirv-tools), python3, curl
#
# Optional overrides:
#   VICEFX_ELF=/path/to/ps5-vicefx-1.1.2.elf   (otherwise downloaded from official GPL-3.0 release & SHA-256 verified)
set -euo pipefail

TC="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "$TC/.." && pwd)"
M3="$REPO/native/m3b3"
ONE="$REPO/native/one"
AUTO="$REPO/native/auto"
DIST="$REPO/dist"

# Prefer LLVM 18 binaries on Ubuntu/Debian if installed side-by-side
if [ -d /usr/lib/llvm-18/bin ]; then
  export PATH="/usr/lib/llvm-18/bin:$PATH"
fi

VICEFX_URL="https://github.com/windystrife/ps5-vicefx/releases/download/v1.1.2/ps5-vicefx-1.1.2.elf"
VICEFX_SHA="cf5eff9bae0304ed0cdcc5754f220e74360007a3027e7c26048a41e4bbafe461"
VICEFX_ELF="${VICEFX_ELF:-$TC/dl/ps5-vicefx-1.1.2.elf}"

mkdir -p "$TC/dl" "$DIST"
if [ ! -s "$VICEFX_ELF" ]; then
  echo "=== downloading official GPL-3.0 ps5-vicefx-1.1.2.elf ==="
  curl -fsSL -o "$VICEFX_ELF" "$VICEFX_URL"
fi
GOT_SHA="$( (sha256sum "$VICEFX_ELF" 2>/dev/null || shasum -a 256 "$VICEFX_ELF") | awk '{print $1}' )"
if [ "$GOT_SHA" != "$VICEFX_SHA" ]; then
  echo "FAIL: SHA-256 mismatch for $VICEFX_ELF: got $GOT_SHA, want $VICEFX_SHA" >&2
  exit 1
fi
echo "verified ps5-vicefx-1.1.2.elf ($GOT_SHA)"

echo "=== 1/5 compiling FSR4 auxiliary compute shaders ==="
SPV_DIR="$(mktemp -d /tmp/revofx-spv.XXXXXX)"
trap 'rm -rf "$SPV_DIR"' EXIT
F4_SHADERS=(f4_exp f4_rcas f4_hist f4_grain f4_hal f4_pass f4_dofa f4_dofp f4_dofg f4_dofz)
for s in "${F4_SHADERS[@]}"; do
  EXTRA_GLSL_FLAGS=()
  if [ "$s" = "f4_rcas" ]; then
    EXTRA_GLSL_FLAGS=(-DREVO_QUALITY_ONLY=1)
  fi
  glslangValidator -V --target-env vulkan1.1 -I"$M3/fsr4" "${EXTRA_GLSL_FLAGS[@]}" -o "$SPV_DIR/$s.spv" "$M3/fsr4/$s.comp"
  if command -v spirv-val >/dev/null 2>&1; then
    spirv-val --target-env vulkan1.1 "$SPV_DIR/$s.spv"
  fi
done

echo "=== 2/5 extracting 01.003.001 tables + FSR4 neural weights/SPIR-V ==="
python3 "$REPO/native/tools/extract_vicefx_assets.py" "$VICEFX_ELF" --spv-dir "$SPV_DIR"

echo "=== 2b/5 building launch hook blob (reghook_blob.h) ==="
LLVM_BIN="$(dirname "$(command -v llvm-nm)")"
PS5_PAYLOAD_SDK="$TC/ps5-payload-sdk" LLVM_BIN="$LLVM_BIN" BLOB_ONLY=1 bash "$REPO/native/m2r/build.sh"

echo "=== 3/5 building RevoFX FSR4-only in-game module (no frame generation) ==="
(
  . "$TC/env.sh"
  export AR="${AR:-$(command -v llvm-ar-18 || command -v llvm-ar)}"
  export REVO_QUALITY_ONLY=1
  export G6_MULTIGEN=1 G6_INLINE=1 G6_MVVIEW=1 G6_MVFG=0
  export G6_FSR3=0 G6_FSR4_F4=1 G6_FSR4_FG=0 G6_FSR4_LSFG=0
  bash "$M3/setup.sh" > "$TC/setup.log" 2>&1 || { tail -30 "$TC/setup.log"; exit 1; }
  bash "$M3/build-lsfg.sh" > "$TC/module-build.log" 2>&1 || { tail -40 "$TC/module-build.log"; exit 1; }
  cp /tmp/g6mod/lsfg/mod-native.elf "$M3/vk.bin"
  (cd "$M3" && "$LLD" -m elf_x86_64 -r -b binary -o vk_blob.o vk.bin)
  python3 "$REPO/native/tools/region_check.py" "$M3/vk.bin"
  file_size() { stat -c %s "$1" 2>/dev/null || stat -f %z "$1"; }
  sha256_short() { (sha256sum "$1" 2>/dev/null || shasum -a 256 "$1") | cut -c1-8; }
  echo "module $(sha256_short "$M3/vk.bin") ($(file_size "$M3/vk.bin") bytes)"
)

echo "=== 4/5 building RevoFX loader payload (ps5-fg.elf) ==="
LLVM_BIN="$(dirname "$(command -v llvm-nm)")"
PS5_PAYLOAD_SDK="$TC/ps5-payload-sdk" LLVM_BIN="$LLVM_BIN" \
  REVO_QUALITY_ONLY=1 VARIANT=120 NODLL=1 bash "$ONE/build.sh"

echo "=== 5/5 building resident auto-launcher (ps5-revofx.elf) ==="
PS5_PAYLOAD_SDK="$TC/ps5-payload-sdk" LLVM_BIN="$LLVM_BIN" \
  REVO_QUALITY_ONLY=1 PAYLOAD="$ONE/ps5-fg.elf" OUT="ps5-revofx.elf" bash "$AUTO/build.sh"

cp "$AUTO/ps5-revofx.elf" "$DIST/ps5-revofx.elf"
(cd "$DIST" && (sha256sum ps5-revofx.elf 2>/dev/null || shasum -a 256 ps5-revofx.elf) > SHA256SUMS.txt)
cat "$DIST/SHA256SUMS.txt"
echo "=== RevoFX build complete: $DIST/ps5-revofx.elf ==="
