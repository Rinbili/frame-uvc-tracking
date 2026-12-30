# Frame UVC Tracking

将外接 UVC 摄像头接入 Steam Frame，直接向 PC 上的 **Cymple** 或 **PaperTracker** 发送单目嘴部图像。一个 Windows 安装助手管理一个 SteamOS ARM64 服务，电脑端无需常驻转发工具。

**[下载 Windows x64 安装助手](https://github.com/Rinbili/frame-uvc-tracking/releases/download/v1.0.0-rc1/FrameUVCSetup-1.0.0-rc1.exe)** · [版本说明、ARM64 包与 SHA-256](https://github.com/Rinbili/frame-uvc-tracking/releases/tag/v1.0.0-rc1)

![Frame UVC Tracking 的设备、接收软件和发送设置](docs/setup.png)

## 安装和切换

1. 在 Steam Frame 的「Steam 设置 → 系统」启用开发者模式。通过头显后部 USB-C 数据口连接 Windows 电脑，在头显内确认调试授权。
2. 运行安装助手，点击「刷新设备」，核对目标头显。选择 **Cymple** 或 **PaperTracker**。只有一台接收电脑和一只相机时，建议保留「自动发现」，摄像头 VID:PID 留空，采集格式选「自动选择」。
3. 点击「安装并启动」，核对配置后确认。安装完成即可关闭助手、断开调试线并接入 UVC 相机。头显和电脑应在同一可信局域网。
4. 打开所选软件的嘴捕预览。Cymple 使用单目嘴捕。PaperTracker 在主页开启面捕设备的「图像接收」，数据源选「自动选择」。以 PC 预览为准，发送计数只反映本机发包。
5. **切换软件**时重新连接调试线，打开助手并选择另一项，点击「切换到…」。选择按钮仅改变待应用的设置，确认应用后才重启服务。头显分别保存两种模式已应用的接收地址、相机编号、格式和登录自启选择。切换时无需卸载。

仅处理外接摄像头的嘴部图像。眼追由各自的官方组件管理。软件不安装眼追、固件或 PC 识别模型。支持带 USB 主控且符合 UVC 的 GC0308 等摄像头，不支持裸 DVP 传感器直接接入 USB。

## 连接模式

| 接收软件 | 自动发现 | 指定电脑 IPv4 |
| --- | --- | --- |
| Cymple | 监听 `239.255.0.100:23302`，选择首个有效心跳来源，向 UDP 23303 发送 | 直接向指定电脑的 UDP 23303 发送，即使客户端关闭也会继续采集 |
| PaperTracker | 监听 UDP 45454 的局域网公告，确认接收端响应后采集。多台电脑同时响应时暂停 | 仅向指定电脑的 UDP 45454 探测，收到响应后采集 |

两种自动发现模式及 PaperTracker 固定地址模式约 5 秒未收到心跳或回复即释放相机。**视频和发现报文没有加密或身份验证**。请仅在可信局域网使用。多台 PC 运行接收软件时建议指定目标 IPv4。若网络限制组播或广播，请改用固定地址。要停止采集，点击「停止」或拔下摄像头。

## 从旧版迁移

- 识别由 UVC2Cymple 和 UVC2Paper 安装器管理的用户服务，读取已有配置作为对应模式的初始值。安装确认后暂停旧服务和登录自启，保留旧程序与配置。安装前请退出旧版 Windows 转发工具，避免同时使用多个安装助手。
- 新服务为 `frame-uvc.service`，程序位于 `~/FrameUVC/`。登录自启仅适用于当前选择的模式。切换时会应用目标模式保存的选项。停止当前服务不会清除自启选项。
- 点击「卸载」会移除合并版服务和配置，并按首次接管时记录的状态恢复仍存在且带管理标记的旧版服务。此前正在运行的旧版服务可能随之恢复采集。若安装或更新失败，助手会尝试回滚。
- 不接管手动启动的进程、无管理标记的同名服务、官方眼追或旧版 USB 权限规则。请先停止其他占用相机的应用。

## 故障排查

- **找不到头显**　确认开发者模式、USB 数据线、Windows ADB Interface 和调试授权。助手仅接受通过原生 SteamOS、ARM64、用户目录和 Steam Frame 组件检查的 USB 设备。
- **没有画面**　点「日志」查看 USB 和 UDP 帧率、接收地址和最近的连接记录。相机支持 MJPEG、YUYV、UYVY，优先尝试 320×240、30 FPS。若 MJPEG 帧过大或花屏，尝试 YUYV。多台相机可用 VID:PID 指定型号，相同型号请仅接入一只。
- **本地试拍**　需要能同时连接摄像头和调试线。「试拍 5 秒」会暂停当前服务，在头显上统计可用帧，不保存或发送试拍图像，结束后尝试恢复此前的运行状态。
- **权限不足**　先检查是否被其他应用占用。仅在需要时填写准确的 VID:PID、勾选访问权限并确认。助手将尝试用 sudo 设置该型号 UVC 设备的 udev 规则，覆盖匹配设备的所有接口。若系统要求手动授权，按操作记录提示处理并重新插拔相机。取消勾选不会清除已写入的规则，卸载时会尝试移除本工具的规则。

## 命令行与构建

ARM64 ZIP 内含静态可执行文件、源码、依赖源文件和许可告知。解压后在头显终端进入 FrameUVC 目录。使用命令行前请先停止正在运行的嘴捕服务。以下两条发送命令任选一条，按 Ctrl+C 停止。

```sh
chmod +x frame-uvc
./frame-uvc --self-test
./frame-uvc --list
./frame-uvc --modes
./frame-uvc --probe
./frame-uvc --target cymple --pc auto
./frame-uvc --target paper --pc 192.168.1.10 --format yuyv
```

原生构建需要 Python 3.10+ 和 Zig 0.14.1。将 zig 加入 PATH 或设置 ZIG 环境变量。脚本按 SHA-256 校验依赖。运行以下命令构建及打包。

```sh
python build.py --test
python build.py
python package.py
bash setup/test-service.sh
```

Windows 安装助手还需要 .NET Framework 4.x C# 编译器和 Windows Android SDK Platform-Tools。设置 ADB_DIR 指向含 adb.exe、配套 DLL 和 NOTICE.txt 的目录，运行 `python setup/build-setup.py`。发布文件输出至 dist。安装助手使用内嵌 ADB，不依赖 Cymple 或 PaperTracker 的安装包。Windows 本地工具缓存位于 `%LOCALAPPDATA%\FrameUVC\Setup`。

项目独立开发，未获 Valve、Cymple 或 PaperTracker 官方认证。依赖包括 libusb 1.0.29、libuvc 0.0.9、stb_image_write、musl 和 Android Platform-Tools，许可信息随相应组件提供。
