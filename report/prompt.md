# Lab7 Prompt 汇总

> 按四段式规范记录本实验使用的全部 Prompt 与真实结果。本文由三位成员分项整理，最后由刘国全合并。

## 一、Prompt 索引

| 编号 | 负责人 | 功能模块 | 结果 |
|------|--------|----------|------|
| P01 | 2411822-刘国全 | Lab2/Lab4/Lab5 内存依赖恢复（PMM/VMM/COW） | 完成，内核可启动并通过内存检查 |
| P02 | 2411822-刘国全 | `cond_wait()` / `cond_signal()` 条件变量 | 完成，`[Test 1] Condition Variable: PASS (50/50)` |
| P03 | 2411350-刘爽 | 管程版哲学家就餐函数 | 完成，`[Test 2] Philosopher Monitor: PASS (50/50)` |
| P04 | 2411350-刘爽 | 进程、系统调用与 `switch.S` 前序依赖恢复 | 完成，`make grade` 100/100，`sleep`/`sleepkill` 通过 |
| P05 | 2413423-王乐妍 | 调度器与 Trap 依赖恢复（`sched.c`、RR/Stride、`trap.c`、`trapentry.S`） | 已完成，整机启动并运行，`make grade` 100/100 |
| P06 | 2413423-王乐妍 / 2411822-刘国全 | 集成构建、评分、睡眠回归和报告合并 | 完成，`make grade` 100/100，`sleep`/`sleepkill`/`hello` 通过 |
| P07 | 2413423-王乐妍 | Challenge 1：死锁与重入探测模块及同步路径最小插桩 | 已完成，自测全部 PASS 且 `make grade` 保持 100/100 |
| P08 | 2411822-刘国全 | Challenge 2：简化 RCU 机制 | 完成，`[RCU] PASS`，`make grade` 100/100 |

---

## P01：Lab2/Lab4/Lab5 内存依赖恢复

**负责人：**2411822-刘国全

**使用工具与模型：**Codex（VS Code/终端 Agent），DeepSeek Flash（推理强度 high）

**使用目的：**在 Lab7 骨架中恢复启动、进程内存和 COW 所需的内存管理代码，使同步互斥实验能够真正创建内核线程、运行用户程序和进行缺页处理。

### Prompt

```text
[PROMPT]
在 lab7 骨架中恢复 Lab2/Lab4/Lab5 已验证的内存依赖：
kern/mm/default_pmm.c、pmm.c、vmm.c，以及 mmu.h 中的 PTE_COW。
恢复 First-Fit PMM 的初始化、分配、释放和合并；补齐 page_init、page_insert、
page_remove、copy_range、dup_mmap 和 do_pgfault；保留 Lab7 已有 VMA、信号量
和 timer 框架，不修改 monitor/sem/wait/sched 的接口，也不修改 tools/ 下的
评分和测试文件。直接修改实际文件并保留对应的 lab2/lab4/lab5 注释标记。

[RELY]
- struct Page、free_area_t、pmm_manager、default_pmm_manager
- get_pte、page_insert、page_remove、copy_range、unmap_range、tlb_invalidate
- struct mm_struct、struct vma_struct、mm_map、dup_mmap、do_pgfault
- PTE_V/PTE_R/PTE_W/PTE_X/PTE_U/PTE_COW、USER_ACCESS、PGSIZE
- Lab7 的 monitor/condvar 与 timer/scheduler 接口

[GUARANTEE]
- 物理页分配/释放、分裂和相邻块合并保持 nr_free 与链表一致
- page_insert/page_remove 维护引用计数、PTE 和 TLB
- copy_range/dup_mmap 建立 COW 映射，do_pgfault 在写异常时复制页面
- 不改动同步框架的接口和行为

[SPECIFICATION]
Pre-Condition:
  dtb_init/pmm_init 已提供物理内存范围；boot_pgdir 和 va_pa_offset 已建立；
  mm 和 vma 接口已定义。

Post-Condition:
  check_alloc_page/check_pgdir/check_boot_pgdir/check_vma_struct/check_vmm 通过；
  fork 产生的父子进程共享 COW 页，写时触发复制并恢复可写映射；
  `make grade` 的 Condition Variable 与 Philosopher Monitor 均能运行。

Failure:
  物理内存范围非法、页表分配失败、VMA 越界或 COW 页无有效引用时应返回错误或
  panic；不能留下错误页表项、泄漏物理页或破坏等待队列。
```

### 结果

五个目标文件已恢复并能够编译；PMM/VMM/COW 路径支撑 `make grade` 的 Condition Variable 与 Philosopher Monitor 测试，完整评分达到 `100/100`；`sleep`、`sleepkill` 和 `hello` 也正常运行。

