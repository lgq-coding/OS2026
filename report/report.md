# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
|------|------|
| **实验名称** | Lab6：进程调度 |
| **小组成员** | 2411822-刘国全、2411350-刘爽、2413423-王乐妍 |
| **完成日期** | 待定 |

### 小组分工

| 成员 | 负责的练习/模块 |
|------|----------------|
| 刘国全 | Lab2/Lab4/Lab5 内存依赖迁移（PMM/VMM）、调度框架 `sched.c`、RR 调度类、时钟 tick |
| 刘爽 | 完整 `proc.c` 进程生命周期迁移、`alloc_proc` 调度字段、`lab6_set_priority` 与系统调用链 |
| 王乐妍 | Stride 调度类与斜堆运行队列、stride 溢出处理、Lab5 Trap 入口迁移、最终验证 |


---

## 一、实验目的

本实验在 Lab5 用户进程的基础上引入统一调度类框架，目标是：

1. 理解 `struct sched_class` 调度类与 `struct run_queue` 运行队列的组织方式，以及通用调度流程与具体调度策略解耦的设计。
2. 更新 `alloc_proc()` 与 `interrupt_handler()`，使进程控制块具备调度字段、时钟节拍能够交给当前调度类处理。
3. 实现 Round Robin 调度算法，观察时间片轮转下进程交替运行的现象。
4. 实现 Stride 调度算法，理解 stride、pass 与优先级的关系，以及无符号溢出下的比较处理。
5. 使用 `priority`、`matrix` 等程序验证调度行为，观察不同优先级进程获得的 CPU 时间是否与优先级成正比。

---

## 二、实验环境

| 项目 | 内容 |
|------|------|
| 操作系统 | WSL2 Ubuntu |
| 目标架构 | RISC-V 64 |
| 交叉编译器 | `riscv64-unknown-elf-gcc` |
| 模拟器 | QEMU |
| 构建工具 | GNU Make、Python 3 |
| 调试工具 | GDB |
| 版本控制 | Git |

### AI 工具配置

| 成员 | AI 编程工具 | 底层模型 | 配置 |
|------|------------|---------|------|
| 刘国全 | 待填写 | 待填写 | 待填写 |
| 刘爽 | 待填写 | 待填写 | 待填写 |
| 王乐妍 | Claude Code | DeepSeek Flash | 推理强度 high |

---

## 三、实验整体逻辑分析

**负责人：**2411822-刘国全

### 3.1 本章逻辑主线

待填写。需要说明 Lab6 的功能是如何按顺序实现的，以及各模块之间的调用关系。

### 3.2 功能的逐步实现

待填写。

---

## 四、实验内容与实现

### 4.1 功能模块：调度框架与进程切换

**负责人：**2411822-刘国全

#### 功能说明

待填写。

#### 核心实现

待填写。

#### Spec

```text
Pre-Condition:
待填写

Post-Condition:
待填写

Failure:
待填写
```

#### 使用的 Prompt

待填写，最终内容同步到 `report/prompt.md`（P02）。

#### 验证状态

待测试。

### 4.2 功能模块：RR 调度算法

**负责人：**2411822-刘国全

#### 功能说明

待填写。

#### 核心实现

待填写。

#### Spec

```text
Pre-Condition:
待填写

Post-Condition:
待填写

Failure:
待填写
```

#### 使用的 Prompt

待填写，最终内容同步到 `report/prompt.md`（P03）。

#### 验证状态

待测试。

### 4.3 功能模块：Stride 调度算法

**负责人：**2413423-王乐妍

#### 功能说明

Stride 调度是一种确定性比例共享（proportional-share）调度算法。每个进程持有两个调度参数：

- `lab6_stride`：累计行程，初始为 0，每次被调度执行后增加一个步长；
- `lab6_priority`：优先级（>= 1），值越大应获得越多 CPU 时间。

核心规则为：每次调度选取当前 `lab6_stride` 最小（最"落后"）的进程运行，运行前将其 stride 推进 `pass = BIG_STRIDE / lab6_priority`。优先级越高的进程步长越小、行程增长越慢，因此被更频繁地选中，最终获得的 CPU 时间与优先级成正比。

