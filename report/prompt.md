# Lab6 Prompt 汇总

## 一、Prompt 索引

| 编号 | 负责人 | 功能模块 | 结果 |
|------|--------|----------|------|
| P01 | 刘国全 | Lab2/Lab4/Lab5 内存依赖迁移（PMM/VMM/fork 内存路径） | 待补充 |
| P02 | 刘国全 | 调度框架 `sched.c` 恢复与 `schedule()` 更新 | 待补充 |
| P03 | 刘国全 | RR 调度类与 `interrupt_handler` 时钟 tick | 待补充 |
| P04 | 刘爽 | 完整 `proc.c` 迁移与 `alloc_proc` 调度字段 | 待补充 |
| P05 | 刘爽 | `lab6_set_priority` 与 `SYS_lab6_set_priority` 系统调用链 | 待补充 |
| P06 | 王乐妍 | Stride 调度类（斜堆运行队列、溢出处理） | 代码完成，静态审查与注入测试推演通过，待联调 |
| P07 | 王乐妍 | Lab5 Trap 入口迁移（`trapentry.S`） | 代码完成，待联调回归 |
| P08 | 全员 | 最终集成验证与报告整理 | 待联调 |

---

## P01：Lab2/Lab4/Lab5 内存依赖迁移

**负责人：**2411822-刘国全

**使用目的：**待补充。

### Prompt

待补充。

### 结果

待补充。

---

## P02：调度框架 `sched.c` 恢复与 `schedule()` 更新

**负责人：**2411822-刘国全

**使用目的：**待补充。

### Prompt

待补充。

### 结果

待补充。

---

## P03：RR 调度类与时钟 tick

**负责人：**2411822-刘国全

**使用目的：**待补充。

### Prompt

待补充。

### 结果

待补充。

---

## P04：完整 `proc.c` 迁移与 `alloc_proc` 调度字段

**负责人：**2411350-刘爽

**使用目的：**待补充。

### Prompt

待补充。

### 结果

待补充。

---

## P05：`lab6_set_priority` 与系统调用链

**负责人：**2411350-刘爽

**使用目的：**待补充。

### Prompt

待补充。

### 结果

待补充。

---

## P06：Stride 调度类（斜堆运行队列、溢出处理）

**负责人：**2413423-王乐妍

**使用目的：**在 `kern/schedule/default_sched_stride.c` 的 `//lab6 function3 YOUR CODE` 标记处实现 Stride 调度器：以斜堆作为运行队列，按进程优先级维护 stride 与步长，提供调度类五个接口并定义 `stride_sched_class` 接入统一调度框架。

### Prompt

```text
[PROMPT]
**任务**：修改 kern/schedule/default_sched_stride.c 文件，实现 Stride 调度器
模块：以斜堆（skew heap）作为运行队列，按进程优先级维护 stride 与步长，
提供调度类的五个接口，并定义 stride_sched_class 调度类，接入统一调度框架。

**操作要求**：你必须在项目中修改实际文件，而不是仅展示代码。在文件中
`//lab6 function3 YOUR CODE` 标记处补全实现，保留现有 include 和既有代码；
不修改 sched.c、default_sched.c、proc.c、trap.c 等其他任何文件。调度类切换
由队友负责，本文件不做。

**输出要求**：直接进行文件操作，使用下面 [RELY]、[GUARANTEE]、
[SPECIFICATION] 的信息，以工程真实代码为准，不要引入无关功能。

[RELY]
// 调度框架（kern/schedule/sched.h，已存在）
#define MAX_TIME_SLICE 5
struct sched_class：name 与 init/enqueue/dequeue/pick_next/proc_tick 五个函数指针
struct run_queue：run_list（Stride 不使用）、proc_num、max_time_slice、
lab6_run_pool（斜堆根节点）

// proc_struct 的 lab6 相关字段（kern/process/proc.h，已存在）
rq（所属运行队列）、time_slice、need_resched、lab6_run_pool（斜堆节点）、
lab6_stride（uint32_t，当前 stride）、lab6_priority（uint32_t，视为 >= 1，
越大应获得越多 CPU 时间）
宏 le2proc(le, member) 可从链/堆节点还原进程指针

