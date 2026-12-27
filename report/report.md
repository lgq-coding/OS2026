# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
|------|------|
| **实验名称** | Lab7：同步互斥 |
| **小组成员** | 2411822-刘国全、2411350-刘爽、2413423-王乐妍 |
| **完成日期** | 2026-11-17 |

### 小组分工

| 成员 | 负责的练习/模块 |
|------|----------------|
| 刘国全 | 待补充 |
| 刘爽 | 待补充 |
| 王乐妍 | 调度器与 Trap 依赖恢复（`schedule()`、RR/Stride 调度类、中断与异常处理、`trapentry.S`）；Challenge 1 死锁与重入探测（`deadlock.c/.h` 与同步路径插桩）；死锁与唤醒关系分析；集成测试、`sleep`/`sleepkill` 回归与测试记录 |

---

## 一、实验目的

（待补充）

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

### 3.1 本章逻辑主线

（待补充）

### 3.2 功能的逐步实现

（待补充）

---

## 四、实验内容与实现

### 4.1 功能模块：信号量机制

（待补充）

### 4.2 功能模块：管程机制

（待补充）

### 4.3 功能模块：同步互斥测试

（待补充）

### 4.4 功能模块：死锁与唤醒分析

**负责人：**2413423-王乐妍

#### 功能说明

本节分析信号量等待/唤醒、等待队列、睡眠定时器与进程调度之间的关系，并结合哲学家就餐场景说明死锁的形成条件。涉及的调度与 Trap 代码（`schedule()`、RR/Stride `proc_tick`、时钟中断 `run_timer_list()`）由 P05 恢复；`sem.c`、`wait.c` 与 `add_timer/del_timer/run_timer_list` 为框架已有实现，本节在不修改其同步语义的前提下进行源码分析。

#### 机制分析

##### 1. `semaphore_t` 与 `wait_queue_t` 的分工

`semaphore_t` 包含两个核心字段：

- `value`：可用资源计数。`value > 0` 表示当前有可直接获取的资源或许可；`value <= 0` 表示资源已被占尽，后续 `down` 调用者必须等待。
- `wait_queue`：类型为 `wait_queue_t` 的链表头，组织所有因该信号量阻塞的 `wait_t` 节点。每个 `wait_t` 保存等待进程指针 `proc`、等待原因 `wait_state`（信号量等待为 `WT_KSEM`）以及唤醒时的返回标志 `wakeup_flags`。

因此，`semaphore_t` 负责表达“资源数量与互斥/计数语义”，`wait_queue_t` 负责表达“谁正在等这个资源、按什么顺序被唤醒”，二者通过 `sem->wait_queue` 关联。

##### 2. 线程 A `down()` 阻塞的完整过程

以 `sem->value == 0` 时线程 A 调用 `down(&sem)` 为例（底层走 `__down(sem, WT_KSEM)`）：

1. `local_intr_save(intr_flag)` 关中断，避免在检查 `sem->value` 与修改等待队列之间被时钟中断或 `up` 打断。
2. 由于 `sem->value <= 0`，A 不能直接减计数返回。`__down` 在栈上构造 `wait_t __wait`，调用 `wait_current_set(&(sem->wait_queue), wait, WT_KSEM)`：
   - 初始化 `wait->proc = current`（即 A）；
   - 将 A 的 `state` 改为 `PROC_SLEEPING`、`wait_state` 改为 `WT_KSEM`；
   - 将 `wait` 链入信号量的 `wait_queue` 链表尾部。
3. 恢复中断后调用 `schedule()`。`schedule()` 在关中断保护下清除 `current->need_resched`，因为当前进程状态已不是 `PROC_RUNNABLE`，不会把 A 重新入队；随后通过 `sched_class_pick_next()` 选择其他可运行进程，调用 `proc_run(next)` 完成内核上下文切换（最终由 `switch_to` 切换栈与 `current`）。
4. A 的栈和寄存器现场被保留在它自己的内核栈中，CPU 转去执行其他进程，A 进入阻塞状态。

`try_down` 则是不阻塞版本：关中断后若 `sem->value > 0` 就减 1 并返回 `true`，否则立即返回 `false`，不触碰等待队列。

##### 3. 线程 B `up()` 唤醒 A 的过程

B 调用 `up(&sem)` 进入 `__up(sem, WT_KSEM)`，同样在关中断保护下执行：

- **等待队列为空**：没有等待者，`sem->value++`，增加一个可用许可。
- **等待队列非空**：`wait_queue_first` 取出队首 `wait_t`（即 A 的等待节点）。此时**不执行 `sem->value++`**，而是调用 `wakeup_wait(..., del = 1)`，把许可直接移交给被唤醒者：
  - 将 `wait` 从等待队列中删除；
  - 设置 `wait->wakeup_flags = WT_KSEM`；
  - 调用 `wakeup_proc(A)`。

`wakeup_proc` 在关中断保护下检查 A 的状态：若 A 不是 `PROC_ZOMBIE` 且当前非 `PROC_RUNNABLE`，则把 A 的 `state` 改回 `PROC_RUNNABLE`、`wait_state` 清零，并在 A 不是当前运行进程时调用 `sched_class_enqueue(A)` 将 A 重新挂入就绪队列。

##### 4. 被唤醒的线程为什么还需要经过调度才能继续运行

`up()` 完成的是“状态与队列层面的唤醒”，并不等于“立刻占有 CPU”。原因是：

1. B 执行 `up()` 时仍处于 B 的内核执行流中，CPU 寄存器上下文、`sp`、`current` 都还是 B 的；A 上次被切换走时，续跑点保存在 A 自己的内核栈和 `context` 中，必须由调度器选中 A 后通过 `switch_to` 恢复才能继续执行。
2. 本实验采用延迟抢占：时钟中断分支只更新时间片并把 `need_resched` 置位（或 `idleproc` 被置位），不在中断处理函数内直接切换进程。真正的切换统一发生在 `schedule()`：主动阻塞/让出、退出、从内核返回用户态且 `current->need_resched != 0`（`trap()` 在返回非内核态现场前检查该标志）等安全点。
3. 因此 A 被唤醒后先进入**就绪队列**而非直接运行。只有当 RR 轮转或 Stride 按最小 `lab6_stride` 选中 A，`schedule()` 调用 `proc_run(A)` 切换到 A 的内核上下文后，A 才从 `__down` 中 `schedule()` 返回的位置继续执行。返回后 A 执行 `wait_current_del`（此时 `wait` 已被 `wakeup_wait` 删除，`wait_in_queue` 判断为假，不会重复删链表），并检查 `wait->wakeup_flags == WT_KSEM` 后正常返回 `down()` 调用者。

