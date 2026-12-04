#!/usr/bin/env bash
set -euo pipefail
export PATH="/usr/sbin:/sbin:$PATH"

if [ "${EUID:-$(id -u)}" -ne 0 ]; then
  echo "请使用 root 或 sudo 运行: sudo $0 [--with-gnome] [--skip-apt]" >&2
  exit 1
fi

WITH_GNOME=0
SKIP_APT=0
for arg in "$@"; do
  case "$arg" in
    --with-gnome) WITH_GNOME=1 ;;
    --skip-apt) SKIP_APT=1 ;;
    -h|--help)
      cat <<USAGE
用法: sudo $0 [选项]
  --with-gnome   同时安装 GNOME 48 (Wayland) 平板桌面、Firefox、拼音输入法与触屏默认配置
  --skip-apt     跳过 apt 软件包安装（仅部署 DKMS 驱动与系统配置）
USAGE
      exit 0
      ;;
    *)
      echo "未知参数: $arg" >&2
      exit 1
      ;;
  esac
done

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

BASE_PKGS=(
  dkms
  build-essential
  linux-headers-amd64
  pipewire
  pipewire-alsa
  pipewire-pulse
  wireplumber
  libspa-0.2-bluetooth
  libspa-0.2-libcamera
  libcamera-tools
  libcamera-ipa
  gstreamer1.0-pipewire
  v4l-utils
  alsa-utils
  alsa-tools
  thermald
  iio-sensor-proxy
  fprintd
  libpam-fprintd
  python3-dbus
  python3-gi
  bluez
  intel-media-va-driver
  swh-plugins
  power-profiles-daemon
)

if [ "$SKIP_APT" -eq 0 ]; then
  export DEBIAN_FRONTEND=noninteractive
  apt-get update
  KVER_HDR="linux-headers-$(uname -r)"
  if apt-cache show "$KVER_HDR" >/dev/null 2>&1; then
    BASE_PKGS+=("$KVER_HDR")
  fi
  apt-get install -y "${BASE_PKGS[@]}"
fi

KVER="$(uname -r)"
for mod in t305ca-alc274 t305ca-tps68470 t305ca-ov13850 t305ca-asus-wmi t305ca-hid-multitouch; do
  dkms remove -m "$mod" -v 1.0 --all >/dev/null 2>&1 || true
  rm -rf "/usr/src/${mod}-1.0"
  cp -a "$SCRIPT_DIR/dkms/${mod}-1.0" "/usr/src/${mod}-1.0"
  chown -R root:root "/usr/src/${mod}-1.0"
  dkms add -m "$mod" -v 1.0
  dkms build -m "$mod" -v 1.0 -k "$KVER"
  dkms install -m "$mod" -v 1.0 -k "$KVER" --force
done

install -D -m 0644 "$SCRIPT_DIR/configs/modprobe.d/t305ca-camera.conf" /etc/modprobe.d/t305ca-camera.conf
install -D -m 0644 "$SCRIPT_DIR/configs/modprobe.d/t305ca-wifi.conf" /etc/modprobe.d/t305ca-wifi.conf
install -D -m 0644 "$SCRIPT_DIR/configs/modprobe.d/t305ca-keyboard.conf" /etc/modprobe.d/t305ca-keyboard.conf
install -D -m 0644 "$SCRIPT_DIR/configs/udev/99-t305ca-camera-dmabuf.rules" /etc/udev/rules.d/99-t305ca-camera-dmabuf.rules
install -D -m 0644 "$SCRIPT_DIR/configs/udev/90-alsa-restore.rules" /etc/udev/rules.d/90-alsa-restore.rules
install -D -m 0644 "$SCRIPT_DIR/configs/udev/99-t305ca-fprint-wakeup.rules" /etc/udev/rules.d/99-t305ca-fprint-wakeup.rules
install -D -m 0644 "$SCRIPT_DIR/configs/udev/99-t305ca-keyboard-bind.rules" /etc/udev/rules.d/99-t305ca-keyboard-bind.rules
install -D -m 0644 "$SCRIPT_DIR/configs/wireplumber/wireplumber.conf.d/50-t305ca-speaker-dsp.conf" /etc/wireplumber/wireplumber.conf.d/50-t305ca-speaker-dsp.conf
install -D -m 0644 "$SCRIPT_DIR/configs/pipewire/pipewire.conf.d/50-t305ca-dsp.conf" /etc/pipewire/pipewire.conf.d/50-t305ca-dsp.conf
rm -f /etc/wireplumber/wireplumber.conf.d/51-t305ca-dmic-dsp.conf
install -D -m 0644 "$SCRIPT_DIR/configs/wireplumber/scripts/t305ca-speaker-dsp.lua" /etc/wireplumber/scripts/t305ca-speaker-dsp.lua
install -D -m 0755 "$SCRIPT_DIR/configs/speaker-rotate/t305ca-speaker-rotate.py" /usr/local/bin/t305ca-speaker-rotate.py
install -D -m 0644 "$SCRIPT_DIR/configs/speaker-rotate/t305ca-speaker-rotate.service" /etc/systemd/system/t305ca-speaker-rotate.service
install -D -m 0755 "$SCRIPT_DIR/configs/als-brightness/t305ca-als-brightness.py" /usr/local/bin/t305ca-als-brightness.py
install -D -m 0644 "$SCRIPT_DIR/configs/als-brightness/t305ca-als-brightness.service" /etc/systemd/system/t305ca-als-brightness.service
install -D -m 0644 "$SCRIPT_DIR/configs/thermal/t305ca-dptf-trips.service" /etc/systemd/system/t305ca-dptf-trips.service
install -D -m 0755 "$SCRIPT_DIR/configs/power-mode/t305ca-power-mode.py" /usr/local/bin/t305ca-power-mode.py
install -D -m 0644 "$SCRIPT_DIR/configs/power-mode/t305ca-power-mode.service" /etc/systemd/system/t305ca-power-mode.service
install -D -m 0644 "$SCRIPT_DIR/configs/libcamera/ipu3/ov13858.yaml" /usr/share/libcamera/ipa/ipu3/ov13858.yaml
install -D -m 0644 "$SCRIPT_DIR/configs/libcamera/ipu3/ov5670.yaml" /usr/share/libcamera/ipa/ipu3/ov5670.yaml
install -D -m 0644 "$SCRIPT_DIR/configs/grub/99-t305ca-iommu.cfg" /etc/default/grub.d/99-t305ca-iommu.cfg