本模块以 `stride_sched_class` 调度类的形式接入统一调度框架，向框架提供 `init / enqueue / dequeue / pick_next / proc_tick` 五项操作；运行队列采用斜堆（skew heap）组织，堆根即 stride 最小的进程。

#### 核心实现

数据组织：运行队列使用 `rq->lab6_run_pool` 作为斜堆根节点，进程的 `lab6_run_pool` 字段作为内嵌的斜堆节点，`proc_num` 记录队列进程数。

六个函数的实现要点：

```c
/* 比较函数：堆根为 stride 最小的进程，回绕安全（见 4.4） */
static int
proc_stride_comp_f(void *a, void *b) {
    struct proc_struct *p = le2proc((skew_heap_entry_t *)a, lab6_run_pool);
    struct proc_struct *q = le2proc((skew_heap_entry_t *)b, lab6_run_pool);
    int32_t c = (int32_t)(p->lab6_stride - q->lab6_stride);
    if (c > 0)  return 1;
    else if (c == 0) return 0;
    return -1;
}
```

- `stride_init`：堆根置 NULL、`proc_num` 清零、`max_time_slice = MAX_TIME_SLICE`，队列进入确定的空状态；
- `stride_enqueue`：`skew_heap_insert` 入堆并记录 `proc->rq`；时间片缺失（<=0）或超限时补齐为 `max_time_slice`，尚有剩余时保留；`proc_num++`；
- `stride_dequeue`：`skew_heap_remove` 移出指定进程（斜堆支持任意节点删除），`proc_num--`，队列变空时堆根自然为 NULL；
- `stride_pick_next`：空队列返回 NULL；否则取堆根进程，按 `pass = BIG_STRIDE / priority` 推进其 stride（优先级 0 按 1 处理防止除零）后返回。**进程不出队**——`sched.c` 的 `schedule()` 在拿到返回值后自行调用 `dequeue`，这是本实现与框架的契约：

```c
proc = le2proc(rq->lab6_run_pool, lab6_run_pool);
uint32_t priority = (proc->lab6_priority == 0) ? 1 : proc->lab6_priority;
proc->lab6_stride += BIG_STRIDE / priority;
return proc;
```

- `stride_proc_tick`：消耗一个时间片，耗尽时置 `need_resched = 1` 请求重新调度。

`BIG_STRIDE` 取 `0x7FFFFFFF`（2^31 - 1）：步长上界即 2^31-1，保证了队列中任意两个进程的 stride 之差（沿无符号回绕方向）恒小于 2^31，从而使有符号差值比较在溢出后依然正确（论证见 4.4）。

`stride_sched_class` 定义如下，类名精确为 `"stride_scheduler"`，框架和注入测试按此字符串引用：

```c
struct sched_class stride_sched_class = {
    .name = "stride_scheduler",
    .init = stride_init,
    .enqueue = stride_enqueue,
    .dequeue = stride_dequeue,
    .pick_next = stride_pick_next,
    .proc_tick = stride_proc_tick,
};
```

#### Spec

```text
## stride_pick_next
Pre-Condition: 运行队列可能为空。
Post-Condition:
  Case 1（空队列）: 返回 NULL，不改变任何状态。
  Case 2（非空队列）: 返回 stride 最小的进程，返回前按其优先级推进该
    进程的 stride（步长 = BIG_STRIDE / 优先级）；进程不出队、队列计数
    不变，出队由框架随后完成。

## stride_enqueue / stride_dequeue
Pre-Condition: enqueue 时 proc 不在运行队列中；dequeue 时 proc 在队列中。
Post-Condition: enqueue 后 proc 位于斜堆且 proc->rq 已记录，计数增 1，
  进程持有合法时间片；dequeue 后 proc 移出斜堆，计数减 1，队列空时
  堆根为 NULL。

## stride_proc_tick
Pre-Condition: proc 为当前进程，非 idleproc（框架保证）。
Post-Condition: time_slice 减 1；减到 0 时置 need_resched。

Failure: 优先级为 0 时按 1 处理，不产生除零；任何接口执行后，斜堆
  结构、队列计数、进程所属队列三者状态一致。
```

