# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
|------|------|
| **实验名称** | Lab5：用户程序 |
| **小组成员** | 2411822-刘国全、2411350-刘爽、2413423-王乐妍 |
| **完成日期** | 2026-11-30 |

### 小组分工

| 成员 | 负责的练习/模块 |
|------|----------------|
| 刘国全 | Lab2 PMM 与 Lab4 页表迁移、`copy_range()`、`dup_mmap()`、`copy_mm()`、`do_fork()` |
| 刘爽 | `alloc_proc`、`kernel_thread`、`init_main`/`user_main`、`kernel_execve`、`do_execve`、`load_icode`、`do_wait`、`do_exit`、`do_yield`、`do_kill` |
| 王乐妍 | 系统调用分发与 `sys_*`、U/S 双向 Trap 返回、Lab3/Lab4 Trap 与调度迁移、GDB 调试 |

> 本报告记录 Lab5 用户程序、系统调用、首次进入用户态、进程复制和进程退出链路的实现与验证。

---

## 一、实验目的

本实验的目标是：

1. 理解用户态程序如何通过 `ecall` 进入内核并获得系统调用服务。
2. 理解 `exception_handler`、`syscall` 和 `sys_*` 的分层关系。
3. 掌握第一个用户进程的 ELF 装载、用户栈建立和首次 `sret` 进入 U 态。
4. 掌握普通 `fork` 对用户地址空间的页级复制。
5. 理解进程退出、等待、僵尸回收和孤儿进程过继。
6. 使用 GDB 观察 `ecall`、异常入口、系统调用处理和 `sret` 返回。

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
| 刘国全 | Codex（VS Code/终端 Agent） | DeepSeek Flash | 推理强度 high |
| 刘爽 | 豆包（桌面端） | 具体模型版本未记录 | 独立 WSL 环境验证 |
| 王乐妍 | Claude Code | DeepSeek Flash | 推理强度 high |

---

## 三、实验整体逻辑分析

### 3.1 本章逻辑主线

Lab5 把 Lab4 的“内核线程调度”继续推进到“用户态程序运行”。本章的逻辑主线是：

```text
内核线程 init_main
  -> user_main
  -> kernel_execve
  -> do_execve
  -> load_icode
  -> 构造用户 Trap frame
  -> sret 进入 U 态
  -> 用户程序执行
  -> ecall 系统调用
  -> exception_handler
  -> syscall
  -> sys_*
  -> do_*
  -> sret 返回用户态
```

系统调用是用户态和内核态之间的唯一安全桥梁。用户库只负责把系统调用号和参数放入约定寄存器，内核负责参数检查、进程管理、地址空间操作和异常返回。

### 3.2 功能的逐步实现

1. **恢复 Lab2/Lab3/Lab4 依赖。**
   - PMM、页表操作、Trap 入口、调度和上下文切换必须先可用。
2. **建立首次进入用户态的启动链。**
   - `init_main` 创建 `user_main`。
   - `user_main` 选择嵌入内核镜像的用户程序。
   - `kernel_execve` 调用 `do_execve`，并构造用户 Trap frame。
   - `load_icode` 解析 ELF、建立用户 VMA、用户栈和用户入口。
3. **实现系统调用入口。**
   - `ecall` 触发 U 态异常。
   - `exception_handler` 识别 `CAUSE_USER_ECALL` 并推进 `epc`。
   - `syscall` 读取 `a0~a5` 并分发到 `sys_*`。
4. **实现进程生命周期。**
   - 普通 `fork` 通过 `copy_mm/dup_mmap/copy_range` 复制用户地址空间。
   - `exit/wait/yield/kill` 完成退出、回收、让出和终止。
5. **验证用户程序。**
   - 使用 `hello`、`yield`、`exit`、`spin`、`forktest` 等程序验证。

---

## 四、实验内容与实现

### 4.1 功能模块：用户进程创建与初始化

**负责人：**2411350-刘爽

#### 功能说明

本模块负责把 Lab4 的“内核线程”扩展成“内核线程 + 用户进程”的双层模型，并建立上电后的第一条进程链：

```text
proc_init
  -> alloc_proc + kernel_thread        : 造出 idleproc(pid 0)
  -> kernel_thread(init_main)          : 造出 initproc(pid 1)
init_main
  -> kernel_thread(user_main)          : 造出即将 execve 的内核线程
  -> do_wait(0, NULL) 循环             : 等所有用户进程退出
```

`alloc_proc` 在 Lab4 的 14 个字段基础上补齐 Lab5 新增的 `exit_code`、`wait_state`、`cptr/yptr/optr`，否则 `do_wait` 遍历子进程链与 `do_exit` 过继子进程时会读到未初始化指针。`kernel_thread` 只负责把 `fn/arg` 塞进 `s0/s1`、把 `epc` 指向 `kernel_thread_entry`；真正的“首次运行现场”由 `copy_thread` 构造；`proc_init` 按“先 idle 后 init”的顺序建立 0/1 号进程。

#### 核心实现

| 函数 | 关键动作 | 易错点 |
|---|---|---|
| `alloc_proc` | `kmalloc` 一个 PCB，逐字段置初值，`pgdir = boot_pgdir_pa` | `tf = NULL`、`mm = NULL` 是内核线程的合法初始状态，`idleproc` 必须保持 `tf == NULL` |
| `kernel_thread` | 构造临时 `trapframe`：`s0 = fn`、`s1 = arg`、`epc = kernel_thread_entry`、`status = SPP|SPIE` 且清 `SIE` | 不能把 `fn` 直接写进 `ra`，内核线程入口是汇编 `kernel_thread_entry` |
| `copy_thread` | `tf` 放在 `kstack + KSTACKSIZE - sizeof(trapframe)`；`tf->gpr.a0 = 0`；`context.ra = forkret`、`context.sp = tf` | `sp` 仅在 `esp == 0` 时用 `tf`，否则用调用方给的 `esp`（用户进程 execve 后要用 USTACKTOP） |
| `proc_init` | 初始化 `proc_list` 与 1024 个哈希桶；`idleproc` 复用 `bootstack`；`need_resched = 1` | `idleproc` 的 `parent == NULL`，**不能**调 `set_links`（内部会解引用 `parent->cptr`），只能 `list_add + nr_process++` |
| `init_main` | 打印 initproc 信息；`kernel_thread(user_main)`；`while (do_wait(0,NULL) == 0) schedule();` 后 `panic("init check memory pass.")` | `do_wait` 是“回收一个就返回 0”，必须循环，否则只收一个孩子就 panic |

内核栈与 trapframe 的布局（`copy_thread` 的直接结果）：

```text
kstack + KSTACKSIZE  ┌──────────────────────────┐
                     │ trapframe (36 * 8 = 288B)│  <- proc->tf
                     │  epc = kernel_thread_entry│
                     │  gpr.s0 = fn, gpr.s1 = arg│
                     │  gpr.sp = tf (或 esp)     │
kstack + KSTACKSIZE-288 └───────────────────────┘
                     │  ... 向下生长的内核栈 ... │
kstack               └──────────────────────────┘
```

#### Spec

```text
Pre-Condition:
  proc_list 与 hash_list 未初始化；boot_pgdir_pa / bootstack 已由 pmm_init 准备好。

Post-Condition:
  idleproc: pid = 0, state = PROC_RUNNABLE, kstack = bootstack, mm = NULL, tf = NULL,
            parent = NULL, runs = 0, flags = 0, context.ra = 0
  initproc: pid = 1, state = PROC_RUNNABLE, parent = idleproc,
            context.ra (= forkret) 与 context.sp (= tf) 均非 0
  current = idleproc，且 idleproc->need_resched = 1，可被 schedule 让出 CPU

Failure:
  alloc_proc 失败        -> panic("cannot alloc idleproc")
  kernel_thread 返回 <=0 -> panic("create init_main failed")
```

#### 使用的 Prompt

P03（见 `report/prompt.md`），覆盖 `alloc_proc` / `kernel_thread` / `copy_thread` / `proc_init` / `init_main`。

#### 验证状态

已完成验证。`tools/inject.py` 在 `proc_init` 末尾注入 `test_lab5_process_create()`，`make grade` 中输出：

```text
[Test Process Create] PASS
```

### 4.2 功能模块：系统调用实现

**负责人：**2413423-王乐妍