---

## P02：条件变量 `cond_wait()` / `cond_signal()`

**负责人：**2411822-刘国全

**使用工具与模型：**Codex（VS Code/终端 Agent），DeepSeek Flash（推理强度 high）

**使用目的：**在已有管程和信号量框架上实现条件变量，使等待线程能够释放管程、进入睡眠并在被通知后重新获得管程。

### Prompt

```text
[PROMPT]
在 kern/sync/monitor.c 中实现 cond_wait(condvar_t *cvp) 和 cond_signal(condvar_t *cvp)，
保留 monitor_init/monitor_free 及既有结构体字段。严格实现 Hoare 管程语义：
cond_wait 增加 cvp->count，释放 owner->mutex（若 next_count>0 则交接 next），
在 cvp->sem 上睡眠，醒来后减少 cvp->count；cond_signal 在 count==0 时不改变状态，
在 count>0 时唤醒一个等待者并通过 next/next_count 完成所有权交接。
不能忙等待，不能修改 sem.c/wait.c 的原有同步语义，不能改动 tools/ 评分文件。

[RELY]
- monitor_t：mutex、next、next_count、cv
- condvar_t：sem、count、owner
- sem_init、down、up、schedule、wakeup_proc
- test_lab7.c 中 Condition Variable 的空信号、双 waiter 和 handoff 断言

[GUARANTEE]
- cond_signal 对空条件变量是 no-op
- cond_signal 在有 waiter 时至多唤醒一个
- cond_wait 释放管程后睡眠，返回时重新占有管程
- 维护 cv->count 与 next_count 一致性
- 不引入忙等待或丢失唤醒

[SPECIFICATION]
Pre-Condition:
  调用者已经持有 owner->mutex；monitor_init 已初始化 mutex/next/cv；
  cvp->owner 指向当前 monitor_t。

Post-Condition:
  cond_wait：cv->count++ 后释放管程，down(cv->sem)，返回后 cv->count--；
  cond_signal：count==0 无状态变化，count>0 时唤醒一个 waiter，
  通过 next/next_count 完成 Hoare 交接。

Failure:
  未持有管程不能调用；不能对空条件变量阻塞；不能让发送者/接收者永久阻塞；
  不能让 next_count 与 next 的等待队列状态不一致。
```

### 结果

`monitor.c` 已实现条件变量；`[Test 1] Condition Variable: PASS (50/50)`、`[Test 2] Philosopher Monitor: PASS (50/50)`，`make grade` 为 `100/100`。后续王乐妍在 `monitor.c`/`sem.c` 加入 Challenge 1 观测 hook，但未改变 `cond_wait/cond_signal` 的核心语义。

---

## P03：管程版哲学家就餐

**负责人：**2411350-刘爽

**使用工具与模型：**豆包（Doubao）桌面版，云端大模型，长上下文用于代码审阅和迁移比对

**使用目的：**使用条件变量和管程实现哲学家就餐，验证相邻哲学家不会同时进餐，且等待线程能在条件满足后被唤醒。

### Prompt

```text
[PROMPT]
在 kern/sync/check_sync.c 的 lab7 function2 位置实现
phi_test_condvar、phi_take_forks_condvar、phi_put_forks_condvar 三个函数，
保留信号量版哲学家和全局 state_condvar、mt、mtp。哲学家只有自己处于 HUNGRY
且左右邻居都不为 EATING 时才进入 EATING；无法进餐时必须调用 cond_wait 进入
条件变量等待，不能忙等待；phi_put 将自身置为 THINKING 后重新检查左右邻居，
并通过 cond_signal 推动可进餐的等待者。函数签名和静态定义必须与注入测试匹配。

[RELY]
- N=5、LEFT(i)、RIGHT(i)、THINKING/HUNGRY/EATING
- state_condvar[]、monitor_t mt、monitor_t *mtp
- cond_wait、cond_signal、mtp->mutex、mtp->cv[i]
- test_lab7.c 对 phi_test/phi_take/phi_put 的断言

[GUARANTEE]
- 任意时刻相邻两个哲学家不能同时处于 EATING
- HUNGRY 但条件不满足时进入 cond_wait，不忙等待
- phi_put 检查左右邻居并发出条件变量通知
- 不修改信号量版哲学家和 tools/ 下的评分文件

[SPECIFICATION]
Pre-Condition:
  monitor_init(&mt, N) 已完成；state_condvar 全部初始化为 THINKING；
  cond_wait/cond_signal 可用；测试注入在 check_sync 入口运行。

Post-Condition:
  phi_test 只在自身 HUNGRY 且左右邻居非 EATING 时将自身置为 EATING 并通知；
  phi_take 进入管程、设为 HUNGRY、条件不满足则等待，条件满足后返回 EATING；
  phi_put 设为 THINKING 并重新测试左右邻居；
  [Test 2] Philosopher Monitor: PASS (50/50)。

Failure:
  出现相邻 EATING、线程永久等待、忙等待、重复信号或线程无法回收均失败；
  不能修改评分脚本来绕过 Test 2。
```

