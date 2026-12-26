# 操作系统实验报告

## 实验基本信息

| 项目               | 内容                                         |
| ------------------ | -------------------------------------------- |
| **实验名称** | Lab6：进程调度                               |
| **小组成员** | 2411822-刘国全、2411350-刘爽、2413423-王乐妍 |
| **完成日期** | 2026 年 12 月 18 日                          |

### 小组分工

| 成员   | 负责的练习/模块                                                                               |
| ------ | --------------------------------------------------------------------------------------------- |
| 刘国全 | Lab2/Lab4/Lab5 内存依赖迁移（PMM/VMM）、调度框架 `sched.c`、RR 调度类、时钟 tick            |
| 刘爽   | 完整 `proc.c` 进程生命周期迁移、`alloc_proc` 调度字段、`lab6_set_priority` 与系统调用链 |
| 王乐妍 | Stride 调度类与斜堆运行队列、stride 溢出处理、Lab5 Trap 入口迁移、最终验证                    |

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

| 项目       | 内容                        |
| ---------- | --------------------------- |
| 操作系统   | WSL2 Ubuntu                 |
| 目标架构   | RISC-V 64                   |
| 交叉编译器 | `riscv64-unknown-elf-gcc` |
| 模拟器     | QEMU                        |
| 构建工具   | GNU Make、Python 3          |
| 调试工具   | GDB                         |
| 版本控制   | Git                         |

### AI 工具配置

| 成员   | AI 编程工具                 | 底层模型       | 配置                                           |
| ------ | --------------------------- | -------------- | ---------------------------------------------- |
| 刘国全 | Codex（VS Code/终端 Agent） | DeepSeek Flash | 推理强度 high                                  |
| 刘爽   | 豆包（Doubao）桌面版        | 云端大模型     | 长上下文对话，用于代码审阅、迁移比对与报告整理 |
| 王乐妍 | Claude Code                 | DeepSeek Flash | 推理强度 high                                  |

---

## 三、实验整体逻辑分析

**负责人：**2411822-刘国全

### 3.1 本章逻辑主线

Lab6 的主线是把 Lab5 的“固定调度”改造成“调度框架 + 可替换调度算法”：

```text
前序实验依赖恢复
  -> alloc_proc 初始化调度字段
  -> 时钟中断调用 sched_class_proc_tick
  -> 调度类框架 sched_init / wakeup_proc / schedule
  -> 先实现 RR 验证基本时间片轮转
  -> 再接入 Stride 和优先级
  -> priority / matrix / make grade 验证
```

### 3.2 功能的逐步实现

1. **恢复 Lab2/Lab4/Lab5 依赖**：补齐 PMM、VMA、COW、进程生命周期和 U/S Trap 入口，使 Lab6 能正常启动用户程序。
2. **更新 PCB 与时钟中断**：`alloc_proc` 初始化 `rq/run_link/time_slice/lab6_run_pool/lab6_stride/lab6_priority`；时钟中断调用 `sched_class_proc_tick(current)`。
3. **建立调度框架**：`sched_init` 绑定调度类，`wakeup_proc` 负责入队，`schedule` 通过 `pick_next/dequeue/ proc_run` 完成切换。
4. **实现 RR**：用 `run_list` 维护 FIFO 队列，时间片耗尽时设置 `need_resched`。
5. **实现 Stride**：用斜堆按 `lab6_stride` 选择最小进程，按优先级推进 stride，并通过 `lab6_set_priority` 接收用户态权重。
6. **验证**：先通过 RR/Stride 注入测试，再运行 `priority` 观察比例、`matrix` 观察多进程交替，最终执行 `make grade`。

---

## 四、实验内容与实现

### 4.1 功能模块：调度框架与进程切换

**负责人：**2411822-刘国全

#### 功能说明

本模块把 Lab5 的固定调度改为调度类框架，并在 `switch.S` 中恢复上下文切换。核心接口和调用链为：

```text
sched_init
  -> 初始化 timer_list、sched_class 和全局 run_queue

wakeup_proc
  -> 状态改为 PROC_RUNNABLE
  -> sched_class_enqueue(proc)

时钟中断
  -> sched_class_proc_tick(current)
  -> need_resched = 1

schedule
  -> 当前 runnable 进程重新入队
  -> pick_next()
  -> dequeue(next)
  -> proc_run(next)
  -> switch_to(from, to)
```

#### 核心实现

- `sched_init()`：设 `rq -> max_time_slice = MAX_TIME_SLICE`，调用调度类的 `init(rq)`；
- `wakeup_proc()`：关中断下修改状态，并在目标不是 `current` 时调用调度类 `enqueue`；
- `schedule()`：关中断后清理 `need_resched`，将仍为 `PROC_RUNNABLE` 的当前进程重新入队，使用 `sched_class_pick_next()` 选择并出队，空队列回退 `idleproc`，最后通过 `proc_run()` 切换；
- `proc_run()`：切换 `current`、`satp` 并执行 `switch_to()`；
- `switch.S`：保存 `ra/sp/s0~s11`，恢复目标上下文，最后恢复 `sp` 并 `ret`。
- `interrupt_handler()`：在原来的中断分发基础上，`IRQ_S_TIMER` 分支递增 `ticks`、每 `TICK_NUM` 次调用 `print_ticks()`、执行 `clock_set_next_event()`，并在 `current != NULL` 时调用 `sched_class_proc_tick(current)`；其他中断原因的处理分支保留。

#### 调度器框架分析（任务三）

**（1）`struct sched_class` 各成员的作用与调用时机**

| 成员          | 作用                                           | 调用时机                                                                                                                        |
| ------------- | ---------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------- |
| `name`      | 调度类名称，用于调试输出和注入测试确认当前策略 | `sched_init()` 打印 `sched class: ...`；测试检查名称是否为 `RR_scheduler` / `stride_scheduler`                          |
| `init`      | 初始化运行队列及该策略需要的字段               | `sched_init()` 绑定 `sched_class` 后调用一次 `sched_class->init(rq)`                                                      |
| `enqueue`   | 将可运行进程加入当前调度类的队列               | `wakeup_proc()` 在进程状态变为 `PROC_RUNNABLE` 且不是 `current` 时调用；`schedule()` 在重新调度当前仍可运行的进程时调用 |
| `dequeue`   | 将选中的进程从运行队列移除                     | `schedule()` 调用 `pick_next()` 得到 `next` 后、执行切换前调用；空队列时不调用                                            |
| `pick_next` | 依据当前策略选择下一个可运行进程               | `schedule()` 在需要切换时调用；队列为空返回 `NULL`，由框架回退到 `idleproc`                                               |
| `proc_tick` | 消耗当前进程的一个时间片，必要时请求重新调度   | 时钟中断处理函数调用 `sched_class_proc_tick(current)` 时，经 `sched_class->proc_tick(rq, current)` 调用                     |

使用函数指针而不是在 `schedule()` 中直接写死某个算法，是为了实现**机制与策略分离**：`schedule()` 只负责关中断、维护 `need_resched`、入队/出队和上下文切换等通用机制，具体选择谁运行由 `sched_class` 决定。这样 RR、Stride 或后续新算法只需实现同一组接口，不需要修改调度器主干；新增策略也不会在 `schedule()` 中形成 `if/else` 分支，便于验证和替换。

**（2）Lab5 与 Lab6 的 `struct run_queue` 对比**

Lab5 没有独立的 `struct run_queue` 和 `struct sched_class`。其 `schedule()` 直接扫描全局 `proc_list`，从 `list_link` 中寻找下一个 `PROC_RUNNABLE` 进程；PCB 中没有 `rq`、`run_link`、`time_slice`、`lab6_run_pool`、`lab6_stride`、`lab6_priority` 等调度专用字段。

Lab6 将调度状态集中到 `struct run_queue`：

- `run_list`：RR 使用的 FIFO 链表头；
- `proc_num`：当前运行队列中的进程数量；
- `max_time_slice`：时间片上限 `MAX_TIME_SLICE`；
- `lab6_run_pool`：Stride 使用的斜堆根指针。

同时 `struct proc_struct` 增加了与具体队列对应的节点和反向指针。Lab6 同时保留链表和斜堆，是因为两种调度策略需要不同的操作语义：RR 需要 O(1) 入队/出队的 FIFO 队列，用侵入式 `list_link` 即可；Stride 需要每次取最小 `lab6_stride` 的进程，用斜堆实现 O(log n) 的插入、删除和最小元访问。`run_queue` 提供两种容器字段，调度类只初始化和使用自己需要的部分，框架不需要知道策略细节。

**（3）`sched_init()`、`wakeup_proc()` 和 `schedule()` 的变化**

- `sched_init()`：Lab5 中不存在统一的调度类初始化；Lab6 新增该函数，完成 `sched_class` 绑定、全局 `__rq` 初始化、`max_time_slice` 设置以及 `sched_class->init(rq)` 调用。
- `wakeup_proc()`：Lab5 只把进程状态改为 `PROC_RUNNABLE` 并清除 `wait_state`；Lab6 在状态发生变化时还要把进程加入当前调度类的运行队列（`current` 和 `idleproc` 除外），否则新唤醒的进程不会被 `pick_next()` 看到。
- `schedule()`：Lab5 直接在 `proc_list` 中轮询查找；Lab6 改为先清零 `need_resched`，把仍为 `PROC_RUNNABLE` 的当前进程重新入队，调用 `sched_class_pick_next()`，再对选中的 `next` 调用 `sched_class_dequeue()`，空队列时回退 `idleproc`，最后通过 `proc_run()` 完成切换。整个过程用 `local_intr_save/restore` 保护。