if [ -d /etc/bluetooth ]; then
  chmod 555 /etc/bluetooth
fi

systemctl daemon-reload
systemctl enable thermald.service iio-sensor-proxy.service bluetooth.service power-profiles-daemon.service \
  t305ca-speaker-rotate.service t305ca-als-brightness.service t305ca-dptf-trips.service t305ca-power-mode.service || true

pam-auth-update --enable fprintd --package >/dev/null 2>&1 || true
sed -i 's/pam_fprintd\.so max-tries=[0-9]\+/pam_fprintd.so max-tries=3/' /etc/pam.d/common-auth || true
powerprofilesctl set balanced >/dev/null 2>&1 || true
# Mute the inverted (phase-flipped) DMIC capture channel; WirePlumber uses the other one.
amixer -c 0 sset Inverted nocap >/dev/null 2>&1 || true
alsactl store >/dev/null 2>&1 || true
udevadm trigger --subsystem-match=usb >/dev/null 2>&1 || true

TARGET_USER="${SUDO_USER:-}"
if [ -n "$TARGET_USER" ] && [ "$TARGET_USER" != "root" ] && id "$TARGET_USER" >/dev/null 2>&1; then
  usermod -aG video,audio,bluetooth "$TARGET_USER" || true
fi

if [ "$WITH_GNOME" -eq 1 ]; then
  if [ "$SKIP_APT" -eq 0 ]; then
    GNOME_PKGS=(
      gnome-core
      firefox-esr
      ibus-libpinyin
      xdg-desktop-portal-gnome
      xdg-desktop-portal-gtk
      fonts-noto-cjk
      fonts-noto-cjk-extra
      fonts-noto-core
      fonts-inter
      fonts-noto-color-emoji
      gnome-tweaks
    )
    if apt-cache show firefox-esr-l10n-zh-cn >/dev/null 2>&1; then
      GNOME_PKGS+=(firefox-esr-l10n-zh-cn)
    fi
    apt-get install -y "${GNOME_PKGS[@]}"
  fi

  mkdir -p /etc/dconf/profile /etc/dconf/db/local.d
  if [ ! -f /etc/dconf/profile/user ]; then
    cat > /etc/dconf/profile/user <<'DCONF_PROFILE'
user-db:user
system-db:local
DCONF_PROFILE
  fi
  install -D -m 0644 "$SCRIPT_DIR/configs/gnome/00-t305ca-tablet" /etc/dconf/db/local.d/00-t305ca-tablet
  install -D -m 0644 "$SCRIPT_DIR/configs/fontconfig/local.conf" /etc/fonts/local.conf
  install -D -m 0644 "$SCRIPT_DIR/configs/firefox-esr/99-t305ca-no-av1.js" /etc/firefox-esr/99-t305ca-no-av1.js
  fc-cache -f || true
  dconf update
  if [ -f /etc/gdm3/greeter.dconf-defaults ] && ! grep -q '^ambient-enabled=false' /etc/gdm3/greeter.dconf-defaults; then
    { echo; cat "$SCRIPT_DIR/configs/gnome/greeter-power.dconf"; } >> /etc/gdm3/greeter.dconf-defaults
    /usr/share/gdm/generate-config || true
  fi
  rm -f /etc/wireplumber/wireplumber.conf.d/51-t305ca-no-portal.conf
  systemctl set-default graphical.target
fi

depmod -a "$KVER"
udevadm control --reload-rules >/dev/null 2>&1 || true
update-initramfs -u -k "$KVER"
update-grub

echo ""
echo "T305CA 驱动与配置已安装完成。"
echo "请执行 sudo systemctl reboot 重启生效（切勿在运行中热卸载 ipu3_cio2 或 ov13850 模块）。"
