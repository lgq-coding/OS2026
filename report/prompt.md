# Lab6 Prompt 汇总

## 一、Prompt 索引

| 编号 | 负责人 | 功能模块 | 结果 |
|------|--------|----------|------|
| P01 | 刘国全 | Lab2/Lab4/Lab5 内存依赖迁移（PMM/VMM/fork 内存路径） | 完成 |
| P02 | 刘国全 | 调度框架 `sched.c` 恢复与 `schedule()` 更新 | 完成 |
| P03 | 刘国全 | RR 调度类与 `interrupt_handler` 时钟 tick | 完成 |
| P04 | 刘爽 | 完整 `proc.c` 迁移与 `alloc_proc` 调度字段 | 已完成，联调通过 |
| P05 | 刘爽 | `lab6_set_priority` 与 `SYS_lab6_set_priority` 系统调用链 | 已完成，联调通过 |
| P06 | 王乐妍 | Stride 调度类（斜堆运行队列、溢出处理） | 已完成，联调通过 |
| P07 | 王乐妍 | Lab5 Trap 入口迁移（`trapentry.S`） | 已完成，联调通过 |
| P08 | 全员 | 最终集成验证与报告整理 | 已完成，make grade 60/60；截图已归档 |
| P09 | 刘国全 | Challenge 1：FIFO/SJF/SRTF/Priority 与定量对比 | 已完成，`[Challenge1] PASS` |

---

## P01：Lab2/Lab4/Lab5 内存依赖迁移

**负责人：**2411822-刘国全

**使用目的：**恢复 Lab6 启动、用户进程运行和 Lab5 COW 所需的物理内存、页表、VMA 与 COW 代码。

### Prompt

```text
[PROMPT]
在 lab6 骨架中恢复 lab5 已验证的内存依赖：
default_pmm.c、pmm.c、vmm.c，以及 mmu.h 中的 PTE_COW 和 vmm.h 中的
do_pgfault 声明。补齐 First-Fit PMM、page_init、page_insert、page_remove、
copy_range、dup_mmap 和 do_pgfault，保留 Lab5 的 COW 行为和现有中断保护。
不修改 Lab6 调度相关接口，不修改评分脚本和测试程序。

[RELY]
- lab5 分支的 default_pmm.c / pmm.c / vmm.c
- struct Page、free_area_t、list、pmm_manager
- PTE_W/PTE_R/PTE_U/PTE_V/PTE_COW
- page_init、page_insert、page_remove、copy_range、dup_mmap、do_pgfault

[GUARANTEE]
- PMM 能建立空闲页链表并分配/回收
- page_insert/page_remove 维护引用计数和 TLB
- copy_range/dup_mmap 支持 COW
- 不允许把内核页表或非 COW 页错误复制

[SPECIFICATION]
Pre-Condition:
  DTB 已提供 128MB 物理内存；boot_pgdir 和 va_pa_offset 已建立。

Post-Condition:
  check_alloc_page/check_pgdir/check_boot_pgdir/check_vma_struct/check_vmm 通过；
  fork 后 COW 页可正确写时复制。

Failure:
  页表项、引用计数、TLB 状态不一致时必须返回错误或 panic，
  不能返回不完整映射。
```

### 结果

五个文件已从 Lab5 迁移到 Lab6，目标文件编译通过；整机启动通过全部 PMM/VMM 检查，Lab5 的 fork/COW 代码未受影响。

---

## P02：调度框架 `sched.c` 恢复与 `schedule()` 更新

**负责人：**2411822-刘国全

**使用目的：**恢复 `schedule()`，并让调度器通过 `struct sched_class` 的五个接口选择下一进程。

### Prompt

