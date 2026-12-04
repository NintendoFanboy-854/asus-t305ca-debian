# ASUS Transformer 3 (T305CA) Debian 13 驱动与系统配置包

适用于 ASUS Transformer 3 (`T305CA`, Intel Core m3-7Y30) 在 Debian 13 (trixie, Linux 6.12+) 上的完整硬件适配包。

## 已包含的适配内容

1. **音频 (`dkms/t305ca-alc274-1.0` + WirePlumber DSP + 随屏旋转)**
   - Realtek ALC274 + TI 功放 MCLK/EAPD 按需门控（待机休眠、避免低频噪声）
   - 耳机自动静音钩子（兼容 PipeWire）与 4 扬声器方向 ALSA 控件 (`Speaker Orientation`)
   - 双麦克风相位修复（`inv_dmic_split`）
   - 提取自原厂 ICEsound 的 8 段扬声器 EQ（`50-t305ca-speaker-dsp.conf` + `t305ca-speaker-dsp.lua`，仅在扬声器路径激活）；扬声器和麦克风 EQ 作为 PipeWire 原生 filter-chain（`/etc/pipewire/pipewire.conf.d/50-t305ca-dsp.conf`）运行，原始 ALSA 节点被标记为 `Audio/Sink/Internal`、`Audio/Source/Internal` 隐藏，声音设置里只显示一个扬声器和一个麦克风；接 3.5mm 耳机或耳麦时由 `t305ca-speaker-dsp.lua` 把 EQ 置平
   - 3.5mm 耳机麦克风 (`Node 0x19`)、DAC 保护、WirePlumber 限幅器（需要 `swh-plugins`）、DMIC 三段 EQ（`51-t305ca-dmic-dsp.conf`）、反相麦克风通道静音 (`Inverted nocap`)
   - `t305ca-speaker-rotate.service` 监听 `iio-sensor-proxy` 自动同步扬声器声道方向
2. **前后摄像头与电源管理 (`dkms/t305ca-tps68470-1.0` + `dkms/t305ca-ov13850-1.0` + `libcamera`)**
   - `TPS68470` PMIC 时钟 / GPIO / 稳压器与 T305CA ACPI 板级上电序列
   - 后置 `OV13850/OV13858`（含 `DW9714` 对焦音圈与真实测试图寄存器 `0x5e00`）、前置 `OV5670` 与 `ipu-bridge`
   - `libcamera` IPU3 调优文件（`ov13858.yaml`、`ov5670.yaml`）与 DMA-BUF udev 权限规则
3. **ACPI / WMI、键盘底座与自动亮度 (`dkms/t305ca-asus-wmi-1.0` + `dkms/t305ca-hid-multitouch-1.0` + `t305ca-als-brightness.service`)**
   - 为 `T305CA` 增加 DMI quirk，启用 `wmi_force_als_set` 唤醒 EC 光线传感器（修复 `in_illuminance_input` 卡死在 `400 lux` 的问题）
   - 绕过 ASUS BIOS `WMNB.GALS` 的 `AE_NOT_FOUND` 缺陷，消除开机 ACPI 报错并暴露 `/sys/devices/platform/asus-nb-wmi/als_enable`
   - 启用 `asus_wmi_kbd_dock_devid` (`SW_TABLET_MODE`)，识别磁吸键盘盖插拔状态
   - 部署 `t305ca-als-brightness.service` 替代 GNOME 自带的线性 `gsd-power` 自动亮度（后者会忽略 ACPI `_ALR` 曲线并在低照度下压低至 ~3.9%）；直接套用 T305CA DSDT 原生 16 点 `OALR` (`ACPI0008._ALR`) 分段响应曲线，并自动记忆用户手动微调基准
   - `t305ca-hid-multitouch`：键盘底座背光 (`asus::kbd_backlight`)、多媒体键映射与精确式触控板多点触控
   - `t305ca-keyboard.conf` / `usbcore.quirks=0b05:184a:gn`：为键盘底座的 USB 控制传输增加 200 ms 间隔，避免开机或热插拔时 `usbhid 1-7:1.0 ... -32` 导致键盘无法绑定
