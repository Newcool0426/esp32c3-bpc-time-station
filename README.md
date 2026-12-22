# ESP32-C3 BPC 68.5 kHz 授时站

基于 **ESP32-C3 + 0.42" OLED** 的 **BPC（中国国家标准低频时码，68.5 kHz）授时信号发射站**。

设备通过 Wi-Fi 从 NTP 获取精确时间，在 **GPIO0** 上产生 68.5 kHz 载波并经磁耦合线圈天线发射符合 BPC 格式的时间码；OLED 显示**时分、日期、星期和秒数**，板载 LED 指示授时状态。

> ⚠️ **免责声明**：本项目仅供实验、学习与近场测试使用。请使用小尺寸线圈天线、保持极低发射功率，并遵守当地无线电管理法规，**不得**连接大尺寸天线或进行远距离发射。

---

## 功能特性

| 功能 | 说明 |
| --- | --- |
| 授时信号 | BPC 68.5 kHz，20 秒一帧，四进制符号（100/200/300/400 ms 载波关断） |
| 天线输出 | GPIO0，经串联电阻驱动磁耦合线圈 |
| 时间同步 | Wi-Fi STA + NTP（阿里 / 腾讯 / cn.pool），中国标准时间 UTC+8 |
| 首次配网 | 无凭据时开启开放热点 `BPC-TimeStation-XXXX`，手机/电脑网页配置 Wi-Fi |
| 显示 | 0.42" OLED，SSD1306 128×64 显存、可见 72×40、偏移 (30,24)，大号时分和反白秒数 |
| 状态指示 | 板载 LED（GPIO8，低电平点亮） |
| 强制对时 | 长按 BOOT 键（GPIO9）1 秒 |
| 云端编译 | GitHub Actions 自动编译并发布，本地无需安装工具链 |

---

## 硬件

| 项目 | 引脚 | 备注 |
| --- | --- | --- |
| BPC 天线输出 | **GPIO0** | 串 330 Ω（≥330Ω）后接线圈，线圈另一端接 GND |
| 板载 LED | GPIO8 | 低电平点亮 |
| BOOT 按键 | GPIO9 | 短按循环切换负脉冲深度；按住 1 至不足 2 秒松开重新对时；长按 2 秒保留 Wi-Fi 并重启进入配网 |
| OLED SDA | GPIO5 | I2C，地址 0x3C |
| OLED SCL | GPIO6 | I2C，400 kHz |

### 天线接法

```
GPIO0 ──[ 330 Ω ]──( 线圈 ~20 圈 )── GND
```

使用 0.3 mm 漆包线绕约 20 圈，直径与到电波表的距离相当即可；将电波表放在约 20 cm 以内对时成功率最高。

---

## 编译（不在本地编译）

固件在 **GitHub Actions** 上编译。把本仓库推到 GitHub 后，会触发 `.github/workflows/build.yml`：

1. 安装 PlatformIO 与 esptool；
2. 用仓库 Secrets 生成 `include/secrets.h`；
3. `pio run -e esp32-c3` 编译；
4. 合并 bootloader + 分区表 + 应用为一个可从 `0x0` 刷写的镜像；
5. 上传构建产物，并维护一个滚动的 **`latest` Release**（含固定名 `bpc-time-station.bin`）。

### Wi-Fi 配网（两种方式）

**方式一：设备热点配网（推荐，改 Wi-Fi 无需重新编译）**

设备没有 Wi-Fi 凭据时，或运行中长按 BOOT 2 秒后，会开启一个**开放热点**：

1. 手机 / 电脑连接热点 `BPC-TimeStation-XXXX`（XXXX 为芯片 ID）；
2. 浏览器打开 `http://192.168.4.1`（多数手机会自动弹出配置页）；
3. 选择 / 输入 2.4GHz Wi-Fi 名称与密码，点击“连接 Wi-Fi”。

设备会暂时关闭热点并尝试连接。连接成功后才添加网络或更新同名密码。失败后热点重新开启，请重新连接热点并重试。等待提交超过 5 分钟会重启，恢复正常启动流程。

最多保存 8 组，满后仍可更新已有密码。添加新网络前，请先在“已保存的网络”中点选对应的“删除”，确认后仅移除该网络。开机按信号强度尝试已知网络，运行中断线则轮换重连。

凭据保存在设备 NVS（`bpcwifi` 命名空间）中，**断电、重启、以及默认的增量刷写都不会丢失**。长按 BOOT 2 秒进入配网会保留已有凭据。

**方式二：编译时内置凭据（可选）**

在 **Settings → Secrets and variables → Actions** 添加：