#### 使用的 Prompt

完整 Prompt 见 `report/prompt.md` **P06**。提示词从四个方面约束生成结果：

| 提示词约束 | 生成结果对照 |
|------------|--------------|
| `[RELY]` 冻结调度框架接口（`sched_class` 五函数指针、`run_queue` 字段、`le2proc`、`skew_heap_*` 及 comp 返回 -1 时 a 为堆根的约定） | 实现严格复用框架与斜堆接口，未自造数据结构 |
| `[RELY]` 声明框架调用约定：`schedule()` 拿到 pick_next 结果后自行 dequeue、idleproc 不进入本模块 | `stride_pick_next` 只选取不删除，与 `sched.c` 契约一致 |
| `[SPECIFICATION]` 逐接口给出 Pre/Post-Condition，含空队列、优先级 0、时间片补齐等边界 | 空队列返回 NULL；优先级 0 按 1；时间片缺失/超限补齐、剩余保留 |
| `[REQUIREMENTS]` 类名精确为 `"stride_scheduler"`、BIG_STRIDE 在本文件定义取 2^31-1 量级保证回绕比较可行 | 类名精确匹配；`#define BIG_STRIDE 0x7FFFFFFF` |

生成结果满足全部要求，一次通过，无迭代。

#### 优先级与 CPU 时间成正比的说明（练习要求）

设系统中 N 个进程优先级分别为 P_1..P_N，初始 stride 均为 0。进程 i 每被调度一次，`stride_i += B / P_i`（B = BIG_STRIDE）。

由于每次总是选取 stride 最小的进程，对任意两个进程 i、j，若 `stride_i` 已比 `stride_j` 大出一个完整步长以上，则 i 一定不会被选中、j 一定会被选中，直到 j 追上。因此在任意时刻，任意两个进程之间满足：

```text
| stride_i - stride_j | <= max(pass_i, pass_j) < 2^31
```

即所有进程的 stride 始终位于一个宽度不超过最大步长的窗口内（这也是 4.4 中回绕比较正确性的不变式）。

设 c_i 为进程 i 已获得的时间片数，则 `stride_i ≈ c_i * (B / P_i)`。由窗口约束，对任意 i、j：

```text
c_i * B / P_i ≈ c_j * B / P_j   （差不超过一个最大步长）
```

化简得 `c_i / c_j ≈ P_i / P_j`。即经过足够多的时间片之后，每个进程分配到的时间片数目与优先级成正比，误差每对进程不超过常数个时间片。`priority` 程序中优先级 1:2:3 的三个进程输出 `sched result: 1 1 2 2 3` 即是该比例的体现。

#### 验证状态

- **已完成**：代码实现；与 `sched.c` 框架契约、`skew_heap.h` 接口约定的静态审查；对注入测试 `test_lab6_stride_scheduler()` 全部断言的逐条推演（类名/函数指针检查、init 空状态、两次 enqueue 计数与堆根、pick_next 选取 pid 101 且 stride 推进、proc_tick 置 need_resched、两次 dequeue 后计数清零堆根为 NULL）。
- **待联调**：`sched_init()` 切换 `sched_class = &stride_sched_class` 后的 `[Test Stride Scheduler] PASS`；`priority` 程序的 `sched result: 1 1 2 2 3` 比例验证；`matrix` 多进程交替。依赖：`proc.c`、`switch.S` 集成完成。

#### 问题与修复

无迭代、无修复。两处边界决策记录：优先级 0 统一按 1 处理（同时被 `lab6_set_priority()` 在写入侧防御）；时间片采用"缺失或超限补齐、剩余保留"策略，保证从睡眠唤醒的进程不重置时间片、新入队进程不会携带非法时间片。

### 4.4 功能模块：优先队列实现（斜堆与 stride 溢出）

**负责人：**2413423-王乐妍

