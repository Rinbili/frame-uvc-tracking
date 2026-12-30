#!/bin/bash
# Optional rule for one verified USB camera model. Never touch the Cymple rules.
set -euo pipefail
[[ $EUID -eq 0 && $# == 1 ]] || exit 2
rule=/etc/udev/rules.d/71-frame-uvc.rules
marker='# FrameUVC USB camera'
[[ ! -L $rule ]] || exit 3
if [[ -e $rule ]]; then grep -Fxq "$marker" "$rule" || exit 3; fi
if [[ $1 == remove ]]; then
    rm -f -- "$rule"
else
    [[ $1 =~ ^[0-9a-f]{4}:[0-9a-f]{4}$ ]] || exit 2
    vendor=${1%:*}
    product=${1#*:}
    mkdir -p /etc/udev/rules.d
    temp=$(mktemp /etc/udev/rules.d/.frame-uvc.XXXXXX)
    trap 'rm -f -- "$temp"' EXIT
    {
        echo "$marker"
        echo "# CAMERA=$1"
        printf 'SUBSYSTEM=="usb", ENV{DEVTYPE}=="usb_device", ATTR{idVendor}=="%s", ATTR{idProduct}=="%s", ENV{ID_USB_INTERFACES}=="*:0e????:*", TAG+="uaccess"\n' "$vendor" "$product"
    } > "$temp"
    chmod 644 "$temp"
    mv -f -- "$temp" "$rule"
fi
udevadm control --reload-rules
echo RULE_OK