整体链路可概括为：

```text
A: down(sem) -> sem->value <= 0
   -> wait_current_set(SLEEPING, 挂入 sem->wait_queue) -> schedule() -> 切出 A
B: up(sem) -> 队首取出 A 的 wait_t -> wakeup_wait(del=1)
   -> wakeup_proc(A): PROC_RUNNABLE + enqueue(A)
后续调度点: schedule() -> pick_next 选中 A -> dequeue -> proc_run(A) -> switch_to
A 恢复执行: __down 返回 -> down() 返回 -> 继续临界区代码
```

##### 5. 定时器睡眠与唤醒链路

`do_sleep(time)` 与信号量阻塞不同：它不挂在信号量等待队列上，而是把栈上的 `timer_t` 通过 `add_timer` 按 `expires` 相对偏移插入有序 `timer_list`（插入时从首节点起逐段扣减 `expires`，形成差分时间链表），随后将 `current->state = PROC_SLEEPING`、`current->wait_state = WT_TIMER` 并调用 `schedule()`。进程被切出期间若时间片已耗尽或定时器链表有变动，醒来后还会调用 `del_timer(timer)` 清理尚未触发的定时器节点。

时钟中断到来时，`interrupt_handler` 的 `IRQ_S_TIMER` 分支执行：

```text
ticks++ -> clock_set_next_event() -> run_timer_list()
```

`run_timer_list()` 将队首 `timer->expires` 减 1，对所有到期（`expires == 0`）的定时器依次调用 `wakeup_proc(proc)` 唤醒睡眠进程并 `del_timer(timer)`，最后执行 `sched_class_proc_tick(current)`。定时器中断只负责“到期唤醒 + 时间片记账（置 `need_resched`）”，真正的进程切换仍延迟到后续 `schedule()` 完成。

##### 6. 死锁与上述机制的关系

死锁不是“正在等待”的同义词：A 在 `sem` 上阻塞只是进入了 `PROC_SLEEPING` 状态，只要未来有线程执行 `up(sem)` 或定时器到期唤醒，它就能重新变为 `PROC_RUNNABLE` 并被调度。只有当一组进程互相持有对方需要的资源、形成不可自行打破的循环等待时，等待队列中的这些进程才永远不会被唤醒，表现为死锁。

结合本实验代码，可以区分两类容易混淆的现象：

1. **哲学家资源循环等待**：若每个哲学家各拿一把叉子并等待另一把，或锁与资源获取顺序不一致，进程会分别阻塞在不同叉子/信号量的 `wait_queue` 上。每个等待者的 `wait->proc` 指向自己，而对应信号量的许可又被另一个等待进程间接持有，形成“进程 → 等待信号量 → 持有者进程 → …”的闭环。基于管程的实现通过集中判断左右邻居状态（只有左右均非 `EATING` 才让自身进入 `EATING`），避免同时持有半套资源，从而消除叉子层面的循环等待。
2. **管程协议错误导致的“伪死锁/永久阻塞”**：在 Hoare 管程中，`cond_signal` 唤醒条件变量等待者后，发送者会 `down(&mtp->next)` 阻塞并让出管程，等待接收者退出管程时“交接”回来。如果 `phi_take_forks_condvar` / `phi_put_forks_condvar` 退出时无视 `next_count` 直接 `up(&mtp->mutex)`，新进入管程的线程会从 `mutex` 上被放行，而睡在 `next`（初值 0）上的 `cond_signal` 发送者可能再也无人 `up(next)`。表象是测试卡住，根因却是管程离开协议不完整，而非 `down/up` 或调度器本身出错。本实验通过在两条退出路径统一按 `next_count > 0` 决定 `up(&next)` 还是 `up(&mutex)` 修复了该问题（详见 4.5 与 6.2）。

#### Spec

```text
Pre-Condition:
  sem 已通过 sem_init 初始化；信号量与管程操作在中断保护下维护状态；
  调度器已初始化，schedule() 只在安全的内核调度点调用。

Post-Condition:
  down 资源不足时：当前进程置 PROC_SLEEPING 并挂入 sem->wait_queue，
    调用 schedule() 让出 CPU，且不会以 RUNNABLE 身份重复入队。
  up 时：队列为空则 value++；非空则将许可移交队首等待者，将其改为
    PROC_RUNNABLE 并入就绪队列，不额外累加 value。
  被唤醒进程只有在后续 schedule() 选中并执行 proc_run 后才会继续运行。
  时钟中断只执行 ticks++、clock_set_next_event、run_timer_list，
    不在中断分支内直接执行 schedule()。

Failure:
  退出管程时不按 next_count 交接 next 信号量，会导致 next 上等待者永久阻塞；
  在时钟中断中直接切换进程或未开启时钟下一次事件，会破坏调度与睡眠唤醒；
  在 -DDEBUG_GRADE 下调用 print_ticks() 会触发 panic("End of Test.")。
```

#### 使用的 Prompt

本节未单独编造新的提示词：调度与定时器中断代码的恢复使用了 `report/prompt.md` 中的 **P05**（其中 `[SPECIFICATION]` 明确约束了 `IRQ_S_TIMER` 只执行 `ticks++`、`clock_set_next_event()`、`run_timer_list()`，`schedule()` 在关中断保护下完成入队/选取/切换），信号量、等待队列与管程交接关系则直接结合 `sem.c`、`wait.c`、`monitor.c` 和框架源码分析得出。

#### 验证状态

- **已完成源码链路核对**：`sem.c` 的 `__down/__up`、`wait.c` 的 `wait_current_set/wakeup_wait`、`sched.c` 的 `wakeup_proc/schedule/run_timer_list`、`proc.c` 的 `do_sleep` 以及 `trap.c` 的 `IRQ_S_TIMER` 分支相互衔接一致。
- **实测通过**：`sleep` 程序连续 10 次睡眠后输出 `sleep pass.` 与 `use 10000 msecs.`；`sleepkill` 输出 `sleepkill pass.`，验证 `PROC_SLEEPING`、定时器唤醒/终止唤醒与 `schedule()` 重新入队链路正常。
- **实测通过**：管程版哲学家在修复退出交接后完成全部迭代并正常 `quit`，`make grade` 得 `100/100`，说明正常等待与唤醒未形成永久死锁。