因此，Lab6 的调度器主干只依赖抽象接口，RR/Stride 的差异全部封装在各自的 `enqueue/dequeue/pick_next/proc_tick` 中，实现了策略与机制解耦。

**（4）从内核启动到调度器初始化的流程**

`kern_init()` 的初始化顺序是：

```text
cons_init -> dtb_init -> pmm_init -> pic_init -> idt_init
          -> vmm_init -> sched_init -> proc_init -> clock_init
          -> intr_enable -> cpu_idle
```

`sched_init()` 在 `proc_init()` 之前执行：先绑定 `sched_class`（初始骨架使用 `default_sched_class`，完成 Stride 后最终选择 `stride_sched_class`），再初始化全局 `rq` 并调用该调度类的 `init`。`default_sched_class` 是 `default_sched.c` 中定义的 RR 调度类实例，`stride_sched_class` 是 `default_sched_stride.c` 中定义的 Stride 实例，二者都由 `default_sched.h` 声明为外部符号，通过 `struct sched_class *sched_class` 指针统一接入框架。随后 `proc_init()` 创建 `idleproc` 和 `initproc`：`idleproc` 作为当前进程和兜底进程不进入普通队列，`initproc` 由内核线程创建路径唤醒并加入运行队列；`clock_init()` 启动时钟，`intr_enable()` 打开中断，最终 `cpu_idle()` 在 `idleproc` 中等待并调用 `schedule()`。

**逐步展开如下：**

1. **启动准备与物理内存初始化**
   - `kern_init()` 先用 `memset(edata, 0, end - edata)` 清零内核未初始化数据区（BSS），然后调用 `cons_init()` 初始化串口控制台，打印 `(THU.CST) os is loading ...` 和内核信息。
   - `dtb_init()` 从设备树读取物理内存基址和大小（本实验为 128 MB），为物理页管理提供参数。
   - `pmm_init()` 初始化 `default_pmm_manager`、建立 `struct Page` 描述符数组、创建空闲页链表和内核启动页表，并执行 `check_alloc_page()`、`check_pgdir()`、`check_boot_pgdir()` 等自检。

2. **中断控制器、虚拟内存和调度器准备**
   - `pic_init()` 初始化中断控制器，`idt_init()` 设置 `stvec = __alltraps`、将 `sscratch` 清零并允许内核访问用户页（`SSTATUS_SUM`）。
   - `vmm_init()` 初始化 VMA/mm 机制并检查虚拟内存结构。
   - `sched_init()` 此时执行，但此时还没有 `idleproc` 和 `current`：
     - `list_init(&timer_list)` 初始化调度器使用的 timer 链表；
     - 根据配置选择 `sched_class`，最终默认选择 `stride_sched_class`（RR 为 `default_sched_class`，Challenge 构建宏可以切换为其他调度类）；
     - `rq = &__rq`，设置 `rq->max_time_slice = MAX_TIME_SLICE`；
     - 调用 `sched_class->init(rq)`，例如 Stride 初始化斜堆根、`proc_num` 和时间片上限，RR 初始化链表；
     - 打印 `sched class: ...`，确认实际使用的调度策略。
   - 因为调度器数据结构只需要初始化 `rq` 和调度类，不依赖具体进程，所以 `sched_init()` 可以在 `proc_init()` 之前执行；`current` 为空时，时钟中断处理也会通过 `if (current != NULL)` 保护，不会在进程创建前调用 tick 处理。

3. **创建 0 号进程 `idleproc`**
   - `proc_init()` 首先初始化 `proc_list` 和 `hash_list` 哈希桶。
   - 调用 `alloc_proc()` 分配 `idleproc` 的 PCB；`alloc_proc()` 将调度字段初始化为 `rq = NULL`、`list_init(run_link)`、`time_slice = 0`、`skew_heap_init(lab6_run_pool)`、`lab6_stride = 0`、`lab6_priority = 1`。
   - 将 `idleproc` 的 PID 设为 0，状态设为 `PROC_RUNNABLE`，内核栈直接使用启动时的 `bootstack`，并设置 `need_resched = 1`；将它加入 `proc_list` 和哈希表后，执行 `current = idleproc`。
   - `idleproc` 是调度器的兜底进程，不调用 `wakeup_proc()` 加入普通运行队列；`sched_class_enqueue()` 内部也再次检查 `proc != idleproc`，确保它不会作为普通进程被入队。

4. **创建 1 号进程 `initproc`**
   - `proc_init()` 调用 `kernel_thread(init_main, "Hello world!!", 0)` 创建 1 号内核线程。
   - `kernel_thread()` 经过 `do_fork()` 创建子进程：`alloc_proc()` 分配子 PCB，`setup_kstack()` 分配内核栈，`copy_thread()` 将 `context.ra` 设置为 `forkret`、`context.sp` 指向子进程的 trapframe，并设置子进程的 PID、进程关系和哈希表。
   - `do_fork()` 最后调用 `wakeup_proc(child)`。此时 `current` 是 `idleproc`，子进程不等于 `current`，所以 `wakeup_proc()` 在持有关中断保护时把子进程状态改成 `PROC_RUNNABLE`，清零 `wait_state`，并调用 `sched_class_enqueue(child)`。
   - 于是 `initproc` 被插入当前 `rq`（RR 链表或 Stride 斜堆），但此时它还只是可运行，尚未执行；`current` 仍是 `idleproc`。

5. **启动时钟、打开中断并进入 idle 循环**
   - `clock_init()` 初始化时钟并设置下一次定时器事件；`intr_enable()` 打开 S-mode 中断。
   - 最后调用 `cpu_idle()`。`cpu_idle()` 在 `idleproc` 中循环检查 `current->need_resched`，由于 `idleproc` 在 `proc_init()` 中已经被设置为 `need_resched = 1`，第一次循环就调用 `schedule()`。

6. **第一次调度：从 `idleproc` 切换到 `initproc`**
   - `schedule()` 关中断，清零 `current->need_resched`，并检查 `current->state == PROC_RUNNABLE`；即使 `idleproc` 可运行，`sched_class_enqueue()` 也会把它排除在普通队列之外。
   - `sched_class_pick_next()` 从当前 `rq` 中选出唯一已入队的 `initproc`，随后 `sched_class_dequeue(initproc)` 将其从队列取出。
   - `next != current`，所以调用 `proc_run(initproc)`：更新 `current`，切换 `satp` 页表、执行 `sfence.vma`，再通过 `switch_to(&idleproc->context, &initproc->context)` 恢复 `initproc` 的内核上下文；由于 `initproc` 的 `context.ra` 指向 `forkret`，它开始执行 `forkret -> forkrets -> __trapret`，最终进入 `init_main` 并创建用户进程。
   - 至此完成从内核启动到调度器初始化完成、第一次进程切换开始的完整链路。

**（5）完整的进程调度流程**

下图用流程图展示完整调度流程；原有的文字流程保留在下方，作为更详细的文字说明。

**图 4-1：Lab6 完整进程调度流程**

![Lab6 完整进程调度流程](images/schedule_flow.png)

```text
外部时钟产生定时事件
  -> RISC-V S-mode 时钟中断
  -> trapentry.S 保存 trapframe
  -> trap() -> trap_dispatch() -> interrupt_handler()
  -> IRQ_S_TIMER:
       ticks++
       每 TICK_NUM 次打印 tick 信息
       clock_set_next_event()
       sched_class_proc_tick(current)
         | current == idleproc: current->need_resched = 1
         | 否则: sched_class->proc_tick(rq, current)
  -> RR/Stride 的 proc_tick:
       time_slice--
       time_slice 减到 0 时置 need_resched = 1
  -> trap() 在 !in_kernel 且 need_resched != 0 时调用 schedule()
  -> schedule():
       关闭中断，current->need_resched = 0
       current->state == PROC_RUNNABLE 时重新入队
       next = sched_class_pick_next(rq)
       若 next != NULL: sched_class_dequeue(next)
       否则: next = idleproc
       next != current 时:
           proc_run(next)
             -> 切换 current、satp/sfence.vma
             -> switch_to(&prev->context, &next->context)
       恢复中断
  -> 返回 trapentry 的 __trapret，sret 回用户态或内核续跑
```

`need_resched` 是“需要重新调度”的延迟标志：中断处理只负责设置它，避免在中断上下文中直接进行复杂切换；真正的 `schedule()` 在安全点执行，并在选择下一进程前清零，防止重复调度。若当前进程已经不可运行（如 `do_exit()`），它不会重新入队；若队列为空，`idleproc` 是唯一兜底。

**（6）切换和增加调度算法的机制**

要实现一种新调度算法，只需在对应文件实现 `init/enqueue/dequeue/pick_next/proc_tick` 五个函数，定义一个 `struct sched_class` 实例，在 `default_sched.h` 中声明，并在 `sched_init()` 中把 `sched_class` 指向它。如果新算法需要额外的 PCB 或运行队列字段，再补充 `struct proc_struct`/`struct run_queue` 的定义和初始化；通用的 `wakeup_proc()`、`schedule()`、`proc_run()` 和时间中断链路不需要随策略重写。这种“框架固定、策略可换”的结构正是 Lab6 调度框架的可扩展性所在。

**为什么当前框架便于切换调度算法：**

