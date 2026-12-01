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
  ./rgds64-miyoo64-test
  tmp=$(mktemp -d)
  trap 'rm -rf "$tmp"' EXIT HUP INT TERM
  ./rgds64-oot-replay --fixture "$tmp/synthetic.cap"
  ./rgds64-oot-replay "$tmp/synthetic.cap" "$tmp/synthetic.ppm"
) > "$log" 2>&1
cat "$log"