### 结果

`check_sync.c` 实现完成；`[Test 2] Philosopher Monitor: PASS (50/50)`；`make grade` 的 Condition Variable 和 Philosopher Monitor 均为 PASS，总分 `100/100`。

---

## P04：进程、系统调用与 `switch.S` 前序依赖恢复

**负责人：**2411350-刘爽

**使用工具与模型：**豆包（Doubao）桌面版，云端大模型，长上下文用于代码审阅和迁移比对

**使用目的：**恢复 Lab4/Lab5/Lab6 的进程、系统调用和内核上下文切换代码，为 Lab7 的内核线程、睡眠、管程和哲学家测试提供运行基础。

### Prompt

```text
[PROMPT]
在 Lab7 骨架中恢复 Lab4/Lab5/Lab6 的进程生命周期、系统调用和 switch.S：
恢复 alloc_proc、kernel_thread、do_fork、copy_mm、copy_thread、proc_init、
init_main、user_main、kernel_execve、do_execve、load_icode、do_wait、do_exit、
do_yield、do_kill、cpu_idle、proc_run、lab6_set_priority 以及 do_sleep；
恢复 syscall.c 的系统调用表和 sys_* 分发；恢复 switch_to 保存/恢复
ra/sp/s0~s11。保留 Lab7 的 timer、check_sync 和 init_main 启动调用点，
不修改 sem/monitor 的接口，不修改 tools/ 评分和测试文件。

[RELY]
- struct proc_struct、struct context、struct trapframe
- kernel_thread、do_fork、do_sleep、schedule、proc_run、switch_to
- syscall.c 的 syscalls[] 与 sys_gettime/sys_sleep 等接口
- Lab7 的 timer_list、wakeup_proc 和 check_sync 调用

[GUARANTEE]
- 进程生命周期、fork/exec/wait/exit/yield/kill 和 do_sleep 可运行
- switch_to 完成内核上下文切换
- syscall 表支持 Lab7 测试需要的系统调用
- init_main 能进入 check_sync/哲学家和普通用户程序

[SPECIFICATION]
Pre-Condition:
  sched_init、proc_init、pmm/vmm 和 trap 依赖可用；current 和 idleproc 有效。

Post-Condition:
  alloc_proc 初始化完整 PCB 和调度字段；do_fork 正确复制/共享地址空间；
  do_sleep 能挂入 timer 并由时钟中断唤醒；
  switch_to 保存/恢复 callee-saved 寄存器；
  make grade、sleep、sleepkill、hello 均能运行。

Failure:
  fork/wait/exit 回滚不完整、文件/页表状态不一致、do_sleep 无法唤醒或
  switch_to 破坏栈指针均视为失败；不得通过修改评分脚本规避错误。
```

### 结果

`proc.c`、`proc.h`、`switch.S`、`syscall.c` 已恢复并合入；`make grade` 为 `100/100`；`sleep` 输出 `sleep pass.`，`sleepkill` 输出 `sleepkill pass.`，`hello` 输出 `hello pass.`。

---

## P05：调度器与 Trap 依赖恢复

**负责人：**2413423-王乐妍

**使用工具与模型：**Claude Code，DeepSeek Flash（推理强度 high）

**使用目的：**从 Lab6/Lab5/Lab4/Lab3 已验证实现恢复 Lab7 启动和同步测试所需的进程调度、RR/Stride 调度类、时钟中断/系统调用/缺页异常处理与 Trap 汇编出入口，同时不破坏 Lab7 框架自带的定时器链表和延迟调度逻辑。

### Prompt