#### 问题与修复

- **问题：P05 迁移后首次 `make grade` 得 50/100（Test 2 卡死超时）** → `phi_*_condvar` 离开管程统一执行 `up(&mutex)`，未按 Hoare 管程协议在 `next_count > 0` 时执行 `up(&next)`，导致 `cond_signal` 中睡在 `next` 上的发送者永久阻塞（`test_lab7.c` 自行处理了 `next_count` 分支所以 Test 1 能过）。修复：`phi_take/put_forks_condvar` 离开管程改为按 `next_count` 优先交接 `next`，体现了 `monitor.c` 与 `phi_*` 跨文件协议一致性检查的必要性。

---

### 4.5 功能模块：Challenge 1 死锁与重入探测

**负责人：**2413423-王乐妍

#### 功能说明

本模块在尽量不改变信号量、管程和调度原有语义的前提下，动态观察内核中的资源持有与等待关系，探测以下三类异常：

1. **循环等待（死锁必要条件在资源等待图中的具体体现）**：存在一组进程，每个进程都在等待某个被环中下一进程持有的互斥资源，形成进程闭环。
2. **重复进入/重入（reentry）**：同一进程已经持有某互斥信号量（或已逻辑占有某管程），在未释放的情况下再次申请同一信号量，或重复调用管程进入接口。
3. **多进程同时进入临界区（multi-enter）**：某管程已有逻辑持有者时，另一进程未遵守互斥加锁约定而进入该管程。

核心文件为新建的 `kern/sync/deadlock.h`、`kern/sync/deadlock.c`，并在 `sem.c`、`monitor.c`、`check_sync.c` 和 `proc.c`（启动调用点）做最小插桩。Makefile 的 `listf` 源文件收集机制会自动把 `kern/sync/` 下新增的 `.c` 文件纳入编译，无需修改 Makefile。

#### 核心实现

##### 1. 数据结构与容量边界

模块内部全部状态定义为文件内 `static` 数组，不新增公开数据结构字段，不改动 `sem.h`、`monitor.h` 中的结构体定义：

| 数据结构 | 容量宏（上限） | 记录内容 | 作用 |
|----------|--------------|----------|------|
| `struct dl_sem_record dl_sems[]` | `DL_MAX_SEMS = 128` | `sem` 地址、`owner`（持有者进程）、`is_lock`（是否按互斥锁处理）、`active` | 将信号量地址映射到逻辑持有者 |
| `struct dl_wait_edge dl_waits[]` | `DL_MAX_WAITS = 64` | `proc`、`sem`、是否已上报 `reported`、`active` | 记录“进程 → 正在等待的信号量”等待边 |
| `struct dl_monitor_record dl_monitors[]` | `DL_MAX_MONITORS = 32` | `monitor` 地址、`owner`（逻辑占有者）、`active` | 记录管程的逻辑临界区占有者 |

设计上的几个关键点：

- **只对互斥型信号量建立“持有者 → 等待者”的拥有关系**：`deadlock_on_sem_init` 在 `value == 1` 时将 `is_lock` 置为 `true`；`value` 大于 1 的计数信号量或值为 0 的通知信号量只参与一般记录，不把 `owner` 当作独占锁所有者，避免把正常计数/通知语义误判成锁等待环。
- **重复初始化清理旧状态**：`sem_init` 会调用 `deadlock_on_sem_init`，除登记或更新 `is_lock`、清空 `owner` 外，还会清除该 `sem` 地址对应的旧等待边，防止内核栈上的临时信号量复用同一地址时残留历史记录。
- **并发保护**：所有公开 hook 都使用 `local_intr_save` / `local_intr_restore` 包裹临界段。由于原 `__down`/`__up` 外层已经关中断，hook 内再次保存/恢复保存的是“已关中断”标志，恢复时仍保持关中断，不会提前打开中断，也不会改变 `down/up` 的执行语义。
- **诊断防重入与去重**：全局标志 `dl_in_report` 在打印诊断信息期间置 `true`，阻止 `cprintf` 等路径若间接触发同步操作时递归进入检测器；每条等待边带 `reported` 标志，已上报的同一闭环不会在每个扫描周期反复刷屏（`up` 释放或重新阻塞时重置该状态）。

##### 2. 等待图构建与环检测算法

等待图是隐式存储的，不需要额外建邻接表。对进程 `p` 求“下一跳持有者”的函数 `dl_next_holder_locked(p)` 执行：

```text
在 dl_waits 中找到 p 的有效等待边 -> 得到 p 正在等待的 sem
在 dl_sems 中找到该 sem 的记录 -> 若 is_lock 且 owner != NULL，返回 owner
否则返回 NULL
```

`dl_find_cycle_locked(start)` 从 `start` 出发沿上述关系逐跳追踪，最多走 `DL_MAX_WAITS` 步（防止异常链表造成死循环）；若在途中再次回到 `start` 则判定存在包含 `start` 的环。`dl_scan_cycles_locked` 遍历所有未 `reported` 的等待边起点调用该检测。

一旦确认有环，`dl_report_cycle_locked` 打印完整环路径，例如：

```text
[deadlock] cycle detected: pid 12(unnamed) -> sem 0xfffffffffc02ddde0 -> pid 13(unnamed) -> sem 0xfffffffffc02dddc8 -> pid 12(unnamed)
```

这条输出直接给出“哪个进程在等哪个信号量、信号量当前归谁持有、最终回到起点”，便于从日志还原死锁环路。扫描时机放在 `deadlock_on_sem_down`（新增阻塞等待边且非重入分支）、`deadlock_on_sem_up`（移除已唤醒等待边或清理无人等待信号量的等待边后）以及 `deadlock_check_and_report()` 中。

##### 3. 重入与多进程进入临界区的判定

- **信号量重入**：`deadlock_on_sem_down` 中，若 `sem->value <= 0`（本次 `down` 本来就会阻塞），且记录中 `sr->is_lock` 为真并且 `sr->owner == proc`，说明该进程已经在持有这把锁的情况下再次申请，输出 `[deadlock] reentry detected: ... already owns sem ...`。标记该等待边 `reported = true` 后不再对该点重复扫环，后续由测试或真实释放路径处理。
- **管程重入**：`deadlock_on_monitor_enter` 发现 `mr->owner == proc` 时输出 `already owns monitor`；发现 `mr->owner != NULL` 且不是当前进程时，输出 `multi-enter detected`，打印原持有者与闯入者的 `pid`、名称和管程地址。`deadlock_on_monitor_enter` 在首次进入正常管程时还会通过 `dl_set_mutex_owner_locked` 同步底层 `monitor->mutex` 信号量的持有者记录。

