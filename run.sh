#!/bin/sh
set -eu
cd "$(dirname "$0")"
mkdir -p build
case "${1:-}" in
  build)
    (cd endpoint && sha256sum -c SHA256SUMS)
    for version in 1 2; do
      install -m 755 "endpoint/endpoint-v$version" "build/endpoint-v$version"
      cp "endpoint/endpoint-v$version.debug" build/
      elf="build/endpoint-v$version"
      readelf -n "$elf" | awk '/Build ID/ {print "elf_build_id=" $3}'
    done
    ;;
  exercise)
    mode=${2:-normal}
    version=${3:-1}
    case "$mode:$version" in normal:1|normal:2|boundary:1|boundary:2) ;; *) exit 2 ;; esac
    "build/endpoint-v$version" "samples/$mode.tsv"
    ;;
  *) echo 'sh run.sh build | sh run.sh exercise normal|boundary 1|2' >&2; exit 2;;
esac
