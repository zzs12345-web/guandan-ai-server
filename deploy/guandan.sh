#!/usr/bin/env bash
# guandan-ai-server management script (repo-relative paths).
#
#   ./deploy/guandan.sh build            # cmake + make the C++ server
#   ./deploy/guandan.sh start [component]
#   ./deploy/guandan.sh stop  [component]
#   ./deploy/guandan.sh restart
#   ./deploy/guandan.sh status
#
# components: server | sidecar | all (default all). nginx is configured
# separately (see deploy/nginx.conf and deploy/setup.md).
#
# Requires: built server binary (run `build` first), MySQL, Python venv with
# sidecar/requirements.txt, and DANLM_CKPT pointing at the model weights.
set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SERVER_BUILD="$ROOT/niuma-server/build"
SERVER_DIR="$SERVER_BUILD/Server"
SERVER_BIN="$SERVER_DIR/Server"
SIDECAR_DIR="$ROOT/sidecar"
SIDECAR_PORT="${SIDECAR_PORT:-8800}"
PYTHON="${PYTHON:-python3}"

SERVER_LOG="${SERVER_LOG:-/tmp/guandan-server.log}"
SIDECAR_LOG="${SIDECAR_LOG:-/tmp/guandan-sidecar.log}"
SERVER_PID="/tmp/guandan-server.pid"
SIDECAR_PID="/tmp/guandan-sidecar.pid"
SERVER_PATTERN="Server$"
SIDECAR_PATTERN="server.py --port $SIDECAR_PORT"

is_running() { [ -f "$1" ] && kill -0 "$(cat "$1")" 2>/dev/null; }

build_server() {
    echo "[build] cmake + make in $SERVER_BUILD"
    mkdir -p "$SERVER_BUILD"
    ( cd "$SERVER_BUILD" && cmake .. >/tmp/guandan-cmake.log 2>&1 && make -j"$(nproc)" )
    if [ ! -x "$SERVER_BIN" ]; then
        echo "[build] FAILED — see /tmp/guandan-cmake.log and make output"; return 1
    fi
    echo "[build] OK: $SERVER_BIN"
}

start_server() {
    if is_running "$SERVER_PID"; then echo "[server] already running"; return 0; fi
    [ -x "$SERVER_BIN" ] || { echo "[server] not built — run: $0 build"; return 1; }
    echo "[server] starting..."
    ( cd "$SERVER_DIR" && nohup ./Server > "$SERVER_LOG" 2>&1 & echo $! > "$SERVER_PID" )
    sleep 2
    is_running "$SERVER_PID" && echo "[server] started (pid $(cat "$SERVER_PID"))" \
        || { echo "[server] FAILED — tail $SERVER_LOG"; return 1; }
}

start_sidecar() {
    if is_running "$SIDECAR_PID"; then echo "[sidecar] already running"; return 0; fi
    echo "[sidecar] starting on :$SIDECAR_PORT..."
    ( cd "$SIDECAR_DIR" && nohup "$PYTHON" server.py --port "$SIDECAR_PORT" > "$SIDECAR_LOG" 2>&1 & echo $! > "$SIDECAR_PID" )
    sleep 3
    if curl -s --max-time 3 "http://127.0.0.1:$SIDECAR_PORT/health" >/dev/null 2>&1; then
        echo "[sidecar] started (pid $(cat "$SIDECAR_PID"))"
    else
        echo "[sidecar] FAILED — tail $SIDECAR_LOG"; return 1
    fi
}

stop_one() {
    local name="$1" pidfile="$2" pattern="$3"
    if is_running "$pidfile"; then kill "$(cat "$pidfile")" 2>/dev/null; fi
    pkill -f "$pattern" 2>/dev/null
    sleep 1
    pkill -9 -f "$pattern" 2>/dev/null
    rm -f "$pidfile"
    echo "[$name] stopped"
}

status() {
    echo "========== guandan-ai-server =========="
    is_running "$SERVER_PID" && echo "  [server]  running (pid $(cat "$SERVER_PID"))" || echo "  [server]  stopped"
    curl -s --max-time 2 "http://127.0.0.1:18080/config.json" >/dev/null 2>&1 && echo "  [server]  HTTP 18080 OK" || echo "  [server]  HTTP 18080 down"
    is_running "$SIDECAR_PID" && echo "  [sidecar] running (pid $(cat "$SIDECAR_PID"))" || echo "  [sidecar] stopped"
    curl -s --max-time 2 "http://127.0.0.1:$SIDECAR_PORT/health" 2>/dev/null | sed 's/^/  [sidecar] /' || echo "  [sidecar] health down"
    echo "======================================="
}

cmd="${1:-status}"; comp="${2:-all}"
case "$cmd" in
    build) build_server ;;
    start)
        [ "$comp" = all ] || [ "$comp" = server ] && start_server
        [ "$comp" = all ] || [ "$comp" = sidecar ] && start_sidecar ;;
    stop)
        [ "$comp" = all ] || [ "$comp" = sidecar ] && stop_one sidecar "$SIDECAR_PID" "$SIDECAR_PATTERN"
        [ "$comp" = all ] || [ "$comp" = server ] && stop_one server "$SERVER_PID" "$SERVER_PATTERN" ;;
    restart) "$0" stop "$comp"; sleep 1; "$0" start "$comp" ;;
    status) status ;;
    *) echo "usage: $0 {build|start|stop|restart|status} [server|sidecar|all]"; exit 1 ;;
esac