1. **通用机制只依赖抽象接口**：`wakeup_proc()`、`schedule()` 和时间中断分别通过 `sched_class_enqueue()`、`sched_class_pick_next()`、`sched_class_dequeue()`、`sched_class_proc_tick()` 调用调度类，`schedule()` 内部没有 `if (RR)` / `if (Stride)` 之类的策略分支，因此切换策略不需要修改调度器主干。
2. **切换点集中在 `sched_init()`**：调度器使用一个 `struct sched_class *sched_class` 指针保存当前策略；`sched_init()` 只需完成一次指针赋值，再调用 `sched_class->init(rq)` 即可初始化对应队列。例如把 `sched_class` 从 `&default_sched_class` 改成 `&stride_sched_class`，RR 的时间片链表就切换为 Stride 的斜堆策略，`schedule()`、`wakeup_proc()`、`proc_run()` 和 `interrupt_handler()` 都不需要按算法分别改写。
3. **策略状态被封装在独立对象中**：RR 的 `run_list`、Stride 的 `lab6_run_pool`、各进程的 `run_link`/`lab6_run_pool`/`time_slice`/`lab6_stride`/`lab6_priority` 已经通过 `struct run_queue` 和 `struct proc_struct` 暴露出来；每个调度类只操作自己需要的字段，不会把算法细节泄漏到进程管理或时钟中断代码。
4. **接口固定，便于独立实现和验证**：`default_sched.c` 与 `default_sched_stride.c` 是独立编译单元，分别定义 `default_sched_class` 和 `stride_sched_class`；`test_lab6.c` 可以通过函数指针检查类名、五个接口和队列行为。Challenge 1 的 `LAB6_CHALLENGE_FIFO/SJF/SRTF/PRIORITY` 也只需在 `sched_init()` 选择不同调度类，证明新增策略不需要修改 `sched.c`。
5. **切换的边界**：本实验的切换发生在内核启动阶段的 `sched_init()`（或通过编译宏选择调度类）；如果要在系统运行过程中热切换策略，必须先把当前进程和运行队列迁移到新类，并重新初始化队列，不能简单地替换一个指针。但这不影响框架在启动时和编译时切换算法的便利性。

因此，当前设计的核心价值是：**`schedule()` 保持通用机制，`struct sched_class` 提供统一策略接口，`sched_init()` 作为唯一的策略选择入口**；RR、Stride 和 Challenge 1 调度类都只是可替换的策略插件。

#### Spec

```text
Pre-Condition:
  sched_init() 已初始化 rq 和 sched_class；
  current 和 idleproc 有效；调度类和 run_queue 指针非空；
  idt_init() 已设置 stvec，clock_init() 已配置下一次时钟事件，
  current 在时钟中断时可能为 NULL。

Post-Condition:
  当前可运行进程在调度前正确入队；
  next 从运行队列取出；
  可运行进程存在时不切换到 idleproc；
  next 与 current 不同时通过 proc_run/switch_to 切换；
  调度过程保持中断关闭直到返回；
  IRQ_S_TIMER 处理中 ticks 递增、时钟重新装载，并在 current 非空时调用
  sched_class_proc_tick(current)；其他中断分支保持原有行为。

Failure:
  空队列不能解引用 NULL，必须回退到 idleproc；
  当前进程不可运行时不能重新入队；
  不能在调度过程中打开中断或破坏 run_queue 状态；
  timer 分支不能遗漏 clock_set_next_event()，也不能在 interrupt_handler()
  内直接写死 RR 或 Stride 的调度逻辑。
```

#### 使用的 Prompt

P02、P03，见 `report/prompt.md`。

#### 验证状态

- `make obj/kern/schedule/sched.o` 编译通过；
- `make grade` 中 RR/Stride 注入测试均通过；
- `priority` 在 Stride 下输出 `sched result: 1 2 2 3 3`，不同优先级进程获得不同 CPU 时间。

#### 问题与修复

- **问题：`switch.S` 在 Lab6 骨架中仍是 `//lab4 请补充你在lab4中的代码` 占位** → 进程首次切换和后续调度时没有保存/恢复上下文，调度流程无法正常完成。修复：实现 `switch_to`，按 `struct context` 布局保存 `ra/sp/s0~s11`，恢复目标上下文后执行 `ret`。
- **问题：评分构建定义 `DEBUG_GRADE` 时，`print_ticks()` 在 100 个 tick 后直接 `panic`** → `priority` 需要运行约 2 秒，测试在打印 `all user-mode processes have quit.` 之前就被提前终止，`make grade` 无法完整通过。修复：移除 `print_ticks()` 中的提前退出逻辑，保持正常 tick 输出，让用户程序完整结束。
- 这两项都是集成验证时根据 QEMU 串口输出和 `make grade` 失败项定位并修复的，没有修改 `grade.sh`、`inject.py` 或测试程序。

### 4.2 功能模块：RR 调度算法

**负责人：**2411822-刘国全

#### 功能说明

RR 调度类使用 `rq->run_list` 维护 FIFO 队列，五个接口为：

```text
RR_init
RR_enqueue
RR_dequeue
RR_pick_next
RR_proc_tick
```

调度类对象名为 `"RR_scheduler"`。

#### 核心实现

```text
RR_init     : run_list 初始化、proc_num 清零、max_time_slice=MAX_TIME_SLICE
RR_enqueue  : 时间片无效（<=0 或 >max_time_slice）时补为 max_time_slice，插入队尾，记录 rq/proc_num
RR_dequeue  : 删除 run_link，清空 proc->rq，proc_num--
RR_pick_next: 空队列返回 NULL，否则取队首
RR_proc_tick: time_slice--；减为 0 时设置 need_resched=1
```

#### 与 Lab5 的对比

以 `wakeup_proc()` 和 `schedule()` 为例：

- Lab5 的 `wakeup_proc()` 只修改 `proc->state = PROC_RUNNABLE` 并清除 `wait_state`；Lab6 还要在进程不是 `current` 时调用 `sched_class_enqueue(proc)`。如果保留 Lab5 的实现，新唤醒或新创建的进程虽然状态变成可运行，却不会进入 RR/Stride 的运行队列，`pick_next()` 永远看不到它。
- Lab5 的 `schedule()` 在全局 `proc_list` 中直接按轮询顺序扫描 `PROC_RUNNABLE` 进程；Lab6 改为调用 `sched_class_pick_next()` 和 `sched_class_dequeue()`，由具体调度类决定选择的顺序。如果不修改，`schedule()` 会绕过调用类和时间片机制，RR/Stride 的队列与 `need_resched` 状态都失去作用。

因此，Lab6 的 `wakeup_proc()` 负责“让进程进入调度器可见的队列”，`schedule()` 负责“通过抽象接口完成选择与切换”，二者共同完成从 Lab5 的固定扫描到 Lab6 调度类框架的迁移。

#### Prompt 如何生成 RR 接口与链表操作

`report/prompt.md` 的 P03 把五个接口、`run_list`、`list_*`/`le2proc`、`proc->rq`、`time_slice`、`need_resched` 和空队列条件写成了明确的约束。根据这些约束生成的实现是：

- `RR_init()`：调用 `list_init(&rq->run_list)`，令 `proc_num = 0`、`max_time_slice = MAX_TIME_SLICE`，并把 `lab6_run_pool` 置空；
- `RR_enqueue()`：先确认 `proc->rq == NULL`，在时间片无效（`<= 0` 或 `> max_time_slice`）时补为 `max_time_slice`，设置 `proc->rq = rq`，用 `list_add_before(&rq->run_list, &proc->run_link)` 插入队尾，并递增 `proc_num`；
- `RR_dequeue()`：检查 `proc->rq == rq`，调用 `list_del_init()` 删除节点，清空 `proc->rq`，递减 `proc_num`；
- `RR_pick_next()`：队列为空返回 `NULL`，否则用 `le2proc(list_next(&rq->run_list), run_link)` 取队首进程；
- `RR_proc_tick()`：将 `time_slice` 减 1，减到 0 时设置 `proc->need_resched = 1`。

边界情况包括：空队列不会解引用链表；重复入队由 `proc->rq == NULL` 防护；重复出队由 `proc->rq == rq` 防护；`idleproc` 在 `sched_class_enqueue()` 和 `sched_class_proc_tick()` 中被统一排除在普通队列之外；时间片耗尽时立即请求重新调度。

#### QEMU 中观察到的调度现象

`make grade` 通过 `tools/inject.py` 把测试注入 `sched_init()` 末尾，QEMU 启动后先执行 RR 接口断言并打印 `[Test RR Scheduler] PASS`，再执行 Stride 接口断言并打印 `[Test Stride Scheduler] PASS`，最终汇总输出：

```text
RR Scheduler: OK
Stride Scheduler: OK
Total Score: 60/60
```

图 4-2 是 `make grade` 的终端截图，其中 `RR Scheduler: OK` 表示 RR 调度器的注入测试通过：

**图 4-2：RR/Stride 调度的 `make grade` 结果**

![make grade 结果](images/grade.png)

由于完成 Stride 后 `sched_init()` 按指导书最终选择 `stride_sched_class`，正常启动后的用户程序演示的是 Stride 调度：`matrix` 在 QEMU 中打印多个 `pid ... is running` 与 `pid ... done` 交替出现，最后输出 `fork ok.` 和 `matrix pass.`；`priority` 打印 `set priority to 5` 到 `1`，最后输出 `sched result: 1 2 2 3 3`。RR 的五接口和 FIFO 行为由注入测试中的 `[Test RR Scheduler] PASS` 验证。

#### RR 的优缺点与时间片大小