```text
[PROMPT]
恢复 lab6 的 kern/schedule/sched.c 中 schedule()，并恢复
kern/process/switch.S 的 switch_to。schedule 必须关中断，清零 need_resched，
将当前 RUNNABLE 进程重新入队，调用当前调度类的 pick_next/dequeue，队列
为空时回退 idleproc，最后通过 proc_run/switch_to 切换。

[RELY]
- struct run_queue、struct sched_class、struct proc_struct
- sched_class_enqueue/dequeue/pick_next、proc_run、switch_to
- local_intr_save/local_intr_restore、need_resched、idleproc

[GUARANTEE]
- 当前可运行进程不会丢失
- next 从队列中正确出队
- idleproc 仅作为兜底
- 调度过程关中断

[SPECIFICATION]
Pre-Condition:
  sched_init 已初始化 sched_class 和 rq；current 与 idleproc 有效。

Post-Condition:
  通过调度类选出 next；next 与 current 不同时执行 proc_run/switch_to。

Failure:
  队列为空时返回 idleproc；不能解引用空节点或在调度窗口打开中断。
```

### 结果

`sched.c` 的 `schedule()` 和 `switch.S` 的 `switch_to()` 已恢复，目标文件编译通过，调度注入测试和 `priority` 程序均通过。

---

## P03：RR 调度类与时钟 tick

**负责人：**2411822-刘国全

**使用目的：**实现 RR 调度类，并把时钟中断的 tick 交给当前调度类。

### Prompt

```text
[PROMPT]
在 kern/schedule/default_sched.c 实现 RR_init、RR_enqueue、RR_dequeue、
RR_pick_next、RR_proc_tick 和 default_sched_class；在 trap.c 的
IRQ_S_TIMER 中增加 sched_class_proc_tick(current)，保留 ticks++、
clock_set_next_event 和其他中断处理。RR 使用 run_list 链表，空队列安全。

[RELY]
- list_init/list_add_before/list_del_init/list_next/list_empty/le2proc
- MAX_TIME_SLICE、time_slice、need_resched、run_link、proc->rq
- sched_class_proc_tick、IRQ_S_TIMER、clock_set_next_event

[GUARANTEE]
- RR_enqueue 设置时间和 rq
- RR_dequeue 清空链表节点和 rq
- pick_next 空队列返回 NULL
- tick 在时间片耗尽时设置 need_resched

[SPECIFICATION]
Pre-Condition:
  rq 已初始化；入队/出队进程具有有效 run_link；时钟中断可重复触发。

Post-Condition:
  RR 测试和 priority 测试通过；时钟 tick 按当前调度类处理。

Failure:
  不能重复删除节点或让 idleproc 进入普通运行队列；
  时间片耗尽必须触发重新调度。
```

### 结果

RR 五个接口和 `default_sched_class` 已实现；`trap.c` 的 timer tick 已调用 `sched_class_proc_tick(current)`。`[Test RR Scheduler] PASS`，`make grade` 最终为 `60/60`。

---

## P04：完整 `proc.c` 迁移与 `alloc_proc` 调度字段

**负责人：**2411350-刘爽

**使用目的：**在 `kern/process/proc.c` 中把 Lab5 已验证的 18 个进程生命周期函数迁回 Lab6 骨架，并在 `alloc_proc()` 的 `//lab6 function1-1` 标记处补齐 6 个调度字段，使 PCB 在创建时即处于可被调度类接纳的确定状态。

### Prompt

