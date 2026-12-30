#!/usr/bin/env bash
# Called with: action target device pc format autostart
set -euo pipefail
umask 077
cd -- "$(dirname -- "$0")"
export XDG_RUNTIME_DIR=/run/user/$(id -u)
export DBUS_SESSION_BUS_ADDRESS=unix:path=$XDG_RUNTIME_DIR/bus
unit=frame-uvc.service
base="$HOME/FrameUVC"
units="$HOME/.config/systemd/user"
file="$units/$unit"
bin="$base/frame-uvc"
mark='# FrameUVC managed'
version=1.0.0-rc1
fail() { echo "ERROR $*" >&2; exit 1; }
ctl() { systemctl --user "$@"; }
owned() { [[ -f $file ]] && grep -Fxq "$mark" "$file"; }
[[ ! -L $base && ! -L $file && ! -L $bin ]] || fail "Unexpected symlink"
if [[ -e $file ]] && ! owned; then fail "Unmanaged service. No changes."; fi
ctl show-environment >/dev/null || fail "User systemd unavailable"
action=$1
target=$2
id=$3
pc=$4
fmt=$5
auto=$6
[[ $target == cymple || $target == paper ]] || fail "Invalid receiver"
[[ $id == auto || $id =~ ^[a-f0-9]{4}:[a-f0-9]{4}$ ]] || fail "Invalid USB ID"
if [[ $pc != auto ]]; then
    [[ $pc =~ ^(10\.|192\.168\.|172\.(1[6-9]|2[0-9]|3[01])\.)[0-9.]+$ ]] || fail "Not a LAN IPv4"
    [[ $pc =~ ^([0-9]{1,3}\.){3}[0-9]{1,3}$ ]] || fail "Invalid IPv4"
    for octet in ${pc//./ }; do ((10#$octet < 256)) || fail "Invalid IPv4"; done
    ((10#${pc##*.} != 255)) || fail "Invalid IPv4"
fi
[[ $fmt =~ ^(auto|mjpeg|yuyv|uyvy)$ && $auto =~ ^(yes|no)$ ]] || fail "Invalid options"
args=()
if [[ $id != auto ]]; then args+=(--device "$id"); fi
if [[ $fmt != auto ]]; then args+=(--format "$fmt"); fi
legacy=(uvc2cymple.service uvc2paper.service)
managed() {
    local name="$1" label
    case "$name" in
        uvc2cymple.service) label=UVC2Cymple ;;
        uvc2paper.service) label=UVC2Paper ;;
        *) return 1 ;;
    esac
    [[ -f $units/$name && ! -L $units/$name ]] && grep -Fxq "# $label managed" "$units/$name"
}
# Persist the original state across updates. Never source config files as shell.
snapshot() {
    local name en ac
    for name in "${legacy[@]}"; do
        managed "$name" || continue
        en=0; ac=0
        if ctl is-enabled --quiet "$name"; then en=1; fi
        if ctl is-active --quiet "$name"; then ac=1; fi
        echo "$name $en $ac"
    done
}
restore() {
    local name en ac
    [[ -f $1 ]] || return 0
    while read -r name en ac; do
        managed "$name" || continue
        if [[ $en == 1 ]]; then ctl enable "$name" || return 1; fi
        if [[ $ac == 1 ]]; then ctl start "$name" || return 1; fi
    done < "$1"
}
pause_old() {
    local name en ac
    while read -r name en ac; do
        managed "$name" || continue
        ctl stop "$name"
        if [[ $en == 1 ]]; then ctl disable "$name"; fi
    done < previous
}
case "$action" in
  install)
    [[ ! -e $bin ]] || owned || fail "Unknown existing binary"
    chmod 700 sender
    ./sender --self-test
    mkdir -p "$base" "$units"
    files=(frame-uvc version.txt receiver "$target.conf" usb-rule.sh legacy.state)
    before=0; enabled=0
    if owned; then
        cp "$file" prev.service
        if ctl is-active --quiet "$unit"; then before=1; fi
        if ctl is-enabled --quiet "$unit"; then enabled=1; fi
    fi
    for f in "${files[@]}"; do
        [[ ! -L $base/$f && ! -d $base/$f ]] || fail "Unexpected path"
        if [[ -f $base/$f ]]; then cp -p "$base/$f" "prev.$f"; fi
    done
    snapshot > previous
    rollback() {
        set +e
        ctl disable --now "$unit" >/dev/null 2>&1
        for f in "${files[@]}"; do
            if [[ -e prev.$f ]]; then cp -p "prev.$f" "$base/$f"; else rm -f "$base/$f"; fi
        done
        if [[ -f prev.service ]]; then cp prev.service "$file"; else rm -f "$file"; fi
        ctl daemon-reload
        restore previous
        if ((enabled)); then ctl enable "$unit"; fi
        if ((before)); then ctl start "$unit"; fi
        echo "ROLLBACK attempted"
    }
    args+=(--target "$target" --pc "$pc")
    printf '%s\n' "$version" > version
    printf '%s\n' "$target" > receiver
    printf '%s %s %s %s\n' "$id" "$pc" "$fmt" "$auto" > config
    cat > service <<UNIT
