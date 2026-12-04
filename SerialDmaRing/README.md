# STM32 HAL UART DMA 循环接收模板

这是一个可复制到其他 STM32 HAL 工程使用的字节流接收模块。DMA 在循环缓冲区中持续写入，主循环通过 DMA 剩余计数推算写位置，按序取出新字节并交给上层协议解析。

本目录是独立模板，**没有接入或修改当前应用的构建和业务代码**。

## 文件

- `serial_dma_ring.h`：上下文结构和公开接口。
- `serial_dma_ring.c`：启动 DMA、轮询消费、UART 错误恢复。

## 工作方式

```text
UART RX -> DMA circular buffer -> SerialDmaRing_Poll()
                                  -> on_byte(context, byte)
                                  -> 协议状态机 / 应用处理
```

串口收到每个字节时，DMA 自动写入缓冲区，不需要逐字节进 UART 中断。主循环读取 DMA 剩余传输计数，计算当前 DMA 写位置，再从上次读取位置追到写位置。缓冲区末尾会回绕到开头。

## 接入步骤

### 1. 配置 UART 与 RX DMA

用 CubeMX 或工程现有初始化代码配置 UART RX DMA：

- DMA 方向：Peripheral to Memory。
- Peripheral increment：关闭。
- Memory increment：开启。
- Peripheral / Memory data alignment：Byte。
- DMA mode：**Circular**。
- 将 DMA handle 关联到 `huart->hdmarx`，并启用对应 DMA 时钟和中断。
- UART 配置为所需波特率、数据位、校验位和停止位。
- DMA 缓冲区至少为 2 字节；实际大小还要满足后文的轮询时限。

`SerialDmaRing_Start()` 会检查 `hdmarx` 已关联且 DMA 模式为 `DMA_CIRCULAR`。其他 STM32 系列可能需要将头文件中的 `stm32f0xx_hal.h` 换成对应系列 HAL 头文件。

### 2. 添加源文件和 include 路径

将 `serial_dma_ring.c/.h` 加入目标工程，并确保编译器能找到头文件。若工程使用显式源文件清单，需要手工将 `.c` 加入清单；不要只复制文件而忘记构建配置。

### 3. 声明实例、缓冲区和字节处理回调

下面是最小接入示例。回调只把字节交给协议状态机；不要在回调内阻塞等待、打印大量日志或执行耗时业务。

```c
#include "serial_dma_ring.h"

#define DEVICE_RX_DMA_SIZE 256U

static SerialDmaRing_t s_device_rx;
static uint8_t s_device_rx_buffer[DEVICE_RX_DMA_SIZE];

static void Device_OnByte(void *context, uint8_t byte)
{
    (void)context;
    ProtocolParser_PushByte(byte);
}

void App_Init(void)
{
    HAL_StatusTypeDef status;

    status = SerialDmaRing_Start(&s_device_rx,
                                 &huart2,
                                 s_device_rx_buffer,
                                 DEVICE_RX_DMA_SIZE,
                                 Device_OnByte,
                                 NULL);
    if (status != HAL_OK) {
        Error_Handler();
    }
}
```

### 4. 在主循环定期消费

轮询间隔要根据波特率和缓冲区大小设定，建议留有余量，并让回调尽量短。

```c
void App_Run(void)
{
    uint16_t consumed;

    if (SerialDmaRing_Poll(&s_device_rx, &consumed) != HAL_OK) {
        /* 按工程规范记录或处理错误。 */
    }

    ProtocolParser_Process();
}
```

`consumed` 是本次交给回调的字节数，可用于调试和统计。模块不规定协议格式；帧头同步、帧长、超时、校验、命令分发都应放在上层协议解析器中。

### 5. 可选：处理 UART 错误

HAL 的 UART 错误回调是全局函数。与其他串口模块一样，按 UART 实例分发，避免一个 UART 的错误影响其他 UART。

```c
void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart == s_device_rx.uart) {
        ProtocolParser_Reset();

        if (SerialDmaRing_Recover(&s_device_rx) != HAL_OK) {
            /* 按工程规范记录恢复失败。 */
        }
    }
}
```

如果 DMA 仍处于接收状态，`Recover()` 会丢弃缓冲区中已有字节并继续使用当前 DMA；如果接收已停止，则重新启动 DMA。协议解析状态复位由应用负责。若工程已有 `HAL_UART_ErrorCallback()`，应把这段逻辑合并进去，不要再定义第二个同名回调。

## 缓冲区大小与轮询时限

8N1 通常每个有效字节在线路上占 10 bit。估算缓冲区被 DMA 写满的时间：

```text
缓冲时间（秒）≈ 缓冲区字节数 × 10 ÷ 波特率
```

例如 115200 bps、512 字节约为 44 ms。主循环必须在 DMA 再次覆盖尚未消费的数据之前完成轮询和消费。建议按连续突发流量、主循环最长阻塞时间及解析耗时留出余量，而不是只按平均数据量选缓冲区。

## 重要限制

- 本模块采用“轮询 DMA 写指针”的轻量方案。DMA 环形缓冲区本身不记录生产者已经绕行了几圈；如果 DMA 在两次轮询之间写满或绕行，单靠剩余计数无法判断是否已覆盖未读数据。因此必须保证轮询频率足够高、缓冲区足够大。
- 当读位置恰好追上写位置时，位置计算无法区分“当前没有新数据”和“DMA 刚好写满了一整圈”。这同样要求不能让消费者落后一个完整缓冲区。
- `on_byte` 在调用 `SerialDmaRing_Poll()` 的上下文中执行（通常是主循环），不是 DMA 中断上下文。回调需要尽快返回。
- DMA 传输完成/半传输 IRQ 仍需按芯片 HAL 要求正确配置，但本模板不依赖它们来逐字节搬运数据。
- 如果应用要求严格统计丢字节、检测任意长时间阻塞，或不能满足轮询期限，应改用带 DMA HT/TC 事件计数的生产者序号方案，或使用硬件/RTOS 支持的流缓冲机制；不要把本模板的指针差值当作精确溢出检测。
- 模块将 HAL 错误状态返回给调用方，不做日志、告警或静默重试。错误记录策略由接入工程决定。