```text
[PROMPT]
**任务**：修改 kern/schedule/sched.c、default_sched.c、default_sched_stride.c 以及 kern/trap/trap.c、trapentry.S 共五个文件，恢复 Lab7 的进程调度与 Trap 依赖。
**操作要求**：必须在项目中修改实际文件，保留现有代码与注释标记，仅在标记位置补全：
- sched.c 只实现 schedule()（LAB4 标记处），不改 sched_init() 的 default_sched_class 绑定，不改框架已有的 wakeup_proc() 和 add_timer/del_timer/run_timer_list；
- default_sched.c、default_sched_stride.c 补全 RR 与 Stride 调度类，并填写 lab6/lab7 标记学号 2413423；
- trap.c 补全 interrupt_handler() 和 exception_handler()（保证 trap_dispatch 调用前可见），保留已有 trap() 等函数不变；
- trapentry.S 只填 #lab5（RESTORE_ALL）与 #lab3（__alltraps 主体）两处，不改 SAVE_ALL、__trapret、forkrets。
**输出要求**：直接进行文件操作，参考 Lab6 分支已验证的调度与 Trap 实现迁移适配，不修改其他文件和 tools/ 评分脚本。

[RELY]
- 调度框架：struct sched_class 的 init/enqueue/dequeue/pick_next/proc_tick 五接口；struct run_queue 的 run_list、proc_num、max_time_slice、lab6_run_pool；宏 MAX_TIME_SLICE；sched.c 内部的 sched_class_enqueue/dequeue/pick_next；proc_run(next)；全局变量 current、idleproc。
- 进程与斜堆：proc_struct 的 state（PROC_RUNNABLE 等）、need_resched、rq、run_link、time_slice、lab6_run_pool、lab6_stride、lab6_priority（本 Lab 无 sched_burst/sched_remaining 字段）；le2proc 宏；skew_heap_init/insert/remove（compare_f 返回 -1 表示前者为堆根）；default_sched.h 已声明 default_sched_class。
- Trap 与中断：struct trapframe 的 gpr/status/epc/tval/cause（36 个 REGBYTES 槽位，槽 2 为原 sp，槽 32/33 为 status/epc）；SSTATUS_SPP、IRQ_S_TIMER、CAUSE_USER_ECALL、三类 PAGE_FAULT 宏；clock.h 的 ticks、clock_set_next_event()；run_timer_list()（内部已含到期唤醒和 sched_class_proc_tick(current)）；syscall()、do_pgfault()、do_exit(-E_KILLED)、PF_EXITING、print_trapframe()、trap_in_kernel()。
- 特别注意：trap.c 的 print_ticks() 在 make grade 的 -DDEBUG_GRADE 下会 panic("End of Test.")，时钟中断中严禁调用；trap() 已统一处理用户返回时的 PF_EXITING 和 need_resched。

[GUARANTEE]
void schedule(void);
// default_sched_class（name 为 "RR_scheduler"）与 RR 五个 static 接口
// stride_sched_class（非 static，name 为 "stride_scheduler"）与 Stride 五个 static 接口
void interrupt_handler(struct trapframe *tf);
void exception_handler(struct trapframe *tf);
// 汇编宏 RESTORE_ALL（可含 static 风格辅助宏）与 __alltraps 标签主体
允许文件内 static 辅助函数、宏与常量，不新增公开接口。

[SPECIFICATION]
## schedule
**Pre-Condition**：调度器已初始化，current 非空。
**Post-Condition**：
  **Case 1**：current 为 PROC_RUNNABLE 且非 idleproc 时重新入队，否则不入队；清除本次 need_resched。
  **Case 2**：从就绪队列选出 next 并出队；队列为空时回退 idleproc。
  **Case 3**：next 与 current 不同则通过 proc_run 完成切换，相同则不切换。
**Requirements**：操作就绪队列与切换决策期间关中断保护，退出时恢复进入前的中断状态；pick_next 只选取不出队。

## RR 与 Stride 调度类
**Pre-Condition**：运行队列经 init 初始化；idleproc 不进入入队接口。
**Post-Condition**：
  **Case 1**（init）：就绪结构为空、proc_num 为 0、max_time_slice 为 MAX_TIME_SLICE（RR 置空 run_list，Stride 置空斜堆根）。
  **Case 2**（enqueue）：time_slice <=0 或超出 max_time_slice 时补齐上限；维护 proc->rq、队列节点与 proc_num。
  **Case 3**（dequeue）：移出队列并清空 proc->rq、递减 proc_num。
  **Case 4**（pick_next）：空队列返回 NULL；RR 返回队首，Stride 返回 lab6_stride 最小进程并使其 stride 增加 BIG_STRIDE/priority（priority<=0 按 1 处理）；均不在此出队。
  **Case 5**（proc_tick）：递减 time_slice，减至 0 时置 need_resched = 1。
**Requirements**：Stride 步长常量 BIG_STRIDE 在本文件定义为 0x7FFFFFFF；stride 比较用 (int32_t)(a->lab6_stride - b->lab6_stride) 处理无符号回绕。

## interrupt_handler 与 exception_handler
**Pre-Condition**：tf 为有效陷入现场，epc 指向被中断/异常的指令或 ecall。
**Post-Condition**：
  **Case 1**（IRQ_S_TIMER）：ticks++、clock_set_next_event()、调用 run_timer_list() 后返回（不重复做 tick 记账，不调 print_ticks）。
  **Case 2**（CAUSE_USER_ECALL）：tf->epc 加 4 后调用 syscall()。
  **Case 3**（三类缺页异常）：当前进程有地址空间且 do_pgfault 成功则原样返回重试；失败且来自用户态则置 PF_EXITING 并调用 do_exit(-E_KILLED)；内核态或未处理异常打印 trapframe。
  **Case 4**（其他中断/异常）：简要提示或打印 trapframe 后返回，不修改 epc。
**Requirements**：中断返回不提前改 epc；缺页处理失败不得无处理返回原出错指令导致死循环。

## trapentry.S（RESTORE_ALL 与 __alltraps）
**Pre-Condition**：SAVE_ALL 已将 trapframe 保存在 sp 指向的 36 槽栈帧中，且保存的槽 2 为陷入前 sp、槽 32/33 为 sstatus/sepc。
**Post-Condition**：
  **Case 1**（__alltraps）：SAVE_ALL 后以 sp 作为参数调用 trap，返回后跳 __trapret，调用前后 sp 保持为同一 trapframe 基址。
  **Case 2**（RESTORE_ALL 回 U 态，SSTATUS_SPP 为 0）：向 sscratch 发布内核栈顶地址；恢复 status、epc、通用寄存器并最后从槽 2 恢复 sp。
  **Case 3**（RESTORE_ALL 回 S 态，SSTATUS_SPP 非 0）：sscratch 置 0，其余恢复动作同 Case 2。
**Requirements**：恢复序列全程中断关闭，直到 __trapret 的 sret 才按 SPIE 原子恢复；最终用户态由后续正常用户程序运行验证 U/S 往返。

Failure:
缺页不处理直接返回、时钟分支调用 print_ticks 或漏调 clock_set_next_event、调度类 name 写错均视为不符合规格。
```