#### 功能说明

系统调用是用户态进入内核的受控入口。用户库将系统调用号和参数放入 `a0~a5`，执行 `ecall`；内核在 `exception_handler` 中识别 `CAUSE_USER_ECALL`，把请求交给 `syscall()`，再把返回值写回用户可见的 `a0`。

#### 核心实现

`exception_handler` 中系统调用分支：

```c
case CAUSE_USER_ECALL:
    tf->epc += 4;
    syscall();
    break;
```

`epc += 4` 用于跳过当前 `ecall` 指令，避免返回用户态后重复执行同一条系统调用。

`syscall()` 的核心步骤：

1. 从 `current->tf->gpr.a0` 读取系统调用号。
2. 从 `a1~a5` 收集参数。
3. 检查系统调用号是否越界。
4. 调用 `syscalls[num](args)`。
5. 将返回值写回 `current->tf->gpr.a0`。
6. 非法编号返回 `-E_INVAL`。

系统调用分发表覆盖：

```text
exit / fork / wait / exec / yield / kill
getpid / putc / puts / pgdir
```

`sys_wait`、`sys_exec`、`sys_puts` 等涉及用户指针的接口必须先检查用户地址；
`sys_putc` 通过内核控制台输出字符；`sys_puts` 在一次系统调用内输出完整用户
缓冲区，供用户态 `cprintf` 保证一行输出不会被时钟抢占打散；`sys_pgdir`
用于打印当前页表。

`sys_pgdir` 的底层是 `kern/mm/pmm.c` 中的 `print_pgdir()`，属于按任务划分的支撑实现（文件主责是刘国全，本次由系统调用模块补齐）。它从 `current->mm->pgdir` 出发逐级遍历，复用 `get_pgtable_items()` 和 `perm2str()` 把连续且权限相同的页表项合并成区间打印，要求：

- 1GiB / 2MiB 的**叶子表项**（带 R/W/X 位）必须直接跳过，不能当成下一级页表指针；
- `current == NULL` 或 `current->mm == NULL`（内核线程误调用）时只打印提示并安全返回；
- 全程只读遍历：不分配页、不改引用计数、不刷 TLB。

易错点：把叶子项当表指针去做 `KADDR(PDE_ADDR(...))`，会得到 `0xFFFFFFFFC0000000` 这类非规范 Sv39 地址，触发 load access fault（`scause=5`），`pgdir` 测试会直接崩在遍历函数里。

#### Spec

```text
Pre-Condition:
  current 指向有效进程；current->tf 保存用户态 Trap frame；
  系统调用号和参数位于 a0~a5。

Post-Condition:
  合法系统调用执行对应内核语义；
  返回值写入 current->tf->gpr.a0；
  用户态 ecall 的 epc 前进 4 字节；
  非法系统调用号返回 -E_INVAL；
  用户指针经过地址合法性检查。

Failure:
  current 或 trapframe 无效时不能直接解引用；
  系统调用号越界不能调用函数指针；
  用户地址非法时返回错误，不能直接 memcpy；
  sys_exit 成功后不返回用户态。
```

此外，异常处理还覆盖 `CAUSE_FETCH_PAGE_FAULT`、`CAUSE_LOAD_PAGE_FAULT` 和
`CAUSE_STORE_PAGE_FAULT`。写异常先交给 `do_pgfault()` 处理 COW；无效的
用户读/取指/写异常会设置 `PF_EXITING` 并调用 `do_exit(-E_KILLED)`，避免
反复返回同一条出错指令。

#### 使用的 Prompt

P02 / P02-b / P02-c / P09（见 `report/prompt.md`），覆盖 `exception_handler`、
`syscall`、`sys_*`、`sys_pgdir` 的支撑实现以及原子输出系统调用 `sys_puts`。

#### 验证状态

已完成并在三模块合并后验证，与本模块相关的测试全部通过：

```text
[Test Syscall] PASS
I am 2, print pgdir.
pgdir ... OK
```

本模块经历三轮修改，过程见 `report/prompt.md` 的 P02 / P02-b / P02-c：

1. 初版在 `syscalls[]` 分发表之后定义九个 `sys_*`，编译报隐式声明错误；
2. 第二轮在分发表前补 `static int sys_xxx(uint64_t arg[]);` 前置声明，通过 `-Wall -Werror`；
3. 第三轮补齐 `sys_pgdir` 依赖的 `print_pgdir()`，并处理叶子页表项与空 `mm` 两个边界。

### 4.3 功能模块：第一次进入用户态

**负责人：**2411350-刘爽

#### 功能说明

本模块回答一个核心问题：一个**内核线程**如何在不“返回”的情况下变成**用户进程**。链路为：

```text
user_main (内核线程, S 态)
  -> KERNEL_EXECVE(hello)
  -> kernel_execve
  -> do_execve      : 拆旧 mm -> 建新 mm -> load_icode -> 更新 mm/pgdir/name
  -> load_icode     : 建 VMA / 分配物理页 / 拷 ELF 段 / 清 bss / 建用户栈 / 改 tf
  -> 跳 __trapret   : sp 指向 current->tf
  -> sret           : SPP = 0 -> 回到 U 态，epc = e_entry
```

关键点在于 `kernel_execve` **不能写成普通函数返回**：它做完 `do_execve` 后，把 `sp` 指到已经改造成“用户态现场”的 `current->tf`，然后 `j __trapret`，复用 Lab3/Lab4 的中断返回路径完成特权级切换。这样“首次进入用户态”和“每次系统调用返回用户态”走的是同一段汇编，不需要再写一份特殊的切换代码。

`load_icode` 负责把 ELF 段变成真正的用户地址空间：每个 `PT_LOAD` 段先 `mm_map` 建 VMA（长度用 `p_memsz`，把 bss 一并圈进去），再逐页 `alloc_page + page_insert`，`filesz` 区间从 ELF 拷贝、`filesz~memsz` 区间保持清零；最后在 `USTACKTOP - USTACKSIZE` 建 256 页用户栈，并重置 trapframe。

用户程序在何时被预先加载、与常规 OS 的 exec/加载流程有什么区别，是 Lab5 的第二个 Challenge；完整分析见 4.8 节。

#### 核心实现

| 函数 | 关键动作 | 易错点 |
|---|---|---|
| `user_main` | `#ifdef TEST` 走 `KERNEL_EXECVE2`，否则 `KERNEL_EXECVE(hello)` | 宏展开后若 execve 失败必须 `panic`，不能 return，否则会掉回 `kernel_thread_entry` 再 `do_exit` |
| `kernel_execve` | `do_execve(name, strlen(name), binary, size)`；成功后 `mv sp, tf; j __trapret` | 不能 `return 0`；`tf` 必须指向内核栈顶那个 `current->tf` |
| `do_execve` | ①切回内核页表后释放旧 mm（`lsatp(boot_pgdir_pa)` → `set_mm_count=0` → `exit_mmap` → `put_pgdir` → `mm_destroy`）②`mm_create + setup_pgdir` ③`load_icode` ④`current->mm = new_mm`、`current->pgdir = PADDR(new_mm->pgdir)`、`lsatp + sfence.vma` 切到新页表、`set_proc_name` | `exit_mmap` 内有 `assert(mm_count == 0)`，必须先清零；PCB 存的是**物理**页目录地址，`mm->pgdir` 是内核虚拟地址，必须 `PADDR`；换页目录后 satp 不会自动更新，不 `lsatp` 就会用内核页表去跑用户地址 |
| `load_icode` | 校验 `ELF_MAGIC`/`e_phoff`；逐 `PT_LOAD` 段 `mm_map` + 逐页装入；清 bss；建 256 页用户栈；重置 `tf` | `tf->status = (sstatus & ~(SPP | SIE)) | SPIE`：SPP=0 回 U 态，SPIE=1 返回后开中断，SIE=0 保证 sret 前不被嵌套中断 |

`load_icode` 的循环骨架（只列关键分支）：