// 斜堆接口（libs/skew_heap.h，经 sched.h 引入）
skew_heap_init / skew_heap_insert / skew_heap_remove
compare_f 约定：comp(a,b) 返回 -1 时 a 作为堆根（最小元）

// 框架调用约定（sched.c 已实现）
schedule() 拿到 pick_next 返回的进程后会自行调用 dequeue；
idleproc 不会进入本模块的任何接口。

// 其他
BIG_STRIDE 在工程中没有定义，需在本文件内定义，取 2^31-1 量级，
保证无符号回绕比较可行
default_sched.h 已有 extern struct sched_class stride_sched_class; 声明

[GUARANTEE]
必须实现的接口：
```c
static int proc_stride_comp_f(void *a, void *b);
static void stride_init(struct run_queue *rq);
static void stride_enqueue(struct run_queue *rq, struct proc_struct *proc);
static void stride_dequeue(struct run_queue *rq, struct proc_struct *proc);
static struct proc_struct *stride_pick_next(struct run_queue *rq);
static void stride_proc_tick(struct run_queue *rq, struct proc_struct *proc);
```
并定义非 static 的 stride_sched_class，把上述函数接入五个接口。
可添加 static 辅助函数和文件内宏定义，不得改变公开接口。

[SPECIFICATION]
## proc_stride_comp_f
**Pre-Condition**:
- a、b 是两个进程斜堆节点的地址。

**Post-Condition**:
- 按 compare_f 约定给出比较结果，使堆根始终是 lab6_stride 最小
  （最落后）的进程；stride 为 uint32_t，比较必须考虑无符号回绕，
  溢出后领先/落后关系反转，排序仍需正确。

## stride_init
**Pre-Condition**:
- rq 已分配，内容未定义。

**Post-Condition**:
- 队列进入确定的空状态：无进程、空斜堆，时间片上限为框架约定值。

## stride_enqueue
**Pre-Condition**:
- proc 不在运行队列中。

**Post-Condition**:
- proc 进入斜堆，并记录其所属队列；队列计数增 1；
  进程持有合法时间片（缺失或超限时补齐，尚有剩余时保留）。

## stride_dequeue
**Pre-Condition**:
- proc 在运行队列中。

**Post-Condition**:
- proc 被移出斜堆，队列计数减 1；
  队列变空时堆根指针为 NULL。

## stride_pick_next
**Pre-Condition**:
- 运行队列可能为空。

**Post-Condition**:

  **Case 1**（空队列）:
  - 返回 NULL，不改变任何状态。

  **Case 2**（非空队列）:
  - 返回当前 lab6_stride 最小的进程，返回前按其优先级推进该进程的
    stride（步长 = BIG_STRIDE / 优先级，体现优先级与获得 CPU 成正比）；
    进程本身不出队、队列计数不变，出队由框架随后完成。

**Requirements**:
- 优先级为 0 时按 1 处理，防止除零。

## stride_proc_tick
**Pre-Condition**:
- proc 为当前进程，非 idleproc。

**Post-Condition**:
- 消耗一个时间片；时间片耗尽时置 need_resched，请求重新调度。

**Requirements**:
- stride_sched_class 的 name 必须精确为 "stride_scheduler"，
  框架和测试按此字符串引用；