### 结果与 Bug 记录

- **生成结果**：五个指定文件均直接在标记位置补全，未改动 `sched_init()` 的 `default_sched_class`（RR）绑定，也未改动 `add_timer/del_timer/run_timer_list`、`trap()`、`SAVE_ALL`、`__trapret`。`schedule()` 用 `local_intr_save/restore` 包裹决策与切换；RR 和 Stride 的 `pick_next` 均只选取不出队，Stride 步长使用 `0x7FFFFFFF` 并以 `(int32_t)(p->lab6_stride - q->lab6_stride)` 做回绕安全比较；`IRQ_S_TIMER` 分支严格只做 `ticks++`、`clock_set_next_event()`、`run_timer_list()`。
- **一次正确性**：指定五个文件的核心逻辑生成后静态审查与编译均通过，后续测试未在这五段实现内部发现逻辑 Bug；迁移时特别处理了 `trapentry.S` 中 `RESTORE_ALL` 先读 `sstatus/sepc`、按 `SSTATUS_SPP` 设置 `sscratch`、最后才恢复 `sp` 的顺序，避免恢复通用寄存器时覆盖仍被当作栈基址的 `sp`。
- **集成补充（不属于本 Prompt 的五文件范围）**：单有五文件只能恢复调度与 Trap 框架，联调时还需要在 `proc.c` 中补上 `do_sleep()`（挂差分定时器、`PROC_SLEEPING/WT_TIMER`、调用 `schedule()`），并在 `init_main()` 确认 `clock_init`、`intr_enable` 已完成的位置调用 `check_sync()`，评分测试才会真正执行。首次 `make grade` 只通过 Test 1，Test 2 卡死，定位到管程版哲学家 `phi_take/put_condvar` 退出时未按 `next_count` 做 Hoare `next` 交接（详见报告 4.4/4.5），修复交接后得到 100/100。
- **验收证据**：`make grade` 输出 `condition variable: PASS (50/50)`、`philosopher monitor: PASS (50/50)`、`Total Score: 100/100`；`sleep` 输出 `sleep pass.`，`sleepkill` 输出 `sleepkill pass.`；用户态 `hello` 等程序正常运行，证明 U/S 双向 Trap 往返、`sret` 恢复与用户缺页/系统调用路径工作正常。截图见报告 `images/grade.png`、`images/sleep.png`、`images/sleepkill.png`。

---

## P06：Lab7 集成构建、评分和报告合并

**负责人：**2413423-王乐妍 / 2411822-刘国全

**使用工具与模型：**Claude Code（DeepSeek Flash，high）与 Codex（DeepSeek Flash，high）交叉 review

**使用目的：**把三成员的内存、进程、调度/Trap、条件变量和哲学家实现整合成可运行的 Lab7 内核，并完成评分、睡眠回归、Challenge 自测和报告合并。

### Prompt