$mark
[Unit]
Description=Frame UVC Tracking ($target)
StartLimitIntervalSec=0
[Service]
ExecStart=%h/FrameUVC/frame-uvc ${args[*]}
Restart=on-failure
RestartSec=6
TimeoutStopSec=4
NoNewPrivileges=yes
[Install]
WantedBy=default.target
UNIT
    if owned; then ctl stop "$unit"; fi
    trap rollback EXIT
    install -m 755 sender "$bin"
    install -m 700 usb-rule.sh "$base/usb-rule.sh"
    install -m 600 config "$base/$target.conf"
    install -m 600 version "$base/version.txt"
    install -m 600 receiver "$base/receiver"
    install -m 644 service "$file"
    cmp -s sender "$bin"
    touch "$base/legacy.state"
    while read -r name en ac; do
        if ! grep -Fq "$name " "$base/legacy.state"; then
            echo "$name $en $ac" >> "$base/legacy.state"
        fi
    done < previous
    ctl daemon-reload
    pause_old
    if [[ $auto == yes ]]; then
        ctl enable "$unit"
        ctl is-enabled --quiet "$unit"
    else
        ctl disable "$unit"
    fi
    ctl start "$unit"
    trap - EXIT
    echo "INSTALLED $version $target"
    ;;
  remove)
    owned || fail "Managed service not found"
    ctl disable --now "$unit"
    restore "$base/legacy.state"
    rm -f -- "$file"
    ctl daemon-reload
    rm -f -- "$bin" "$base/version.txt" "$base/receiver" "$base/paper.conf" "$base/cymple.conf" "$base/legacy.state"
    if [[ ! -e /etc/udev/rules.d/71-frame-uvc.rules ]]; then rm -f -- "$base/usb-rule.sh"; fi
    rmdir "$base" 2>/dev/null || true
    if ctl is-active --quiet "$unit" || [[ -e $file || -e $bin ]]; then fail "Removal incomplete"; fi
    echo REMOVED
    exit 0 ;;
  start|stop)
    owned || fail "Not installed"
    if [[ $action == start ]]; then
        [[ $(cat "$base/receiver") == "$target" ]] || fail "Apply the selected receiver first"
        for name in "${legacy[@]}"; do
            if managed "$name" && ctl is-active --quiet "$name"; then fail "Old service active. Reapply settings."; fi
        done
    fi
    ctl "$action" "$unit" ;;
  probe)
    owned || fail "Not installed"
    if ctl is-active --quiet "$unit"; then
        ctl stop "$unit"
        trap 'ctl start "$unit"' EXIT
    fi
    timeout -k 2 15 "$bin" --probe "${args[@]}"
    if [[ -n $(trap -p EXIT) ]]; then ctl start "$unit"; trap - EXIT; fi ;;
  status) ;;
  *) fail "Invalid operation" ;;
esac
echo "STATE=$(ctl is-active "$unit" || true)"
echo "AUTOSTART=$(ctl is-enabled "$unit" 2>/dev/null || true)"
if [[ -x $bin ]]; then
    timeout 5 "$bin" --list || true
    journalctl --user --no-pager -o cat -u "$unit" -n 8 2>/dev/null || true
fi
