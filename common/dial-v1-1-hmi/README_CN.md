# M5Dial v1.1 ESPHome LVGL 控制器

[English](README.md)

240×240 圆屏、ft63x6 触摸、旋钮、RTC、背光和蜂鸣器。通过 ESPHome 原生 API 控制 HA 的灯、风扇、空调、播放器和摄像头。保留现有黑色界面、图标、屏保和操作逻辑；不包含 NFC、Sendspin 或 Music Wizard。

## 环境与入口

本项目已针对 ESPHome 2026.11.3 开发，首次验证请使用该版本。HA 必须支持 ESPHome 无预置密钥设备的首次配置，实际 HA 最低版本尚待实机确认，不应以旧版要求输入固定密钥的界面作为通过标准。

- 公共配置：common/dial-v1-1-hmi/dial-v1-1-hmi-base.yaml
- 空白设备出厂配置：examples/hmi/dial-v1-1-hmi.factory.yaml
- board/：硬件、启动、引脚和时钟。
- services/：网络、API、OTA、HA 绑定、HTTP 和诊断。
- ui/：配置实体、周期回调和 LVGL 根页面。
- theme/：字体和图片声明。
- include/dial_ui.h：实际页面布局及交互逻辑。

模块资源使用相对声明文件的路径，需保留整个目录结构。普通实体绑定在 HA 设备配置中完成，无需修改 YAML。

## 首次安装：从 Fork 开始

先按仓库根目录 FORK_AND_TEST_CN.md 把项目推送到自己的测试分支。以下地址只有推送成功后才能使用。

在 Builder 新建设备，进入 Edit，将自动生成的内容全部替换为：

```yaml
packages:
  dial:
    url: https://github.com/allen1279960730/esphome-yaml
    ref: feat/dial-v1-1-hmi
    files:
      - examples/hmi/dial-v1-1-hmi.factory.yaml
    refresh: 0s
```

不要保留向导自动生成的 api.encryption.key、Wi-Fi 账号或 OTA 密码；本次验证的是空白设备出厂流程。这个本地入口可以命名为 dial-v1-1.yaml。

1. Save → Validate。确认能从 Fork 取得全部 YAML、字体、PNG、C++ 文件和分区表。
2. Install → Manual download，选择用于首次安装的 factory 格式，而不是 OTA 应用文件。不同 Builder 版本菜单措辞可能不同。
3. 使用 USB 连接 Dial。测试要求空白设备，已有设备必须先备份需要的资料并完整擦除 Flash；擦除会删除 Wi-Fi、绑定和密钥。可以使用支持 ESP32-S3 的烧录工具将完整 factory 文件写到 0x0。不要把 OTA 文件写到 0x0。
4. 重新上电，连接无密码热点 M5Dial-V1.1，打开 http://192.168.4.1 输入家庭 Wi-Fi。
5. 在 15 分钟配置窗口内，在 HA → 设置 → 设备与服务中添加发现的 ESPHome 设备；未发现时填写设备 IP。由支持该机制的 HA 配置新密钥，不从源码寻找共享密钥。
6. 若 HA 只要求填写已有密钥而没有完成首次配置，保留日志和 HA 版本反馈，不要随机填入一个密钥后宣称配对成功。
7. 成功后允许设备执行 HA 操作，填写下面的绑定。断电重启，确认无需重新配置密钥且控制恢复。

配置窗口到期可能关闭热点；尚未完成配置时重新上电重试。屏保根据热点实际状态显示 active/starting，并非无限期保证热点开启。

## HA 绑定

| 配置 | 内容 |
|---|---|
| Light entity ID | light.* |
| Fan entity ID | fan.* |
| Ac entity ID | climate.* |
| Music entity ID | media_player.* |
| Camera entity ID | camera.* |
| Camera HA URL | HA 可访问的根 URL，如 http://192.168.1.10:8123 |
| Music source helper | 可选 input_text.*，普通播放控制无需填写 |

input_boolean 不能直接作为 light。绑定修改后会保存并重启。摄像头显示 HA 摄像头快照，按比例裁剪铺满圆屏。

一级旋转选择、单击进入；二级快速双击退出。Light/Fan 单击切换开关，旋转调亮度/速度；Music 单击播放暂停，旋转调音量；AC 单击电源，触摸模式选择；Settings 单击进入编辑，旋转改值，再单击结束编辑；Camera 单击不执行操作。

## 密钥和后续更新

源码不包含固定 API 密钥或 OTA 密码。API 首次配置的密钥保存在设备中；ESPHome 2026.11.3 的 OTA 实现能够使用已配置的 API 密钥。HA 和 Builder 是不同客户端，不能假设 Builder 自动拥有 HA 保存的密钥。

OTA 时，使用 Builder 提供的设备凭据管理功能；若该版本要求在用户本地 YAML 配置密钥，则使用 HA 实际保存的同一密钥（可通过本地 !secret 引用），不要生成不同密钥，也不要提交到 GitHub。这属于用户私有配置，不是公共固件的共享预置密钥。若界面无法提供/使用该密钥，应记录版本和错误继续排查，USB 可以用于恢复，不能算 OTA 测试通过。

首次安装的验收包括：远程编译、USB 安装、热点配网、HA 首次配对、断电保持、六个页面回归和一次认证 OTA。源码验证和编译成功不能代替这些实机结果。