```text
[PROMPT]
整合当前 lab7 分支的全部依赖与功能代码，确认：
1. default_pmm/pmm/vmm 和 proc/syscall/switch 已恢复；
2. sched/default_sched/trap/trapentry 可正常启动并进入用户态；
3. monitor.c 的 cond_wait/cond_signal 与 check_sync.c 的哲学家函数匹配；
4. init_main 在时钟/中断初始化之后调用 check_sync、deadlock_test、rcu_test；
运行 make grade、make qemu、make build-sleep && make qemu、
make build-sleepkill && make qemu，记录真实串口输出；不修改 tools/grade.sh、
tools/inject.py 和 tools/test_lab7.c。完成后合并 report/report.md、
report/prompt.md 和测试截图，检查所有 lab2~lab7 注释标记和学号。

[RELY]
- lab7 当前源码树及 Makefile/KSRCDIR 自动收集规则
- monitor.c、check_sync.c、sem.c、wait.c、sched.c、proc.c
- tools/grade.sh、tools/inject.py、tools/test_lab7.c（只读）
- report/report.md、report/prompt.md

[GUARANTEE]
- make grade 100/100
- sleep/sleepkill/hello 回归通过
- Challenge 1 和 Challenge 2 自测输出稳定可复现
- 不修改评分脚本和测试程序

[SPECIFICATION]
Pre-Condition:
  三人的代码都已合入 lab7；内核可编译；init_main 的调用顺序满足
  clock_init/intr_enable 已完成。

Post-Condition:
  [Test 1] Condition Variable: PASS (50/50)
  [Test 2] Philosopher Monitor: PASS (50/50)
  Total Score: 100/100
  sleep pass. / sleepkill pass. / hello pass.
  [Challenge1] PASS / [RCU] PASS
  报告中各成员章节、Prompt 和截图均已合并。

Failure:
  任何一个测试失败都应定位到对应模块，而不是修改评分脚本；
  不能伪造测试截图或把未运行的测试写成通过。
```

### 结果

- `make grade`：`Total Score: 100/100`；
- `sleep`、`sleepkill`、`hello` 均实际运行通过；
- `[Challenge1] PASS` 和 `[RCU] PASS` 均在 QEMU 串口输出；
- `report/report.md`、`report/prompt.md` 已合并，7 张真实截图（`grade.png`、`sleep.png`、`sleepkill.png`、`challenge1.png`、`condvar.png`、`philosopher.png`、`rcu.png`）已归档到 `report/images/` 并在报告 5.3 节引用。

---

## P07：Challenge 1 死锁与重入探测机制

**负责人：**2413423-王乐妍

**使用工具与模型：**Claude Code，DeepSeek Flash（推理强度 high）

**使用目的：**新建独立的死锁/重入探测模块，并在不修改原信号量与管程同步语义的前提下对 `sem.c` 等路径做最小插桩，提供可在 QEMU 串口稳定复现的正常、循环等待、重入和多进程进入临界区自测。

### Prompt