##### 4. 管程 Hoare 交接下的“逻辑占有”一致性处理

这是插桩中最容易产生误报的地方。在本实验的 Hoare 管程里，`monitor->mutex` 并不是在每次重新获得管程控制权时都经过一次普通 `down(mutex)`：

- `cond_wait` 释放管程时走的是 `up(next)` 或 `up(mutex)`，阻塞在 `cv->sem` 上；被 `cond_signal` 唤醒后，它直接从 `cv->sem` 返回并重新独占管程，**不会再次调用 `down(mutex)`**。
- `cond_signal` 发送者 `down(&next)` 让出管程后，若接收者退出管程时执行 `up(next)`，发送者从 `down(next)` 返回即重新占有管程。

如果检测器只监听 `mutex` 的 `down/up`，`cond_wait` 返回后的进程逻辑上已经独占管程，但 `dl_monitors.owner` 仍为空或属于别人，后续同进程或他人操作会被误判为重入/multi-enter。为此在 `monitor.c` 和 `deadlock.c` 中补充了两个内部协调接口：

- 在 `cond_wait` 释放管程锁之前调用 `deadlock_on_monitor_exit(current, mtp)`，清空逻辑 `owner` 并同步清空 `mutex` 信号量的 `sr->owner`；被唤醒、`cv->count--` 之后调用 `deadlock_on_monitor_reenter(current, mtp)`，直接将逻辑占有者和 `mutex` 持有者登记为当前进程。
- 在 `cond_signal` 从 `down(&next)` 返回后同样调用 `deadlock_on_monitor_reenter`。
- `phi_take_forks_condvar` / `phi_put_forks_condvar` 在正常 `down(&mtp->mutex)` 之后调用 `deadlock_on_monitor_enter`，在离开管程（无论 `up(next)` 还是 `up(mutex)`）之前调用 `deadlock_on_monitor_exit`。

对于 `cond_wait` 返回后重新获得管程的逻辑占有，它本身已经持有管程互斥语义上的访问权，不应被视为违规重入；而自测试中对“同一进程连续两次调用 `deadlock_on_monitor_enter`”的显式测试仍会命中 `mr->owner == proc` 分支，准确区分了正常唤醒交还和异常重入。

##### 5. 插桩点与启动接入汇总

| 文件 | 位置 | 接入的 hook | 是否改变原逻辑 |
|------|------|-------------|----------------|
| `sem.c` | `sem_init` | `deadlock_on_sem_init` | 否，仅登记锁属性与清理旧记录 |
| `sem.c` | `__down` 判断 `value > 0` 之前 | `deadlock_on_sem_down` | 否，只观察本次将立即获得还是阻塞 |
| `sem.c` | `__up` 检查 `wait_queue_first` 之前 | `deadlock_on_sem_up` | 否，原 `up` 的许可移交与 `value++` 不变 |
| `monitor.c` | `cond_wait` 释放锁前后、`cond_signal` 从 `next` 唤醒后 | `monitor_exit` / `monitor_reenter` / `check_and_report` | 否，只同步检测器的逻辑占有记录 |
| `check_sync.c` | 管程版 take/put 进出管程处 | `monitor_enter` / `monitor_exit` | 否（离开时的 Hoare 交接修复属于同步正确性修复） |
| `proc.c` | `init_main` 中 `clock_init`、`intr_enable` 与调度器均就绪后 | `deadlock_init()` → `check_sync()` → `deadlock_test()` | 测试入口顺序安排，不改 `down/up` |

`check_sync()` 必须在时钟中断、定时器、调度器初始化完成且中断开启后执行，因此将 `deadlock_init()` 与 `deadlock_test()` 都放在 `init_main()` 的 `check_sync()` 前后：`check_sync()` 在正常启动时执行管程版哲学家测试（`make grade` 时注入的测试也插在 `check_sync` 入口），先验证正常同步负载下计数器保持 0（无误报），随后 `deadlock_test()` 再主动构造异常场景。相比把自测放进 `proc_init()` 或时钟中断里，这个位置既不会干扰启动早期的调度初始化，也能复用真实的管程和进程环境。

##### 6. 诊断状态与交互式 monitor 的选择

题目要求发现异常时“进入 monitor 状态并打印探测信息”。本实现采用 `dl_in_report` 诊断状态保护 + `cprintf` 结构化诊断输出的方式进入内部诊断流程，而**没有**直接调用交互式 `kmonitor(NULL)`。原因是 `kmonitor` 会进入阻塞读取串口的命令循环，一旦在 `make grade` 或自动启动流程中被触发，QEMU 就会停在交互提示符等待键盘输入，导致后续评分测试和恢复流程无法继续。当前方案满足打印进程、资源地址和环路关系的诊断要求，同时保证了可复现的非交互自测与测试后系统继续运行。

##### 7. 自测用例设计（`deadlock_test()`）

自测共包含四组场景，使用真实的内核线程和真实的 `down`/`up`/管程原语：