```c
for (每个 proghdr) {
    if (p_type != ELF_PT_LOAD) continue;
    mm_map(mm, p_va, p_memsz, vm_flags, NULL);           // VMA 覆盖 bss
    for (va = p_va; va < p_va + p_memsz; va += PGSIZE) { // 一页一页装
        page = alloc_page(); memset(page2kva(page), 0, PGSIZE);
        if (off < file_end) memcpy(...);                 // 文件部分
        page_insert(mm->pgdir, page, va, perm);          // perm 来自 p_flags
    }
}
mm_map(mm, USTACKTOP - USTACKSIZE, USTACKSIZE, VM_READ|VM_WRITE|VM_EXEC, NULL);
for (i = 0; i < USTACKPAGE; i++) { ... USTACKTOP - (i+1)*PGSIZE ... }
tf->epc = elf->e_entry; tf->gpr.sp = USTACKTOP;
```

#### Spec

```text
Pre-Condition:
  current 是一个内核线程（mm == NULL，tf 指向内核栈上的 trapframe）；
  binary 是内核镜像内一段合法 ELF，size 为其字节长度。

Post-Condition:
  current->mm 指向新 mm，current->pgdir = PADDR(mm->pgdir)；
  current->name 为程序名；
  current->tf->epc = e_entry、gpr.sp = USTACKTOP、status.SPP = 0、status.SPIE = 1；
  kernel_execve 不返回，CPU 经 __trapret + sret 进入 U 态执行用户代码。

Failure:
  e_magic != ELF_MAGIC / e_phnum == 0 / p_filesz > p_memsz -> -E_INVAL_ELF
  mm_create 或 setup_pgdir 失败                             -> -E_NO_MEM（并清理已建对象）
  alloc_page 或 page_insert 失败                            -> -E_NO_MEM（旧 mm 已释放，进程由调用方决定退出）
```

#### 使用的 Prompt

P03（见 `report/prompt.md`），覆盖 `user_main` / `kernel_execve` / `do_execve` / `load_icode`。

#### 验证状态

已完成，`make qemu` 与 `make grade` 中实际输出：

```text
kernel_execve: pid = 2, name = "hello".
Hello world!!.
I am process 2.
hello pass.
```

### 4.4 功能模块：进程退出处理

**负责人：**2411350-刘爽

#### 功能说明

本模块完成进程生命周期的后半段：`do_exit` 负责“自己退场”，`do_wait` 负责“父进程收尸”，`do_yield` 负责主动让出，`do_kill` 负责打上退出标记。

这套设计的关键是**退出与回收分离**：进程退出时不能顺手把自己的 PCB 也释放掉，因为父进程可能还想读它的退出码；于是 `do_exit` 只把自己变成 `PROC_ZOMBIE`，真正的 `kfree` 必须由父进程在 `do_wait` 里完成。同时为避免父进程先死导致孤儿进程无人回收，`do_exit` 会把自己所有孩子过继给 `initproc`（1 号进程常驻，负责兜底）。

```text
子进程 do_exit
  -> 释放 mm / pgdir
  -> flags |= PF_EXITING, exit_code = error_code
  -> 孩子过继给 initproc（若孩子已是僵尸则顺便唤醒 initproc）
  -> 父进程若睡在 WT_CHILD 上则唤醒它
  -> state = PROC_ZOMBIE; schedule();   // 永不返回

父进程 do_wait(pid, &code)
  -> 有僵尸孩子 : unhash -> remove_links -> put_kstack -> kfree，写回退出码
  -> 有活孩子   : state = PROC_SLEEPING, wait_state = WT_CHILD, schedule()
  -> 没孩子     : -E_BAD_PROC
```

#### 核心实现

| 函数 | 关键动作 | 易错点 |
|---|---|---|
| `do_exit` | 拒绝对 `idleproc/initproc` 调用；切回内核页表后释放 mm（`lsatp(boot_pgdir_pa)` → `set_mm_count=0` → `exit_mmap` → `put_pgdir` → `mm_destroy`）；`PF_EXITING`；过继孩子；唤醒父进程；置 `PROC_ZOMBIE`；`schedule()` | 必须先存 `exit_code` 再变僵尸；`parent` 可能为 `NULL`（idleproc 的孩子），判空；`wakeup_proc` 只能唤醒休眠进程；释放页目录前必须先把 satp 切回内核页表 |
| `do_wait` | 先校验 `code_store` 是用户可写地址；在 `proc_list` 里筛 `parent == current` 的孩子；僵尸则四步回收；有活孩子则睡 `WT_CHILD` 后 `goto repeat` | `kfree` 之后再读 `exit_code` 就是 use-after-free；成功回收一个僵尸返回 0（失败才返回负错误码） |
| `do_yield` | `current->need_resched = 1;` 然后 `schedule();` | Lab4 原始版本的 `trap.c` 时钟中断不置 `need_resched`；本实验 Trap 模块已补上定时器置位（spin/forktest 依赖抢占），但 `do_yield` 仍显式置位，不依赖下一次时钟中断 |
| `do_kill` | `find_proc(pid)` 校验；置 `PF_EXITING`；若目标是 `PROC_SLEEPING` 则唤醒 | 对已 `PF_EXITING` 或非法 pid 返回 `-E_INVAL`；测试要求 `do_kill(-1) == -E_INVAL` |

`do_wait` 的回收四步（顺序固定）：

```c
exit_code = zombie->exit_code;  // 先存退出码：kfree 之后就不能再读
unhash_proc(zombie);      // 1. 从 pid 哈希表摘除，find_proc 立刻查不到
remove_links(zombie);     // 2. 从 proc_list 与兄弟链摘除，nr_process--
put_kstack(zombie);       // 3. 归还 2 页内核栈
kfree(zombie);            // 4. 归还 PCB 本身
return 0;                 // 成功回收一个僵尸，ucore 约定返回 0
```

#### Spec

```text
Pre-Condition:
  do_exit: current != idleproc 且 current != initproc。
  do_wait: current 至少可能拥有子进程；code_store 若非空必须是用户可写地址。

Post-Condition:
  do_exit: current->state == PROC_ZOMBIE，mm == NULL，pgdir == boot_pgdir_pa，
           exit_code 已写入；孩子 parent 均指向 initproc；父进程被唤醒；不再返回。
  do_wait: 目标僵尸孩子已从哈希表/进程链表/内核栈/PCB 中彻底释放，
           *code_store 得到退出码，成功时返回 0（失败返回负错误码）。
  do_yield: current->need_resched == 1，随后 schedule()。
  do_kill: 目标 proc->flags 含 PF_EXITING，返回 0。

Failure:
  do_wait 无子进程                      -> -E_BAD_PROC
  do_wait code_store 非法               -> -E_INVAL
  do_kill pid 非法或目标已在退出中      -> -E_INVAL
  do_exit 被唤醒后发现 PF_EXITING       -> do_exit(-E_KILLED)
```

#### 使用的 Prompt

P05（见 `report/prompt.md`），覆盖 `do_wait` / `do_exit` / `do_yield` / `do_kill`。

#### 验证状态

已完成，`make grade` 中实际输出：

```text
[Test Process Control] PASS
waitpid 3 ok.
exit pass.
kill returns 0
wait returns 0
spin may pass.
I am child 31
forktest pass.
```

### 4.5 功能模块：GDB 调试系统调用与返回

**负责人：**2413423-王乐妍

#### 功能说明

本模块用 guest GDB（QEMU gdbstub）观察一次完整的系统调用往返：

```text
用户态 ecall (U) -> __alltraps -> trap_dispatch -> exception_handler
                 -> syscall -> sys_*
                 -> __trapret -> sret (回到 U)
```

`make debug` 以 `-s -S` 启动 QEMU 并停在复位向量，`make gdb` 加载 `bin/kernel` 符号后连接 `localhost:1234`。内核断点优先用于观察 `kern/syscall/syscall.c:syscall()` 的系统调用分发和 `sys_*` 内核语义；用户库断点用于观察 `ecall` 前的用户态参数和指令，需要额外加载 `obj/__user_hello.out`。两类断点用途不同，不能简单用同名 `break syscall` 代替。host GDB 跟踪 QEMU TCG 翻译属于延伸实验，本次以 guest GDB 的实测路径为准。

#### 核心实现

实际操作（截图见 `images/08_gdb_ecall.png`、`images/09_gdb_sret.png`）：

```text
make debug                 # 终端 A：QEMU 以 -s -S 暂停
make gdb                   # 终端 B：加载 bin/kernel 并连接 localhost:1234

(gdb) break kern/syscall/syscall.c:97
(gdb) continue
```