```text
[PROMPT]
**任务**：新建 kern/sync/deadlock.c 和 deadlock.h，实现简化的死锁（循环等待）与重入/多进程进入临界区探测模块，并在 sem.c 等同步路径做最小插桩与自测。
**操作要求**：必须在项目中新建和修改实际文件（kern/sync 目录已在 Makefile 源路径中，自动参与编译）。保持 down/up/try_down、cond_wait/cond_signal 原有同步语义不变，hook 只做观测记录、不代替原同步操作；不改动 sem.h/monitor.h 结构体定义和 tools/ 下评分测试文件。
**输出要求**：直接进行文件操作，用 C 实现资源关系记录与环检测，自测结果可在 QEMU 串口日志中稳定复现。

[RELY]
- sem.h / monitor.h：semaphore_t（value、wait_queue）、monitor_t（mutex、next、next_count、cv）；down/up/try_down、cond_wait/cond_signal 的现有阻塞与唤醒流程。
- 插桩点事实：__down 在 sem->value <= 0 时把 current 挂入等待队列并调 schedule() 阻塞；__up 在队列非空时通过 wakeup_wait 把许可直接移交给被唤醒进程，否则 sem->value++；cond_wait 内部先释放管程 mutex 再 down(cv->sem) 等待。
- 通用接口：current（pid、name、wait_state 字段）、local_intr_save/local_intr_restore、cprintf；kmonitor.h 的 kmonitor(struct trapframe *tf)（交互式命令循环，会阻塞读串口）。

[GUARANTEE]
void deadlock_init(void);
void deadlock_on_sem_down(struct proc_struct *proc, semaphore_t *sem);
void deadlock_on_sem_up(struct proc_struct *proc, semaphore_t *sem);
void deadlock_on_monitor_enter(struct proc_struct *proc, monitor_t *monitor);
void deadlock_on_monitor_exit(struct proc_struct *proc, monitor_t *monitor);
void deadlock_check_and_report(void);
void deadlock_test(void); // 自测入口，在正常启动流程中执行一次（放在注入测试之后）

可在 deadlock.c 内使用 static 辅助函数、固定大小静态表与防重入标志；不改动上述公开签名，不使用会睡眠的内核内存分配接口。

[SPECIFICATION]

## 等待与持有关系维护（sem_down/up 及 monitor 接口）
Pre-Condition：proc 与资源指针非空，hook 在原同步原语对应位置被调用。
Post-Condition：
Case 1（立即获取成功）：记录持有关系，不留下持续等待边；若同一非递归资源已被该 proc 持有却再次获取，或出现冲突持有者，记录重入/多进入异常。
Case 2（即将因资源不足真正阻塞）：记录「等待进程 → 资源」边并触发一次有环检测；try_down 失败等非阻塞失败不记录持续等待边。
Case 3（释放或被唤醒交接）：无等待者时清除持有者；有等待者时把许可的持有关系从唤醒者转移给被唤醒进程并清除其等待边，保证进程从等待点恢复执行时对应的持续等待边已被清理。

## 死锁与重入判定及报告（deadlock_check_and_report）
Pre-Condition：内部关系表处于一致状态（更新与查询均在关中断保护或防重入保护下完成）。
Post-Condition：
Case 1（正常阻塞与正常管程操作，如 cond_wait 释放 mutex 后等待 cv）：无环、无误报，静默返回；正常哲学家并发运行不得误报。
Case 2（检测到等待—持有关系构成环）：打印死锁/循环等待诊断（涉及线程 pid/name、资源地址、持有者 pid 与环路路径），保存已检出状态并给出 DETECTED 标记。
Case 3（检测到重入或冲突持有者）：打印异常类型与涉及线程、资源指针，保存已检出状态并给出 DETECTED 标记。
Requirements：诊断输出本身不得递归进入检测器（设 dl_in_report 重入保护）；诊断统一采用非阻塞 cprintf 打印状态，不调用交互式 kmonitor(NULL)，保证测试流程不卡死在 K> 命令行。

## deadlock_test 自测
Pre-Condition：调度、时钟中断和信号量/管程均可用；自测不遗留会卡死 init_main 回收循环（do_wait）的失控线程，也不污染后续正常程序运行。
Post-Condition：依次验证正常并发、多线程循环等待、重入（信号量二次 down 与管程重复进入）以及多进入（冲突持有者闯入管程）四类场景，在串口按序稳定输出：
[Challenge1] normal case: PASS
[Challenge1] deadlock case: DETECTED
[Challenge1] reentry case: DETECTED
[Challenge1] multi-enter case: DETECTED
[Challenge1] PASS
（中间可穿插各检测器的详细诊断行；只有上述四类检查全部符合预期才打印最后一行 PASS，否则打印 FAIL。）

Failure:
误报正常哲学家、hook 改变原信号量值或唤醒逻辑、诊断递归刷屏、自测死锁线程导致后续进程无法回收或 40 秒评分超时，均视为实现不合格。
```

### 结果与 Bug 记录

- **生成结果**：新建 `kern/sync/deadlock.h` 和 `deadlock.c`，实现了 `[GUARANTEE]` 要求的全部接口（参数类型中 `struct monitor` 与 `monitor_t` 等价，使用前置声明避免 `monitor.h` 重复包含问题）。内部用静态数组分别维护互斥信号量持有者记录、进程等待边和管程逻辑 owner；`down` 阻塞分支沿 `proc -> sem -> owner` 隐式等待图查环并打印完整环路，`up` 时同步等待边删除与持有者移交；管程进入接口区分 `reentry`（owner 为自己）和 `multi-enter`（owner 为其他进程）。
- **一次正确性与后续联调补充**：核心环检测、重入计数和自测框架生成后即可编译运行，但要做到“正常负载零误报、Hoare 管程状态一致、自测不卡死后续系统”，联调中做了三处关键完善：
  1. **区分锁与计数/通知信号量**：增加 `deadlock_on_sem_init` 记录 `value == 1` 的互斥锁属性并在 `sem_init` 时清理复用地址的旧等待边，避免把普通信号量或内核栈地址复用当成锁 owner。
  2. **管程 Hoare 交接与 `cond_wait` 的逻辑占有同步**：初版未考虑 `cond_wait` 不经 `down(mutex)` 释放/重获管程，正常并发下会出现 `owner` 陈旧导致误报 multi-enter。为此在 `deadlock.h` 增加 `deadlock_on_monitor_reenter`，在 `cond_wait` 释放管程前调用 `monitor_exit`、醒来后及 `cond_signal` 从 `next` 唤醒后调用 `monitor_reenter`，并用 `dl_set_mutex_owner_locked` 同步底层 `mutex` 信号量记录。
  3. **非阻塞诊断与自测救援**：诊断路径采用 `dl_in_report` 防重入标志配合 `cprintf` 打印环路、重入与闯入详情，自测进入非阻塞诊断打印状态而不调用交互式 `kmonitor`，不会停在 `K>` 命令行；内部状态使用固定大小静态表，不使用会睡眠的内存分配接口，`try_down` 不经 `__down` hook 因而失败时不记录持续等待边。自测中真实阻塞的二次 `down` 线程、交叉持锁线程均配套主线程 `up` 救援和 `do_wait` 回收，不遗留失控线程，自测结束后内核能继续运行 `hello`。
