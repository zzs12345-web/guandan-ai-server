#!/bin/bash
# ============================================================
# 掼蛋整套服务管理脚本
#   1. C++ 游戏服务端  /opt/niuma-server/server-main/build/Server/Server
#   2. Python AI 旁车  ~/niuma-danlm/sidecar/server.py (端口 8800)
#   3. Nginx 前端      Cocos 客户端 (PC 端口 80, H5 端口 81)
#
# 用法:
#   ./guandan.sh start    启动全部服务
#   ./guandan.sh stop     停止全部服务
#   ./guandan.sh restart  重启全部服务
#   ./guandan.sh status   查看服务状态
#   ./guandan.sh scheme            查看当前 AI 方案
#   ./guandan.sh scheme danlm      切到纯 DanLM（默认）并重启服务端+旁车
#   ./guandan.sh scheme peek18     切到「手牌≤18 张时偷看全桌牌推演」并重启服务端+旁车
#                                 （可选值：danlm | peek12 | peek18 | peek27）
#   ./guandan.sh deploy   编译服务端并重启（改完 C++ 代码必走这步，防止「编译了没部署」）
#   ./guandan.sh start sidecar   只启动旁车
#   ./guandan.sh stop sidecar    只停止旁车
#   ./guandan.sh start nginx     只启动前端
#   ./guandan.sh stop nginx      只停止前端
#
# ⚠️ 权威管理方式 = 本脚本（nohup+pidfile）。不要再用 systemctl 起 niuma-server，
#    也不要手动裸 nohup —— 2026-08-14 事故：19:43 编译的修复因旧进程占端口没生效。
# ============================================================

SERVER_DIR="/opt/niuma-server/server-main/build/Server"
SERVER_BIN="$SERVER_DIR/Server"
SERVER_LOG="/tmp/niuma-server.log"
SERVER_PID="/tmp/niuma-server.pid"

SIDECAR_DIR="$HOME/niuma-danlm/sidecar"
SIDECAR_SCRIPT="$SIDECAR_DIR/server.py"
SIDECAR_LOG="/tmp/sidecar.log"
SIDECAR_PID="/tmp/sidecar.pid"
SIDECAR_PORT=8800

# AI 方案（持久化；start/restart 都按它启动）。danlm=纯 DanLM；peekN=手牌≤N 张时用全桌真实手牌推演
SCHEME_FILE="$HOME/niuma-danlm/ai-scheme"
get_scheme() {
    local v
    v=$(cat "$SCHEME_FILE" 2>/dev/null | tr -d '[:space:]')
    case "$v" in
        danlm|peek12|peek18|peek27) echo "$v" ;;
        *) echo "danlm" ;;
    esac
}
valid_scheme() {
    case "$1" in danlm|peek12|peek18|peek27) return 0 ;; *) return 1 ;; esac
}
# 服务端等旁车预测的超时：纯 DanLM 2 秒；peek 方案搜索较慢放到 20 秒
server_sidecar_timeout() {
    if [ "$(get_scheme)" = "danlm" ]; then echo 2; else echo 20; fi
}

# ------------------------------------------------------------
# 工具函数
# ------------------------------------------------------------
is_running() {
    # $1 = pid 文件路径，$2 = pgrep 模式（已展开）
    local pid_file="$1"
    local pattern="$2"
    if [ -f "$pid_file" ]; then
        local pid=$(cat "$pid_file" 2>/dev/null)
        if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then
            return 0
        fi
    fi
    # pid 文件失效，尝试按进程名找
    if pgrep -f "$pattern" > /dev/null 2>&1; then
        return 0
    fi
    return 1
}

# 服务端进程匹配（实际命令行是 ./Server）
SERVER_PATTERN="Server$"
# 旁车进程匹配
SIDECAR_PATTERN="server.py --port $SIDECAR_PORT"

# ------------------------------------------------------------
# 服务端
# ------------------------------------------------------------
start_server() {
    if is_running "$SERVER_PID" "$SERVER_PATTERN"; then
        echo "[server] 已在运行 (pid $(pgrep -f "$SERVER_PATTERN" | head -1))"
        return 0
    fi
    echo "[server] 启动中..."
    cd "$SERVER_DIR" || { echo "[server] 目录不存在: $SERVER_DIR"; return 1; }
    GUANDAN_SIDECAR_TIMEOUT=$(server_sidecar_timeout) nohup ./Server > "$SERVER_LOG" 2>&1 &
    echo $! > "$SERVER_PID"
    sleep 2
    if is_running "$SERVER_PID" "$SERVER_PATTERN"; then
        echo "[server] 已启动 (pid $(cat $SERVER_PID))"
        # 验证 HTTP 端口
        curl -s --max-time 3 http://127.0.0.1:18080/config.json > /dev/null 2>&1 \
            && echo "[server] HTTP 端口 18080 正常" \
            || echo "[server] ⚠️ HTTP 端口 18080 未就绪，查看日志: tail -20 $SERVER_LOG"
    else
        echo "[server] ❌ 启动失败，日志: tail -20 $SERVER_LOG"
        return 1
    fi
}