```text
[PROMPT]
**任务**：修改 code/kern/process/proc.c，把 lab5 分支中已验证的完整进程
生命周期迁移到 lab6 骨架，并补齐 alloc_proc 的 Lab6 调度字段。

**背景**：lab6 分支的 proc.c 目前只有约 300 行骨架，仅保留 set_proc_name /
set_links / get_pid / find_proc / setup_kstack / setup_pgdir 等辅助函数，
进程生命周期主干全部被清空（//YOUR CODE 标记处）。

**操作要求**：必须在项目中修改实际文件，而不是仅展示代码；只在标记处补全
实现，保留现有 include 与既有辅助函数；不修改 kern/schedule/ 下的任何文件，
不修改 proc.h / sched.h 的接口签名。

**输出要求**：直接进行文件操作，以下面 [RELY]、[GUARANTEE]、
[SPECIFICATION] 的信息为准，以工程真实代码为依据。

[RELY]
// kern/process/proc.h（已存在，不得改）
struct proc_struct 字段顺序：state / pid / kstack / need_resched / parent /
  mm / pgdir / context / tf / cr3（如有）/ flags / name / list_link /
  hash_link / exit_code / wait_state / cptr / yptr / optr /
  rq / run_link / time_slice / lab6_run_pool / lab6_stride / lab6_priority
宏：le2proc、PF_EXITING、WT_CHILD、WT_INTERRUPTED、PROC_UNINIT /
  PROC_SLEEPING / PROC_RUNNABLE / PROC_ZOMBIE

// kern/schedule/sched.h（已存在）
struct sched_class：name 与 init/enqueue/dequeue/pick_next/proc_tick 五个函数指针
struct run_queue：run_list、proc_num、max_time_slice、lab6_run_pool
#define MAX_TIME_SLICE 5

// libs/skew_heap.h（已存在）
skew_heap_init / skew_heap_insert / skew_heap_remove / skew_heap_merge

// kern/mm/memlayout.h 与 pmm.h（已存在）
KSTACKSIZE、PGSIZE、boot_pgdir_pa、USERTOP、USTACKTOP

// code/tools/test_lab6.c（只读）
test_lab6_rr_scheduler 会构造 mock_proc 并检查 alloc_proc 之后的
rq / run_link / time_slice / lab6_run_pool 字段可用性

// Lab5 实现可作迁移来源，但不得照搬与本分支不一致的符号名

[GUARANTEE]
迁移必须包含这 18 个函数：
alloc_proc、kernel_thread、do_fork、copy_mm、copy_thread、proc_init、
init_main、user_main、kernel_execve、do_execve、load_icode、do_wait、
do_exit、do_yield、do_kill、cpu_idle、proc_run、lab6_set_priority。
alloc_proc 中必须补齐：
proc->rq = NULL; list_init(&proc->run_link); proc->time_slice = 0;
skew_heap_init(&proc->lab6_run_pool); proc->lab6_stride = 0;
proc->lab6_priority = 1;
不得删除 Lab5 的 exit_code / wait_state / cptr / yptr / optr 初始化；
不得在 alloc_proc 内把进程加入运行队列（入队统一由 wakeup_proc 负责）；
普通 fork 与 CLONE_VM 两条路径必须分开处理；
不实现 RR / Stride 调度类（属其他成员文件）；
不修改评分脚本、测试程序与评分正则。

[SPECIFICATION]
Pre-Condition：
1. sched_init() 已完成，全局 rq 与 sched_class 就绪；
2. proc_init 已创建 idleproc（mm == NULL、tf == NULL 属合法状态）；
3. 调用者 current 为有效 PCB，clone_flags 仅 0 或 CLONE_VM。

Post-Condition：
1. 18 个函数全部定义，签名与 proc.h 声明一致，YOUR CODE 全部替换为学号；
2. alloc_proc 成功时 6 个调度字段均为确定值且进程未入队，state 为
   PROC_UNINIT；
3. do_fork 成功时子进程为 PROC_RUNNABLE 且已在 rq 中，首次调度后从
   do_fork 返回 0；
4. do_execve 成功后 current->mm 更新且 satp 已切换（lsatp + sfence.vma）；
5. do_exit 后进程为 PROC_ZOMBIE，PCB 保留待回收，父进程被唤醒。

Failure：
1. kmalloc 失败：alloc_proc 返回 NULL，do_fork 返回 -E_NO_MEM；
2. setup_kstack / copy_mm 失败：逐级回滚，不泄漏 kstack / PCB；
3. nr_process >= MAX_PROCESS：返回 -E_NO_FREE_PROC；
4. 用户态非法地址：sys_exec 的 user_mem_check 返回 -E_INVAL，不进入
   load_icode。
```

### 结果

`proc.c` 迁移为 1004 行，18 个生命周期函数齐全，`YOUR CODE` 残留 0 处并全部替换为学号 `2411350`；Lab5 的 `exit_code`/`wait_state`/`cptr`/`yptr`/`optr` 与 Lab6 的 6 个基础调度字段同在 `alloc_proc` 中初始化，Challenge 1 另初始化 `sched_burst`/`sched_remaining`。`gcc -fsyntax-only -std=gnu99 -nostdinc -D__riscv -D__riscv_xlen=64` 在完整 include 路径下 0 warning。后续实际联调得到 `make grade` 60/60、`priority` 的 `sched result: 1 2 2 3 3` 与 `matrix pass.`，详见 4.5 与 5.2。