| Secret | 说明 |
| --- | --- |
| `WIFI_SSID` | Wi-Fi 名称 |
| `WIFI_PASS` | Wi-Fi 密码 |

正常启动时，若列表未满且没有同名网络，固件会补录内置凭据。手动删除过的内置网络不会在重启时自动恢复，仍可通过网页重新添加。

---

## 下载 + 重命名 + 刷写（一键）

先在 GitHub 上把仓库变成"有 `latest` Release"（推一次代码即可）。

Windows PowerShell **5.1 或 7 均可**（脚本为纯 ASCII，兼容两种版本）：

```powershell
# PowerShell 7
pwsh -File tools\flash.ps1
# 或 Windows PowerShell 5.1
powershell -ExecutionPolicy Bypass -File tools\flash.ps1
```

脚本会自动：

1. 从 `latest` Release 下载分区块固件（走 `api.github.com`，即使 `github.com` 直连受限也可用）；
2. 按版本号保存到 `firmware/`；
3. 自动安装 esptool（如缺失）；
4. 自动探测串口，按分区刷写并复位（偶发串口错误会自动重试，最多 3 次）。

### 默认：增量刷写，保留配网信息

默认写入 4 个分区：

```
0x0     bpc-bootloader.bin
0x8000  bpc-partitions.bin
0xe000  bpc-boot_app0.bin
0x10000 bpc-app.bin
```

NVS 分区在 `0x9000`，**不在这四个区间内**，所以**升级固件不会丢失已保存的 Wi-Fi 配网信息**。

### 可选：整片刷写（首次 / 救砖）

用单个合并镜像整片写入 `0x0`，方便但会**清空 NVS（配网信息丢失）**：

```powershell
pwsh -File tools\flash.ps1 -Full
```

若刷写时找不到设备，请按住 **BOOT** 键再插 USB 进入下载模式，然后指定 `-Port` 重试。

常用参数：

```powershell
-Repo owner/name   # 覆盖自动识别的仓库
-Port COM5         # 指定串口
-Token ghp_xxx     # 私有仓库需要 Token
-NoFlash           # 只下载不刷写
-Full              # 合并镜像整片刷写（清空配网）
```

> 本地只需 Python + esptool 用于**刷写**，不需要任何编译工具链。

---

## 手机调整亮度与指示灯