stop_server() {
    if ! is_running "$SERVER_PID" "$SERVER_PATTERN"; then
        echo "[server] 未在运行"
        rm -f "$SERVER_PID"
        return 0
    fi
    echo "[server] 停止中..."
    # 优先用 pid 文件，其次按进程名
    if [ -f "$SERVER_PID" ]; then
        kill "$(cat $SERVER_PID)" 2>/dev/null
    fi
    pkill -f "$SERVER_PATTERN" 2>/dev/null
    sleep 2
    if is_running "$SERVER_PID" "$SERVER_PATTERN"; then
        echo "[server] ❌ 停止失败，强制结束"
        pkill -9 -f "$SERVER_PATTERN" 2>/dev/null
        sleep 1
    fi
    rm -f "$SERVER_PID"
    echo "[server] 已停止"
}

# ------------------------------------------------------------
# 编译部署（编译 + 重启服务端）
# ------------------------------------------------------------
deploy_server() {
    echo "[deploy] 编译服务端..."
    cd "$SERVER_DIR/.." || { echo "[deploy] 目录不存在: $SERVER_DIR/.."; return 1; }
    local make_out make_ret
    make_out=$(make -j"$(nproc)" 2>&1)
    make_ret=$?
    echo "$make_out" | tail -5
    if [ $make_ret -ne 0 ]; then
        echo "[deploy] ❌ 编译失败"
        return 1
    fi
    if [ ! -x "$SERVER_BIN" ]; then
        echo "[deploy] ❌ 编译产物不存在: $SERVER_BIN"
        return 1
    fi
    echo "[deploy] 编译完成，重启服务端..."
    stop_server
    sleep 1
    start_server
}

# ------------------------------------------------------------
# 旁车
# ------------------------------------------------------------
start_sidecar() {
    if is_running "$SIDECAR_PID" "$SIDECAR_PATTERN"; then
        echo "[sidecar] 已在运行 (pid $(pgrep -f "$SIDECAR_PATTERN" | head -1))"
        return 0
    fi
    echo "[sidecar] 启动中..."
    cd "$SIDECAR_DIR" || { echo "[sidecar] 目录不存在: $SIDECAR_DIR"; return 1; }
    GUANDAN_AI_SCHEME=$(get_scheme) nohup "$HOME/niuma-danlm/.venv-danlm/bin/python" server.py --port $SIDECAR_PORT > "$SIDECAR_LOG" 2>&1 &
    echo $! > "$SIDECAR_PID"
    sleep 2
    if is_running "$SIDECAR_PID" "$SIDECAR_PATTERN"; then
        echo "[sidecar] 已启动 (pid $(cat $SIDECAR_PID))"
        echo "[sidecar] AI 方案: $(get_scheme)"
        curl -s --max-time 3 http://127.0.0.1:$SIDECAR_PORT/health > /dev/null 2>&1 \
            && echo "[sidecar] 端口 $SIDECAR_PORT 正常" \
            || echo "[sidecar] ⚠️ 端口 $SIDECAR_PORT 未就绪，查看日志: tail -20 $SIDECAR_LOG"
    else
        echo "[sidecar] ❌ 启动失败，日志: tail -20 $SIDECAR_LOG"
        return 1
    fi
}

stop_sidecar() {
    if ! is_running "$SIDECAR_PID" "$SIDECAR_PATTERN"; then
        echo "[sidecar] 未在运行"
        rm -f "$SIDECAR_PID"
        return 0
    fi
    echo "[sidecar] 停止中..."
    if [ -f "$SIDECAR_PID" ]; then
        kill "$(cat $SIDECAR_PID)" 2>/dev/null
    fi
    pkill -f "$SIDECAR_PATTERN" 2>/dev/null
    sleep 2
    if is_running "$SIDECAR_PID" "$SIDECAR_PATTERN"; then
        echo "[sidecar] ❌ 停止失败，强制结束"
        pkill -9 -f "$SIDECAR_PATTERN" 2>/dev/null
        sleep 1
    fi
    rm -f "$SIDECAR_PID"
    echo "[sidecar] 已停止"
}