#### 功能说明

Lab6 的 `struct run_queue` 同时包含链表（`run_list`）和斜堆（`lab6_run_pool`）两种组织方式：RR 调度类使用链表实现 FIFO 语义，Stride 调度类使用斜堆实现优先队列语义。运行队列结构对两种数据结构的支持使框架可以承载不同性质的调度算法，而调度类各自只使用自己需要的部分。

选择斜堆作为 Stride 优先队列的原因：

1. **侵入式节点**：`lab6_run_pool` 内嵌在 `struct proc_struct` 中，入队/出队不需要额外分配内存，进程出队后重新入队也不需要重建关联；
2. **O(log n) 合并**：`skew_heap_merge` 递归合并两个堆，插入 = 与单节点堆合并；
3. **任意节点删除**：节点带 `parent` 指针，`skew_heap_remove` 可以在 O(log n) 内移除堆中任意进程（框架在 `pick_next` 之后 dequeue 被选中的堆根，也需要通用删除能力）。

#### 核心实现

**比较函数契约**：`libs/skew_heap.h` 约定 `comp(a, b)` 返回 -1 时 a 作为堆根（最小元）。`proc_stride_comp_f` 在 a 的 stride 小于 b 时返回 -1，因此堆根始终是 stride 最小（最落后）的进程，`stride_pick_next` 直接取堆根即可。

**一致性不变式**：斜堆结构、`rq->proc_num`、`proc->rq` 三者由 `enqueue`/`dequeue` 成对维护；`skew_heap_insert` 内部调用 `skew_heap_init` 重置节点链接，保证同一进程出队后再入队是安全的。

**stride 无符号溢出处理**（本模块的关键正确性问题）：

`lab6_stride` 是 `uint32_t`，`pass = BIG_STRIDE / priority` 最大可达 2^31-1，stride 必然回绕。直接用无符号大小比较在回绕后会把"最落后"的进程误判为"最领先"。本实现利用回绕窗口不变式解决：

> **不变式**：任意时刻，队列中任意两个进程的 stride 之差（沿无符号回绕方向）不超过最大步长，即 `2^31 - 1 < 2^31`。
>
> **归纳证明**：初始全 0 成立。新入队进程的 stride 是其上次出队时的值，仍位于窗口内；每次 `pick_next` 选取的是最小 stride 进程，推进后 `新 stride = 最小值 + pass <= 最小值 + 最大步长`，即新值不会超出以当前队首最小值为基准、宽度为最大步长的窗口。因此不变式始终成立。

在该不变式下，`(int32_t)(a - b)` 的符号与"沿回绕方向谁更落后"一致——当差值小于 2^31 时，有符号差值正确反映无符号回绕序；差值不可能达到 2^31（不变式排除），因此不会落入符号翻转的歧义区。这就是 `proc_stride_comp_f` 用 `int32_t` 差值符号做比较的正确性依据。

#### Spec

```text
Pre-Condition: proc_stride_comp_f 的 a、b 参数为两个已在堆中的进程的
  lab6_run_pool 节点地址。
Post-Condition: 返回 -1/0/1 对应 a 的 stride 沿回绕序小于/等于/大于 b，
  使堆根始终为最落后进程；在"任意两 stride 差 < 2^31"的不变式下，
  溢出前后排序均正确。
Failure: 若不变式被破坏（如外部直接篡改 stride 且超过窗口），比较结果
  不再可靠——本模块所有接口均不破坏该不变式。
```

#### 使用的 Prompt

见 `report/prompt.md` **P06** 中 `proc_stride_comp_f` 的 SPECIFICATION（要求比较"必须考虑无符号回绕"）与 `[RELY]` 中 BIG_STRIDE "取 2^31-1 量级，保证无符号回绕比较可行"的取值约束。生成结果以 `(int32_t)` 差值符号实现回绕比较，`BIG_STRIDE = 0x7FFFFFFF` 与提示词约束一致。

#### 验证状态