命中后观察“进入内核”的现场：

```text
sepc     0x8000a2        # 用户态那条 ecall 的地址
scause   0x8             # 8 = 用户态 ecall（U -> S）
sstatus  0x...6020       # SPP=0，说明 trap 来自 U 态
   0x8000a2:  ecall
#0 syscall () at kern/syscall/syscall.c:97
#1 exception_handler ... kern/trap/trap.c:157
#2 trap_dispatch ...    kern/trap/trap.c:185
#3 trap ...             kern/trap/trap.c:209
#4 __alltraps ...       kern/trap/trapentry.S:154
```

再在 `ecall` 的下一条用户指令下断，验证 `sret` 确实回到 U 态：

```text
(gdb) break *($sepc+4)
(gdb) continue
Breakpoint 2, 0x00000000008000a6 in ?? ()

pc        0x8000a6        # 用户地址
=> 0x8000a6:  sd a0,28(sp)   # ecall 之后的第一条用户指令
```

`scause=0x8` 与 `sepc -> ecall` 证明系统调用由 U 态发起；随后 `sepc+4` 落在用户地址，说明 `__trapret + sret` 正确恢复了用户调用现场。部分 GDB/QEMU 组合在 U 态查询 `sstatus` 会返回 `E14`，此时以 PC 回到用户地址和内核断点处保存的 `sstatus` 为证据。

#### Spec

```text
Pre-Condition:
  QEMU 以 -s -S 启动，guest GDB 可连接；
  用户程序已带有调试符号；
  host GDB 跟踪 QEMU TCG 为可选延伸。

Post-Condition:
  能观察到 ecall 的 U->S 切换；
  能观察到 sys_* 的实际调用；
  能观察到 sret 的 S->U 返回；
  形成 guest GDB 调试截图和调用路径记录。

Failure:
  断点地址必须对应正确的虚拟地址；
  同名符号（内核 syscall 与用户库 syscall）必须按文件限定；
  必须区分 guest 寄存器现场与 QEMU 模拟器状态。
```

#### 使用的 Prompt

P06（见 `report/prompt.md`），覆盖 U/S Trap 返回和 GDB 调试。

#### 验证状态

已完成，实测证据：

- `images/08_gdb_ecall.png`：断在 `syscall()`，`scause=0x8`、`sepc` 指向用户态 `ecall`，`bt` 显示 `__alltraps -> trap -> exception_handler -> syscall`；
- `images/09_gdb_sret.png`：`break *($sepc+4)` 命中用户地址 `0x8000a6`，`sstatus` SPP=0，说明已经 `sret` 返回 U 态。

### 4.6 功能模块：用户进程复制与地址空间复制

**负责人：**2411822-刘国全

#### 功能说明

本模块负责把父进程的用户地址空间复制成子进程的地址空间。普通 `fork` 不能只复制 PCB，还必须让子进程拥有独立的用户 VMA、页表和物理页副本；内核线程路径则继续共享内核页表。

核心链路：

```text
do_fork
  -> copy_mm
  -> mm_create
  -> setup_pgdir
  -> dup_mmap
  -> copy_range
  -> page_insert
```

#### 核心实现

`copy_range()` 位于 `kern/mm/pmm.c`，按页遍历源进程的地址范围：

1. 使用 `get_pte(from, start, 0)` 找到源页表项；
2. 如果源页有效，则取 `pte2page(*ptep)`；
3. 普通 fork 时分配新物理页并复制页内容；
4. 保持源 PTE 的 `PTE_U/PTE_R/PTE_W/PTE_X` 权限；
5. 通过 `page_insert(to, new_page, start, perm)` 建立子进程映射；
6. 失败时用 `unmap_range(to, begin, start)` 回收已建立的映射。

`dup_mmap()` 位于 `kern/mm/vmm.c`，遍历父进程的 VMA：

```text
for each vma in from->mmap_list
  -> vma_create(相同起止地址和权限)
  -> insert_vma_struct(to, new_vma)
  -> copy_range(to->pgdir, from->pgdir,
                vma->vm_start, vma->vm_end, false)
```

`copy_mm()` 位于 `kern/process/proc.c`：

- `current->mm == NULL`：内核线程路径，保持 `proc->mm = NULL`；
- `clone_flags & CLONE_VM`：共享父进程 `mm`，增加 `mm_count`；
- 普通用户 fork：
  - `mm_create()`
  - `setup_pgdir()`
  - `dup_mmap()`
  - `mm_count_inc()`
  - 设置 `proc->mm` 和 `proc->pgdir = PADDR(mm->pgdir)`。

`do_fork()` 负责整体资源组织的顺序：

```text
alloc_proc
  -> setup_kstack
  -> copy_mm
  -> copy_thread
  -> get_pid
  -> hash_proc
  -> set_links
  -> wakeup_proc
```

失败时按资源获得顺序逆序清理：内核栈失败释放 PCB，`copy_mm` 失败释放内核栈和 PCB。

#### Spec

```text
Pre-Condition:
  current->mm 为父进程地址空间；mm_create、setup_pgdir、page_insert 可用；
  start/end 按页对齐且属于用户虚拟地址范围。

Post-Condition:
  copy_range 在 to 页表中建立与 from 对应的页映射；
  普通 fork 时父子进程页内容独立；
  dup_mmap 复制父进程全部 VMA，保持地址范围和权限；
  copy_mm 正确选择共享 mm 或新建 mm；
  do_fork 成功返回子进程 pid，子进程首次返回到 forkret 链。

Failure:
  mm_create/setup_pgdir/alloc_page/page_insert 失败返回 -E_NO_MEM；
  copy_range 失败必须清理已建立的子进程映射；
  do_fork 失败必须按逆序释放内核栈和 PCB，不能留下半挂接进程。
```

#### 使用的 Prompt

对应 `report/prompt.md` 中的 **P04：用户进程复制与地址空间复制**。

#### 验证状态

已完成，`make grade` 中与 fork/地址空间相关的测试全部 OK：

```text
badsegment ... OK
faultread ... OK
faultreadkernel ... OK
testbss ... OK
badarg ... OK
forktest ... OK
```

选做的 `cowtest` 另跑 `make build-cowtest && make qemu`，输出 `cow pass.`。

### 4.7 Challenge 1：Copy-on-Write 与 Dirty COW 安全模拟

**负责人：**2411822-刘国全

#### 4.7.1 普通 COW 实现

普通 `fork` 直接复制用户页；COW 则让父子进程先共享只读物理页，只有当某个进程尝试写入时才复制该页。

实现要点：

1. `PTE_COW` 使用 `PTE_SOFT` 中的软件位标记 COW 页面。
2. `dup_mmap()` 调用 `copy_range(..., share=true)`，父子进程共享物理页。
3. `copy_range()` 共享路径清除 `PTE_W`，并在父子 PTE 上设置 `PTE_COW`，同时通过 `page_insert()` 增加页面引用计数。
4. `CAUSE_STORE_PAGE_FAULT` 进入 `do_pgfault()`。
5. `do_pgfault()` 找到 COW PTE，分配新页、复制旧页内容、建立可写映射，并减少旧页引用计数。
6. 只读页、非法地址和非 COW 页面不应被错误复制。

普通 COW 的安全不变量是：

```text
只要 PTE 仍指向共享页，PTE 就不能同时具有 PTE_W 和 PTE_COW 的有效写权限。
写共享页之前，必须先完成私有页复制和 PTE 替换。
```

测试程序 `user/cowtest.c` 的预期行为：

```text
父进程初始值 0x1234
子进程写入 0x5678
父进程仍应看到 0x1234
```

实际输出：

```text
cow parent initial value: 0x1234
cow child value after write: 0x5678
cow parent value after child write: 0x1234
cow pass.
```

#### 4.7.2 Dirty COW 背景

Dirty COW 是 Linux 的 CVE-2016-5195。其核心不是“复制时算错了一个数”，而是 COW 的权限/复制流程中存在竞争窗口：

```text
一个进程先把页面当作只读私有映射；
另一个执行路径在 COW 尚未正确完成时获得对底层共享页的写权限；
写入落到共享页而不是私有副本；
私有映射的进程或原文件随后观察到本不应出现的修改。
```

经典 Linux 场景借助 `madvise(MADV_DONTNEED)` 与缺页/写保护路径的竞争，使只读文件映射最终被写穿。其安全本质是：