# ------------------------------------------------------------
# Nginx 前端
# ------------------------------------------------------------
start_nginx() {
    if systemctl is-active --quiet nginx; then
        echo "[nginx]  已在运行"
        return 0
    fi
    echo "[nginx]  启动中..."
    sudo systemctl start nginx 2>&1
    sleep 1
    if systemctl is-active --quiet nginx; then
        echo "[nginx]  已启动 (端口 80 PC, 81 H5)"
    else
        echo "[nginx]  ❌ 启动失败"
        return 1
    fi
}

stop_nginx() {
    if ! systemctl is-active --quiet nginx; then
        echo "[nginx]  未在运行"
        return 0
    fi
    echo "[nginx]  停止中..."
    sudo systemctl stop nginx 2>&1
    sleep 1
    if systemctl is-active --quiet nginx; then
        echo "[nginx]  ❌ 停止失败"
        return 1
    else
        echo "[nginx]  已停止"
    fi
}

# ------------------------------------------------------------
# AI 方案切换
# ------------------------------------------------------------
switch_scheme() {
    if [ -z "$2" ]; then
        echo "当前 AI 方案: $(get_scheme)  （可选: danlm | peek12 | peek18 | peek27）"
        return 0
    fi
    if ! valid_scheme "$2"; then
        echo "[scheme] ❌ 未知方案: $2 （可选: danlm | peek12 | peek18 | peek27）"
        return 1
    fi
    echo "$2" > "$SCHEME_FILE"
    echo "[scheme] 已切换为 $2，重启服务端+旁车..."
    stop_server
    stop_sidecar
    sleep 1
    start_sidecar
    start_server
    start_nginx   # nginx 若已停，切完会「后端正常、页面打不开」；顺带确保在线（幂等）
}

# ------------------------------------------------------------
# 状态
# ------------------------------------------------------------
status() {
    echo "========== 掼蛋服务状态 =========="
    echo "  [scheme]  AI 方案: $(get_scheme)"
    if is_running "$SERVER_PID" "$SERVER_PATTERN"; then
        local spid=$(pgrep -f "$SERVER_PATTERN" | head -1)
        echo "  [server]  ✅ 运行中 (pid $spid)"
        curl -s --max-time 2 http://127.0.0.1:18080/config.json > /dev/null 2>&1 \
            && echo "  [server]  HTTP 18080: ✅" \
            || echo "  [server]  HTTP 18080: ❌"
    else
        echo "  [server]  ❌ 未运行"
    fi
    if is_running "$SIDECAR_PID" "$SIDECAR_PATTERN"; then
        local cpid=$(pgrep -f "$SIDECAR_PATTERN" | head -1)
        echo "  [sidecar] ✅ 运行中 (pid $cpid)"
        local healthy=$(curl -s --max-time 2 http://127.0.0.1:$SIDECAR_PORT/health 2>/dev/null)
        echo "  [sidecar] 端口 $SIDECAR_PORT: ✅ ($healthy)"
    else
        echo "  [sidecar] ❌ 未运行"
    fi
    if systemctl is-active --quiet nginx; then
        echo "  [nginx]  ✅ 运行中 (端口 80 PC, 81 H5)"
    else
        echo "  [nginx]  ❌ 未运行"
    fi
    echo "=================================="
}

# ------------------------------------------------------------
# 主入口
# ------------------------------------------------------------
case "$1" in
    start)
        if [ "$2" = "sidecar" ]; then
            start_sidecar
        elif [ "$2" = "server" ]; then
            start_server
        elif [ "$2" = "nginx" ]; then
            start_nginx
        else
            start_sidecar
            start_server
            start_nginx
        fi
        ;;
    stop)
        if [ "$2" = "sidecar" ]; then
            stop_sidecar
        elif [ "$2" = "server" ]; then
            stop_server
        elif [ "$2" = "nginx" ]; then
            stop_nginx
        else
            stop_nginx
            stop_server
            stop_sidecar
        fi
        ;;
    restart)
        stop_nginx
        stop_server
        stop_sidecar
        sleep 1
        start_sidecar
        start_server
        start_nginx
        ;;
    deploy)
        deploy_server
        ;;
    status)
        status
        ;;
    scheme)
        switch_scheme "$@"
        ;;
    *)
        echo "用法: $0 {start|stop|restart|deploy|status|scheme} [server|sidecar|nginx]"
        echo "  scheme [danlm|peek12|peek18|peek27]   查看/切换 AI 方案"
        exit 1
        ;;
esac