- **已完成**：静态审查确认比较函数与 `skew_heap_merge` 的 comp 契约匹配（返回 -1 时 a 为堆根，最小 stride 在堆根）；不变式归纳论证成立；注入测试中 enqueue/pick/dequeue 序列推演通过。
- **待联调**：长时间运行下 stride 自然回绕后的调度正确性（`priority` 程序持续运行观察比例稳定）。

#### 问题与修复

无。

### 4.5 功能模块：进程控制块迁移与优先级

**负责人：**2411350-刘爽

#### 功能说明

待填写。（`proc.c` 完整迁移、`alloc_proc` Lab6 调度字段、`lab6_set_priority` 与系统调用链）

#### 核心实现

待填写。

#### Spec

```text
Pre-Condition:
待填写

Post-Condition:
待填写

Failure:
待填写
```

#### 使用的 Prompt

待填写，最终内容同步到 `report/prompt.md`（P04、P05）。

#### 验证状态

待测试。

### 4.6 功能模块：Trap 入口迁移（U/S 双向入口与返回）

**负责人：**2413423-王乐妍

#### 功能说明

Lab6 的调度验证依赖用户程序在用户态与内核态之间往返：时钟中断打断用户进程触发抢占、`ecall` 系统调用（如 `lab6_setpriority`）、页错误等。`kern/trap/trapentry.S` 提供 U/S 双向的 Trap 入口（`__alltraps`）与返回（`__trapret`），是这些往返的汇编基础。

本模块将 Lab5 分支中已通过全部测试（`make grade` 130/130）的 Trap 入口实现迁移到 Lab6 框架的标记位置，并保持逐行一致，不重新设计。Lab6 框架的 `SAVE_ALL` 宏与 `forkrets` 入口保持不变；`trap.c` 的时钟 tick 分支属刘国全，不在本模块范围。

#### 核心实现

**sscratch 协议**：内核态约定 `sscratch = 0`，用户态运行时 `sscratch = 内核栈顶`。`SAVE_ALL` 以一次 `csrrw sp, sscratch, sp` 原子交换区分来向：

```text
U 态陷入: csrrw 后 sp = 内核栈顶（非 0）-> bnez 跳 _save_context
          sscratch = 用户 sp，随后经 csrrw s0, sscratch, x0 存入槽 2 并将
          sscratch 清 0（供嵌套内核异常识别）
S 态陷入: csrrw 后 sp = 0 -> 落入 _restore_kernel_sp: csrr sp, sscratch
          恢复内核栈，继续在当前栈保存现场
```

**trapframe 布局**：36 个槽位（`gpr[0..31]` + `status/epc/tval/cause`，共 36*REGBYTES = 288 字节），与 `struct trapframe` 一一对应；`sp`（槽 2）不在通用保存序列中，由 SAVE_ALL 末尾专门保存、RESTORE_ALL 各路径最后恢复，避免恢复过程中 sp 失效。

**返回路径按 SPP 分支**：

```text
SPP = 0（返回 U 态）: 先发布 sscratch = sp + 36*REGBYTES（内核栈顶，
                      供下次 U 态陷入换栈），再写回 sstatus/sepc
SPP = 1（返回 S 态）: sscratch = 0，保持内核态约定
两条路径最后执行 RESTORE_GPRS（x1、x3..x31）并 LOAD sp, 2*REGBYTES(sp)
```

**中断安全性**：陷入发生时硬件自动将 SIE 清零、原 SIE 保存进 SPIE，因此帧内保存的 `sstatus` 恒为 SIE=0。`RESTORE_ALL` 写回该值不会提前打开中断，直到 `sret` 才原子地以 SPIE 恢复 SIE——整个恢复序列（包括发布 sscratch 之后）不存在"中断已打开但现场未恢复完毕"的窗口，嵌套 Trap 不会破坏正在恢复的 trapframe。

**首次返回**：`forkrets` 以 `copy_thread` 放置在内核栈顶的 trapframe 为栈跳入 `__trapret`，新进程首次 `sret` 时 U 态路径同时完成 sscratch（内核栈顶）的首次发布。

#### Spec