4. **Wi-Fi、温控、功耗、指纹、启动与平板默认设置**
   - `t305ca-dptf-trips.service` 为 `SEN1..SEN4` 写入触发点后再启动 `thermald`；`t305ca-power-mode.service` 按是否接键盘底座切换 RAPL 功耗上限，并使用 `power-profiles-daemon` 的 `balanced` 模式
   - `99-t305ca-fprint-wakeup.rules` 启用指纹读取器唤醒，`pam_fprintd` 限制 `max-tries=3`
   - `--with-gnome` 同时向 GDM 登录界面写入 `ambient-enabled=false`，避免登录界面与 `t305ca-als-brightness` 互相覆盖亮度
   - Intel 8260 禁用激进省电断流（`t305ca-wifi.conf`）
   - `grub` 参数（`iommu=pt loglevel=3 splash`）、`udev` ALSA 恢复规则修复
   - 可选安装 GNOME 48 (Wayland) 触屏平板环境、拼音输入法与 `dconf` 默认配置（关闭自动锁屏、关闭空闲息屏/自动休眠、关闭线性 `ambient-enabled`、启用自动旋转与分数缩放）

## 重装 Debian 后的恢复步骤

1. 安装基础系统（Debian 13 amd64）并连网后安装 `git`：
   ```bash
   sudo apt update && sudo apt install -y git
   ```
2. 克隆本仓库并执行一键安装：
   - 仅安装驱动与硬件服务（适合无桌面或自己选桌面）：
     ```bash
     git clone https://github.com/NintendoFanboy-854/asus-t305ca-debian.git
     cd asus-t305ca-debian
     sudo ./install.sh
     ```
   - 连同 GNOME 48 平板桌面、浏览器、中文输入法与触屏设置一起安装：
     ```bash
     git clone https://github.com/NintendoFanboy-854/asus-t305ca-debian.git
     cd asus-t305ca-debian
     sudo ./install.sh --with-gnome
     ```
3. 重启电脑：
   ```bash
   sudo systemctl reboot
   ```

## 安装后可选操作

- 录入指纹：运行 `fprintd-enroll`，或在 GNOME「设置 -> 用户」中直接录入。
- 验证摄像头与光线传感器：运行 `timeout 15 cam -l`、`cat /sys/bus/iio/devices/iio:device0/in_illuminance_input` 或打开系统「相机（Snapshot）」。
- 若将来在 GNOME 中通过 `NetworkManager` 管理 Wi-Fi，安装桌面时请确保无线网卡配置未在 `/etc/network/interfaces` 中锁定。

## 注意事项

- 五个内核驱动已注册到 DKMS，后续通过 `apt` 升级 Debian 内核时会自动编译；前提是已安装 `linux-headers-amd64` 元包（`install.sh` 会安装），否则升级内核后驱动不会为新内核重编。
- `--with-gnome` 还会通过 `/etc/firefox-esr/99-t305ca-no-av1.js` 关闭 Firefox 的 AV1（Kaby Lake 核显不支持 AV1 硬解），让网站改发 H.264 / VP9，由核显经 VA-API 硬解，实测解码进程 CPU 从约 60% 降到约 4%，封装功耗从约 4.6 W 降到约 2.5 W。
- `--with-gnome` 会安装 `Inter` + 思源黑体/宋体全字重并写入 `/etc/fonts/local.conf`；系统语言可自行用 `sudo update-locale LANG=zh_CN.UTF-8` 切换为中文。
- 运行期间请勿使用 `modprobe -r` 热卸载 `ipu3_cio2` 或 `ov13850`。
- 如需移除所有本仓库安装的驱动与配置，可执行 `sudo ./uninstall.sh` 后重启。