```text
检查“是否需要 COW”
   与
执行“复制并替换 PTE”
   不是一个不可分割的操作。
```

#### 4.7.3 为什么 ucore Lab5 不能照搬 Linux 的复现方式

Lab5 与 Linux Dirty COW 环境不同：

- 没有文件映射和页缓存；
- 没有 `madvise(MADV_DONTNEED)`；
- 当前实验主要运行在单核 QEMU 上；
- Trap 进入内核后 `SIE=0`，`do_pgfault()` 执行期间不会被同一个 CPU 上的定时器抢占；
- 没有 Linux 那种 `get_user_pages` 与 COW 写保护的并发路径。

因此不能在本实验里原样复刻 Linux 的内核竞争，但可以**安全地模拟它破坏的核心语义**：COW 处理函数错误地把共享页直接改成可写，而没有先复制。这样不会影响默认系统，却能用测试证明“共享页被写穿”这一后果。

#### 4.7.4 受控漏洞模拟

在 `do_pgfault()` 中增加一个默认关闭的编译分支：

```c
#ifdef DIRTY_COW_VULNERABLE
    uint32_t vulnerable_perm =
        (*ptep & (PTE_U | PTE_R | PTE_X)) | PTE_W;
    *ptep = pte_create(page2ppn(old_page), vulnerable_perm);
    tlb_invalidate(mm->pgdir, ROUNDDOWN(addr, PGSIZE));
    return 0;
#endif

    /* 默认安全路径：先 alloc_page + memcpy，再 page_insert */
```

该错误分支故意违反 COW 不变量：

```text
共享页引用计数仍然大于 1
但当前进程 PTE 被直接改成可写
没有复制物理页
```

它不会在正常的 `make grade` 构建中出现，因为 `DIRTY_COW_VULNERABLE` 默认未定义。只有显式编译演示版本时才启用，因而属于**受控、可回退的安全模拟**，不是在提交的默认内核里留下可利用漏洞。

#### 4.7.5 测试用例

新增 `user/dirtycowtest.c`：

```text
父进程有一个全局变量 shared_value = 0x1234
fork 后子进程写入 shared_value = 0x5678
父进程 wait 后读取 shared_value
```

安全 COW 应该看到：

```text
dirtycow parent value after child write: 0x1234
dirtycow safe: parent keeps a private COW page.
```

故意启用错误分支时应该看到：

```text
dirtycow parent value after child write: 0x5678
dirtycow vulnerable: child changed the shared page.
```

第二组输出证明子进程的写操作穿透到了父进程的共享页，模拟了 Dirty COW 的后果。

#### 4.7.6 运行方法与实测结果

安全路径（默认）：

```bash
cd code
make clean
make build-dirtycowtest
make qemu
```

实测输出：

```text
dirtycow parent value after child write: 0x1234
dirtycow safe: parent keeps a private COW page.
```

![Dirty COW 安全运行](images/10_dirtycow_safe.png)

受控漏洞路径：

```bash
cd code
make clean
make build-dirtycowtest DEFS+=-DDIRTY_COW_VULNERABLE
make qemu
```

实测输出：

```text
dirtycow parent value after child write: 0x5678
dirtycow vulnerable: child changed the shared page.
```

![Dirty COW 受控漏洞运行](images/11_dirtycow_vulnerable.png)

#### 4.7.7 实现与测试代码（完整）

PTE 标记定义（`kern/mm/mmu.h`）：

```c
#define PTE_SOFT 0x300
#define PTE_COW  0x100
```

`copy_range()` 的完整实现（`kern/mm/pmm.c`）：

```c
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share)
{
    assert(start % PGSIZE == 0 && end % PGSIZE == 0);
    assert(USER_ACCESS(start, end));

    uintptr_t begin = start;
    do
    {
        pte_t *ptep = get_pte(from, start, 0);
        if (ptep == NULL)
        {
            start = ROUNDDOWN(start + PTSIZE, PTSIZE);
            continue;
        }

        if (*ptep & PTE_V)
        {
            struct Page *page = pte2page(*ptep);
            uint32_t perm = *ptep & (PTE_U | PTE_R | PTE_W | PTE_X);

            if (share)
            {
                pte_t old_pte = *ptep;
                uint32_t cow_perm = (*ptep & (PTE_U | PTE_R | PTE_X)) | PTE_COW;

                // Both parent and child see the page as read-only COW.
                *ptep = pte_create(page2ppn(page), cow_perm);
                tlb_invalidate(from, start);

                if (page_insert(to, page, start, cow_perm) != 0)
                {
                    // Restore the parent mapping if the child mapping fails.
                    *ptep = old_pte;
                    tlb_invalidate(from, start);
                    goto failed;
                }
            }
            else
            {
                struct Page *new_page = alloc_page();
                if (new_page == NULL)
                {
                    goto failed;
                }
                memcpy(page2kva(new_page), page2kva(page), PGSIZE);
                if (page_insert(to, new_page, start, perm) != 0)
                {
                    free_page(new_page);
                    goto failed;
                }
            }
        }
        start += PGSIZE;
    } while (start != 0 && start < end);

    return 0;

failed:
    if (start > begin)
    {
        unmap_range(to, begin, start);
    }
    return -E_NO_MEM;
}
```

`do_pgfault()` 的完整实现（`kern/mm/vmm.c`，包含默认关闭的 Dirty COW 受控漏洞分支）：

