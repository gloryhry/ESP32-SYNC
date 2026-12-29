# Shared by production and SoftAP diagnostic entry points.
case "${1:-}" in
  core|supermini) board="$1"; shift ;;
  *) echo "Usage: $0 {core|supermini} [PORT [action]]" >&2; exit 2 ;;
esac
project_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
idf_image='espressif/idf:v5.5.5@sha256:a9231d0697ab8f7517cc072e93b7c83e04907bfbfba80b6440d7dbbf90665cf2'
profile=production
if [[ "$0" == *-ap-probe.sh ]]; then profile=ap-probe; fi
