# 可移植协作式多任务调度器

这是从本工程调度结构提炼出的独立 C 模块：硬件定时器提供固定基础节拍，中断只累计各周期任务的待执行次数，前台主循环取出节拍并执行具体业务。它不是 RTOS，不负责抢占、线程、延时或资源同步。

## 目录内容

- `scheduler.h` / `scheduler.c`：不依赖 STM32 HAL、CMSIS 或动态内存的调度核心。
- 业务任务仍由应用层编写；硬件时钟和临界区通过小接口接入。

## 设计要点

1. **时基与业务分离**：定时器中断只调用 `Scheduler_OnBaseTick()`；业务函数只在主循环执行。
2. **周期任务**：每个任务用基础节拍数配置周期。例如基础节拍为 1ms 时，周期 10、50、200 分别代表 10ms、50ms、200ms。
3. **待执行计数而非布尔标志**：主循环短暂繁忙时，节拍会排队，不会因为标志已置位而合并。
4. **有界内存**：固定容量任务表，不使用堆；每个任务最多积压 255 次。队列满后该次到期会计入丢拍诊断计数。
5. **主循环单线程执行**：任务之间不会互相抢占。耗时任务会延迟其他任务，调度器不会让阻塞代码变成非阻塞。
6. **临界区由移植层提供**：消费待执行数和读取诊断计数时，调用方提供的 enter/exit 钩子保护共享数据。恢复时必须还原进入临界区前的中断状态，而不是无条件开中断。

## 移植步骤

1. 将 `scheduler.c`、`scheduler.h` 加入目标工程的编译和头文件搜索路径。
2. 选择一个稳定的硬件定时器，配置为固定基础周期。周期越短，中断负载越高；所有任务周期必须是该基础周期的整数倍。
3. 实现 `Scheduler_CriticalSection` 的 `enter` / `exit`。在单核 MCU 上通常是保存中断屏蔽状态、关闭中断，然后恢复原状态。
4. 在定时器中断回调里调用 `Scheduler_OnBaseTick()`，仅调用一次；初始化时先配置调度器，再启动该定时器中断。
5. 在主循环每轮调用 `Scheduler_Take(id)`，成功时执行该业务任务。任务表的顺序即任务 ID（从 0 开始）。
6. 观察 `Scheduler_GetMissedCount()`；若持续增长，说明主循环消费速度不足、某任务过慢或有长时间阻塞。

## STM32 HAL 接入示例

下面仅展示接入形状，`htimX`、业务函数、IRQ 名称按目标芯片和工程替换：

```c
#include <stddef.h>
#include "scheduler.h"
#include "stm32xxxx_hal.h"

enum {
    TASK_10MS = 0,
    TASK_50MS,
    TASK_200MS,
    TASK_COUNT
};

static const Scheduler_TaskConfig task_config[TASK_COUNT] = {
    { 10U }, { 50U }, { 200U }
};

static uint32_t Critical_Enter(void *context)
{
    uint32_t primask;
    (void)context;

    primask = __get_PRIMASK();
    __disable_irq();
    return primask;
}

static void Critical_Exit(void *context, uint32_t primask)
{
    (void)context;
    __set_PRIMASK(primask);
}

void App_Init(void)
{
    Scheduler_CriticalSection critical = {
        NULL, Critical_Enter, Critical_Exit
    };

    if (Scheduler_Init(task_config, TASK_COUNT, critical) != SCHEDULER_STATUS_OK) {
        Error_Handler();
    }

    /* 在此处启动目标定时器的更新中断。 */
}

void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance == TIMx) {
        Scheduler_OnBaseTick();
    }
}

void App_Run(void)
{
    if (Scheduler_Take(TASK_10MS)) {
        Task_10ms();
    }
    if (Scheduler_Take(TASK_50MS)) {
        Task_50ms();
    }
    if (Scheduler_Take(TASK_200MS)) {
        Task_200ms();
    }
}
```

配置 `{10, 50, 200}` 的前提是定时器每次中断恰好代表 1ms。比如基础周期改为 5ms，应相应配置 `{2, 10, 40}`。

## 与原工程结构的对应关系

- `Core/Src/main.c`：硬件初始化后调用应用初始化，随后在 `while (1)` 中反复运行应用层。
- `Core/Src/tim.c`：硬件定时器产生 1ms 更新中断。
- `User/Applation/scheduler.c`：将 1ms 基础节拍累计成 10/50/200ms 待执行计数。
- `User/Applation/app.c`：主循环消费节拍，调用按频率划分的业务任务；同一处托管 HAL 回调。

原工程中 GPS 解析还会在每圈主循环里轮询，不属于固定周期任务；类似的轻量、尽快处理的轮询可以留在主循环每圈。中断回调应只做时间戳、计数或收发状态更新，避免在中断里执行耗时业务。

## 注意事项

- 本模块的任务周期是“经过多少次基础 tick”，并非独立时钟。禁止在中断中调用阻塞延时。
- `Scheduler_Take()` 每成功一次只消费一个待执行次数。主循环通常使用 `if` 以轮流服务各任务；若要一次性追赶积压，可以针对单个任务用 `while`，但需避免长期占用主循环。
- 丢拍计数按“因待执行计数已满而丢弃的到期次数”累计，不包括基础定时器本身丢中断等硬件时基异常。
- 临界区钩子必须适配目标平台。若主循环与中断并发且未正确保护共享计数，不可移除钩子。
- 本目录是独立移植模板，没有自动修改本工程的 CMake、启动文件或业务调用。