1. **正常并发基线（normal case）**：在 `deadlock_init` 之后、`deadlock_test` 之前已经跑过正常管程版哲学家（在 `make grade` 下则是注入的条件变量与哲学家测试）。检查 `dl_stat_cycles == 0 && dl_stat_reentries == 0 && dl_stat_multi_enter == 0`，验证正常同步负载没有误报，通过输出 `[Challenge1] normal case: PASS`。
2. **循环等待（deadlock case）**：创建两个内核线程 `dl_deadlock_thread`。线程 0 先 `down(&dl_test_a)`，线程 1 先 `down(&dl_test_b)`，各自通过 `dl_test_started[]` 通知主线程“已拿到第一把锁”。主线程收到双方就绪后各 `up` 一次 `dl_test_go` 放行两个线程：线程 0 再 `down(&dl_test_b)`，线程 1 再 `down(&dl_test_a)`，必然互相等待。主线程用 `do_sleep(2)` 轮询等待活跃等待边达到 2 条（上限 200 次，避免无限等），调用 `deadlock_check_and_report()` 输出环路径，再检查 `dl_stat_cycles` 增量。**自测收尾（rescue）**：主线程主动 `up(&dl_test_a)` 和 `up(&dl_test_b)`，把两个卡死的测试线程唤醒，让它们释放锁并 `up(&dl_test_done)`，最后 `do_wait(p1/p2)` 回收，保证自测不会把内核永远卡死。成功时输出 `[Challenge1] deadlock case: DETECTED`。
3. **重入（reentry case）**：分两种真实路径验证：
   - 信号量重入：创建真实线程 `dl_reentry_thread` 对已持有的 `dl_test_reentry_lock` 连续执行两次 `down`。第二次在 `__down` 入口被 hook 捕获（打印 `pid 14(unnamed) already owns sem ...`），随后线程真实阻塞在第二次 `down` 上；主线程最多 `do_sleep(1)` 轮询等待计数增加，再 `up(&dl_test_reentry_lock)` 救援唤醒它，让它释放锁、回收并退出。
   - 管程重入：初始化真实管程 `dl_test_monitor`，当前进程（`init`，pid 1）连续两次调用 `deadlock_on_monitor_enter` 后再 `exit` 一次，触发 `mr->owner == proc` 分支。
   两者都检测到才输出 `[Challenge1] reentry case: DETECTED`。
4. **多进程进入临界区（multi-enter case）**：线程 `dl_holder_thread` 持有 `dl_test_monitor.mutex` 并调用 `deadlock_on_monitor_enter` 后，通过 `dl_multi_in_section` 通知主线程，自己阻塞在 `dl_multi_release` 上停留在临界区内。主线程再创建“闯入者”线程 `dl_intruder_thread`，不执行 `down(mutex)` 直接调用 `deadlock_on_monitor_enter(current, &dl_test_monitor)`，触发 `mr->owner` 为他人而判定的 multi-enter 分支。主线程随后释放 `dl_multi_release` 让持有者正常退出管程并回收两个线程，`monitor_free` 释放条件变量数组，输出 `[Challenge1] multi-enter case: DETECTED`。

所有子项均为真时最终输出 `[Challenge1] PASS`，随后正常启动流程继续创建用户进程运行 `hello`（截图中可见后续 `hello pass.`），验证异常注入和救援后内核调度、同步与用户态执行未受破坏。

#### Spec

```text
Pre-Condition:
  deadlock_init() 在调度器、时钟与中断可用之后、测试负载之前调用；
  hook 参数 proc、sem、monitor 非空（空指针安全忽略）；
  sem_init 传入 value == 1 表示互斥锁，其他初值不作为独占锁跟踪 owner。

Post-Condition:
  正常同步负载运行后，若未发生循环等待/重入/闯入，则
  dl_stat_cycles、dl_stat_reentries、dl_stat_multi_enter 均保持 0。
  当进程因 sem->value <= 0 阻塞且该互斥锁持有者已包含该进程时，
  在阻塞前打印 reentry 信息并累加计数；原 down 随后仍按原逻辑阻塞。
  当等待图中存在 p0 -> sem0 -> p1 -> sem1 -> ... -> p0 闭环时，
  打印完整环路并累加 dl_stat_cycles，每个未重置的等待边只上报一次。
  monitor_enter 遇到 owner == proc 报 reentry，owner 为其他非空进程
  报 multi-enter；cond_wait 睡眠与唤醒、cond_signal 经 next 交接均
  正确同步逻辑 owner，不产生误报。
  自测结束后，通过 up 救援和 do_wait 回收使所有测试线程退出，
  内核可继续正常运行用户程序。

Failure:
  hook 不得改变原 down/up 的 value、等待队列或唤醒结果，不得替代加解锁；
  诊断打印路径必须受 dl_in_report 保护，不得无限递归进入检测器；
  不得将正常的条件变量暂时释放管程误判为多进程同时进入；
  任一自测子项未触发预期计数时打印 MISS 或 FAIL，不能输出伪造的 PASS。
```

#### 使用的 Prompt

完整 Prompt 见 `report/prompt.md` **P07**。提示词中的关键约束与实际结果对照如下：

| 提示词约束 | 实现与验证结果 |
|------------|----------------|
| 新建 `deadlock.c/.h`，在 `kern/sync` 下自动参与编译；不改 `sem.h`/`monitor.h` 结构体 | 全部内部状态放在 `deadlock.c` 的静态数组中；`deadlock.h` 仅前置声明 `struct monitor`，还规避了框架 `monitor.h` 保护宏拼写不一致导致的重复包含问题 |
| 保持 `down/up/try_down`、`cond_wait/cond_signal` 原有语义，hook 只观测不替代同步操作 | 所有 hook 均只读写 `deadlock.c` 内部表并输出日志，未修改原 `__down/__up` 的计数、入队或唤醒分支；`make grade` 100/100 |
| 只使用 static 辅助函数、固定大小静态表与防重入标志，不使用会睡眠的内核内存分配接口 | 三张记录表均为编译期固定容量静态数组，仅用 `memset` 清零，未调用 `kmalloc`；诊断用 `dl_in_report` 防递归 |
| `sem_down/up` 三态维护：立即获取记持有、真实阻塞记等待边并查环、`try_down` 等非阻塞失败不留等待边、释放/唤醒移交持有者并清边 | `try_down` 不经过 `__down` 插桩点，失败自然不留边；`__down` 按 `value > 0` 区分立即获取与阻塞；`__up` 按 `wait_queue_first` 是否为空决定清 owner 或移交给 `wait->proc` |
| 自动化自测默认只进入非阻塞诊断打印状态，不卡死在 `K>` 命令行 | 自测路径固定采用 `dl_in_report` 保护下的 `cprintf` 诊断输出，不调用交互式 `kmonitor`，正常跑完自测与后续 `hello` |
| 按序输出 normal PASS、deadlock DETECTED、reentry DETECTED、multi-enter DETECTED 和最终 PASS，异常时输出 FAIL；自测线程全部可回收 | 五行结论均按序出现，总 PASS 要求正常并发、循环等待、重入（信号量与管程）和多进入四项检查全部通过；所有测试线程经 `up` 救援和 `do_wait` 回收，自测在秒级完成，无 40 秒超时风险 |
| 不改动 `tools/` 评分文件，自测在 QEMU 串口稳定复现 | 未修改 `tools/`；自测通过 `init_main` 在 `check_sync()` 之后自动运行一次，结果可稳定复现 |
| 提供 `deadlock_init`、五类事件 hook、`deadlock_check_and_report`、`deadlock_test` 接口 | 接口全部实现；另增加了内部协调用的 `deadlock_on_sem_init` 和 `deadlock_on_monitor_reenter` 解决初始化区分与 Hoare 交接同步问题 |