```text
Pre-Condition: idt_init() 已将 stvec 指向 __alltraps 并将 sscratch 置 0；
  用户进程首次 sret 前，其 trapframe 已位于内核栈顶向下 36*REGBYTES 处
  （由 copy_thread 保证）。
Post-Condition: U/S 两种来向的陷入均正确换栈并保存完整现场；返回时按
  SPP 恢复 U/S 路径，U 态返回前 sscratch 已更新为内核栈顶，sp 最后恢复；
  恢复序列期间 SIE 保持关闭，中断由 sret 从 SPIE 原子恢复。
Failure: trap 类型判断与兜底由 trap.c 负责，trapentry.S 不做 cause 分支；
  任何路径不得在 SIE 打开状态下修改 trapframe 或 CSR。
```

#### 使用的 Prompt

见 `report/prompt.md` **P07**。与 Lab4 P02 相同，迁移任务不重新设计提示词，使用汇总性提示词将 Lab5 已验证实现原样回填到 Lab6 标记位置，并显式约束"不得修改 SAVE_ALL、`__trapret` 的 sret、forkrets、trap.c 的 tick 分支"。回填结果与 Lab5 分支逐行一致。

#### 验证状态

- **已完成**：与 Lab5 分支版本的逐行比对（一致）；trapframe 布局与 `struct trapframe` 的对应关系核对；sscratch 协议与中断安全窗口的静态论证（见核心实现）。
- **待联调**：Lab6 侧 U/S 往返回归——`priority` 程序正常执行（覆盖 ecall 进入与 sret 返回）、时钟抢占下用户进程被中断并正确恢复、不出现 sscratch/sp/sepc 相关异常。Lab5 同款代码已在 Lab5 全量测试中实测通过，预期迁移后行为不变。

#### 问题与修复

无。

### 4.7 功能模块：调度测试与结果分析

**负责人：**全员（RR/tick 由刘国全、priority/matrix 由刘爽主测，王乐妍负责 Stride 输出与最终验证）

#### 功能说明

待填写。

#### 核心实现

待填写。

#### Spec

```text
Pre-Condition:
待填写

Post-Condition:
待填写

Failure:
待填写
```

#### 使用的 Prompt

待填写，最终内容同步到 `report/prompt.md`（P08）。

#### 验证状态

待测试。（王乐妍负责项的验证清单：`[Test Stride Scheduler] PASS`、`sched class: stride_scheduler`、`priority` 输出 `sched result: 1 1 2 2 3` 附近、`matrix` 多进程交替、Trap 入口 U/S 往返无异常。）

---

## 五、测试与验证

### 5.1 测试环境说明

WSL2 Ubuntu + QEMU（riscv64），构建与评分命令：`make`、`make qemu`、`make grade`（由 `tools/inject.py` 将 `tools/test_lab6.c` 注入临时副本评分）。

### 5.2 测试矩阵

| 测试 | 验证内容 | 结果 |
|------|----------|------|
| `[Test RR Scheduler]` | RR 五接口与类名 | 待联调 |
| `[Test Stride Scheduler]` | Stride 五接口、斜堆与类名 | 待联调（断言已静态推演通过） |
| `priority` 程序 | CPU 时间按优先级比例（`sched result: 1 1 2 2 3` 附近） | 待联调 |
| `matrix` 程序 | 多进程交替执行 | 待联调 |
| `make grade` | 全部注入测试 | 待联调 |

### 5.3 测试截图

待补充截图到 `report/images/`。

---

## 六、实验总结与收获

### 6.1 对操作系统的理解

待填写。

### 6.2 AI 协作开发经验

待填写。

### 6.3 本实验涉及的重要知识点

待填写。

### 6.4 本实验未覆盖的重要 OS 知识点

待填写。

---

## 七、提交检查

- [ ] 代码中的 `YOUR CODE` 已替换为学号
- [ ] 所有实验要求函数已实现
- [ ] `make grade` 通过
- [ ] `report/report.md` 完成
- [ ] `report/prompt.md` 完成
- [ ] 测试截图已放入 `report/images/`