- **验收证据**：串口按序输出 `[Challenge1] normal case: PASS`、`[Challenge1] deadlock case: DETECTED`、`[Challenge1] reentry case: DETECTED`、`[Challenge1] multi-enter case: DETECTED` 和最终的 `[Challenge1] PASS`，各结论之间穿插完整 pid/信号量地址环路、持有者地址与闯入者 PID 等诊断行，随后用户程序正常执行并输出 `hello pass.`。整个启动与自测在秒级完成，远低于 40 秒限制；重新执行 `make grade` 得到 `Total Score: 100/100`，验证 hook 未改变原信号量值与唤醒逻辑。截图见报告 `images/challenge1.png`。

---

## P08：Challenge 2 简化 RCU 机制

**负责人：**2411822-刘国全

**使用工具与模型：**Codex（VS Code/终端 Agent），DeepSeek Flash（推理强度 high）

**使用目的：**在 ucore 单核环境中实现简化的 RCU：读侧计数、宽限期等待、延迟回调和指针发布辅助，并提供可复现自测。

### Prompt

```text
[PROMPT]
新建 kern/sync/rcu.h 和 rcu.c，实现：
rcu_init、rcu_read_lock、rcu_read_unlock、synchronize_rcu、
call_rcu(struct rcu_head *, rcu_callback_t)、rcu_barrier，
以及 rcu_dereference/rcu_assign_pointer 辅助宏。
采用单核简化模型：用 rcu_readers 统计活跃读者，在读写关键状态时用
local_intr_save/restore 保护；读者退出并使计数归零时唤醒等待宽限期的写者；
synchronize_rcu 必须在 readers>0 时睡眠并循环重查；call_rcu 只登记回调，
rcu_barrier 在宽限期结束后执行回调。新增 rcu_test，验证无读者、
活跃读者阻塞宽限期、延迟回收和指针辅助，并在 init_main 中与
deadlock_test 一起调用。不要修改 tools/ 评分文件。

[RELY]
- struct semaphore_t、sem_init、down、up
- local_intr_save/local_intr_restore、current、schedule
- kernel_thread、do_sleep、do_wait、cprintf
- init_main 现有 deadlock_init/check_sync/deadlock_test 调用位置
- 单核 ucore 无 per-CPU 运行环境

[GUARANTEE]
- rcu_read_lock/unlock 配对维护 rcu_readers
- synchronize_rcu 不在活跃读者存在时返回
- call_rcu 不提前释放对象；rcu_barrier 在宽限期后执行回调
- 回调链表的插入/摘除受中断保护
- 自测输出 [RCU] PASS，不破坏 make grade

[SPECIFICATION]
Pre-Condition:
  rcu_init 已初始化 rcu_gp_sem 和全局状态；读者/写者线程可被调度；
  call_rcu 的 head 在回调执行前有效。

Post-Condition:
  无读者时 synchronize_rcu 立即返回；
  有读者时写者睡眠，读者 unlock 后写者才返回；
  call_rcu 回调在 rcu_barrier 的宽限期结束后执行；
  rcu_test 输出 no-reader grace period、reader blocks grace period、
  deferred reclamation 和 [RCU] PASS。

Failure:
  读者永久持有读锁、读者/写者计数竞争、回调提前执行或唤醒丢失均视为失败；
  不能在读侧临界区内递归调用 synchronize_rcu 导致自等待。
```

### 结果

已在 `kern/sync/rcu.c`、`rcu.h` 中实现接口并将 `rcu_init()`、`rcu_test()` 接入 `init_main()`。QEMU 实际输出：

```text
[RCU] no-reader grace period: PASS
[RCU] reader blocks grace period: PASS
[RCU] deferred reclamation: PASS
[RCU] PASS
```

后续 `hello pass.`，并且 `make grade` 仍为 `100/100`。该实现为单核简化 RCU，不包含真实 Linux RCU 的 per-CPU 队列、异步回收和 stall detection。