#### 验证状态

- **已完成代码与插桩审查**：`deadlock.c/.h` 及 `sem.c`、`monitor.c`、`check_sync.c`、`proc.c` 插桩点核对完毕，无残留 `YOUR CODE`。
- **正常负载无误报**：在管程版哲学家完整运行之后，`[Challenge1] normal case: PASS`。
- **异常场景全部命中**：
  - 循环等待：打印 pid 12 与 pid 13 经两个信号量构成的完整环路，`[Challenge1] deadlock case: DETECTED`；
  - 重入：分别捕获真实线程二次 `down`（pid 14）和 `init`（pid 1）重复进入管程，`[Challenge1] reentry case: DETECTED`；
  - 多进程进入：捕获 pid 16 在 pid 15 持有管程期间闯入，`[Challenge1] multi-enter case: DETECTED`；
  - 总结果：`[Challenge1] PASS`，随后用户进程 `hello` 输出 `hello pass.`。
- **集成评分通过**：`make grade` 输出 Condition Variable `PASS (50/50)`、Philosopher Monitor `PASS (50/50)`，`Total Score: 100/100`，证明最小插桩未破坏原同步语义。

#### 问题与修复

- **问题 1：`cond_wait` 睡眠导致正常管程被误报 multi-enter** → 初版如果只记录 `monitor_enter`/`exit` 与 `down(mutex)`，`cond_wait` 暂时释放管程后，其他哲学家正常进入管程会被当成闯入者；或者 `cond_wait` 醒来后因未经 `down(mutex)` 而没有恢复 `owner`。修复：在 `cond_wait` 释放锁前显式调用 `deadlock_on_monitor_exit`（逻辑让出管程），醒来 `cv->count--` 后调用 `deadlock_on_monitor_reenter` 恢复逻辑占有；`cond_signal` 在 `next` 上被唤醒后也调用 `reenter`，并用 `dl_set_mutex_owner_locked` 同步 `mutex` 信号量的 `owner`。
- **问题 2：初版自测用假进程直接调 hook，管程监控未接入真实路径（提示词迭代）** → 第一版把重入/多进程进入写成伪造 `proc_struct` 调 `deadlock_on_monitor_enter/exit`，而这两个接口在真实代码中未被调用，偏离分工手册「错误持有者进入真实临界区」的要求。通过追加提示词要求 hook 接入 `phi_*` 真实进出路径、`cond_wait` 释放与唤醒同步 owner、测试 3/4 改用真实线程和 `monitor_init` 管程后修复（管程退出 `next` 交接问题见 4.4）。
- **问题 3：Windows 换行符导致 WSL 评分脚本执行异常** → 仓库 `core.autocrlf` 默认开启会把 `tools/grade.sh` 转成 CRLF，导致 WSL 下 shell 解释报错。在本地仓库单独设置 `core.autocrlf=false` 并将文件统一恢复为 LF 后，`make grade` 正常执行；未对评分脚本逻辑做任何修改。

---

### 4.6 功能模块：Challenge 2 简化 RCU

（待补充）

---

## 五、测试与验证

**负责人：**2413423-王乐妍（本节记录已完成的集成测试与本人负责模块测试；其他 Challenge 测试由对应负责人补充）

### 5.1 测试环境说明

- **运行环境**：Windows 宿主机上的 WSL2 Ubuntu，RISC-V 64 交叉编译工具链 `riscv64-unknown-elf-gcc`，QEMU 模拟器（`make qemu` 通过串口 `stdio` 输出）。所有构建和评分测试均在 WSL 中执行。
- **评分机制**：`make grade`（`code/Makefile`）先清理构建产物，将整个源码树复制到临时目录 `/tmp/lab7_grade`，运行 `python3 tools/inject.py /tmp/lab7_grade` 把 `tools/test_lab7.c` 中的测试代码注入到临时副本的 `check_sync` 函数入口，随后以 `-DDEBUG_GRADE` 编译并通过 `tools/grade.sh` 在 QEMU 中执行评分。原工作区源码和 `tools/` 下的测试、评分脚本不会被修改。
- **测试入口位置**：`check_sync()` 被放在 `init_main()` 中 `clock_init()`、`intr_enable()` 与调度器初始化均完成之后调用。这样条件变量与哲学家测试运行时，时钟中断、`run_timer_list()` 和 `schedule()` 都已正常工作；同时满足 `-DDEBUG_GRADE` 下评分测试的时序要求。时钟中断 `IRQ_S_TIMER` 分支没有调用 `print_ticks()`，避免在 `-DDEBUG_GRADE` 下提前触发 `panic("End of Test.")`。
- **回归与自测运行方式**：
  - 评分测试：在 `code/` 下执行 `make grade`。
  - 睡眠回归：执行 `make build-sleep` 生成以 `user/sleep` 为启动用户程序的镜像后运行 `make qemu`；同理执行 `make build-sleepkill` 后运行 `make qemu`。（Makefile 通过通用模式规则 `build-%` 传入 `-DTEST=$*` 与对应二进制符号。）
  - Challenge 1 自测：正常构建启动内核（`make qemu`）时，`init_main` 会依次执行 `deadlock_init()`、`check_sync()`（管程版哲学家负载）和 `deadlock_test()`，无需修改评分文件即可在串口日志中复现自测输出。

### 5.2 测试矩阵

