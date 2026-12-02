#!/bin/sh
# Read-only diagnostic except for the requested log and temporary fixture.
set -eu
cd "$(dirname "$0")"
log="${1:-rgds64-device.log}"
(
  uname -a
  cat /etc/os-release 2>/dev/null || :
  ls -l /dev/dri 2>/dev/null || :
  ldd ./rgds64-smoke || :
  unset LIBGL_ALWAYS_SOFTWARE
  export EGL_PLATFORM=surfaceless
  ./rgds64-smoke
  ./rgds64-combiner
  ./rgds64-tiles
  ./rgds64-targets
  if [ -x ./rgds64-oot-tmem-feedback-test ]; then
    RG64_OOT_EXPORT_DIRECT=0 ./rgds64-oot-tmem-feedback-test
    RG64_OOT_EXPORT_DIRECT=1 ./rgds64-oot-tmem-feedback-test --direct
  fi
  if [ -x ./rgds64-oot-memory-blend-test ]; then
    ./rgds64-oot-memory-blend-test
  fi
  RG64_RECEIVER_DZ=1 RG64_RECEIVER_DZ_STRICT=1 RG64_DECAL_DIRECT=0 ./rgds64-targets --strict-dz
  RG64_RECEIVER_DZ=1 RG64_RECEIVER_DZ_STRICT=1 RG64_DECAL_DIRECT=1 ./rgds64-targets --strict-dz
  ./rgds64-miyoo64-test
  tmp=$(mktemp -d)
  trap 'rm -rf "$tmp"' EXIT HUP INT TERM
  ./rgds64-oot-replay --fixture "$tmp/synthetic.cap"
  ./rgds64-oot-replay "$tmp/synthetic.cap" "$tmp/synthetic.ppm"
  ./rgds64-oot-replay --selftest-decal
  if [ -x ./rgds64-oot-depth-init-test ]; then
    ./rgds64-oot-depth-init-test --legacy
    ./rgds64-oot-depth-init-test
  fi
  if [ -x ./rgds64-oot-opaque-blend-test ]; then
    ./rgds64-oot-opaque-blend-test --legacy
    ./rgds64-oot-opaque-blend-test
  fi
  ./rgds64-oot-replay --sequence 12 "$tmp/synthetic.cap"
  # Do NOT open SDL/KMS from this SSH diagnostic; it requires display ownership.
) > "$log" 2>&1
cat "$log"