RR 的优点是实现简单、队列操作 O(1)、对普通可运行进程不会饥饿、等待时间上界可估计，适合作为公平调度的基础。缺点是所有进程平均分配 CPU，无法表达优先级或权重差异；突发 I/O 进程与 CPU 密集型进程的响应特性不同；进程数量较多时，单个时间片会被拉长，交互延迟可能变大。

时间片大小需要折中：

- **太大**：上下文切换少，缓存和 TLB 局部性好，吞吐量较高，但交互进程响应变慢，CPU 密集型进程会占用较长时间；
- **太小**：响应更及时、调度更频繁，但保存/恢复上下文、切换页表和缓存失效的开销增大，有效吞吐量和 CPU 利用率下降。

本实验的 `MAX_TIME_SLICE = 5` 是教学用的固定值；真实系统通常会根据负载、交互性和权重动态计算时间片。

#### 拓展思考

如果要让 AI 生成支持优先级的 RR，提示词需要新增：优先级字段及取值范围、时间片如何按权重计算（如 `time_slice = base * weight`）、低优先级进程的防饥饿规则、优先级 0 或溢出的处理、`lab6_set_priority` 如何影响当前进程，以及对应的测试判据。当前实现不支持多核调度：只有一个全局 `run_queue` 和一个 `current`，没有 per-CPU 队列、锁或 CPU 亲和性。若要支持多核，提示词还必须要求每 CPU 运行队列、spinlock/原子操作、负载均衡与进程迁移、IPI 触发重新调度、CPU 亲和性、idleproc 的每核管理，以及多核并发测试。

#### Spec

```text
Pre-Condition:
  run_queue 已由 RR_init 初始化；
  入队/出队的 proc 对应有效 run_link。

Post-Condition:
  队列顺序满足 FIFO；
  proc_num 与链表节点数量一致；
  time_slice 在耗尽时触发重新调度；
  空队列 pick_next 返回 NULL。

Failure:
  不能重复删除节点；
  idleproc 不进入普通 RR 队列；
  时间片耗尽不能返回旧时间片值。
```

#### 使用的 Prompt

P03，见 `report/prompt.md`。

#### 验证状态

`make grade` 输出：

```text
[Test RR Scheduler] PASS
[Test Stride Scheduler] PASS
Total Score: 60/60
```

#### 问题与修复

- **问题：`RR_enqueue()` 最初保留了 `assert(proc->state == PROC_RUNNABLE)`** → 注入测试 `test_lab6.c` 使用 `memset` 构造 mock 进程，其 `state` 为 `PROC_UNINIT` 且并不经过 `wakeup_proc()`，导致断言在测试真正检查队列之前就失败。修复：移除状态断言，保留 `assert(proc->rq == NULL)`、时间片补齐和链表操作；真实调度路径中的进程状态由 `wakeup_proc()` 和 `schedule()` 统一保证。
- 这次失败来自“测试夹具刻意构造最小 mock 进程”的边界，而不是链表或时间片算法错误；修复后 RR 注入测试稳定输出 `[Test RR Scheduler] PASS`。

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

| 提示词约束                                                                                                                                    | 生成结果对照                                                  |
| --------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------- |
| `[RELY]` 冻结调度框架接口（`sched_class` 五函数指针、`run_queue` 字段、`le2proc`、`skew_heap_*` 及 comp 返回 -1 时 a 为堆根的约定） | 实现严格复用框架与斜堆接口，未自造数据结构                    |
| `[RELY]` 声明框架调用约定：`schedule()` 拿到 pick_next 结果后自行 dequeue、idleproc 不进入本模块                                          | `stride_pick_next` 只选取不删除，与 `sched.c` 契约一致    |
| `[SPECIFICATION]` 逐接口给出 Pre/Post-Condition，含空队列、优先级 0、时间片补齐等边界                                                       | 空队列返回 NULL；优先级 0 按 1；时间片缺失/超限补齐、剩余保留 |
| `[REQUIREMENTS]` 类名精确为 `"stride_scheduler"`、BIG_STRIDE 在本文件定义取 2^31-1 量级保证回绕比较可行                                   | 类名精确匹配；`#define BIG_STRIDE 0x7FFFFFFF`               |

生成结果的五个接口、斜堆使用和回绕比较逻辑满足约束；接入骨架后仍需结合注入测试检查运行队列同步，并在集成时修复 `stride_dequeue()` 的 `proc->rq` 清理以及 `sched_init()` 的调度类选择问题（见本节“问题与修复”）。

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

化简得 `c_i / c_j ≈ P_i / P_j`。即经过足够多的时间片之后，每个进程分配到的时间片数目与优先级成正比，误差每对进程不超过常数个时间片。`priority` 程序创建优先级 1～5 的五个子进程，本次实测输出 `sched result: 1 2 2 3 3`，整体随优先级提高而增加，体现了比例共享的趋势；具体数字会因 QEMU 时钟粒度和运行时间略有波动。

#### 验证状态

- **已完成**：代码实现；与 `sched.c` 框架契约、`skew_heap.h` 接口约定的静态审查；对注入测试 `test_lab6_stride_scheduler()` 全部断言的逐条推演（类名/函数指针检查、init 空状态、两次 enqueue 计数与堆根、pick_next 选取 pid 101 且 stride 推进、proc_tick 置 need_resched、两次 dequeue 后计数清零堆根为 NULL）。
- **已完成**：`sched_init()` 已切换 `stride_sched_class`；`[Test Stride Scheduler] PASS`；`priority` 实测输出 `sched result: 1 2 2 3 3`，不同优先级进程获得不同程度 CPU 时间；`matrix` 代码已完成，调度器可以交替运行多进程。

#### 问题与修复

- **问题：`stride_dequeue()` 最初只从斜堆删除节点，没有清空 `proc->rq`** → 进程被 `schedule()` 选中并出队后仍指向旧运行队列，后续再次入队或状态检查时会出现“已经出队但仍像在队列中”的状态不一致。修复：在 `stride_dequeue()` 中同时执行 `proc->rq = NULL`，保证斜堆、`proc_num` 和 PCB 反向指针三者一致。
- **问题：Stride 实现完成后，`sched_init()` 仍绑定 `default_sched_class`（RR）** → 正常启动运行的是 RR，`priority` 无法体现 Stride 的比例共享行为。修复：将 `sched_init()` 切换为 `stride_sched_class`；RR 仍由注入测试单独验证。
- 两处边界决策记录：优先级 0 统一按 1 处理（同时被 `lab6_set_priority()` 在写入侧防御）；时间片采用"缺失或超限补齐、剩余保留"策略，保证从睡眠唤醒的进程不重置时间片、新入队进程不会携带非法时间片。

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
- **已完成**：Stride 注入测试和 `priority` 持续运行验证通过；`BIG_STRIDE=0x7FFFFFFF` 的回绕比较路径经过代码审查。

#### 问题与修复

- **问题：Stride 比较若直接使用无符号 `uint32_t` 大小比较，stride 回绕后会选错堆根**。修复：按 `2^31 - 1` 的步长上界，使用 `(int32_t)(a->lab6_stride - b->lab6_stride)` 的差值符号比较，并在提示词中明确要求考虑无符号溢出；注入测试与 `priority` 运行验证了 `pick_next` 能选出最小 stride 并推进其值。
- 斜堆插入/删除的结构一致性由 `skew_heap_insert/remove` 和 `proc_num` 维护；集成时还补上了 `stride_dequeue()` 清空 `proc->rq` 的修复（见 4.3）。

### 4.5 功能模块：进程控制块迁移与优先级

**负责人：**2411350-刘爽

#### 功能说明

Lab6 骨架中的 `kern/process/proc.c` 只保留了 `set_proc_name`、`set_links`、`get_pid`、`find_proc`、`setup_kstack`、`setup_pgdir` 等辅助函数（约 300 行），进程生命周期的主干被整体清空。本模块完成三件事：

1. **进程生命周期回填**：把 Lab5 中已验证的 18 个函数迁回 Lab6 骨架——`alloc_proc`、`kernel_thread`、`do_fork`、`copy_mm`、`copy_thread`、`proc_init`、`init_main`、`user_main`、`kernel_execve`、`do_execve`、`load_icode`、`do_wait`、`do_exit`、`do_yield`、`do_kill`、`cpu_idle`、`proc_run`、`lab6_set_priority`。
2. **PCB 调度字段补齐**：在 `alloc_proc()` 的 `//lab6 function1-1` 标记处补 6 个 Lab6 基础调度字段（`rq`、`run_link`、`time_slice`、`lab6_run_pool`、`lab6_stride`、`lab6_priority`），Challenge 1 另初始化 `sched_burst`/`sched_remaining`，使 PCB 一诞生就处于"可被调度类接纳"的确定状态，同时保留 Lab5 的 `exit_code` / `wait_state` / `cptr` / `yptr` / `optr`。
3. **优先级链路打通**：`lab6_set_priority()` → `SYS_lab6_set_priority`（编号 255）→ 用户库，把 `lab6_priority` 从用户态写入内核 PCB，使 Stride 的权重真正生效。

迁移后 `proc.c` 为 1004 行，`YOUR CODE` 全部替换为学号 `2411350`；`syscall.c` 为 130 行，系统调用表 11 项（含 255）。

优先级之所以必须打通到 PCB，是因为 Stride 的核心公式是 `pass = BIG_STRIDE / lab6_priority`：优先级越大，进程每次被调度后 `lab6_stride` 增长越慢，在斜堆中越容易保持为最小元，被 `pick_next` 选中的次数就越多，最终 CPU 时间占比与优先级成正比。

#### 核心实现

**（1）`alloc_proc()`：三类字段一次落地**

