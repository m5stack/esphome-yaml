#!/usr/bin/env bash
# Run one ESPHome CLI command in the pinned official image.
#
#   esphome_docker.sh <image> <cache-root> <data-dir> <command> <config> [args...]
#
# The repository is mounted read-only; ESPHome writes only to <data-dir>
# (per-config downloads, external components, build tree) and <cache-root>
# (ESP-IDF toolchain, PlatformIO packages, ccache), both owned by the
# calling user. Nothing from the runner environment is passed through.
set -euo pipefail

if [[ $# -lt 5 ]]; then
  echo "usage: $0 <image> <cache-root> <data-dir> <command> <config> [args...]" >&2
  exit 2
fi

image=$1 cache_root=$2 data_dir=$3
shift 3
repo_root="$(git -C "$(dirname "$0")" rev-parse --show-toplevel)"
mkdir -p "$cache_root" "$data_dir"

tty_args=()
[[ -t 1 ]] && tty_args=(--tty)

exec docker run --rm --init ${tty_args[@]+"${tty_args[@]}"} \
  --user "$(id -u):$(id -g)" \
  --cap-drop ALL \
  --security-opt no-new-privileges \
  --pids-limit 4096 \
  --volume "$repo_root:/src:ro" \
  --volume "$cache_root:/cache" \
  --volume "$data_dir:/data" \
  --workdir /src \
  --env HOME=/tmp \
  --env ESPHOME_DATA_DIR=/data \
  --env ESPHOME_NOGITIGNORE=1 \
  --env PLATFORMIO_SETTING_ENABLE_TELEMETRY=No \
  --env CCACHE_MAXSIZE="${CCACHE_MAXSIZE:-10G}" \
  --env PYTHONUNBUFFERED=1 \
  "$image" "$@"