- 任何接口执行后，斜堆结构、队列计数、进程所属队列三者的状态一致。
```

### 结果

已实现 `stride_sched_class`（`stride_scheduler`）及比较函数与五个接口：斜堆运行队列、`pass = BIG_STRIDE / priority`（优先级 0 按 1）、`int32_t` 差值回绕比较、时间片补齐，`pick_next` 只选取不删除，出队由框架完成。注入测试 `test_lab6_stride_scheduler()` 断言推演通过；`make grade` 与 `priority` 比例验证待联调。

---

## P07：Lab5 Trap 入口迁移（`trapentry.S`）

**负责人：**2413423-王乐妍

> 与 Lab4 P02 的处理方式一致：依赖迁移不重新设计提示词，将 Lab5 分支中已通过全部测试（`make grade` 130/130）的实现原样回填到 Lab6 框架的标记位置。此处记录迁移用的汇总性提示词。

### Prompt

```text
[PROMPT]
Lab6 框架中 kern/trap/trapentry.S 保留了 SAVE_ALL 宏，并在 RESTORE_ALL 内留有
"#lab5:填写你在lab5中实现的代码" 标记、在 __alltraps 内留有
"#lab3:填写你在lab3中完成的代码" 标记。请将 Lab5 分支中已通过全部测试的
Trap 入口实现原样回填到对应标记位置，包括：RESTORE_ALL 宏的 U/S 双路径恢复
序列（含 RESTORE_GPRS 辅助宏）、__alltraps 中向 trap() 传参并跳转 __trapret
的入口代码。只做代码迁移，不重新设计；不得修改 SAVE_ALL 宏、__trapret 的
sret、forkrets；不得修改 trap.c 的 tick 分支（Lab6 tick 由刘国全负责）及
其他任何文件。

[RELY]
Lab5 分支已验证的 trapentry.S 实现；Lab6 框架保留的 SAVE_ALL 宏与
forkrets 入口；riscv.h 的 REGBYTES、STORE/LOAD、SSTATUS_SPP 宏；
trap.h 中 struct trapframe 的 36 槽位布局（gpr[0..31] + status/epc/
tval/cause，共 36*REGBYTES 字节）；sscratch 协议：内核态约定 sscratch=0，
从用户态陷入时 sscratch 保存内核栈顶。

[GUARANTEE]
必须回填的接口：
RESTORE_GPRS 宏：恢复除 x2(sp) 外的全部通用寄存器，sp 由各返回路径最后恢复
RESTORE_ALL  宏：按保存的 sstatus.SPP 分支，U 态返回先发布
               sscratch=内核栈顶，S 态返回保持 sscratch=0，随后写回
               sstatus/sepc、恢复通用寄存器并最后恢复 sp
__alltraps:  SAVE_ALL 后执行 mv a0, sp、jal trap、j __trapret
不得改动 SAVE_ALL、__trapret、forkrets 及 trap.c 的任何代码。

[SPECIFICATION]
Pre-Condition：
idt_init() 已将 stvec 指向 __alltraps，并将 sscratch 置 0 表示当前处于
内核态；用户进程首次 sret 前，其 trapframe 已由 copy_thread 放在内核栈顶
向下 36*REGBYTES 处。

Post-Condition：
U 态陷入：SAVE_ALL 经 csrrw 换栈（bnez sp 分支），trapframe 槽 2 保存
原始用户 sp，处理期间 sscratch=0 供嵌套内核异常识别；
S 态陷入：换栈后 sp=0，落入 csrr 恢复路径继续在内核栈保存现场；
U 态返回：SPP=0，先发布 sscratch=内核栈顶再写回 CSR，sp 最后恢复；
S 态返回：SPP=1，保持内核约定 sscratch=0；
中断安全：陷入时硬件已清 SIE，帧内保存的 sstatus 恒为 SIE=0，写回后
中断仍关闭，直到 sret 才从 SPIE 原子恢复，恢复序列中不存在可被打断的
窗口；forkrets 能以传入 trapframe 为栈经 __trapret 完成新进程首次返回。

Failure：
trap 类型判断与兜底全部由 trap.c 负责，trapentry.S 不做任何 cause 分支；
任何路径不得在 SIE 打开的状态下修改 trapframe 或 CSR。
```

### 结果

已回填到标记位置，与 Lab5 分支实现一致。U/S 往返与 `priority` 回归待 `proc.c`、`switch.S` 集成后进行。

---

## P08：最终集成验证与报告整理

**负责人：**全员（刘国全汇总）

**使用目的：**待补充。

### Prompt

待补充。

### 结果

待补充。