---

## P05：`lab6_set_priority` 与 `SYS_lab6_set_priority` 系统调用链

**负责人：**2411350-刘爽

**使用目的：**补齐优先级链路：内核侧 `lab6_set_priority()` 写 `current->lab6_priority`，`syscall.c` 实现 `sys_lab6_set_priority` 并在系统调用表中以 255 号注册，同时核对用户库（`ulib.c` → `syscall.c` → `unistd.h`）三处编号一致，使 Stride 的 `pass = BIG_STRIDE / priority` 真正按用户设定生效。

### Prompt

```text
[PROMPT]
**任务**：在 lab6 分支上补齐优先级链路，共三处：
1. code/kern/process/proc.c 的 void lab6_set_priority(uint32_t priority)：
   priority == 0 时按 1 处理，写入 current（不得写父进程或 idleproc）；
2. code/kern/syscall/syscall.c：
   - 实现 sys_lab6_set_priority(uint64_t arg[])，取 arg[0] 调用
     lab6_set_priority 并返回 0；
   - 系统调用表中必须有 [SYS_lab6_set_priority] = sys_lab6_set_priority；
   - 同时把 lab5 的 sys_exit/sys_fork/sys_wait/sys_exec/sys_yield/sys_kill/
     sys_getpid/sys_putc/sys_pgdir 与 syscall() 分发函数迁移回来；
   - 保留骨架中已有的 sys_gettime（ticks * 10）；
3. 核对用户库链路：user/libs/ulib.c 的 lab6_setpriority() →
   user/libs/syscall.c 的 sys_lab6_set_priority() → libs/unistd.h 的
   SYS_lab6_set_priority（编号 255）。

**要求在代码注释或回答中说明**：为什么 priority == 0 必须归一化为 1；
为什么使用指定初始化器（designated initializer）时 NUM_SYSCALLS 会变成 256。

**操作要求**：修改实际文件，不修改 proc.h / sched.h 的接口签名，不改动
他人的调度类实现。

[RELY]
// code/libs/unistd.h（已存在）
#define SYS_lab6_set_priority 255
其余系统调用号：SYS_exit / SYS_fork / SYS_wait / SYS_exec / SYS_yield /
  SYS_kill / SYS_getpid / SYS_putc = 30 / SYS_pgdir = 31

// code/kern/process/proc.h（已存在）
void lab6_set_priority(uint32_t priority);
struct proc_struct 中 lab6_priority 字段（uint32_t）

// code/user/priority.c（只读，用于确认语义）
父进程先将自身优先级设为 6，然后 fork 出 5 个子进程，每个子进程在自己的
代码中设置 1..5；据此可知调用只应影响 current 自身

// code/kern/schedule/default_sched_stride.c（他人模块，只读）
stride_enqueue 中 pass = BIG_STRIDE / priority，是本条链路存在的原因

// code/user/libs/ulib.c 与 user/libs/syscall.c（已存在）
lab6_setpriority(int priority) → syscall(SYS_lab6_set_priority, priority)
实际函数名与参数个数以源码为准

[GUARANTEE]
只写 current 的 lab6_priority，其他 PCB（父进程、兄弟进程、idleproc）不受影响；
priority == 0 归一化为 1，绝不出现除零或超大 pass 导致进程饿死；
系统调用表项缺失或编号非法时 syscall() 返回 -E_INVAL，不会跳空指针；
不修改 proc.h / sched.h 的接口签名，不改动他人的调度类实现；
不修改评分脚本、测试程序与评分正则。

[SPECIFICATION]
Pre-Condition：
1. current 不为 NULL 且不是 idleproc（pid = 0 不会被用户态调用）；
2. syscalls[] 长度覆盖 255（指定初始化器保证数组长度为 256）；
3. 用户态通过 ecall 传入 a0 = 255、a1 = priority（取值 0 ~ UINT32_MAX）。

Post-Condition：
1. current->lab6_priority == (priority == 0 ? 1 : priority)；
2. 其他进程的 lab6_priority 不变；
3. 下一次 stride_enqueue / pick_next 使用新的 pass，CPU 时间占比随之变化，
   priority.c 的 sched result 接近 1:2:3:4:5；
4. 函数返回 0，用户态 lab6_setpriority() 正常返回。

Failure：
1. priority == 0：归一化为 1，不产生除零；
2. 系统调用号非法或槽位为 NULL：syscall() 返回 -E_INVAL，不修改任何
   PCB 字段；
3. current == NULL（内核初始化早期）：不在用户态可达路径上，由 trap
   前置条件保证。
```