```c
proc->state = PROC_UNINIT;                       // 基础字段
proc->pid = -1;  proc->kstack = 0;  proc->need_resched = 0;
proc->parent = NULL;  proc->mm = NULL;  proc->pgdir = boot_pgdir_pa;
memset(&(proc->context), 0, sizeof(struct context));
proc->tf = NULL;  proc->flags = 0;
memset(proc->name, 0, PROC_NAME_LEN + 1);
list_init(&(proc->list_link));  list_init(&(proc->hash_link));

proc->exit_code = 0;                             // Lab5 进程树字段（不可删）
proc->wait_state = 0;  proc->cptr = proc->optr = proc->yptr = NULL;

proc->rq = NULL;                                 // Lab6 调度字段
list_init(&(proc->run_link));
proc->time_slice = 0;
skew_heap_init(&(proc->lab6_run_pool));
proc->lab6_stride = 0;
proc->lab6_priority = 1;
```

五个刻意的设计点：

1. `state` 必须是 `PROC_UNINIT` 而非 `PROC_RUNNABLE`。`PROC_UNINIT` 表示"PCB 已分配但还不能被调度"，待 `copy_thread` 完成后由 `wakeup_proc` 改成 `PROC_RUNNABLE` 并入队；若此处写成 `RUNNABLE`，`wakeup_proc` 会命中"wakeup runnable process"告警分支，该进程永远不进运行队列。
2. `rq = NULL` 与 `list_init(&run_link)` 必须成对出现。前者是"挂在哪个队列"的反向指针，后者是链表节点本身；只初始化其一，RR 出队时会对未初始化节点做 `list_del`，把内核链表写成垃圾值。
3. `lab6_run_pool` 必须 `skew_heap_init`（`parent = left = right = NULL`）。斜堆的插入/删除全靠这三个指针，未初始化时 `skew_heap_merge` 会沿野指针递归。
4. `lab6_priority` 缺省必须为 `1`。`BIG_STRIDE / 0` 在 RISC-V 上不陷入，会得到极大 pass，使该进程永久占据 CPU。
5. `alloc_proc` **不**把进程入队。造 PCB 与入队是两件事，入队集中在 `wakeup_proc`（关中断下改状态 + `sched_class_enqueue`），因此 `idleproc`、内核线程与 fork 中间态都不会误入队列。

**（2）生命周期主干：两条 fork 路径与三级回滚**

`copy_mm()` 严格区分两条路径：`CLONE_VM` 只做 `mm_count_inc` 并共享 `mm`/页表；普通 fork 走 `mm_create → setup_pgdir → dup_mmap`，其中 `dup_mmap` 通过 `copy_range(..., share=1)` 建立写时复制映射，由页错误路径完成真正的复制。混用的后果是 `CLONE_VM` 也去复制页表，导致 `exit_mmap` 时引用计数与页表相互打架。

`do_fork()` 的失败回滚分三级，任一级失败都不泄漏资源：

```c
if (setup_kstack(proc) != 0) goto bad_fork_cleanup_proc;          // 回收 PCB
if (copy_mm(clone_flags, proc) != 0) goto bad_fork_cleanup_kstack; // 回收内核栈
...
bad_fork_cleanup_kstack: put_kstack(proc);
bad_fork_cleanup_proc:   kfree(proc);  goto fork_out;
```

`wakeup_proc(proc)` 放在最后而非 `alloc_proc` 内，既保证"只有完整可运行的子进程才入队"，也让 Lab6 的"入队集中在 wakeup"约定成立。`context`（14 个 callee-saved 寄存器）描述内核续跑点，`trapframe`（36 槽完整现场）描述用户态被打断的瞬间；首次运行的内核线程没有用户现场，`context.ra` 直接指向 `forkret`，再由 `forkrets(current->tf)` 恢复并 `sret`。

**（3）`lab6_set_priority()` 与 255 号系统调用**

```c
void lab6_set_priority(uint32_t priority)
{
    cprintf("set priority to %d\n", priority);
    if (priority == 0)
        current->lab6_priority = 1;
    else
        current->lab6_priority = priority;
}

static int sys_lab6_set_priority(uint64_t arg[]) {
    lab6_set_priority((uint64_t)arg[0]);
    return 0;
}
static int (*syscalls[])(uint64_t arg[]) = {
    ...
    [SYS_lab6_set_priority] sys_lab6_set_priority,
};
```

要点：只写 `current`（`priority.c` 中父进程先把自己设为 6，再 fork 出 5 个子进程各自设 1～5，父进程的调用不应波及子进程）；`0` 归一化为 `1` 以避免除零饿死；子进程不继承父进程优先级（`alloc_proc` 统一初始化为 1），必须各自调用一次。`SYS_lab6_set_priority` 取 255 是指导书约定的实验专用号，避开 `SYS_putc=30`、`SYS_pgdir=31`；由于使用指定初始化器，`NUM_SYSCALLS = sizeof(syscalls)/sizeof(syscalls[0])` 自然扩到 256，`syscall()` 中 `num < NUM_SYSCALLS && syscalls[num] != NULL` 的双重判断保证非法编号返回 `-E_INVAL` 而不跳空指针。

**（4）生命周期回归的四条不变量**

回归不改代码，关键是先确认 `proc.c` 的四个不变量，再用 Lab5 已有程序观测：

1. `alloc_proc` 返回时 `state == PROC_UNINIT` 且未入队；
2. `do_fork` 失败路径逐级回滚，不泄漏 kstack / PCB（否则 `nr_process` 涨满，返回 `-E_NO_FREE_PROC`）；
3. `do_wait` 先取 `pid`/`exit_code` 再 `kfree(zombie)`（否则退出码随机）；
4. `do_exit` 先 `wakeup_proc(parent)` 再 `schedule()`（否则父进程永久睡眠，`make grade` 卡住）。

#### Spec

```text
Pre-Condition:
1. sched_init() 已完成，全局 rq 与 sched_class 就绪；proc_init 已创建
   idleproc（mm == NULL、tf == NULL 属合法状态）；
2. 调用者 current 为有效 PCB，clone_flags 仅 0 或 CLONE_VM；
3. syscalls[] 中 [255] 已指向 sys_lab6_set_priority，用户态通过 ecall
   传入 a0 = 255、a1 = priority。

Post-Condition:
1. 18 个生命周期函数全部定义，签名与 proc.h 声明一致，YOUR CODE 全部
   替换为学号 2411350；
2. alloc_proc 成功时 6 个 Lab6 基础调度字段为确定值且进程未入队
   （Challenge 1 另初始化 sched_burst/sched_remaining）；Lab5 的
   exit_code/wait_state/cptr/yptr/optr 保持初始化；
3. do_fork 成功时子进程为 PROC_RUNNABLE 且已在 rq 中，首次调度后从
   do_fork 返回 0；do_execve 成功后 current->mm 与 satp 同步更新；
4. do_exit 后进程为 PROC_ZOMBIE，PCB 保留待父进程回收，父进程被唤醒；
5. current->lab6_priority == (priority == 0 ? 1 : priority)，其余 PCB 的
   lab6_priority 不变，后续 stride 按新 pass 分配 CPU 时间。

Failure:
1. kmalloc 失败：alloc_proc 返回 NULL，do_fork 返回 -E_NO_MEM；
2. setup_kstack / copy_mm 失败：逐级回滚，不泄漏 kstack 与 PCB；
3. nr_process >= MAX_PROCESS：返回 -E_NO_FREE_PROC；
4. 用户态非法地址：sys_exec 的 user_mem_check 返回 -E_INVAL，不进入
   load_icode；
5. 系统调用号非法或槽位为 NULL：syscall() 返回 -E_INVAL，不修改任何
   PCB 字段。
```

#### 使用的 Prompt

见 `report/prompt.md` **P04**（完整 `proc.c` 迁移与 `alloc_proc` 调度字段）与 **P05**（`lab6_set_priority` 与系统调用链）。两段提示词都以 `[RELY]` 约束"关键事实从源码读取"，把 `struct proc_struct` 字段顺序、`sched_class` 五个函数指针、`SYS_lab6_set_priority = 255`、`skew_heap_*` 接口列为不可凭印象填写的依据；`[GUARANTEE]` 中显式禁止"在 alloc_proc 内入队""混用普通 fork 与 CLONE_VM""修改 `proc.h`/`sched.h` 接口签名"。

#### 验证状态

- **已完成**：18 个生命周期函数齐全，`YOUR CODE` 0 处，`gcc -fsyntax-only -std=gnu99 -nostdinc -D__riscv` 全量 include 路径下 0 warning；`syscall.c` 系统调用表 11 项含 `[SYS_lab6_set_priority]`，语法校验 0 warning；用户库三处编号一致（`user/libs/ulib.c: lab6_setpriority()` → `user/libs/syscall.c` → `libs/unistd.h: 255`）；`proc.h` 中 `do_fork/do_exit/do_yield/do_execve/do_wait/do_kill` 声明与实现签名逐条核对一致。
- **已完成**：`make grade` 通过 `60/60`；`priority` 输出优先级设置及 `sched result: 1 2 2 3 3`；另外实际运行 `forktest`、`exit`、`waitkill`、`yield` 四个生命周期回归程序并分别得到通过输出，详见 4.7、5.2。

#### 问题与修复

