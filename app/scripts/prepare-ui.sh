#!/bin/sh
# Runs before `tauri dev` / `tauri build` (beforeDevCommand / beforeBuildCommand in
# tauri.conf.json): stages the simcore sidecar, then starts the Vite dev server or builds the UI.
#
# The shell tells the UI the simcore address when the window opens (config.rs, ui_init_script),
# so the build does not depend on the port.
#
# Usage: prepare-ui.sh dev|build
set -eu

script_dir=$(cd "$(dirname "$0")" && pwd)
ui_dir="$script_dir/../../ui"
# Not 5173: the user's own `npm run dev` often runs there (CLAUDE.md, Learnings).
dev_server_port=5180

sh "$script_dir/stage-sidecar.sh"

case "${1:-}" in
    dev)
        # --strictPort: fail instead of silently moving to another port that devUrl does not know.
        exec npm --prefix "$ui_dir" run dev -- --port "$dev_server_port" --strictPort
        ;;
    build)
        exec npm --prefix "$ui_dir" run build
        ;;
    *)
        echo "usage: $0 dev|build" >&2
        exit 2
        ;;
esac