### 结果

`syscall.c` 为 130 行，系统调用表 11 项且 `[SYS_lab6_set_priority] = sys_lab6_set_priority` 已就位，`sys_gettime` 保留；`gcc -fsyntax-only` 0 warning。用户库链路三处编号一致：`user/libs/ulib.c: lab6_setpriority()` → `user/libs/syscall.c: syscall(SYS_lab6_set_priority, …)` → `libs/unistd.h: 255`。`lab6_set_priority()` 只写 `current`，`0` 归一化为 `1`，子进程不继承父进程优先级（由 `alloc_proc` 统一初始化为 1，须各自调用一次），与 `user/priority.c` 的用法一致。运行期验证已通过：`priority` 输出 `set priority to 1..5`，`sched result: 1 2 2 3 3`；`matrix` 输出 `matrix pass.`。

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

已实现 `stride_sched_class`（`stride_scheduler`）及比较函数与五个接口：斜堆运行队列、`pass = BIG_STRIDE / priority`（优先级 0 按 1）、`int32_t` 差值回绕比较、时间片补齐，`pick_next` 只选取不删除，出队由框架完成。注入测试 `test_lab6_stride_scheduler()` 通过；`make grade` 得到 60/60，`priority` 实测输出 `sched result: 1 2 2 3 3`。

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

**使用目的：**把前序实验依赖、RR/Stride 调度类、进程生命周期、Trap 入口和报告组合成可运行的 Lab6 提交。

### Prompt

```text
[PROMPT]
整合当前 lab6 分支：恢复 switch_to，检查 alloc_proc 调度字段，实现
RR/Stride 调度类，确保 sched_init 使用 stride_sched_class，保留
sched_class_proc_tick，运行 make、make grade、priority 和 matrix，
并独立运行 forktest、exit、waitkill、yield 做生命周期回归；
根据真实结果更新报告、Prompt 和提交检查项。不得修改评分脚本或测试逻辑。

[RELY]
- lab6 全仓库当前状态
- user/priority.c、user/matrix.c
- tools/test_lab6.c、tools/inject.py
- report/report.md、report/prompt.md

[GUARANTEE]
- make grade 通过
- RR/Stride 注入测试通过
- priority 输出体现不同优先级
- forktest/exit/waitkill/yield 生命周期回归通过
- 报告结论与真实运行结果一致

[SPECIFICATION]
Pre-Condition:
  前序依赖和三个调度模块均已合入。

Post-Condition:
  make grade 汇总输出 RR Scheduler: OK、Stride Scheduler: OK 和
  Total Score: 60/60；
  priority 输出 set priority 与 sched result；
  forktest/exit/waitkill/yield 均实际运行通过；
  report 和 prompt 无待填写占位。

Failure:
  保留失败日志和未完成项，不能修改评测逻辑或伪造截图。
```

### 结果

已实际执行 `make grade`，QEMU 注入测试输出 `[Test RR Scheduler] PASS` 和 `[Test Stride Scheduler] PASS`，终端汇总为：

```text
RR Scheduler: OK
Stride Scheduler: OK
Total Score: 60/60
```

`priority` 实跑输出 `sched result: 1 2 2 3 3`，`matrix` 实跑输出 `matrix pass.`，满足优先级调度和多进程交替执行目标。另行运行 `forktest`、`exit`、`waitkill`、`yield`，分别输出 `forktest pass.`、`exit pass.`、`kill child1 ok.`、`yield pass.`，均在 `all user-mode processes have quit.` / `init check memory pass.` 正常结束。报告中的代码实现和 Prompt 已同步更新；真实测试截图已归档到 `report/images/`，并在报告 5.3 节引用。