- **风险点：`alloc_proc` 中 `state` 误写为 `PROC_RUNNABLE`** → `wakeup_proc` 命中告警分支，进程永不入队。处理：统一初始化为 `PROC_UNINIT`，由 `wakeup_proc` 负责状态跃迁与入队。
- **风险点：`rq` / `run_link` / `lab6_run_pool` 漏初始化** → RR 出队时 `list_del` 未初始化节点、斜堆合并沿野指针递归，表现为内核随机崩溃而非断言失败。处理：三者在 `alloc_proc` 中成组初始化，并把 Lab5 的进程树字段一并保留。
- **风险点：`syscalls[]` 漏写 `[SYS_lab6_set_priority]` 一行** → 数组仍被撑到 256，但该槽为 `NULL`，用户态调用静默返回 `-E_INVAL`，`priority.c` 输出退化成各子进程均分，属"不报错但结果错"。处理：核对表项与 `unistd.h` 编号，并在 `syscall()` 保留 `!= NULL` 判断。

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
- **已完成**：`priority` 程序通过 U/S 往返和时钟抢占测试，未出现 `sscratch`、`sp`、`sepc` 相关异常；Lab5 已有 130/130 回归作为基线。

#### 问题与修复

无。

### 4.7 功能模块：调度测试与结果分析

**负责人：**全员（RR/tick 由刘国全、priority/matrix 由刘爽主测，王乐妍负责 Stride 输出与最终验证）

#### 功能说明

本节是全组的验证闭环，回答一个问题：**Lab6 改的是"谁下一个跑"，怎么证明它既没破坏 Lab5 的进程语义、又真的实现了两种调度策略**。验证分三层：

1. **注入式接口测试**（`make grade`）：`code/tools/inject.py` 把 `code/tools/test_lab6.c` 注入到临时副本，该文件在 `sched_init()` 末尾调用 `test_lab6_rr_scheduler()` 与 `test_lab6_stride_scheduler()`，对调度类的五个接口与类名做断言，通过则打印 `[Test RR Scheduler] PASS` / `[Test Stride Scheduler] PASS`。
2. **调度效果测试**（`priority`、`matrix`）：`user/priority.c` 由父进程 fork 出 5 个子进程并分别设置优先级 1～5，在固定时间内累加计数，退出时打印 `sched result`，用于验证 Stride 的比例性（刘爽主测）；`user/matrix.c` 多进程并发计算，用于验证时间片轮转下的交替执行与抢占（刘爽主测）。
3. **生命周期回归**（`forktest`、`exit`、`waitkill`、`yield`）：确认 `proc.c` 迁移没有破坏 fork/exit/wait/yield 语义（刘爽）。

#### 核心实现

**（1）注入式测试的执行链**

```text
make grade
  -> tools/grade.sh
     -> tools/inject.py：复制 code/ 到临时目录，把 test_lab6.c 注入 sched_init 末尾
     -> make（在临时目录编译，不影响工程源码）
     -> qemu-system-riscv64 启动，串口输出被正则匹配
     -> 汇总 [Test ...] PASS 行与 Total Score，输出评分
```

判读要点：两个 `PASS` 由 `sched_init()` 末尾的注入点打印，**必须先有调度类、再谈调度效果**——如果 `proc.c` 的 `alloc_proc` 漏初始化 `rq`/`run_link`，会在注入测试构造 mock_proc 时崩溃，表现为"卡在 boot"而不是"某条断言失败"。

**（2）`priority` 的观测与判读**

`priority.c` 的语义是：父进程把自己设为 6，fork 五个子进程后每个子进程设置各自的优先级，各进程在固定时长内做累加，最后由父进程打印五个数字。判据：

- 先看到 `set priority to 1` … `set priority to 5` 五行，说明系统调用链打通（若只有一部分，说明某个子进程的 `lab6_set_priority` 没生效）；
- `sched result` 五个数字应整体随优先级提高而增加，接近 `1:2:3:4:5` 的比例。QEMU 上受时钟粒度与进程启动开销影响，绝对比例会有偏差；本次实测为 `1 2 2 3 3`，不同 QEMU 下也可能出现 `1 1 2 3 3`、`1 2 2 2 3` 等波动，判据取"高优先级总体更大且不下降"而非严格等比例；
- 若五个数字几乎相同，典型原因是 `syscalls[]` 中 `[SYS_lab6_set_priority]` 槽位为 `NULL`（调用静默返回 `-E_INVAL`），或 `stride_enqueue` 里 `pass` 未按 `lab6_priority` 计算。

**（3）`matrix` 的观测与判读**

`matrix.c` 每个子进程持续打印自己的编号。判据是"交替出现且都能跑完"：

- 某个编号长时间不出现 → 该进程未入队或 `dequeue` 时链表断裂；
- 某进程只出现一次就消失 → `sched_class` 的 `pick_next` 返回了已出队的进程，或 `dequeue` 重复执行；
- 输出完全不交替（一个跑完再一个）→ 时间片未生效，`proc_tick` 没有把 `need_resched` 置位。

**（4）生命周期回归**

回归不改代码，先按 4.5 的四条不变量核对 `proc.c`，再用 QEMU 实际运行了四个 Lab5 程序：

- `make build-forktest && make qemu`：输出 `forktest pass.`；
- `make build-exit && make qemu`：输出 `waitpid 3 ok.` 和 `exit pass.`；
- `make build-waitkill && make qemu`：输出 `kill parent ok.` 和 `kill child1 ok.`；
- `make build-yield && make qemu`：输出 `yield pass.`。

四项最后都到达 `all user-mode processes have quit.` 和 `init check memory pass.`，没有出现 user panic。需要特别说明：`make grade` 本身没有运行这四个程序，因此它们是独立执行的回归验证，不能仅从 `make grade` 的 60/60 推断。

#### Spec

```text
Pre-Condition:
1. 三个成员的代码均已合入 lab6 分支：proc.c/syscall.c（刘爽）、
   sched.c 与 RR 调度类（刘国全）、stride 调度类与 trapentry.S（王乐妍）；
2. 工程可在 WSL2 下用 riscv64-unknown-elf-gcc 编译，qemu-system-riscv64 可用；
3. tools/test_lab6.c、grade.sh、inject.py 未被修改。

Post-Condition:
1. make grade 汇总输出 RR Scheduler: OK、Stride Scheduler: OK 和
   Total Score: 60/60；QEMU 串口日志中两条 [Test ... Scheduler] PASS 均出现，
   priority 运行结束时打印 init check memory pass.；
2. priority 输出 set priority to 1..5 与整体随优先级不下降的 sched result；
3. matrix 多进程输出交替，全部子进程跑完并输出 matrix pass.；
4. forktest/exit/waitkill/yield 均实际运行并通过，与 Lab5 行为一致；
5. 上述结果以截图形式归档到 report/images/。

Failure:
1. 卡在 boot 不输出：先查 alloc_proc 的 rq/run_link/lab6_run_pool 初始化，
   再查 sched_init 是否把 sched_class 指向了正确实现；
2. 断言失败在 time_slice：查 alloc_proc 的 time_slice 初值与
   sched_class_enqueue 是否按 max_time_slice 赋值；
3. priority 比例退化为均分：查 syscalls[] 的 255 槽位与 pass 计算；
4. matrix 不交替或丢进程：查 proc_tick 的 need_resched 置位与
   schedule() 中 pick_next/dequeue 的配对；
5. make grade 分数不满：按注入测试逐条定位，不改测试与评分脚本。
```

#### 使用的 Prompt

见 `report/prompt.md` **P08**（最终集成验证与报告整理，全员）。本节测试用例的组织方式来自 P04 的 `[SPECIFICATION]`（把 18 个函数与 6 个调度字段的可验证行为写成前后条件），P05 的 `[SPECIFICATION]` 则给出 `priority` 比例验证的判据来源。

#### 验证状态

- **已完成（刘爽部分）**：静态检查——`proc.c`/`syscall.c` 18 函数齐全、`YOUR CODE` 0 处、`gcc -fsyntax-only` 0 warning、系统调用表 11 项含 255、用户库三处编号一致；`priority`/`matrix` 的观测判据与失败归因已明确（见核心实现 2、3）。
- **其他成员负责项**：RR 调度类与 `sched.c`（刘国全）、Stride 调度类与 Trap 入口（王乐妍）的实现状态以其 4.1、4.2、4.3、4.4、4.6 节与 P01～P03、P06、P07 为准，本节只负责给出统一的验证判据与汇总口径。
- **已完成**：在 WSL 实跑 `make grade`，得到 `Total Score: 60/60`；`priority` 已实跑并输出 `sched result: 1 2 2 3 3`。
- **已完成**：独立运行 `forktest`、`exit`、`waitkill`、`yield` 四个生命周期回归程序，分别得到 `forktest pass.`、`exit pass.`、`kill child1 ok.`、`yield pass.`，均正常退出。
- **已完成**：真实测试截图已归档至 `report/images/`，并在 5.3 节引用。

### 4.8 Challenge 1：其他基本调度算法与定量对比

**负责人：**2411822-刘国全

#### 功能说明

Lab6 的基本要求已经实现 RR 和 Stride。Challenge 1 要求在此基础上尽可能实现更多基本调度算法，并用测试用例定量比较不同算法的差异。本实现新增了 `kern/schedule/challenge_sched.[ch]`，提供以下四个可接入 `struct sched_class` 框架的调度类：

