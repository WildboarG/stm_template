# LiteRTT —— 最小化双通道 RTT 日志与波形输出

`LiteRtt` 是一个面向 Cortex-M 的轻量 RTT 实现，用一份固件端 C 代码和一份宿主机 Python 工具，通过 SWD 读取目标 SRAM，并分别转发到两个本地 TCP 通道：

- Channel 0：文本日志，使用 `RawData` 格式。
- Channel 1：波形数据，使用 VOFA+ `JustFloat` 格式。

本目录不依赖 SEGGER RTT 客户端库、HAL 或文件系统，也不占用串口。固件只维护两个固定环形缓冲区；宿主机通过 pyOCD 扫描 `_SEGGER_RTT` 控制块并读取数据。

## 目录内容

| 文件 | 用途 |
| --- | --- |
| `lite_rtt.h` | 缓冲区配置、日志接口、波形接口和通道宏 |
| `lite_rtt.c` | RTT 控制块、双环形缓冲区及数据编码实现 |
| `lite_rtt.py` | pyOCD 扫描、SWD 读取、TCP 分流和终端监控 |
| `requirements.txt` | Python 运行依赖 |

## 工作原理

```text
固件应用
  |
  +-> LiteRTT_WriteStr / WriteInt / WriteHex -> Channel 0 日志环形缓冲区
  |
  +-> LiteRTT_WriteWave / WriteI16       -> Channel 1 波形环形缓冲区
                                           |
                                           v
                                      _SEGGER_RTT 控制块
                                           |
                                      SWD / pyOCD
                                           |
                               +-----------+-----------+
                               |                       |
                         TCP 9091 RawData        TCP 9090 JustFloat
                               |                       |
                           日志查看器             VOFA+
```

固件中的 `_SEGGER_RTT` 控制块放置在普通可读写 SRAM 中，结构兼容 SEGGER RTT 上行缓冲区布局。宿主机扫描目标 SRAM 查找魔术字符串 `SEGGER RTT`，找到控制块后读取两个通道的缓冲区基址、容量及读写偏移。

每个缓冲区大小必须是 2 的幂；不满足时，编译会在 `lite_rtt.c` 中因 `#error` 中止。

## 固件接入

### 1. 添加文件并设置 include 路径

将 `lite_rtt.c` 和 `lite_rtt.h` 加入工程，并确保编译器能找到 `lite_rtt.h`。

默认缓冲区配置位于 `lite_rtt.h`：

```c
#define LITE_RTT_LOG_BUF_SIZE   512U
#define LITE_RTT_WAVE_BUF_SIZE  4096U
#define LITE_RTT_MAX_CHANNELS   8U
```

可根据日志频率、波形速率及 SRAM 余量调整两个容量。两个大小必须为 2 的幂，且最多支持 8 路浮点或定点波形通道。

### 2. 输出日志

日志会写入 Channel 0：

```c
#include "lite_rtt.h"

LiteRTT_WriteStr("System started\r\n");
LiteRTT_WriteInt(-125);
LiteRTT_WriteStr("\r\n");
LiteRTT_WriteHex(0x1234ABCD);
LiteRTT_WriteStr("\r\n");
```

日志接口：

- `LiteRTT_WriteStr()`：写入以 `'\0'` 结尾的字符串，不自动添加换行。
- `LiteRTT_WriteInt()`：写入十进制有符号整数。
- `LiteRTT_WriteHex()`：写入十六进制字符串，固定为 `0xXXXXXXXX` 格式。


### 3. 输出浮点波形

浮点波形写入 Channel 1，并以 VOFA+ JustFloat 格式发送：

```c
float temperature = 36.5f;
float voltage = 3.30f;

LiteRTT_WriteWave(temperature, voltage);
```

宏最多支持 1 到 8 个参数。每帧依次包含 4 字节浮点通道，末尾追加 JustFloat 固定尾字节 `00 00 80 7F`。

宿主机启动时应使用与通道数一致的浮点模式：

```powershell
python lite_rtt.py --float32 2
```

### 4. 输出 int16 定点波形

定点波形使用 2 字节有符号整型，适合带宽或环形缓冲区较紧张的场景：

```c
LiteRTT_WriteI16(adc0, adc1, adc2);
```

宏最多支持 8 路。宿主机启动时指定通道数，并用逗号分隔比例系数将整型转换为显示浮点值：

```powershell
python lite_rtt.py --int16 3 --scales 4096,4096,4096
```

例如目标值范围为 `-2048` 至 `2047`，`--scales 4096` 表示原始数据除以 4096 后发送给 VOFA+。比例参数数量不足时，脚本会以 `1.0` 补齐；多余参数会被忽略。