```c
int do_pgfault(struct mm_struct *mm, uint32_t error_code, uintptr_t addr)
--------------
  vma related functions:
   global functions
     struct vma_struct * vma_create (uintptr_t vm_start, uintptr_t vm_end,...)
     void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma)
     struct vma_struct * find_vma(struct mm_struct *mm, uintptr_t addr)
   local functions
     inline void check_vma_overlap(struct vma_struct *prev, struct vma_struct *next)
---------------
   check correctness functions
     void check_vmm(void);
     void check_vma_struct(void);
     void check_pgfault(void);
*/

static void check_vmm(void);
static void check_vma_struct(void);

// mm_create -  alloc a mm_struct & initialize it.
struct mm_struct *
mm_create(void)
{
    struct mm_struct *mm = kmalloc(sizeof(struct mm_struct));

    if (mm != NULL)
    {
        list_init(&(mm->mmap_list));
        mm->mmap_cache = NULL;
        mm->pgdir = NULL;
        mm->map_count = 0;

        mm->sm_priv = NULL;

        set_mm_count(mm, 0);
        lock_init(&(mm->mm_lock));
    }
    return mm;
}

// vma_create - alloc a vma_struct & initialize it. (addr range: vm_start~vm_end)
struct vma_struct *
vma_create(uintptr_t vm_start, uintptr_t vm_end, uint32_t vm_flags)
{
    struct vma_struct *vma = kmalloc(sizeof(struct vma_struct));

    if (vma != NULL)
    {
        vma->vm_start = vm_start;
        vma->vm_end = vm_end;
        vma->vm_flags = vm_flags;
    }
    return vma;
}

// find_vma - find a vma  (vma->vm_start <= addr <= vma_vm_end)
struct vma_struct *
find_vma(struct mm_struct *mm, uintptr_t addr)
{
    struct vma_struct *vma = NULL;
    if (mm != NULL)
    {
        vma = mm->mmap_cache;
        if (!(vma != NULL && vma->vm_start <= addr && vma->vm_end > addr))
        {
            bool found = 0;
            list_entry_t *list = &(mm->mmap_list), *le = list;
            while ((le = list_next(le)) != list)
            {
                vma = le2vma(le, list_link);
                if (vma->vm_start <= addr && addr < vma->vm_end)
                {
                    found = 1;
                    break;
                }
            }
            if (!found)
            {
                vma = NULL;
            }
        }
        if (vma != NULL)
        {
            mm->mmap_cache = vma;
        }
    }
    return vma;
}

// check_vma_overlap - check if vma1 overlaps vma2 ?
static inline void
check_vma_overlap(struct vma_struct *prev, struct vma_struct *next)
{
    assert(prev->vm_start < prev->vm_end);
    assert(prev->vm_end <= next->vm_start);
    assert(next->vm_start < next->vm_end);
}

// insert_vma_struct -insert vma in mm's list link
void insert_vma_struct(struct mm_struct *mm, struct vma_struct *vma)
{
    assert(vma->vm_start < vma->vm_end);
    list_entry_t *list = &(mm->mmap_list);
    list_entry_t *le_prev = list, *le_next;

    list_entry_t *le = list;
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *mmap_prev = le2vma(le, list_link);
        if (mmap_prev->vm_start > vma->vm_start)
        {
            break;
        }
        le_prev = le;
    }

    le_next = list_next(le_prev);

    /* check overlap */
    if (le_prev != list)
    {
        check_vma_overlap(le2vma(le_prev, list_link), vma);
    }
    if (le_next != list)
    {
        check_vma_overlap(vma, le2vma(le_next, list_link));
    }

    vma->vm_mm = mm;
    list_add_after(le_prev, &(vma->list_link));

    mm->map_count++;
}

// mm_destroy - free mm and mm internal fields
void mm_destroy(struct mm_struct *mm)
{
    assert(mm_count(mm) == 0);

    list_entry_t *list = &(mm->mmap_list), *le;
    while ((le = list_next(list)) != list)
    {
        list_del(le);
        kfree(le2vma(le, list_link)); // kfree vma
    }
    kfree(mm); // kfree mm
    mm = NULL;
}

int mm_map(struct mm_struct *mm, uintptr_t addr, size_t len, uint32_t vm_flags,
           struct vma_struct **vma_store)
{
    uintptr_t start = ROUNDDOWN(addr, PGSIZE), end = ROUNDUP(addr + len, PGSIZE);
    if (!USER_ACCESS(start, end))
    {
        return -E_INVAL;
    }

    assert(mm != NULL);

    int ret = -E_INVAL;

    struct vma_struct *vma;
    if ((vma = find_vma(mm, start)) != NULL && end > vma->vm_start)
    {
        goto out;
    }
    ret = -E_NO_MEM;

    if ((vma = vma_create(start, end, vm_flags)) == NULL)
    {
        goto out;
    }
    insert_vma_struct(mm, vma);
    if (vma_store != NULL)
    {
        *vma_store = vma;
    }
    ret = 0;

out:
    return ret;
}

//lab5 function3 2411822
int
dup_mmap(struct mm_struct *to, struct mm_struct *from)
{
    assert(to != NULL && from != NULL);

    list_entry_t *list = &(from->mmap_list);
    list_entry_t *le = list;
    while ((le = list_next(le)) != list)
    {
        struct vma_struct *vma = le2vma(le, list_link);
        struct vma_struct *new_vma = vma_create(vma->vm_start,
                                                vma->vm_end,
                                                vma->vm_flags);
        if (new_vma == NULL)
        {
            return -E_NO_MEM;
        }
        insert_vma_struct(to, new_vma);

        if (copy_range(to->pgdir, from->pgdir, vma->vm_start,
                       vma->vm_end, 1) != 0)
        {
            return -E_NO_MEM;
        }
    }
    return 0;
}

//lab5 function3 2411822 COW page fault
int do_pgfault(struct mm_struct *mm, uint32_t error_code, uintptr_t addr)
{
    if (mm == NULL || error_code != CAUSE_STORE_PAGE_FAULT)
    {
        return -E_INVAL;
    }

    struct vma_struct *vma = find_vma(mm, addr);
    if (vma == NULL || !(vma->vm_flags & VM_WRITE))
    {
        return -E_INVAL;
    }

    pte_t *ptep = get_pte(mm->pgdir, addr, 0);
    if (ptep == NULL || !(*ptep & PTE_V) || !(*ptep & PTE_COW))
    {
        return -E_INVAL;
    }

    struct Page *old_page = pte2page(*ptep);

#ifdef DIRTY_COW_VULNERABLE
    /*
     * Dirty-COW 安全模拟：这是故意保留的错误分支，仅在显式定义
     * DIRTY_COW_VULNERABLE 时编译。它错误地把共享 COW 页直接改成可写，
     * 而没有先复制，因而会让另一个进程观察到本进程的写入。
     * 默认 make grade 不定义该宏，仍走下面的安全 COW 路径。
     */
    uint32_t vulnerable_perm = (*ptep & (PTE_U | PTE_R | PTE_X)) | PTE_W;
    *ptep = pte_create(page2ppn(old_page), vulnerable_perm);
    tlb_invalidate(mm->pgdir, ROUNDDOWN(addr, PGSIZE));
    return 0;
#endif

    struct Page *new_page = alloc_page();
    if (new_page == NULL)
    {
        return -E_NO_MEM;
    }

    memcpy(page2kva(new_page), page2kva(old_page), PGSIZE);
    uint32_t perm = (*ptep & (PTE_U | PTE_R | PTE_X)) | PTE_W;
    if (page_insert(mm->pgdir, new_page, ROUNDDOWN(addr, PGSIZE), perm) != 0)
    {
        free_page(new_page);
        return -E_NO_MEM;
    }
    return 0;
}
```

普通 COW 测试程序（`user/cowtest.c`）：

```c
#include <stdio.h>
#include <ulib.h>

int
main(void)
{
    int pid;
    int value = 0x1234;
    int code = -1;

    cprintf("cow parent initial value: 0x%x\n", value);
    pid = fork();
    if (pid < 0)
    {
        panic("cow fork failed: %d", pid);
    }

    if (pid == 0)
    {
        value = 0x5678;
        cprintf("cow child value after write: 0x%x\n", value);
        exit(0);
    }

    if (waitpid(pid, &code) != 0 || code != 0)
    {
        panic("cow child wait failed, code=%d", code);
    }

    cprintf("cow parent value after child write: 0x%x\n", value);
    assert(value == 0x1234);
    cprintf("cow pass.\n");
    return 0;
}
```

Dirty COW 安全模拟测试程序（`user/dirtycowtest.c`）：

```c
#include <ulib.h>
#include <stdio.h>
#include <syscall.h>

static volatile uint32_t shared_value = 0x1234;

int
main(void) {
    int pid = fork();

    if (pid == 0) {
        shared_value = 0x5678;
        exit(0);
    }

    assert(pid > 0);
    int code = 0;
    assert(waitpid(pid, &code) == 0);

    cprintf("dirtycow parent value after child write: 0x%x\n", shared_value);
    if (shared_value == 0x1234) {
        cprintf("dirtycow safe: parent keeps a private COW page.\n");
        return 0;
    }

    cprintf("dirtycow vulnerable: child changed the shared page.\n");
    return 1;
}
```

#### 4.7.8 COW/Dirty COW 状态转换

```text
S0  Private-Writable
    PTE: V=1, W=1, COW=0
    refcount=1

        fork / copy_range(share=true)
                  |
                  v
S1  Shared-ReadOnly-COW
    PTE: V=1, W=0, COW=1
    refcount>=2

        store page fault
           /            \
          /              \
  安全路径             错误模拟路径
   /                      \
  v                        v
S2 Private-COW-Page      S3 Shared-Writable-Bug
   V=1,W=1,COW=0            V=1,W=1,COW=0
   新页 ref=1               旧共享页 ref>=2
   父进程数据不变            父进程数据被修改

        unmap / refcount-- / refcount=0
                         |
                         v
                       Freed
```

对应状态机定义：

| 状态 | PTE/引用计数特征 | 含义 |
|---|---|---|
| `S0 Private-Writable` | `W=1, COW=0, ref=1` | 进程私有可写页 |
| `S1 Shared-ReadOnly-COW` | `W=0, COW=1, ref>=2` | fork 后父子共享只读页 |
| `S2 Private-COW-Page` | `W=1, COW=0, ref=1` | 正确写时复制后的私有页 |
| `S3 Shared-Writable-Bug` | `W=1, COW=0, ref>=2` | Dirty COW 模拟中的错误共享可写页 |
| `S4 Freed` | `ref=0` | 最后一个映射释放后的物理页 |

| 当前状态 | 事件 | 条件 | 动作 | 下一状态 |
|---|---|---|---|---|
| `S0` | `fork` | `share=true` | 清 `W`、置 `COW`、增加映射 | `S1` |
| `S1` | store page fault | 合法 VMA 且 PTE_COW | 分配、复制、替换 PTE | `S2` |
| `S1` | store page fault | 受控漏洞宏开启 | 直接把共享页改为可写 | `S3`（错误） |
| `S1/S2/S3` | `unmap` | `ref>1` | 删除当前 PTE、`ref--` | 原共享状态 |
| `S1/S2/S3` | `unmap` | `ref==1` | 删除 PTE、释放物理页 | `S4` |

