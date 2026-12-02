#!/usr/bin/env sh
# Build and start the dashboard with sample data.
set -eu
cd "$(dirname "$0")"
make
exec ./kv-snapshot serve --demo --open "$@"