| 测试项 | 运行命令/触发方式 | 验证内容 | 实测结果 |
|--------|-------------------|----------|----------|
| `make grade` 总体评分 | `cd code && make grade` | 临时副本注入测试、编译、QEMU 自动评分 | 通过，`Total Score: 100/100` |
| `[Test 1] Condition Variable` | 由 `make grade` 注入执行 | 空条件变量 `signal`、等待/唤醒、`next` 管程所有权交接等（Test 1 断言细节见 4.2） | 通过，`condition variable: PASS (50/50)` |
| `[Test 2] Philosopher Monitor` | 由 `make grade` 注入执行 | 管程版哲学家状态机、相邻不同时在吃、无死锁运行与线程退出回收 | 通过，`philosopher monitor: PASS (50/50)` |
| `sleep` 睡眠回归 | `make build-sleep && make qemu` | `do_sleep` 挂入差分定时器链表、`WT_TIMER` 睡眠、时钟中断 `run_timer_list` 到期唤醒、重新入队调度 | 通过，10 次睡眠共 `use 10000 msecs.`，输出 `sleep pass.` |
| `sleepkill` 睡眠终止回归 | `make build-sleepkill && make qemu` | 睡眠进程收到 kill 后由等待/唤醒路径退出、回收，验证睡眠与进程退出交互 | 通过，输出 `sleepkill pass.` |
| Challenge 1 正常并发 | 正常启动执行 `deadlock_test()` | 真实管程版哲学家并发运行后计数器无误报 | 通过，`[Challenge1] normal case: PASS` |
| Challenge 1 循环等待 | 两个内核线程交叉持有 `dl_test_a`/`dl_test_b` 后互等 | 等待图成环检测、完整环路地址/PID 打印、救援唤醒后线程可回收 | 通过，打印 pid 12/13 环路，`[Challenge1] deadlock case: DETECTED` |
| Challenge 1 重入 | 真实线程二次 `down` 同一互斥量；`init` 重复 `monitor_enter` | 信号量重入与管程重入分支、阻塞前捕获、主线程救援恢复 | 通过，`[Challenge1] reentry case: DETECTED` |
| Challenge 1 多进程进入 | 持有者停留在管程内，另一线程绕过 `down(mutex)` 调用 enter hook | 非空逻辑持有者与闯入者区分、PID/管程地址诊断输出 | 通过，`[Challenge1] multi-enter case: DETECTED` |
| Challenge 1 总结与系统继续运行 | 上述自测全部完成后 | 总判定、自测清理后能否继续调度并运行普通用户程序 | 通过，输出 `[Challenge1] PASS`，随后 `hello pass.` |

**关于测试末尾 `kernel panic` 输出的说明：**

`sleep`、`sleepkill` 以及 Challenge 1 所在的普通启动截图末尾，都会出现：

```text
all user-mode processes have quit.
kernel panic at kern/process/proc.c:553 (或 558):
    init check memory pass.
sbi_trap_error: hart0: trap handler failed (error -2)
...
```

这里的 `panic` 信息正文就是 `init check memory pass.`，是框架在 `init_main` 回收完所有用户进程后主动调用的停机检查结束路径，表示内存与进程检查通过并结束运行，**不是**测试失败；随后的 `sbi_trap_error ... (error -2)` 是该停机路径在 OpenSBI 关机/异常处理阶段产生的伴随输出，不影响此前已经打印出的 `sleep pass.`、`sleepkill pass.` 和 `[Challenge1] PASS` 结论。

### 5.3 测试截图

本节使用 4 张真实 QEMU 串口终端截图，均已保存至 `report/images/`。为突出结论，截图保留各测试的关键结果行，不重复粘贴完整编译日志：

| 截图文件 | 对应命令 | 关键输出内容 |
|----------|----------|--------------|
| `images/grade.png` | `make grade` | `condition variable: PASS (50/50)`、`philosopher monitor: PASS (50/50)`、`Total Score: 100/100` |
| `images/sleep.png` | `make build-sleep` 后 `make qemu` | `sleep 1`～`sleep 10 x 100 slices.`、`use 10000 msecs.`、`sleep pass.` |
| `images/sleepkill.png` | `make build-sleepkill` 后 `make qemu` | 管程版哲学家正常退出后执行 `sleepkill`，输出 `sleepkill pass.` |
| `images/challenge1.png` | 正常构建启动（`init_main` 自动执行自测） | `normal case: PASS`、cycle/reentry/multi-enter 诊断详情与三条 `DETECTED`、`[Challenge1] PASS`，以及后续 `hello pass.` |

#### `make grade` 评分结果

![make grade 100/100 结果](images/grade.png)

#### `sleep` 定时器睡眠与唤醒回归

正常启动时会先执行 `check_sync()` 的管程版哲学家负载（截图上方为其运行与退出日志），随后启动 `sleep` 用户程序完成 10 次定时器睡眠。

![sleep 运行通过](images/sleep.png)

#### `sleepkill` 睡眠终止回归

![sleepkill 运行通过](images/sleepkill.png)

#### Challenge 1 死锁与重入探测自测

![Challenge 1 自测全部通过](images/challenge1.png)

---

## 六、实验总结与收获

> 以下为 2413423-王乐妍的个人总结部分，其他成员的个人体会可在对应小节下继续补充。

### 6.1 对操作系统的理解

**王乐妍：**这次实验让我对“阻塞、唤醒、调度”三者边界有了比单看调度算法时更具体的认识。以前容易把 `up` 理解成“把对方立刻跑起来”，读完 `__up` 和 `wakeup_proc` 后才清楚：唤醒只是把 PCB 从 `PROC_SLEEPING` 改成 `PROC_RUNNABLE` 并放回就绪队列，把资源许可移交给它；它什么时候真正在 CPU 上继续执行，取决于下一次 `schedule()` 什么时候选中它。时钟中断同样如此，中断里只做时间片扣减和置 `need_resched`，真正的切换集中在 `schedule()` 的安全点完成，才避免了中断重入和运行队列状态被打乱。

另一个体会是管程的“互斥锁”不完全等同于底层 `mutex` 信号量的简单加减。Hoare 管程里，`cond_signal` 发送者睡在 `next` 上、接收者在条件变量上醒来后直接获得管程访问权，退出管程时可能 `up(next)` 而不是 `up(mutex)`。只有把所有进入、睡眠释放、唤醒返回、signal 返回的路径放在一起看，才能理解为什么漏掉一次 `next_count` 判断就会让测试永久卡住。死锁也不只发生在“五把叉子”这种经典图上，错误的协议交接同样会制造单点永久等待。

### 6.2 AI 协作开发经验

**王乐妍：**四段式 Prompt 在“跨 Lab 恢复代码”这类任务上效率很高，但前提是 `[RELY]` 里的事实必须来自当前分支源码，不能直接照搬上一个 Lab 的记忆。例如 P05 中专门写明了 Lab7 的 PCB 没有 `sched_burst`/`sched_remaining` 字段、`run_timer_list()` 内部已经调用 `sched_class_proc_tick(current)`、`-DDEBUG_GRADE` 下 `print_ticks()` 会 panic，这些约束直接挡住了最容易犯的重复记账和编译字段错误。把 `schedule()` 的 Pre/Post-Condition 拆成“当前进程是否重新入队、pick_next 是否出队、队空回退 idleproc”几条 Case，生成代码一次就对齐了框架契约。