安全实现中 `S1 -> S2` 必须先完成：

```text
alloc new page
copy old page
page_insert(new page, W=1, COW=0)
page_remove_pte(old page)
```

错误模拟则是错误的：

```text
直接修改当前 PTE，令 W=1
旧共享页没有复制
```

#### 4.7.9 修复原则与结论

Dirty COW 的修复原则是：

1. COW 判断和 PTE 权限修改必须在同一受保护临界区；
2. 在共享页仍被多个进程引用时，永不直接设置可写；
3. 必须先分配并复制新页，再替换 PTE；
4. 替换后减少旧页引用计数并刷新 TLB；
5. 失败时保留原只读 COW 映射，不能留下半更新状态；
6. 多核环境下要使用锁/原子操作保证检查和替换的原子性。

本实验用 `DIRTY_COW_VULNERABLE` 做受控反例，用默认安全路径和 `dirtycowtest` 做正向验证。两者结合满足 Challenge 对“错误模拟、解决方案、测试和状态转换”的要求。

#### 4.7.10 Challenge 1 Spec 与 Prompt

```text
Pre-Condition:
  普通 fork 的所有用户页都已建立 VMA 和 PTE；
  父子进程可共享只读 COW 页；
  DIRTY_COW_VULNERABLE 默认未定义。

Post-Condition:
  cowtest 父进程数据保持 0x1234；
  dirtycowtest 安全构建保持 0x1234；
  显式开启 DIRTY_COW_VULNERABLE 后，受控构建能观察到 0x5678；
  默认 make grade 仍为 130/130。

Failure:
  共享页 refcount > 1 时直接置 PTE_W；
  COW 写异常没有复制或 TLB 未刷新；
  错误分支被默认编译进提交内核。
```

对应 Prompt：`P07`（普通 COW）、`P07-b`（Dirty COW 安全模拟），见 `report/prompt.md`。

### 4.8 Challenge 2：用户程序何时被预先加载

**负责人：**2411822-刘国全

#### 4.8.1 加载发生在编译/链接阶段

Lab5 的用户程序不是运行时从磁盘读出的，而是在**编译和链接内核镜像时**被嵌入内核。

Makefile 使用：

```text
--format=binary
```

把 `obj/user/*.out` 当作二进制目标文件链接进 `bin/kernel`。链接器为每个用户 ELF 生成符号：

```text
_binary_obj___user_hello_out_start
_binary_obj___user_hello_out_size
```

因此：

```text
编译用户程序
  -> 生成 obj/user/hello.out
  -> 作为二进制段链接进 bin/kernel
  -> objcopy 得到 bin/ucore.img
  -> QEMU 加载 bin/ucore.img 时用户程序随内核镜像一起进入物理内存
```

#### 4.8.2 运行时到底做了什么

`load_icode()` 运行时并不访问文件系统，也不从磁盘读取 ELF。它接收的 `binary` 已经是内核镜像中的一段内存：

```text
binary -> elfhdr
       -> program headers
       -> PT_LOAD 段
       -> alloc_page + memcpy + page_insert
```

然后构造：

```text
current->mm       新用户地址空间
current->pgdir    新页表
current->tf->epc  ELF e_entry
current->tf->gpr.sp = USTACKTOP
current->tf->status.SPP = 0
```

最后由 `kernel_execve -> __trapret -> sret` 进入用户程序入口。

#### 4.8.3 与常规操作系统加载的区别

| 项目 | 常规 OS 的 exec | ucore Lab5 |
|---|---|---|
| 程序来源 | 文件系统路径 | 内核镜像内的二进制段 |
| ELF 读取 | VFS/页缓存/磁盘 | 直接访问内核镜像内存 |
| 地址空间建立 | loader 按 ELF 段映射文件页 | `load_icode` 分配物理页并复制 |
| 动态链接 | 用户态动态加载器参与 | 无 |
| 程序替换 | 可以从磁盘换另一个 ELF | 只能从预嵌入集合中选择 |
| 主要目的 | 完整进程执行环境 | 先验证用户态/系统调用/Trap 链路 |

#### 4.8.4 实验这样设计的原因

1. Lab5 之前还没有文件系统、块设备驱动和 VFS。
2. 若 `exec` 必须按路径读磁盘，第一个用户进程就无法启动。
3. 嵌入内核镜像可以让加载过程只依赖内存和页表，便于聚焦系统调用、Trap 和进程生命周期。
4. 代价是所有用户程序都进入内核镜像，镜像变大，不能动态替换程序，也不支持真正的文件执行语义。

#### 4.8.5 结论

本题的准确回答是：

> 用户程序在编译/链接阶段通过 `--format=binary` 被嵌入内核镜像，QEMU 加载内核时一起进入物理内存；运行时 `load_icode` 只把这段已在内核内存中的 ELF 内容复制到新建的用户地址空间，并不从文件系统读取。常规 OS 则会在 exec 时按路径通过 VFS/页缓存读取 ELF 并建立映射。这样简化是因为 Lab5 尚未实现文件系统，课程希望先完成用户态、系统调用和进程生命周期主线。

#### 4.8.6 Challenge 2 Spec 与 Prompt

```text
Pre-Condition:
  用户程序已编译为 obj/user/*.out；
  Makefile 使用 --format=binary 将其链接进内核镜像。

Post-Condition:
  bin/kernel 中含 _binary_obj___user_*_out_start/size；
  QEMU 加载镜像时用户程序随内核进入物理内存；
  load_icode 运行时从内核内存复制 ELF，不访问文件系统。

Failure:
  把预加载误说成运行时从磁盘读取；
  忽略 VFS/页缓存/动态链接与课程嵌入方式的差异；
  忽略镜像变大、无法动态替换程序等代价。
```

对应 Prompt：`P07-c`，见 `report/prompt.md`。

---

## 五、测试与验证

### 5.1 测试环境说明

测试在 WSL2（Ubuntu 22.04）+ QEMU 4.1.1 调试版 + riscv64-unknown-elf 工具链中执行，内存 128 MB。评分项与判定逻辑保持课程版本不变，仅将 `code/Makefile` 和 `code/tools/grade.sh` 使用的 QEMU 可执行文件固定为课程调试版：

```bash
make clean && make
make grade
```

`make grade` 会把 `code/` 复制到 `/tmp/lab5_grade`，注入 `tools/test_lab5.c`，逐个编译并运行 13 个测试程序、比对串口输出。最终结果：

```text
Total Score: 130/130
```

`code/Makefile` 和 `code/tools/grade.sh` 中使用的 QEMU 均已指向课程调试版；评分项和判定逻辑没有修改。若使用系统 QEMU 5.1 自带的 OpenSBI 0.7，SBI shutdown 可能触发 M 态 store access fault（`mcause=0x7`、`mtval=0x100000`），这是模拟器收尾环境问题，不影响评分脚本和内核功能。

评分曾偶发 `123/130`，日志表现为 `forktest` 的 `I am child 0` 一整行
被其他子进程输出拆开。根因是用户态 `cprintf` 逐字符执行 `sys_putc`，
时钟抢占可能发生在两个字符的系统调用之间。修复方式是：用户态格式化时
先写入 128 字节缓冲，换行或缓冲满时通过新增的 `SYS_puts` 一次提交，内核
在一次系统调用内完成输出。与此同时，首次从内核线程通过人工 trapframe
进入用户态时清除 `sstatus.SIE`，并让 `RESTORE_ALL` 在写回 `sstatus` 前
设置好 `sscratch`，避免 `sret` 前被嵌套中断覆盖 `sepc/sstatus`。修复后
完整评分连续通过，且 `forktest` 单独重复 20 次均得到完整的 32 行子进程
输出。

### 5.2 测试矩阵

