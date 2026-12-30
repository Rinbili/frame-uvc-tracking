#!/usr/bin/env bash
set -eu
root=$(cd "$(dirname "$0")" && pwd)
d=$(mktemp -d)
trap 'rm -rf -- "$d"' EXIT
export HOME="$d/home"
units="$HOME/.config/systemd/user"
mkdir -p "$units" "$d/mock"
export PATH="$d/mock:$PATH"
cat > "$d/mock/systemctl" <<'SH'
#!/usr/bin/env bash
set -eu
[[ $1 == --user ]]
name=${!#}
case $2 in
  show-environment|daemon-reload) exit 0 ;;
esac
[[ $name =~ ^(frame-uvc|uvc2paper|uvc2cymple)\.service$ ]] || exit 2
case "$2" in
  start) if [[ -e $HOME/fail && $name == frame-uvc.service ]]; then rm "$HOME/fail"; exit 1; fi; touch "$HOME/$name.on" ;;
  stop) rm -f "$HOME/$name.on" ;;
  enable) touch "$HOME/$name.en" ;;
  disable) rm -f "$HOME/$name.en"; if [[ $3 == --now ]]; then rm -f "$HOME/$name.on"; fi ;;
  is-active) if [[ -f $HOME/$name.on ]]; then echo active; else echo inactive;exit 3;fi ;;
  is-enabled) if [[ -f $HOME/$name.en ]]; then echo enabled; else echo disabled;exit 1;fi ;;
  *) exit 2 ;;
esac
SH
printf '#!/bin/bash\necho MOCK_LOG\n' > "$d/mock/journalctl"
chmod +x "$d/mock/"*
run() {
    local temp
    temp=$(mktemp -d "$d/upload.XXXXXXXX")
    cp "$root/manage.sh" "$root/usb-rule.sh" "$temp/"
    printf '#!/bin/bash\necho "MOCK $*"\n' > "$temp/sender"
    bash "$temp/manage.sh" "$@"
}
unit="$units/frame-uvc.service"
new="$HOME/frame-uvc.service"
cy="$HOME/uvc2cymple.service"
pt="$HOME/uvc2paper.service"
echo '# UVC2Cymple managed' > "$units/uvc2cymple.service"
echo '# UVC2Paper managed' > "$units/uvc2paper.service"
touch "$cy.en" "$pt.on" "$HOME/fail"
if run install paper auto auto auto yes; then exit 1; fi
[[ -e $cy.en && -e $pt.on && ! -e $new.on && ! -e $unit ]]
run install paper auto auto auto yes
grep -q -- '--target paper --pc auto' "$unit"
[[ -f $new.on && -f $new.en && ! -e $cy.en && ! -e $pt.on ]]
run probe paper auto auto auto yes
[[ -f $new.on ]]
run stop paper auto auto auto no
[[ ! -e $new.on ]]
if run start cymple auto auto auto no; then exit 1; fi
run start paper auto auto auto no
touch "$HOME/fail"
if run install cymple 1234:abcd 192.168.1.3 yuyv no; then exit 2; fi
[[ -f $new.on && -f $new.en && ! -e $pt.on && ! -e $cy.en ]]
grep -qx paper "$HOME/FrameUVC/receiver"
run install cymple 1234:abcd 192.168.1.3 yuyv no
grep -q -- '--device 1234:abcd --format yuyv --target cymple --pc 192.168.1.3' "$unit"
[[ ! -f $new.en && -f $new.on ]]
grep -qx 'auto auto auto yes' "$HOME/FrameUVC/paper.conf"
run install paper auto auto auto yes
grep -qx '1234:abcd 192.168.1.3 yuyv no' "$HOME/FrameUVC/cymple.conf"
if run install both auto auto auto yes; then exit 3; fi
if run install paper auto 8.8.8.8 auto no; then exit 3; fi
run remove paper auto auto auto no
[[ ! -e $new.on && ! -e $new.en && ! -e $unit && ! -e $HOME/FrameUVC/frame-uvc ]]
[[ -e $cy.en && ! -e $cy.on && -e $pt.on && ! -e $pt.en ]]
echo 'other service' > "$unit"
if run remove cymple auto auto auto no; then exit 4; fi
grep -q 'other service' "$unit"
echo 'PASS: migration, profiles, exclusivity, rollback, probe, stop/start, restore, foreign unit protection'