手机与授时站连在同一局域网时，浏览器访问 [http://bpc.local/](http://bpc.local/)。如果手机不支持 mDNS，已联网对时后按住 BOOT 1 至不足 2 秒再松开。设备会重新对时，并在时钟底部显示本机 IP 约 8 秒。用浏览器打开 `http://设备IP/` 即可。路由器需允许设备之间互访。

配网热点下也可以打开 `http://192.168.4.1/settings`，或从 Wi-Fi 设置页进入“显示设置”。热点仍按原来的 5 分钟时限关闭。局域网页可调整显示设置、查看当前连接及已保存的网络名称（不显示密码），并支持直接添加潜在可用的 Wi-Fi 或更新同名网络密码（不中断当前连接）；删除网络仍需长按 BOOT 2 秒进入配网热点。页面没有登录验证，同一网络中可访问设备的人都能修改设置，建议在可信网络使用。

- 白天、夜间亮度分别可调 1% 至 100%。1% 至 99% 采用 VCOMH0 调光，100% 恢复原版满亮参数。百分比表示驱动档位，实际亮度变化可能不均匀。默认 81% 和 6%。
- 夜间时段按北京时间精确到分钟，默认 21:00 至次日 07:00。开始时刻进入夜间，结束时刻恢复白天亮度。起止时间相同则全天使用白天亮度。开机尚未对时时使用白天亮度。
- “蓝色状态灯”控制 GPIO8 的蓝灯，不控制独立的红色电源灯。关闭后配网、等待联网和对时期间也不闪烁。开启时沿用原有指示规则，对时后熄灭。
- 点击“保存设置”后生效，无需重启。显示配置单独保存在 NVS，不会修改 Wi-Fi 列表。
- 在“添加 Wi-Fi”中填写 2.4 GHz 网络名称和密码（开放网络可留空，否则 8 至 64 位）即可预存至已知网络列表（最多 8 组）；提交时不扫描也不切换当前连接，设备移至该网络环境或断线重连时会自动尝试连接。

## LED 状态含义

| LED | 含义 |
| --- | --- |
| 慢闪（约 0.35 s 周期） | 未连接 Wi-Fi |
| 中速闪（约 0.3 s 周期） | 配网热点已开启，OLED 滚动显示热点名，等待手机/电脑配置 |
| 快闪（约 0.12 s 周期） | 已连 Wi-Fi，正在等待 NTP 对时 |
| 熄灭 | **已授时**：时间已同步，指示灯熄灭（避免干扰） |

---

## OLED 显示

亮度和夜间时段可从手机调整，出厂默认值定义在 `include/config.h`。手机网页固定使用浅色。

- 开机显示 BPC 发射塔和频率。连接时显示网络名和本次尝试的剩余秒数。过长的名称会缩小或省略，非 ASCII 名称用 `WI-FI` 代替。
- 连接失败时显示简短原因和可用的断开码，例如 `AUTH T/O` 和 `CODE 2` 表示认证超时。未对时且离线时，`BOOT 2s: AP` 提示长按 BOOT 进入配网。
- 联网后显示设备 IP，等待对时期间显示 `TIME SYNC` 和 `NTP`。
- 配网时，上方显示 `WI-FI SETUP`，中间滚动显示完整热点名，例如 `BPC-TimeStation-7D10`。首尾各停留 1.5 秒，下方固定显示访问地址。
- 对时后，主行用 24 像素高的实心数字显示 24 小时制时分。底栏从左到右显示月/日、英文星期缩写和反白秒数。
- 短按 BOOT 后，底栏临时显示脉冲设置 3 秒，时分位置保持不变。

> 本 0.42" 面板**实测可见窗口为 x=30、y=24**（部分资料写的 y=12 不适用），
> 已在 `include/config.h` 的 `OLED_OFF_X` / `OLED_OFF_Y` 中设置。若换用同款面板可沿用。
>
> Release 只保留最新一版产物（固定文件名，每次构建覆盖）。

---

## 项目结构

```
platformio.ini                     PlatformIO 工程（GitHub Actions 使用）
include/config.h                   硬件与运行参数
include/bpc.h, src/bpc.cpp         BPC 时间码编码
include/wifi_provision.h, src/wifi_provision.cpp   热点 / 网页配网
include/display_settings.h, src/display_settings.cpp  显示设置与局域网服务
include/portal_page.h              配网和显示设置页面
src/main.cpp                       主程序（Wi-Fi/NTP/OLED/LED/信号发生）
include/secrets.example.h          Wi-Fi 凭据示例（复制为 secrets.h）
.github/workflows/build.yml        云端编译 + 发布 Release
tools/flash.ps1                    一键下载 + 重命名 + 刷写
```

---

## 工作原理

- **载波**：LEDC 在 GPIO0 产生 68.5 kHz 方波（满幅占空比 50%）。
- **时间码**：每 20 秒一帧。每整秒起始处产生一个**负脉冲**（载波幅度降低，深度由 `BPC_PULSE_DUTY` 控制），其**宽度**表示一个四进制符号：

  | 符号 | 负脉冲宽度 | 比特 |
  | --- | --- | --- |
  | 0 | 100 ms | 00 |
  | 1 | 200 ms | 01 |
  | 2 | 300 ms | 10 |
  | 3 | 400 ms | 11 |

  > 注意：符号 0 是 **100 ms**（不是 0 ms）；第 0 秒（帧起始）无负脉冲。

  帧内依次编码：帧序号、时、分、星期、日、月、年以及 P1/P2 偶校验（详见 `src/bpc.cpp`）。
- **对时**：`configTime()` 通过 NTP 写入系统时间，取 `gettimeofday()` 的整秒对齐发射。

---

## 微调与实测

- **负脉冲深度**：短按 BOOT 循环切换 `0 → 8 → 12 → 20 → 28 → 36 → 48 → 64`（屏幕显示 `PULSE xx`，自动存 NVS）。
  数值越小负脉冲越深（0 = 完全关断）；一边短按一边看电波表的信号等级，目标是稳定在高档（如 L3）。
- **实测**：卡西欧 **GW-M5610**（Multi-Band 6，主时间城市设为 +8 中国城市，如 HKG/BJS）在约 2 cm 处**成功自动对时**。
- 其它可调项见 `include/config.h`（载波频率、NTP 轮询 / 强制对时、OLED 偏移等）。
- **关键修正记录**：负脉冲宽度必须为 `符号 0→100ms、1→200ms、2→300ms、3→400ms`。曾因误写成 `符号值×100`（少 100ms，且符号 0 变成“无脉冲”）导致接收端能测到信号却始终无法解码（ERR）。

---

## 参考资料

- [BPC (time signal) — Wikipedia](https://en.wikipedia.org/wiki/BPC_(time_signal))
- [bpcTransmitterEsp32](https://github.com/nehcgnem/bpcTransmitterEsp32)（BPC 编码参考项目）
- [dcfake77](https://github.com/luigicalligaris/dcfake77)（DCF77 发射实现，LEDC 载波思路参考）

## 许可

MIT License，详见 [LICENSE](LICENSE)。