| 测试 | 验证内容 | 结果 |
|------|----------|------|
| `badsegment` | 用户段错误与地址空间 | OK |
| `divzero` | 用户除零异常 | OK |
| `softint` | 用户态非法中断/异常 | OK |
| `faultread` | 用户缺页/非法读 | OK |
| `faultreadkernel` | 用户访问内核地址 | OK |
| `hello` | 首个用户进程与 ELF 装载 | OK |
| `testbss` | bss 清零与越界写 | OK |
| `pgdir` | `sys_pgdir` + `print_pgdir` | OK |
| `yield` | `do_yield` 主动让出 | OK |
| `badarg` | `wait`/`waitpid` 参数检查 | OK |
| `exit` | 退出、等待、僵尸回收 | OK |
| `spin` | `do_kill` 与时钟抢占 | OK |
| `forktest` | 并发 `do_fork`、等待回收与整行串口输出 | OK |
| `cowtest`（选做） | COW 写时复制 | `cow pass.` |
| `dirtycowtest`（选做，安全） | COW 私有页隔离 | 父进程保持 `0x1234` |
| `dirtycowtest`（选做，受控漏洞） | 模拟共享页被写穿 | 父进程观察到 `0x5678` |

### 5.3 测试截图

`make qemu` 运行默认 hello 程序：

![make qemu 启动](images/01_qemu_hello_boot.png)

![hello 通过](images/02_qemu_hello_pass.png)

`make grade` 的编译过程与全部测试结果（含最终 130/130）：

![grade 编译](images/03_grade_build.png)

![grade 全部测试通过](images/04_grade_tests.png)

COW Challenge 运行结果：

![cowtest 运行](images/06_cowtest_1.png)

![cowtest cow pass](images/07_cowtest_2.png)

`dirtycowtest` 的文本实测结果已写入 4.7 节：安全构建输出
`dirtycow safe`，显式定义 `DIRTY_COW_VULNERABLE` 的受控构建输出
`dirtycow vulnerable`。

Dirty COW 安全运行与受控漏洞运行：

![Dirty COW 安全运行](images/10_dirtycow_safe.png)

![Dirty COW 受控漏洞运行](images/11_dirtycow_vulnerable.png)

GDB 调试截图见 4.5 节（`images/08_gdb_ecall.png`、`images/09_gdb_sret.png`）。

---

## 六、实验总结与收获

### 6.1 对操作系统的理解

Lab5 的关键是“用户态入口、系统调用入口、地址空间复制和进程生命周期”四层协作。用户程序通过 `ecall` 请求内核服务，内核通过 `sys_*` 转换为 `do_*`，再由进程管理和内存管理完成实际操作。

### 6.2 AI 协作开发经验

Prompt 应明确数据结构和失败路径。例如 `copy_range` 必须说明页权限、引用计数和候选页复制；`load_icode` 必须说明 ELF 入口、用户栈和 `sstatus` 的配置。

多轮迭代比“一次生成成功”更接近真实协作：系统调用模块的初版在分发表之前调用 `sys_*`，编译器直接报隐式声明；第二轮补前置声明后才通过。说明提示词除了描述功能，还应约束“分发表与函数定义的先后顺序”“`static` 作用域”这类工程细节。

联调阶段还暴露了三个跨模块问题，均由王乐妍在整机测试中定位并修复，代码分别落在 `proc.c`、`pmm.c`：

- `proc_run()` 用 `SATP64_MODE`（它是 `0xF...` 掩码，不是模式值）写 `satp`，MODE=0xF 被硬件忽略，切换到新页表不生效，导致 fork 后父子进程用错页表；
- `do_wait()` 成功回收僵尸时返回子进程 pid，而用户库约定成功返回 0，`exit`/`badarg`/`spin`/`forktest` 的断言全部失败；
- `print_pgdir()` 把 1GiB 叶子页表项当作下级页表指针，`KADDR` 得到非规范地址并触发 load access fault。

三者的共同经验是：单模块“编译通过”不等于语义正确，返回值约定、页表模式位和页表层级都必须靠整机 `make grade` 验证。

### 6.3 本实验涉及的重要知识点及对应 OS 原理

| 实验知识点 | 对应 OS 原理 | 含义与关系 | 本实验的简化/差异 |
|---|---|---|---|
| U/S Trap 与 `sstatus/sscratch/sret` | 特权级切换、中断上下文 | Trap 保存用户现场，内核处理后恢复并返回低特权级 | 只使用单核、固定 Trapframe，无完整硬件中断控制器抽象 |
| 系统调用分发表 | 受保护的过程调用/系统调用 ABI | 用户通过 `ecall` 把请求交给内核，内核按编号分发 | 参数和寄存器约定固定，未实现完整 POSIX 系统调用集 |
| ELF 装载与首次用户态执行 | 程序加载器、地址空间建立 | `load_icode` 建立 VMA、页表和用户栈，`sret` 到入口 | 用户程序预嵌入内核镜像，不经过文件系统 |
| `fork/copy_mm/copy_range` | 进程复制、地址空间隔离 | 子进程复制 PCB、上下文和虚拟内存，父进程返回 pid、子进程返回 0 | 当前用 COW 取代完整物理页复制，尚未实现共享文件映射 |
| COW 与写时复制写异常 | 虚拟内存、页错误处理 | 共享只读页在写异常时复制为私有页，保证进程隔离 | 只处理 COW store fault，没有完整按需分页和页替换 |
| Dirty COW 的检查/替换竞争 | 内核并发、原子性和安全不变量 | COW 判断与 PTE 替换必须不可分割，否则可写穿共享页 | 单核下用受控宏模拟错误语义，不复制 Linux 的真实 SMP 竞争 |
| 进程退出、僵尸与 wait | 进程生命周期、父子关系和资源回收 | 退出进程释放用户 mm，僵尸由父进程 wait 回收 PCB/内核栈 | 没有完整信号、作业控制和多线程线程组 |
| 时钟中断与 `need_resched` | 抢占式调度、就绪队列 | 时钟中断设置重调度标志，`schedule` 选择下一个进程 | 当前只有简单 round-robin，无优先级和公平调度策略 |
| TLB、`satp` 与 `sfence.vma` | 地址翻译和地址空间切换 | 切页表必须更新 `satp` 并刷新旧翻译 | QEMU 软件模拟，TLB 行为与真实硬件时序不完全相同 |
| 串口并发输出 | 临界区、设备抽象和 I/O 原子性 | 多进程输出需要按行/按缓冲区串行化 | 当前用 `SYS_puts` 的 Trap 临界区，不是完整 VFS write 和 console lock |

### 6.4 本实验未覆盖的重要 OS 知识点

真实多核调度、文件系统、设备驱动、完整信号处理、缺页性能优化、页替换、完整 VFS 文件语义和用户态调试器支持。

---

## 七、提交检查

### 7.1 必做功能审计

| 要求 | 代码位置 | 状态 |
|---|---|---|
| `exception_handler` / `syscall` / 全部 `sys_*` | `kern/trap/trap.c`、`kern/syscall/syscall.c` | 已实现 |
| `alloc_proc`、`kernel_thread`、`do_fork`、`copy_thread` | `kern/process/proc.c` | 已实现 |
| `copy_mm`、`dup_mmap`、`copy_range` | `proc.c`、`vmm.c`、`pmm.c` | 已实现 |
| `init_main`、`user_main`、`kernel_execve` | `proc.c` | 已实现 |
| `do_execve`、`load_icode` | `proc.c` | 已实现 |
| `do_wait`、`do_exit`、`do_yield`、`do_kill` | `proc.c` | 已实现 |
| U/S 双向 `RESTORE_ALL` | `kern/trap/trapentry.S` | 已实现 |
| GDB 分支任务 | `report.md` 4.5、`images/08/09` | 已完成 |
| Challenge 1 COW + Dirty COW | `pmm.c`、`vmm.c`、`user/cowtest.c`、`user/dirtycowtest.c` | 已实现 |
| Challenge 2 预加载分析 | `report.md` 4.8 | 已完成 |

### 7.2 提交清单

- [x] 代码中的 `YOUR CODE` 已替换为学号
- [x] 所有实验要求函数已实现并有对应验证
- [x] `make grade` 通过（130/130）
- [x] `report/report.md` 完成，包含 Spec、Prompt、Bug、知识点和 Challenge
- [x] `report/prompt.md` 完成，包含 P01~P09 的迭代记录
- [x] Challenge 1 的完整代码、测试、设计报告和状态转换已写入 4.7 节
- [x] Challenge 2 的预加载分析已写入 4.8 节
- [x] Dirty COW 安全/漏洞两种运行截图已放入 `report/images/`