| 调度类                   | 调度类别           | 队列结构                                        | 抢占行为                                       |
| ------------------------ | ------------------ | ----------------------------------------------- | ---------------------------------------------- |
| `fifo_sched_class`     | FIFO/FCFS          | `run_list` 链表                               | 非抢占，当前进程运行到主动让出或退出           |
| `sjf_sched_class`      | 非抢占式 SJF       | `lab6_run_pool` 斜堆，按 `sched_burst` 排序 | 非抢占                                         |
| `srtf_sched_class`     | 抢占式 SJF（SRTF） | 斜堆，按 `sched_remaining` 排序               | 更短剩余时间的进程到达或时间片耗尽时请求重调度 |
| `priority_sched_class` | 非抢占式优先级调度 | 斜堆，按 `lab6_priority` 降序排序             | 非抢占，高优先级进程等待当前进程让出 CPU       |

ucore 原 PCB 没有 CPU burst/剩余时间字段，因此 Challenge 1 在 `struct proc_struct` 中增加了两个仅供挑战使用的字段：`sched_burst`（估计总 CPU burst，单位为 tick）和 `sched_remaining`（剩余 burst）。两者都在 `alloc_proc()` 中初始化为 0；各调度类入队时将 0 规范化为 1，避免异常输入导致除零或排序不确定。默认 Stride 路径不使用这两个字段。

`challenge_sched.c` 中的四个类通过同一个 `struct sched_class` 接口接入框架，因此默认 `sched_init()` 仍选择 `stride_sched_class`，不改变 `make grade` 的基本行为。要单独运行某个挑战调度器，可以在构建时指定编译宏：

```text
LAB6_CHALLENGE_FIFO      -> fifo_sched_class
LAB6_CHALLENGE_SJF       -> sjf_sched_class
LAB6_CHALLENGE_SRTF      -> srtf_sched_class
LAB6_CHALLENGE_PRIORITY  -> priority_sched_class
```

#### 定量测试方法

`challenge_test.c` 构造了四个到达时间错开的模拟作业，直接调用实际调度类的 `init/enqueue/dequeue/pick_next/proc_tick` 接口进行逐 tick 模拟。作业参数为：

```text
P101: arrival=0, burst=8, priority=1
P102: arrival=1, burst=4, priority=2
P103: arrival=2, burst=9, priority=5
P104: arrival=3, burst=5, priority=4
```

指标定义如下：

- `avg_wait`：`completion - arrival - burst`，进程在就绪队列中等待的总时间；
- `avg_turn`：`completion - arrival`，周转时间；
- `avg_resp`：第一次开始运行时间 `first_start - arrival`，响应时间；
- `makespan`：从时刻 0 到最后一个作业完成的长度；
- `order`：各作业第一次被选中的顺序。

实测命令：

```bash
cd ~/OS2026/code
make clean
make 'DEFS+=-DLAB6_CHALLENGE_TEST'
make qemu
```

在 QEMU 中实际得到的结果（tick）：

| 调度器   | 首次开始顺序    | avg_wait | avg_turn | avg_resp | makespan |
| -------- | --------------- | -------- | -------- | -------- | -------- |
| RR       | 101 102 103 104 | 11.0     | 17.5     | 5.5      | 26       |
| Stride   | 101 104 103 102 | 11.5     | 18.0     | 6.0      | 26       |
| FIFO     | 101 102 103 104 | 8.8      | 15.3     | 8.8      | 26       |
| SJF      | 101 102 104 103 | 7.8      | 14.3     | 7.8      | 26       |
| SRTF     | 101 102 104 103 | 7.0      | 13.5     | 4.8      | 26       |
| Priority | 101 103 104 102 | 10.3     | 16.8     | 10.3     | 26       |

QEMU 同时打印 `[Challenge1] PASS`，说明四个新增调度类和 RR/Stride 基线都完成了同一组作业的模拟。此外分别用 `LAB6_CHALLENGE_FIFO`、`LAB6_CHALLENGE_SJF`、`LAB6_CHALLENGE_SRTF`、`LAB6_CHALLENGE_PRIORITY` 构建并启动内核，均能正常启动、运行 `hello` 并以 `all user-mode processes have quit.` 结束，证明新的调度类已经可以在真实 ucore 启动路径中选择。

#### Spec

```text
Pre-Condition:
  默认 Stride 路径不变；struct proc_struct 已包含 sched_burst/sched_remaining
  并在 alloc_proc() 中初始化；challenge_test 的模拟进程 pid 唯一；
  每个调度类调用 init() 后运行队列为空，作业 burst > 0。

Post-Condition:
  FIFO/SJF/SRTF/Priority 均提供 init/enqueue/dequeue/pick_next/proc_tick
  五个接口并通过 struct sched_class 接入框架；
  默认构建仍使用 stride_sched_class，make grade 保持 60/60；
  自测输出 [Challenge1] PASS、首次开始顺序和平均等待/周转/响应指标；
  四个编译选择宏均能让对应调度类在真实 ucore 启动路径中运行。

Failure:
  空队列 pick_next 必须返回 NULL，不能解引用空节点；
  不得重复 dequeue 或让 proc_num、rq、链表/斜堆节点不一致；
  不得为通过测试而修改 grade.sh、inject.py 或伪造指标。
```

#### 使用的 Prompt

见 `report/prompt.md` **P09**（Challenge 1 基本调度算法扩展与定量对比），其中记录了对四个调度类的接口、队列结构、burst 字段、测试指标和默认 Stride 不变性的完整约束。

#### 结果分析与适用范围

- **FIFO/FCFS**：实现最简单，按到达顺序服务，适合批处理或对响应时间不敏感的场景；缺点是长作业在前面会产生“护航效应”，提高后续短作业的平均等待时间。
- **SJF**：在已知 CPU burst 的条件下，非抢占 SJF 能降低平均等待时间；但必须预先知道或估计作业长度，长作业可能饥饿，在线系统中估计误差会影响效果。
- **SRTF**：抢占式 SJF，在本组错开到达的负载中把 `avg_wait` 从 SJF 的 7.8 降到 7.0，把 `avg_resp` 从 7.8 降到 4.8，说明短作业到达后及时抢占可以改善响应；代价是更多上下文切换、需要维护剩余时间，并可能导致长作业饥饿。
- **Priority**：让高优先级 P103 在 P101 完成后优先运行，符合重要性优先的目标；但低优先级 P102 的等待时间增加，若持续有高优先级作业到达会产生饥饿和优先级反转问题，实际系统需要老化或优先级继承。
- **RR / Stride**：RR 通过时间片轮转让多个进程交替运行，Stride 按优先级比例分配长期 CPU 时间。在本组数据中它们的 `avg_resp` 低于 FIFO，但由于抢占和时间片切换，作业的等待/周转指标不一定优于 SJF/SRTF。这也说明调度算法没有唯一“最优”，取决于系统更重视交互响应、吞吐量、等待时间还是优先级公平。

本实现中的 `sched_burst` 是已知 burst 的测试输入；如果用于真实系统，需要由历史运行时间预测、用户提示或作业状态提供估计，不能假设内核天然知道未来 CPU 需求。Challenge 2（CFS）属于不计成绩的选做扩展，需要虚拟运行时间、红黑树/调度实体、权重和睡眠唤醒等更完整的机制，本次不纳入基本提交。

## 五、测试与验证

### 5.1 测试环境说明

WSL2 Ubuntu + QEMU（riscv64）。Makefile 默认优先使用 `~/riscv/bin/qemu-system-riscv64-4.1.1-debug`，若该文件不存在则回退到 PATH 中的 `qemu-system-riscv64`。构建与评分命令：`make`、`make qemu`、`make grade`（由 `tools/inject.py` 将 `tools/test_lab6.c` 注入临时副本评分）。

### 5.2 测试矩阵

| 测试                        | 验证内容                                 | 结果                                                |
| --------------------------- | ---------------------------------------- | --------------------------------------------------- |
| `[Test RR Scheduler]`     | RR 五接口与类名                          | 通过                                                |
| `[Test Stride Scheduler]` | Stride 五接口、斜堆与类名                | 通过                                                |
| `priority` 程序           | CPU 时间按优先级比例                     | 通过，实测 `sched result: 1 2 2 3 3`              |
| `matrix` 程序             | 多进程交替执行                           | 通过，输出 `matrix pass.`                         |
| `forktest` 程序           | fork/子进程生命周期                      | 通过，输出 `forktest pass.`                       |
| `exit` 程序               | exit/wait 回收                           | 通过，输出 `waitpid 3 ok.`、`exit pass.`        |
| `waitkill` 程序           | wait/kill                                | 通过，输出 `kill parent ok.`、`kill child1 ok.` |
| `yield` 程序              | 主动让出 CPU                             | 通过，输出 `yield pass.`                          |
| `make grade`              | 全部注入测试                             | 通过 `60/60`                                      |
| Challenge 1 自测            | FIFO/SJF/SRTF/Priority 与 RR/Stride 基线 | 通过，输出 `[Challenge1] PASS` 和定量指标         |

### 5.3 测试截图

共 6 张真实终端截图，统一放在 `report/images/`。由于 `priority` 和 `matrix` 的输出较长，按终端滚动位置拆分为多张连续截图，未进行拼接或修改。