Prompt 不能替代集成验证的地方也很明显。P05 只负责五个调度/Trap 文件，但整机跑通还依赖 `proc.c` 的 `do_sleep()` 和 `init_main()` 中 `check_sync()` 的调用时机；`make grade` 首次 Test 2 卡死也不是调度器本身的问题，而是管程版哲学家两条退出路径漏掉了按 `next_count` 交接 `next` 信号量，这个协议层 Bug 必须靠读 `next`/`mutex` 的真实等待队列关系定位。P07 虽然列清了接口，但 `cond_wait`/`cond_signal` 的 Hoare 交接如何映射到检测器的 `owner` 字段，同样是在联调出现误报后才补齐的。我的经验是：Prompt 负责把接口、边界条件和失败模式写死，生成后仍要顺着真实调用链做一遍静态推演，再用 `make grade`、`sleep` 和故障注入自测三层证据验证，不能只看编译通过。

此外，在 Windows 与 WSL 混合操作时还要留意仓库换行符配置：`core.autocrlf` 导致 `grade.sh` 变成 CRLF 的问题与 C 代码逻辑无关，却会直接阻塞评分，排查时需要把“环境/脚本执行问题”和“内核功能问题”分开定位。

### 6.3 本实验涉及的重要知识点

**王乐妍：**

| 本实验接触的知识点 | 在代码中的体现 | 理解的要点 |
|--------------------|----------------|------------|
| 信号量与等待队列 | `semaphore_t.value`、`wait_queue_t`、`__down/__up`、`wait_current_set/wakeup_wait` | `value` 管许可计数，等待队列管阻塞进程；`up` 队列非空时直接移交许可而不是 `value++` |
| 睡眠、唤醒与上下文切换 | `do_sleep`、`timer_t` 差分链表、`wakeup_proc`、`schedule()`、`switch_to` | 唤醒只改状态并入就绪队列；`schedule()` 关中断选出 next 并切换内核栈，`__down` 在醒来后从原栈返回 |
| 延迟抢占与时钟中断 | `IRQ_S_TIMER` → `run_timer_list` → `proc_tick` → `need_resched` → `trap()` 返回前检查 | 中断处理保持短小且不做进程切换，调度延迟到内核返回用户态等安全点 |
| 管程与条件变量 | `monitor_t`（`mutex/next/next_count`）、`condvar_t`（`count/sem/owner`）、`cond_wait/cond_signal` | `cond_wait` 先让出管程再睡 `cv->sem`，醒来已独占管程；离开管程需按 `next_count` 交接 Hoare 协议 |
| 死锁与资源等待图 | 哲学家互斥条件、循环等待检测 `proc -> sem -> owner` | 正常阻塞会有人来唤醒，死锁是资源依赖闭环；消除同时持有部分资源或保证图无环可避免 |
| 动态插桩与观测隔离 | `deadlock.c` 静态记录表、`local_intr_save/restore` 保护、hook 只读观测 | 检测器不能改变原同步结果，必须处理栈对象地址复用、嵌套关中断和诊断打印重入问题 |

### 6.4 本实验未覆盖的重要 OS 知识点

**王乐妍：**

1. **多核（SMP）下的同步与死锁检测**：本实验在单核 QEMU 上用 `local_intr_save` 关中断就能保护等待队列和检测器表；多核下其他 CPU 的线程仍会并发执行，需要自旋锁/排队锁保护共享结构，还会涉及跨核持锁顺序、远端唤醒 IPI 和 SMP 下的 RCU 宽限期推进。
2. **优先级反转与优先级继承**：如果低优先级线程持有互斥锁、高优先级线程阻塞等待，而中优先级计算线程抢占低优先级线程，高优先级会被间接拖延。本实验的互斥信号量和管程没有实现优先级继承（Priority Inheritance）或优先级天花板协议。
3. **更一般化的资源死锁建模与恢复**：当前检测器以二值互斥信号量（初值 1）的单一持有者和管程逻辑 owner 为主要模型，未覆盖多实例资源（`value > 1` 且部分许可被多方持有）的银行家算法式判定，也未实现自动杀死/回滚进程恢复死锁，只做了自测内的手动救援。
4. **内核交互式调试器与非交互诊断的结合**：实验要求提到进入 monitor 状态，本实现采用非阻塞打印诊断以保证自动化测试继续运行，没有深入实现 `kmonitor` 的非阻塞命令处理、断点单步与远程 GDB 联调在死锁现场中的应用。
5. **真实 Linux 的锁依赖检查（lockdep）与 RCU 完整机制**：本实验只跟踪瞬时等待边，没有像 lockdep 那样维护“锁类获取顺序”来预测潜在 AB-BA 死锁；Challenge 2 的简化 RCU 也未涉及 Linux 的多级 rcu_node 树、停滞检测与 `rcu_barrier` 等完整机制。

---

## 七、提交检查

> 当前状态为 Lab7 联调完成、报告各章节合并前的检查记录；全组最终合并后可再统一确认报告与 Prompt 完整性两项。

- [x] 本人负责代码中的 `YOUR CODE` 占位已补全，保留 `lab2`～`lab7` 注释标记并填入学号 `2413423`
- [x] 本人负责的 `schedule()`、RR/Stride 五接口、`interrupt_handler()`、`exception_handler()`、`RESTORE_ALL`、`__alltraps` 已实现
- [x] Challenge 1 `deadlock.c/.h`、同步路径最小插桩及四组自测已实现并通过（`[Challenge1] PASS`）
- [x] 管程版哲学家退出路径已按 Hoare `next_count` 协议交接，`cond_wait`/`cond_signal` 及哲学家功能通过评分测试
- [x] `make grade` 实测通过（Condition Variable 50/50 + Philosopher Monitor 50/50 = `100/100`）
- [x] `sleep` 与 `sleepkill` 回归通过，分别输出 `sleep pass.` 与 `sleepkill pass.`
- [x] 测试截图（`grade.png`、`sleep.png`、`sleepkill.png`、`challenge1.png`）已放入 `report/images/` 并在报告中引用
- [x] 本人使用的 Prompt（P05、P07）已整理进 `report/prompt.md`，原始内容与实测结果一致
- [ ] 其他成员负责的实验目的、3.1/3.2、4.1～4.3、4.6 及个人总结段落已合并（待对应成员补充后勾选）
