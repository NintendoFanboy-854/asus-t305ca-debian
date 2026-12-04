#!/usr/bin/env bash
set -euo pipefail
export PATH="/usr/sbin:/sbin:$PATH"

if [ "${EUID:-$(id -u)}" -ne 0 ]; then
  echo "请使用 root 或 sudo 运行: sudo $0" >&2
  exit 1
fi

systemctl disable --now t305ca-speaker-rotate.service t305ca-als-brightness.service t305ca-dptf-trips.service t305ca-power-mode.service >/dev/null 2>&1 || true

for mod in t305ca-alc274 t305ca-tps68470 t305ca-ov13850 t305ca-asus-wmi t305ca-hid-multitouch; do
  dkms remove -m "$mod" -v 1.0 --all >/dev/null 2>&1 || true
  rm -rf "/usr/src/${mod}-1.0"
done

rm -f \
  /etc/modprobe.d/t305ca-camera.conf \
  /etc/modprobe.d/t305ca-wifi.conf \
  /etc/modprobe.d/t305ca-keyboard.conf \
  /etc/udev/rules.d/99-t305ca-fprint-wakeup.rules \
  /etc/udev/rules.d/99-t305ca-keyboard-bind.rules \
  /etc/fonts/local.conf \
  /etc/firefox-esr/99-t305ca-no-av1.js \
  /etc/wireplumber/wireplumber.conf.d/51-t305ca-dmic-dsp.conf \
  /etc/pipewire/pipewire.conf.d/50-t305ca-dsp.conf \
  /etc/systemd/system/t305ca-dptf-trips.service \
  /usr/local/bin/t305ca-power-mode.py \
  /etc/systemd/system/t305ca-power-mode.service \
  /etc/udev/rules.d/99-t305ca-camera-dmabuf.rules \
  /etc/udev/rules.d/90-alsa-restore.rules \
  /etc/wireplumber/wireplumber.conf.d/50-t305ca-speaker-dsp.conf \
  /etc/wireplumber/scripts/t305ca-speaker-dsp.lua \
  /usr/local/bin/t305ca-speaker-rotate.py \
  /etc/systemd/system/t305ca-speaker-rotate.service \
  /usr/local/bin/t305ca-als-brightness.py \
  /etc/systemd/system/t305ca-als-brightness.service \
  /var/lib/t305ca-als-brightness.json \
  /usr/share/libcamera/ipa/ipu3/ov13858.yaml \
  /usr/share/libcamera/ipa/ipu3/ov5670.yaml \
  /etc/default/grub.d/99-t305ca-iommu.cfg

if [ -f /etc/dconf/db/local.d/00-t305ca-tablet ]; then
  rm -f /etc/dconf/db/local.d/00-t305ca-tablet
  command -v dconf >/dev/null 2>&1 && dconf update || true
fi

systemctl daemon-reload
depmod -a
udevadm control --reload-rules >/dev/null 2>&1 || true
update-initramfs -u -k "$(uname -r)"
update-grub

echo "已移除 T305CA DKMS 驱动与相关配置，请重启系统生效。"