| 文件                      | 对应命令                             | 主要内容                                                                                                                                        |
| ------------------------- | ------------------------------------ | ----------------------------------------------------------------------------------------------------------------------------------------------- |
| `images/grade.png`      | `cd ~/OS2026/code && make grade`   | `RR Scheduler: OK`、`Stride Scheduler: OK`、`Total Score: 60/60`                                                                          |
| `images/priority-1.png` | `make build-priority && make qemu` | 构建并启动，OpenSBI v0.4、内核加载与 DTB 初始化                                                                                                 |
| `images/priority-2.png` | 同上                                 | 内存/VMA 检查、`sched class: stride_scheduler`、`set priority`、`sched result: 1 2 2 3 3`、全部用户进程退出和 `init check memory pass.` |
| `images/matrix-1.png`   | `make build-matrix && make qemu`   | 构建并启动，OpenSBI v0.4、内核加载和 DTB 初始化                                                                                                 |
| `images/matrix-2.png`   | 同上                                 | 内存检查、`sched class: stride_scheduler`、`kernel_execve ... matrix`、多进程交替输出与 `fork ok.`                                        |
| `images/matrix-3.png`   | 同上                                 | 后续交替输出、`matrix pass.`、`all user-mode processes have quit.`、`init check memory pass.`                                             |

#### make grade 结果

![make grade 结果](images/grade.png)

#### priority 运行结果

![priority 启动阶段](images/priority-1.png)

![priority 优先级比例结果](images/priority-2.png)

#### matrix 多进程交替结果

![matrix 启动阶段](images/matrix-1.png)

![matrix 多进程交替输出](images/matrix-2.png)

![matrix 完成与全部进程退出](images/matrix-3.png)

---

## 六、实验总结与收获

### 6.1 对操作系统的理解

这次实验让我最直接地体会到"机制与策略分离"不是一句口号，而是会决定代码结构的东西。Lab6 之前，进程能不能跑是由 `proc.c` 自己决定的；Lab6 之后，`proc.c` 只负责把 PCB 造出来、把它标记成"可调度"，至于谁先跑、跑多久，全部交给 `sched_class`。`alloc_proc` 里的 `rq`、`run_link`、`lab6_run_pool` 这几个字段之所以必须在这一步初始化干净，正是因为它们是"策略"进入"机制"的唯一插口——少初始化一个指针，调度类的链表操作就会踩到野地址，而这种错误不会在编译期暴露，只会表现为随机崩溃。

第二个体会是"状态机的边界必须精确"。`PROC_UNINIT` 与 `PROC_RUNNABLE` 之间差的不只是一个枚举值，而是"PCB 存在但不可调度"和"PCB 可被 `enqueue`"两种语义。把入队统一收敛到 `wakeup_proc`，看上去只是挪了几行代码，实际上把 `idleproc`、内核线程、fork 中间态这些特殊路径一次性排除在运行队列之外，省掉了后面无数的特判。

第三个体会来自优先级链路。优先级不是一个数字，而是一条从用户库、`ecall`、系统调用表、内核 PCB 一直到 `pass` 计算的完整通路；任何一环缺失都不会报错，只会让结果悄悄变错（比如五个子进程均分 CPU）。这条链让我理解了"系统调用表用指定初始化器"这类看似细节的设计，其实承担着"编号越界如何失败"的语义。

### 6.2 AI 协作开发经验

这次最有用的做法是把提示词写成"工程契约"，而不是"帮我写个函数"。四段式里，`[RELY]` 强制把事实来源钉死在源码上（字段顺序、宏名、系统调用号、接口签名），避免了模型按印象编出不存在的符号；`[GUARANTEE]` 列出硬约束（不得在 `alloc_proc` 内入队、不得混用普通 fork 与 `CLONE_VM`、不得改 `proc.h` 接口），这些恰恰是最容易被"顺手优化"破坏的地方；`[SPECIFICATION]` 把行为写成前后条件与失败分支，等于先想清楚验收标准再动手。

另一个有效手段是"让 AI 先做静态验证，再等联调"。在没有 RISC-V 工具链的机器上，用 `gcc -fsyntax-only -std=gnu99 -nostdinc -D__riscv` 加全量 include 路径，能提前抓出类型不匹配与未声明符号；再加上"18 个函数逐个点名、`YOUR CODE` 计数归零、系统调用表项逐条核对"这类可机械检查的清单，能把绝大部分低级错误挡在 QEMU 之前。

也需要承认 AI 的边界：它擅长把 Lab5 的实现准确搬到 Lab6、把散落的约束整理成清单，但"这个断言为什么失败"仍然要靠自己读 `test_lab6.c` 与串口输出。我的经验是把 AI 当作"能读全仓库的审稿人"，而不是"能替我 debug 的人"。

### 6.3 本实验知识点与 OS 原理的对应关系

下面把本实验中的具体实现与操作系统原理对应起来，并说明教学实验与真实内核的差异。

| 实验知识点                                                    | 对应 OS 原理                                       | 含义与联系                                                                                                                             | 教学实验与真实系统的差异                                                                               |
| ------------------------------------------------------------- | -------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------ |
| `struct sched_class` 函数指针与 `schedule()`              | 调度框架、机制与策略分离                           | `schedule()` 固定处理入队、出队和切换等通用机制；`sched_class` 用函数指针封装选择策略，因此 RR、Stride 可以替换而不改主流程        | ucore 接口较少、无锁近似；Linux 等真实内核还要处理抢占、优先级继承、调度统计、锁和模块状态             |
| `struct run_queue` 与 PCB 调度字段                          | 就绪队列、PCB/TCB                                  | `run_queue` 抽象可运行的进程集合，PCB 中的 `rq`、`run_link`、`time_slice`、`stride`、`priority` 保存进程的调度状态         | 实验使用一个全局队列，真实系统通常使用 per-CPU 队列、负载均衡和更复杂的优先级结构                      |
| 时钟中断 → `proc_tick` → `need_resched` → `schedule` | 抢占式多任务、时钟中断、时间片                     | 定时器提供抢占时钟；中断处理消耗时间片并设置延迟调度标志，内核在安全点执行 `schedule()` 完成切换                                     | 实验时间片是固定 `MAX_TIME_SLICE`，真实系统使用动态时间片、虚拟运行时间、tickless 和中断下半部等机制 |
| Round Robin 调度                                              | 轮转调度（Round Robin）                            | 用 FIFO 队列让可运行进程轮流获得时间片，保证基本公平和有限等待时间                                                                     | 实验无优先级、无 I/O 突发识别；真实系统常见多级队列、优先级、CFS 等更复杂策略                          |
| FIFO、SJF、SRTF、Priority 扩展                                | FCFS、最短作业优先、抢占式最短剩余时间、优先级调度 | 用不同队列排序规则比较平均等待、平均周转和响应时间；SJF/SRTF 需要 burst/remaining 估计，Priority 依赖静态或动态优先级                  | 真实系统不会假设内核知道未来 burst，需要历史预测、老化、优先级继承和多核锁保护                         |
| Stride 调度                                                   | 比例共享调度（proportional-share，类似 WFQ 思想）  | 以 `pass = BIG_STRIDE / priority` 推进进程 stride，每次选择最小 stride，使长期时间片比例接近优先级比例                               | 实验使用固定整数步长和单个斜堆；真实系统常用虚拟运行时间、红黑树和动态权重                             |
| 斜堆优先队列                                                  | 优先队列/堆数据结构                                | 侵入式节点和 `O(log n)` 合并用于快速选取最小 stride 并删除任意节点，比较函数保证堆根语义                                             | 实验用斜堆；真实内核常用红黑树/堆，并需考虑并发、缓存局部性和可预测性                                  |
| `switch_to`、trapframe、`sret`                            | 上下文切换、用户态/内核态切换                      | `context` 保存内核续跑所需的 callee-saved 寄存器，`trapframe` 保存用户态被打断时的完整寄存器现场，`sret` 按 CSR 恢复到目标特权级 | 实验面向 RISC-V 单核和简化寄存器集合；真实系统还需保存浮点/SIMD、TLB/ASID、调试和安全状态              |
| COW、`fork`/`wait`/`exit` 与进程生命周期                | 进程管理、虚拟内存和写时复制                       | 调度以正确的 PCB 状态、地址空间和进程树为基础；可运行进程必须已完成页表、栈和退出状态初始化                                            | 实验使用 SLOB、固定物理内存和简化进程模型；真实系统还需文件描述符、权限、审计和多核同步                |

### 6.4 本实验未覆盖的重要 OS 知识点

1. **多核（SMP）调度**：本实验只有单核、单一全局 `run_queue`；真实系统需要 per-CPU 运行队列、负载均衡、CPU 亲和性与迁移，还要处理"进程正在另一个核上运行"的并发问题。
2. **实时调度与优先级反转**：Stride 是比例共享而非实时保证，没有截止期概念；实时调度（EDF、RM）与优先级继承/天花板协议（解决优先级反转）都未涉及。
3. **调度器公平性与延迟指标**：实验只观测"比例是否接近"，没有测量调度延迟、唤醒延迟、尾延迟（P99），也没有讨论 CFS 的虚拟运行时间与红黑树实现。
4. **NUMA 与缓存亲和**：放置决策在真实系统中还要考虑 NUMA 节点、LLC 共享与跨核缓存失效，本实验的资源维度只有 CPU 时间。
5. **能耗与频率调节**：调度与 DVFS、大小核异构（big.LITTLE）的配合是移动/服务器场景的关键，本实验完全未涉及。
6. **内核抢占与临界区**：本实验的 `wakeup_proc`/`schedule` 用关中断保证原子性，但没有讨论可抢占内核、自旋锁与 `preempt_count` 的完整模型。

---

## 七、提交检查

- [X] 代码中的 `YOUR CODE` 已替换为学号
- [X] 所有实验要求函数已实现
- [X] `make grade` 通过
- [X] `report/report.md` 完成
- [X] `report/prompt.md` 完成
- [X] 测试截图已放入 `report/images/` 并在报告中引用
- [X] Challenge 1：FIFO/SJF/SRTF/Priority 已实现并完成定量自测