### 5. 写入自定义通道数据

底层接口可直接写入指定缓冲区：

```c
LiteRTT_WriteChannel(0U, data, data_len);
```

- `ch = 0`：日志 Channel 0。
- `ch = 1`：波形 Channel 1。
- `data = NULL` 或长度为 0 时不执行写入。
- 缓冲区剩余空间不足时，本次整帧会被丢弃，不进行部分写入。

应用可周期性调用底层接口，但不应在与程序无关的高速中断中持续拼接长日志。

## Python 宿主机程序

### 安装依赖

在仓库根目录或 `LiteRtt` 目录执行：

```powershell
py -m pip install -r LiteRtt\requirements.txt
```

依赖：

- `pyocd>=0.36.0`
- `rich>=13.7.0`

Python 版本应满足项目依赖包和目标环境要求。首次使用时确保已安装目标芯片对应的 pyOCD CMSIS-Pack 和调试探针驱动。

### 基本启动

浮点模式：

```powershell
py LiteRtt\lite_rtt.py --float32 2
```

定点模式：

```powershell
py LiteRtt\lite_rtt.py --int16 3 --scales 4096,4096,4096
```

直接透传 Channel 1 的原始字节：

```powershell
py LiteRtt\lite_rtt.py --float32 0
```

### 参数

| 参数 | 默认值 | 用途 |
| --- | --- | --- |
| `-f, --float32 CH` | 无 | 浮点模式通道数，与 `LiteRTT_WriteWave()` 参数数一致 |
| `-i, --int16 CH` | 无 | 定点模式通道数，与 `LiteRTT_WriteI16()` 参数数一致 |
| `-s, --scales` | `1` | int16 定点模式的显示比例除数，逗号分隔 |
| `--freq` | `4000000` | SWD 时钟频率，单位 Hz |
| `--sram-start` | `0x20000000` | RTT 控制块扫描起始地址 |
| `--sram-size` | `0x10000` | 从扫描起始地址向后读取的 SRAM 字节数 |
| `-p, --port` | `9090` | VOFA+ JustFloat 波形 TCP 端口 |
| `--log-port` | `9091` | 原始日志 TCP 端口 |
| `-b, --batch` | `512` | 波形攒批读取阈值，单位字节 |

例如将 SWD 降速并指定芯片 SRAM：

```powershell
py LiteRtt\lite_rtt.py --float32 2 --freq 2000000 --sram-start 0x20000000 --sram-size 0x20000
```

目标芯片必须支持 SWD；脚本不会停止或修改固件中的业务逻辑，连接后会调用 `target.resume()`，断开或按 `Ctrl+C` 时尝试恢复并释放芯片。

## VOFA+ 与日志查看

脚本启动两个 TCP 服务：

- `127.0.0.1:9090`：JustFloat 波形；在 VOFA+ 中选择 TCP 或对应原始数据接收方式。
- `127.0.0.1:9091`：日志原始字节；可使用通用 TCP 客户端或调试终端接收。

浮点模式应在 VOFA+ 中选择 `JustFloat` 协议，通道数与启动参数一致。定点模式经过脚本转换后，也会以 `JustFloat` 写入 9090 端口。

启动脚本后，终端界面会显示：

- SWD 控制块地址和当前通道数。
- 两个 TCP 客户端连接状态。
- 当前编码模式。
- SWD 实际吞吐和峰值。
- 波形缓冲区水位及读写偏移。
- 最近系统事件。

按 `Ctrl+C` 可退出并关闭 TCP 服务。

## 重要限制与移植说明

- 固件的环形缓冲区采用丢帧策略：剩余空间不足时直接丢弃本次写入，不覆盖未读取数据。
- 宿主机写入读指针时会按整帧对齐波形数据；新连接建立后，多余帧尾不会传给下一帧。
- 日志通道默认每 10 ms 左右轮询一次；波形通道根据 `--batch` 或 15 ms 刷新时间读取。
- 长时间阻塞、日志过量或波形写入频率过高时可能丢帧，应增大缓冲区并降低峰值速率。
- 控制块、缓冲区和读写偏移布局假定为 32 位 Cortex-M 内存。若更换目标架构或编译器需重新验证结构布局。
- 当前底层只支持最多两个固定上行通道：日志为 0，波形为 1。
- `lite_rtt.c` 使用 ARM GCC `__asm volatile ("dmb" ::: "memory")` 和 `__attribute__((used))`；移入其他编译器时需要替换内存屏障及保留符号写法。
- Python 扫描默认从 `0x20000000` 搜索 64 KB；不同芯片、不同 RAM 链接区域需通过 `--sram-start` 和 `--sram-size` 配置。