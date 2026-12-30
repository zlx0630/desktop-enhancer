#!/usr/bin/bash
# 只安装独立的系统服务，不变更桌面插件和现有电源服务的启用状态。
set -euo pipefail
umask 022
name=legion-power-profiles
bin=/usr/local/sbin/$name
unit=/etc/systemd/system/$name.service
state=/var/lib/$name
cpu=/sys/devices/system/cpu/cpufreq
if (( EUID != 0 )); then echo '请使用系统管理员权限运行' >&2; exit 1; fi

# 安装失败时恢复本次接管前的逐策略快照，不猜测默认频率。
restore_snapshot() {
    local id boost cap epp
    while read -r id boost cap epp; do
        [[ $id =~ ^policy[0-9]+$ && -d $cpu/$id ]] || continue
        printf '%s\n' "$boost" > "$cpu/$id/boost"
        printf '%s\n' "$cap" > "$cpu/$id/scaling_max_freq"
        printf '%s\n' "$epp" > "$cpu/$id/energy_performance_preference"
    done < "$state/before"
}

case ${1:-} in
install)
    # 1. 首次部署只接受全新的路径，不覆盖用户已有规则。默认校验 R9000P ARX8，可通过环境变量适配其他机型。
    expected_model="${LEGION_POWER_PRODUCT_VERSION:-Legion R9000P ARX8}"
    [[ $# -eq 5 && $(cat /sys/class/dmi/id/product_version) == "$expected_model" ]]
    for f in "$bin" "$unit" "$state"; do
        if [[ -e $f || -L $f ]]; then echo "保留已有路径 $f" >&2; exit 1; fi
    done
    systemctl is-active --quiet power-profiles-daemon.service
    mkdir -m 700 "$state"
    trap 'rm -f "$state/app" "$state/unit" "$state/before"; rmdir "$state"' EXIT
    install -m 755 "$2" "$state/app"
    install -m 644 "$3" "$state/unit"
    printf '%s  %s\n' "$4" "$state/app" "$5" "$state/unit" | sha256sum -c -
    # 2. 先保存当前档位和策略，包含手动设置的上限。
    for p in "$cpu"/policy[0-9]*; do
        boost=$(<"$p/boost"); cap=$(<"$p/scaling_max_freq"); epp=$(<"$p/energy_performance_preference")
        printf '%s %s %s %s\n' "${p##*/}" "$boost" "$cap" "$epp"
    done > "$state/before"
    rollback() {
        set +e
        systemctl disable --now "$name.service"
        restore_snapshot
        rm -f "$unit" "$bin" "$state/app" "$state/unit"
        systemctl daemon-reload
        echo "部署未通过，已尝试恢复，快照保留在 $state/before" >&2
    }
    # 3. 服务启动后用单独的只读进程验收，超时或中途失败回退。
    trap rollback EXIT
    install -m 755 "$state/app" "$bin"
    install -m 644 "$state/unit" "$unit"
    systemctl daemon-reload
    systemctl enable --now "$name.service"
    for ((i=0;i<40;i++)); do
        if systemctl is-active --quiet "$name.service" && "$bin" --check 2>/dev/null; then
            rm -f "$state/app" "$state/unit"
            trap - EXIT
            exit 0
        fi
        sleep 0.2
    done
    journalctl -u "$name.service" -b -n 6 --no-pager >&2
    exit 1
    ;;
remove)
    # 停止服务后解除频率上限，并让原生服务按当前档位恢复 Boost 和 EPP。
    [[ -f $state/before && -x $bin && -f $unit ]]
    systemctl disable --now "$name.service"
    "$bin" --reset
    systemctl restart power-profiles-daemon.service
    rm -f "$unit" "$bin"
    systemctl daemon-reload
    rm -f "$state/before"
    rmdir "$state"
    ;;
*) echo '用法: install.sh install 二进制文件 单元文件 二进制摘要 单元摘要 | remove' >&2; exit 2 ;;
esac
