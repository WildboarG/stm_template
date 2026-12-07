# STM32 嵌入式通用组件模板库 (`stm_template`)

本仓库沉淀了一系列**高内聚、低耦合、跨系列可复用**的 STM32 嵌入式 C 语言基础设施模板。每个模块均采用纯正的状态机与硬件抽象设计，不依赖特定 RTOS，可直接集成至裸机（Super-Loop）或各类实时操作系统工程中。

## 📦 模块导航总览

| **模块名称**                                                 | **核心功能**                         | **适用场景**                                         | **目录路径**           |
| ------------------------------------------------------------ | ------------------------------------ | ---------------------------------------------------- | ---------------------- |
| [**ReusableScheduler**](https://gemini.google.com/u/1/app/58b4eeabc695e150#1-reusablescheduler-轻量级前后台时间片调度器) | 中断打点计数 + 主循环临界区原子消费  | 多周期定时任务解耦、防中断阻塞、过载丢帧监控         | `./ReusableScheduler/` |
| [**SerialDmaRing**](https://gemini.google.com/u/1/app/58b4eeabc695e150#2-serialdmaring-串口循环-dma-无空闲中断环形接收器) | 循环 DMA 硬件写入 + 主循环双指针追逐 | 高吞吐串口通信、无 `IDLE` 中断兼容场景、总线错误自愈 | `./SerialDmaRing/`     |
| [**LiteRtt**](./LiteRtt/README.md)                         | 固件端双通道 RTT + SWD-to-TCP 分流    | 日志输出、浮点/定点波形、无需串口的在线调试         | `./LiteRtt/`           |
| *(持续扩展中...)*                                            | 更多外设驱动与中间件模板规划中       | SPI/I2C 异步状态机、软件定时器、Flash 参数存储等     | —                      |

## 1. ReusableScheduler —— 轻量级前后台时间片调度器

### 设计理念

传统的定时器中断回调往往将业务逻辑耦合在 ISR 中，容易引发中断嵌套延迟与竞态条件。`ReusableScheduler` 将任务调度拆分为两个完全解耦的上下文：

- **中断上下文 (`Scheduler_OnBaseTick`)**：极简计数逻辑，仅累加 `elapsed_ticks` 并在周期到达时为 `pending` 令牌桶加 1（饱和上限 `255`），满载溢出时自动记录 `s_missed_count`，**绝不在中断内运行业务代码**。
- **主循环上下文 (`Scheduler_Take`)**：通过外部注入的 `Scheduler_CriticalSection`（开关中断回调），在主循环中安全地原子消费令牌并执行对应任务。

### 工作原理动画

![](./ReusableScheduler/scheduler.svg)

### 核心接口速览

- `Scheduler_Init()`：注册任务周期配置表与平台无关的临界区锁回调。
- `Scheduler_OnBaseTick()`：挂载至硬件基准定时器中断（如 1ms SysTick / TIM）。
- `Scheduler_Take(task_id)`：主循环轮询调用，返回 `true` 时安全执行一次任务。
- `Scheduler_GetMissedCount()`：查询因主循环长期阻塞导致的任务满载丢帧次数。



## 2. SerialDmaRing —— 串口循环 DMA 无空闲中断环形接收器

### 设计理念

部分低端 MCU（如 STM32F0 系列）串口外设缺乏硬件空闲中断（IDLE）或配置繁琐。`SerialDmaRing` 利用 DMA 的循环模式（`DMA_CIRCULAR`）与主循环轮询，实现零中断开销的流式字节接收：

- **硬件写指针 (`write_index`)**：通过实时读取 DMA 剩余传输计数寄存器（`__HAL_DMA_GET_COUNTER`）反推写入位置，到达数组末尾自动回绕。
- **软件读指针 (`read_index`)**：主循环调用 `SerialDmaRing_Poll()` 追赶写指针，逐字节取出并触发 `on_byte` 回调进行协议解析。
- **异常一键自愈 (`SerialDmaRing_Recover`)**：当串口发生帧错误、噪声或溢出错误时，若 DMA 仍在运行则瞬间拉齐读写指针丢弃残帧；若已停止则自动重启接收。

### 工作原理动画

![](./SerialDmaRing/serial_dma_ring.svg)

### 核心接口速览

- `SerialDmaRing_Start()`：绑定串口句柄、外部静态缓冲区与字节处理回调，启动循环 DMA。
- `SerialDmaRing_Poll()`：在主循环中定期调用，消费当前所有已到达的字节。
- `SerialDmaRing_Recover()`：挂载至 `HAL_UART_ErrorCallback()` 中实现总线异常无感恢复。


## 3. LiteRtt —— 最小化 SWD RTT 日志与波形通道

### 设计理念

`LiteRtt` 用目标板普通 SRAM 保存两个兼容 SEGGER RTT 布局的上行环形缓冲区：Channel 0 用于文本日志，Channel 1 用于浮点或定点波形。宿主机通过 pyOCD 扫描 RTT 控制块并读取数据，不占用串口外设。

- **固件端**：提供零 `stdio` 日志接口、浮点 `JustFloat` 波形接口和 int16 定点波形接口。
- **主机端**：通过 SWD 周期读取双通道环形缓冲区；波形转发到本地 9090 端口，日志转发到本地 9091 端口。
- **分离策略**：日志和波形可独立连接 TCP 客户端，互不影响应用中的串口资源。

### 工作原理动画

![](./LiteRtt/lite_rtt.svg)
### 核心接口速览

- `LiteRTT_WriteStr()` / `LiteRTT_WriteInt()` / `LiteRTT_WriteHex()`：写入日志 Channel 0。
- `LiteRTT_WriteWave(...)`：写入 1 到 8 路浮点波形 Channel 1。
- `LiteRTT_WriteI16(...)`：写入 1 到 8 路 int16 定点波形 Channel 1。
- `lite_rtt.py`：启动 SWD 扫描、pyOCD 读回、JustFloat 转换与 TCP 分流。

完整接入步骤、参数说明和限制见 [LiteRtt 模块说明](./LiteRtt/README.md)。



## 🚀 后续扩展规范（新增模板指南）

为保持仓库文档体验与代码质量的一致性，后续新增模板建议遵循以下目录与文档规范：

1. **独立目录隔离**：每个新模块建立独立文件夹（如 `ModuleName/`），包含头文件 `.h`、源文件 `.c`、模块说明 `README.md` 及原理示意图 `.svg`。
2. **同步更新索引**：在本文档顶部的 **模块导航总览** 表格中新增一行入口，并补充对应的设计理念、动画引用与核心 API 摘要。