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

`tools/inject.py` 会在 `proc_init` 末尾注入 `test_lab5_process_create()`，待三个模块合并后由 `make grade` 验证：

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
getpid / putc / pgdir
```

`sys_wait`、`sys_exec` 等涉及用户指针的接口必须先检查用户地址；`sys_putc` 通过内核控制台输出字符；`sys_pgdir` 用于打印当前页表。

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

#### 使用的 Prompt

P02（见 `report/prompt.md`），覆盖 `exception_handler`、`syscall` 和 `sys_*`。

#### 验证状态

代码结构已确定，待系统调用模块合并后验证：

```text
[Test Syscall] PASS
pgdir pass.
```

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

用户程序是如何被“预先加载”的（思考题）：Makefile 在链接内核时用 `--format=binary` 把 `obj/user/*.out` 直接当成目标文件塞进内核镜像，符号名形如 `_binary_obj___user_hello_out_start`。于是用户二进制在**编译期**就与内核同处一个镜像，QEMU 加载内核时它随内核一起进内存；`load_icode` 并不“读文件”，只是把这段已在内核镜像里的字节复制到新 `mm` 的物理页。常规 OS 则是在 exec 时按路径查文件系统、从磁盘/页缓存读 ELF 再映射。实验这样做的原因是：Lab5 之前还没有文件系统和块设备驱动，若要求 exec 读磁盘，第一个用户进程将无法启动；代价是所有用户程序体积都被计入内核镜像，且无法动态替换，属于实验环境的简化。

#### 核心实现

| 函数 | 关键动作 | 易错点 |
|---|---|---|
| `user_main` | `#ifdef TEST` 走 `KERNEL_EXECVE2`，否则 `KERNEL_EXECVE(hello)` | 宏展开后若 execve 失败必须 `panic`，不能 return，否则会掉回 `kernel_thread_entry` 再 `do_exit` |
| `kernel_execve` | `do_execve(name, strlen(name), binary, size)`；成功后 `mv sp, tf; j __trapret` | 不能 `return 0`；`tf` 必须指向内核栈顶那个 `current->tf` |
| `do_execve` | ①切回内核页表后释放旧 mm（`lsatp(boot_pgdir_pa)` → `set_mm_count=0` → `exit_mmap` → `put_pgdir` → `mm_destroy`）②`mm_create + setup_pgdir` ③`load_icode` ④`current->mm = new_mm`、`current->pgdir = PADDR(new_mm->pgdir)`、`lsatp + sfence.vma` 切到新页表、`set_proc_name` | `exit_mmap` 内有 `assert(mm_count == 0)`，必须先清零；PCB 存的是**物理**页目录地址，`mm->pgdir` 是内核虚拟地址，必须 `PADDR`；换页目录后 satp 不会自动更新，不 `lsatp` 就会用内核页表去跑用户地址 |
| `load_icode` | 校验 `ELF_MAGIC`/`e_phoff`；逐 `PT_LOAD` 段 `mm_map` + 逐页装入；清 bss；建 256 页用户栈；重置 `tf` | `tf->status = (sstatus & ~SPP) | SPIE`：SPP=0 回 U 态，SPIE=1 返回后开中断，SIE 保持 0 |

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

待三模块合并后运行 `make grade`，预期：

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
| `do_wait` | 先校验 `code_store` 是用户可写地址；在 `proc_list` 里筛 `parent == current` 的孩子；僵尸则四步回收；有活孩子则睡 `WT_CHILD` 后 `goto repeat` | 回收时 `kfree` 之后再读 `pid/exit_code` 就是 use-after-free，必须先存到栈上；`copy_to_user` 要放在中断恢复之后 |
| `do_yield` | `current->need_resched = 1;` 然后 `schedule();` | Lab4 的 `trap.c` 定时器不置 `need_resched`，主动让出必须自己置位，否则 `schedule` 立刻返回 |
| `do_kill` | `find_proc(pid)` 校验；置 `PF_EXITING`；若目标是 `PROC_SLEEPING` 则唤醒 | 对已 `PF_EXITING` 或非法 pid 返回 `-E_INVAL`；测试要求 `do_kill(-1) == -E_INVAL` |

`do_wait` 的回收四步（顺序固定）：

```c
pid_ret = zombie->pid; exit_code = zombie->exit_code;  // 先存关键值
unhash_proc(zombie);      // 1. 从 pid 哈希表摘除，find_proc 立刻查不到
remove_links(zombie);     // 2. 从 proc_list 与兄弟链摘除，nr_process--
put_kstack(zombie);       // 3. 归还 2 页内核栈
kfree(zombie);            // 4. 归还 PCB 本身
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
           *code_store 得到退出码，返回值为该孩子 pid。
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

待三模块合并后运行 `make grade`，预期：

```text
[Test Process Control] PASS
exit pass.
spin may pass.
forktest pass.
```

### 4.5 功能模块：GDB 调试系统调用与返回

**负责人：**2413423-王乐妍

#### 功能说明

本模块使用双重 GDB 观察系统调用：

- guest GDB 调试 uCore 内核；
- host GDB 调试 QEMU/TCG；
- 在用户 `syscall()` 的 `ecall` 指令处下断点；
- 观察 U 态进入 S 态；
- 观察 `exception_handler` 到 `sys_*` 的调用；
- 再观察 `sret` 返回 U 态；
- 结合 QEMU 源码理解指令翻译和特权级切换。

#### 核心实现

演示流程：

```text
1. make debug
2. guest GDB 连接 ucore
3. 加载 user 程序符号
4. 在用户态 syscall() 的 ecall 前打断点
5. 单步执行 ecall
6. host GDB attach QEMU
7. 跟踪异常处理和 sret
8. 记录调用路径、寄存器和 QEMU 翻译流程
```

重点观察：

```text
ecall -> __alltraps -> exception_handler
      -> syscall -> sys_*
      -> __trapret -> sret
```

#### Spec

```text
Pre-Condition:
  QEMU 以 -s -S 启动；
  guest 和 host GDB 均可连接；
  用户程序已带有调试符号。

Post-Condition:
  能观察到 ecall 的 U->S 切换；
  能观察到 sys_* 的实际调用；
  能观察到 sret 的 S->U 返回；
  形成调试截图和 QEMU 关键路径记录。

Failure:
  断点地址必须对应正确程序和虚拟地址；
  不能把 QEMU 指令翻译断点与 guest 断点混淆；
  必须区分 guest 寄存器状态和 QEMU 模拟器状态。
```

#### 使用的 Prompt

P06（见 `report/prompt.md`），覆盖 U/S Trap 返回和 GDB 调试。

#### 验证状态

待系统调用模块完成后执行双重 GDB 调试并补充截图。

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

代码已完成，`copy_range` / `dup_mmap` / `copy_mm` / `do_fork` 已通过编译；完整运行验证需要等待系统调用和 Trap 返回部分合并后执行 fork 相关测试：

```text
badarg
badsegment
faultread
testbss
forktest
all user-mode processes have quit.
init check memory pass.
```

### 4.7 Challenge：Copy-on-Write

**负责人：**2411822-刘国全

COW 是 Lab5 的选做大 Challenge。普通 `fork` 直接复制用户页；COW 则让父子进程先共享只读物理页，只有当某个进程尝试写入时才复制该页。

实现要点：

1. `PTE_COW` 使用 `PTE_SOFT` 中的软件位标记 COW 页面。
2. `dup_mmap()` 调用 `copy_range(..., share=true)`，父子进程共享物理页。
3. `copy_range()` 共享路径清除 `PTE_W`，并在父子 PTE 上设置 `PTE_COW`，同时增加页面引用计数。
4. `CAUSE_STORE_PAGE_FAULT` 进入 `do_pgfault()`。
5. `do_pgfault()` 找到 COW PTE，分配新页、复制旧页内容、建立可写映射，并减少旧页引用计数。
6. 只读页、非法地址和非 COW 页面不应被错误复制。

测试程序 `user/cowtest.c`：

```text
父进程初始值 0x1234
子进程写入 0x5678
父进程仍应看到 0x1234
```

当前 COW 代码已编译通过；完整用户态运行需要系统调用、U/S Trap 返回和其他模块合并后再执行。

---

## 五、测试与验证

### 5.1 测试环境说明

测试在 WSL2 中执行，先运行 `make clean && make && make grade`。当前系统调用和 Trap 模块仍在集成中，完整评分结果待合并后生成。

### 5.2 测试矩阵

| 测试 | 验证内容 | 结果 |
|------|----------|------|
| 用户进程复制 | `copy_range`、`dup_mmap`、`copy_mm`、`do_fork`、fork 页表隔离 | 编译通过，待集成测试 |
| 系统调用 | `exception_handler`、`syscall`、`sys_*` 参数检查 | 待集成测试 |
| 用户程序 | `hello`、`yield`、`exit`、`spin`、`forktest` | 待集成测试 |
| GDB | `ecall`、`sret` 和 QEMU TCG 路径 | 待调试 |

### 5.3 测试截图

待所有模块合并并完成 `make grade` 后补充真实终端截图。

当前报告已包含用户进程创建、系统调用、首次进入用户态、进程退出和用户进程复制章节；测试截图与最终 100/100 结果待整体集成后补齐。

---

## 六、实验总结与收获

### 6.1 对操作系统的理解

Lab5 的关键是“用户态入口、系统调用入口、地址空间复制和进程生命周期”四层协作。用户程序通过 `ecall` 请求内核服务，内核通过 `sys_*` 转换为 `do_*`，再由进程管理和内存管理完成实际操作。

### 6.2 AI 协作开发经验

Prompt 应明确数据结构和失败路径。例如 `copy_range` 必须说明页权限、引用计数和候选页复制；`load_icode` 必须说明 ELF 入口、用户栈和 `sstatus` 的配置。

### 6.3 本实验涉及的重要知识点

用户态/内核态切换、系统调用分发、ELF 装载、用户地址空间复制、进程退出与僵尸回收、`ecall`/`sret` 和 TLB 一致性。

### 6.4 本实验未覆盖的重要 OS 知识点

COW 的完整写时复制状态机、真实多核调度、文件系统、设备驱动、完整信号处理、缺页性能优化和用户态调试器支持。

---

## 七、提交检查

- [ ] 代码中的 `YOUR CODE` 已替换为学号
- [ ] 所有实验要求函数已实现
- [ ] `make grade` 通过
- [ ] `report/report.md` 完成
- [ ] `report/prompt.md` 完成
- [ ] 测试截图已放入 `report/images/`