---

## P09：Challenge 1 基本调度算法扩展与定量对比

**负责人：**2411822-刘国全

**使用目的：**在 Lab6 已有的调度类框架上实现 FIFO、SJF、SRTF 和 Priority 四种基本调度算法，并用同一组模拟作业定量比较平均等待时间、平均周转时间、响应时间和 makespan。

### Prompt

```text
[PROMPT]
在 Lab6 的 kern/schedule/challenge_sched.[ch] 中实现 FIFO、非抢占式 SJF、
抢占式 SJF（SRTF）和非抢占式 Priority 四个 struct sched_class 调度类；
不要改变默认 Stride 调度路径，也不要修改 grade.sh、inject.py 或测试程序。
为 SJF/SRTF 在 struct proc_struct 中增加 sched_burst 和 sched_remaining
字段，并在 alloc_proc() 中初始化。实现 challenge_sched_test()，使用同一
组到达时间和 CPU burst 的模拟作业，直接调用各调度类的五个接口，输出
首次开始顺序、avg_wait、avg_turn、avg_resp 和 makespan。

[RELY]
- kern/schedule/sched.h：struct sched_class、struct run_queue、MAX_TIME_SLICE
- kern/schedule/default_sched.h：default_sched_class、stride_sched_class
- kern/process/proc.h：struct proc_struct 和 le2proc
- libs/list.h、libs/skew_heap.h
- 现有 RR/Stride 调度类和 kern/schedule/sched.c 的调用契约

[GUARANTEE]
- FIFO 使用 run_list，按到达/入队顺序服务，非抢占
- SJF 使用按 sched_burst 排序的斜堆，非抢占
- SRTF 使用按 sched_remaining 排序的斜堆，在更短作业到达时请求重调度
- Priority 使用按 lab6_priority 降序排列的斜堆，非抢占
- 维持 proc->rq、proc_num、链表/斜堆节点的一致性
- 不破坏默认 Stride 的 make grade 结果

[SPECIFICATION]
Pre-Condition:
  proc.sched_burst > 0；sched_remaining 初始为 burst；
  各调度类调用 init 后运行队列为空；进程 pid 唯一。

Post-Condition:
  所有作业均完成，输出 [Challenge1] PASS；
  FIFO/SJF/SRTF/Priority 与 RR/Stride 都能输出完整的定量指标；
  avg_wait = completion - arrival - burst，
  avg_turn = completion - arrival，
  avg_resp = first_start - arrival。

Failure:
  空队列 pick_next 返回 NULL；
  不允许从错误队列 dequeue 或造成 proc_num 与节点数量不一致；
  Challenge 1 失败时保留真实输出并修复，不能伪造指标。
```

### 结果

执行：

```bash
cd ~/OS2026/code
make clean
make 'DEFS+=-DLAB6_CHALLENGE_TEST'
make qemu
```

QEMU 输出 `[Challenge1] PASS`，实际指标为：

```text
RR:       order 101 102 103 104 | avg_wait=11.0 avg_turn=17.5 avg_resp=5.5 makespan=26
Stride:   order 101 104 103 102 | avg_wait=11.5 avg_turn=18.0 avg_resp=6.0 makespan=26
FIFO:     order 101 102 103 104 | avg_wait=8.8  avg_turn=15.3 avg_resp=8.8 makespan=26
SJF:      order 101 102 104 103 | avg_wait=7.8  avg_turn=14.3 avg_resp=7.8 makespan=26
SRTF:     order 101 102 104 103 | avg_wait=7.0  avg_turn=13.5 avg_resp=4.8 makespan=26
Priority: order 101 103 104 102 | avg_wait=10.3 avg_turn=16.8 avg_resp=10.3 makespan=26
```

另外分别以 `LAB6_CHALLENGE_FIFO`、`LAB6_CHALLENGE_SJF`、`LAB6_CHALLENGE_SRTF`、`LAB6_CHALLENGE_PRIORITY` 构建内核，均能正常启动、运行 `hello` 并退出。Challenge 1 的实现和结果已写入报告 4.8 节；Challenge 2（CFS）不计成绩，本次不实现。
