# Lab5 Prompt 汇总

> 按 Lab0.5 的四段式规范记录本实验使用的全部 Prompt。

## 一、Prompt 索引

| 编号 | 负责人 | 功能模块 | 结果 |
|------|--------|----------|------|
| P01 | 刘国全 | Lab2 PMM / Lab4 页表依赖迁移 | 编译通过，PMM 专用验证通过 |
| P02 | 王乐妍 | 系统调用入口与 `sys_*` 分发（初版） | 编译失败：`sys_*` 隐式声明 |
| P02-b | 王乐妍 | 补 `sys_*` 前置声明（第二轮修改） | 编译通过，`[Test Syscall] PASS` |
| P02-c | 王乐妍 | `print_pgdir()`（第三轮修改，`sys_pgdir` 底层） | `pgdir` 测试通过 |
| P03 | **刘爽** | 第一个用户进程与 ELF 装载 | 合并后 `hello pass.` |
| P04 | 刘国全 | 用户进程复制与地址空间复制 | 合并后 fork 类测试通过 |
| P05 | **刘爽** | 进程退出 / 等待 / 让出 / 终止 | 合并后 `exit`/`spin`/`forktest` 通过 |
| P06 | 王乐妍 | U/S Trap 返回与 GDB 调试 | 实测 ecall/sret，截图见报告 4.5 |
| P07 | 刘国全 | Challenge 1：普通 COW | `cowtest` 输出 `cow pass.` |
| P07-b | 刘国全 | Challenge 1：Dirty COW 安全模拟与分析 | 安全路径父进程值不变，漏洞路径成功复现共享页被修改 |
| P07-c | 刘国全 | Challenge 2：用户程序预加载分析 | 完成编译期嵌入与运行时 `load_icode` 对比说明 |
| P08 | 全员 | 报告、截图与最终验证 | `make grade` 130/130，截图已收齐 |
| P09 | 刘国全 | 评分输出的时序稳定性修复 | 完整评分稳定通过，`forktest` 连续 20 次通过 |

---

## P01：Lab2 PMM / Lab4 页表依赖迁移

**负责人：**2411822-刘国全

**使用目的：**恢复 Lab5 所需的 PMM、`page_init()`、`page_insert()` 和 `page_remove()`，为后续 ELF 装载和用户进程 fork 提供物理页和页表基础。

### Prompt

```text
[PROMPT]
请在 Lab5 的 kern/mm/default_pmm.c 和 kern/mm/pmm.c 中恢复 Lab2/Lab4
依赖代码：实现 First-Fit 物理页管理器、page_init()、page_insert() 和
page_remove()。必须保留 Lab5 的中断保护和现有测试函数，不修改
basic_check()/default_check()。page_init 要根据 DTB 内存范围建立 Page
描述符数组，保留内核、页表和描述符区域，再把剩余完整页交给 PMM。

[RELY]
- kern/mm/default_pmm.c、default_pmm.h、pmm.c、pmm.h
- get_memory_base()、get_memory_size()
- struct Page、free_area_t、list_*、PageReserved、PageProperty
- DRAM_BASE、PGSIZE、PPN、PADDR、ROUNDUP、ROUNDDOWN
- init_memmap()、pa2page()、alloc_page()、free_page()
- get_pte()、pte_create()、pte2page()、page_ref_inc/dec
- tlb_invalidate()、flush_tlb()
- 已有 basic_check()/default_check() 不得修改

[GUARANTEE]
派生：
- default_init()
- default_init_memmap()
- default_alloc_pages()
- default_free_pages()
- default_nr_free_pages()
- default_pmm_manager
- page_init()
- page_insert()
- page_remove()

[SPECIFICATION]
Pre-Condition：
  DTB 已初始化，kernel end 和 boot_page_table_sv39 可用；
  PMM 的空闲链表尚未建立。

Post-Condition：
  Page 描述符覆盖 [DRAM_BASE, mem_end)；
  kernel、页表和描述符数组以上述区域为 reserved；
  空闲链表只包含完整可用物理页；
  page_insert 成功建立映射并维护引用计数；
  page_remove 对已有映射减少引用计数，对未映射地址安全返回；
  页表修改后刷新 TLB。

Failure：
  DTB 范围非法、描述符数组越界或没有可用内存时 panic；
  page_insert 的 get_pte 失败返回 -E_NO_MEM；
  page_remove 不能因未映射地址崩溃。
```

### 结果

- `default_pmm.c` 恢复 First-Fit PMM；
- `pmm.c` 恢复 `page_init()`、`page_insert()`、`page_remove()`；
- PMM 专用临时构建通过 `check_alloc_page()`、`check_pgdir()`、`check_boot_pgdir()`。

---

## P02：系统调用入口与 `sys_*` 分发

**负责人：**2413423-王乐妍

**使用目的：**实现 Lab5 的 U 态 `ecall` 入口、系统调用分发和用户态返回值回写。

### Prompt

```text
[PROMPT]
在 Lab5 中实现用户态系统调用链路：
1. 在 kern/trap/trap.c 的 exception_handler 中识别 CAUSE_USER_ECALL，
   将 epc 前进 4 字节并调用 syscall()；
2. 在 kern/syscall/syscall.c 中从 current->tf->gpr.a0 读取系统调用号，
   从 a1~a5 读取参数，检查编号边界后分发；
3. 实现 sys_exit、sys_fork、sys_wait、sys_exec、sys_yield、sys_kill、
   sys_getpid、sys_putc、sys_pgdir；
4. 返回值写回 current->tf->gpr.a0；
5. 所有用户指针都必须经过 user_mem_check 或 copy_from_user/copy_to_user。

[RELY]
- current、current->tf、struct trapframe、CAUSE_USER_ECALL
- syscalls[]、NUM_SYSCALLS、SYS_* 编号
- do_exit/do_fork/do_wait/do_execve/do_yield/do_kill
- cputchar、print_pgdir
- user_mem_check、copy_from_user、copy_to_user
- error.h 的 E_INVAL、E_NO_MEM、E_BAD_PROC

[GUARANTEE]
派生：
- exception_handler 的 USER_ECALL 分支
- syscall()
- 所有 sys_* 包装函数

[SPECIFICATION]
Pre-Condition：
  current 和 current->tf 有效；
  a0 为系统调用号，a1~a5 为参数。

Post-Condition：
  合法系统调用执行对应 do_* 语义；
  结果写回 tf->gpr.a0；
  epc 前进 4 字节；
  非法编号返回 -E_INVAL；
  用户指针非法时返回错误。

Failure：
  不能越界访问 syscalls[]；
  不能直接信任用户指针；
  sys_exit 成功后不能返回用户态；
  不得修改测试代码或评分脚本。
```

### 结果

初版实现完成后编译失败：分发表写在九个 `sys_*` 定义之前，编译器按隐式声明处理，`-Wall -Werror` 下直接失败。第二轮补前置声明（P02-b）后通过，合并后 `[Test Syscall] PASS`；第三轮补齐 `sys_pgdir` 依赖的 `print_pgdir()`（P02-c），`pgdir` 测试通过。

---

## P02-b：补 `sys_*` 前置声明（第二轮修改）

**负责人：**2413423-王乐妍

**使用目的：**修复初版 `syscall.c` 的编译错误，使其在 `-Wall -Werror` 下通过。

### Prompt

```text
[PROMPT]
出现了未声明报错，在 syscalls[] 分发表之前为九个 sys_* 函数添加
static int sys_xxx(uint64_t arg[]); 前置声明；或将分发表与 NUM_SYSCALLS
宏移至九个函数定义之后、syscall() 之前。保持分发表结构、函数签名和
static 作用域不变。

[RELY]
- 现有 syscalls[] 分发表与 NUM_SYSCALLS 宏
- 九个 sys_* 函数定义
- GNU C99 + -Wall -Werror

[GUARANTEE]
- syscall.c 编译通过
- 分发表结构与九个接口签名不变

[SPECIFICATION]
Pre-Condition：
  分发表位于 sys_* 定义之前，编译器按隐式声明处理并报错。

Post-Condition：
  在分发表前补前置声明（或调整分发表与定义的顺序），
  编译无警告，syscall() 的行为不变。

Failure：
  不得把 sys_* 改为非 static；
  不得修改分发表结构和测试代码。
```

### 结果

补上前置声明后编译通过；与 Trap、进程模块合并后 `[Test Syscall] PASS`。

---

## P02-c：`print_pgdir()`（第三轮修改，`sys_pgdir` 底层）

**负责人：**2413423-王乐妍

**使用目的：**为 `sys_pgdir` 提供页表打印实现，使 `pgdir` 测试程序能正常执行并退出。

### Prompt

```text
[PROMPT]
修改 kern/mm/pmm.c，在文件末尾实现 print_pgdir()：从 current->mm->pgdir
出发逐级遍历页目录和页表，用 get_pgtable_items() 找出连续且权限相同的
有效表项区间，逐级缩进打印“起始-结束线性地址、物理地址、权限字符串”。
只做只读遍历，不分配页、不改引用计数、不刷 TLB。current 或 current->mm
为 NULL 时打印提示后安全返回。不得改动 pmm.h、syscall.c、trap.c 等其他文件。

[RELY]
- void print_pgdir(void)（pmm.h 已声明）
- static const char *perm2str(int perm)
- static int get_pgtable_items(...)
- NPDEENTRY / NPTEENTRY / PGSIZE / PTSIZE / PDX1SHIFT / PDX0SHIFT / PTXSHIFT
- PDE_ADDR / KADDR / PGADDR
- PTE_V / PTE_U / PTE_R / PTE_W / PTE_X
- current->mm->pgdir

[GUARANTEE]
- 只新增 print_pgdir() 及必要的 static 辅助函数
- 不修改已有的 perm2str、get_pgtable_items、copy_range 等函数

[SPECIFICATION]
Pre-Condition：
  处于内核态，由 sys_pgdir 调用，页表结构完好。

Post-Condition：
  打印所有有效映射区间后正常返回；
  页目录、页表、引用计数和 TLB 均不被修改；
  内核线程误调用（mm == NULL）时安全返回。

Failure：
  1GiB/2MiB 叶子表项必须跳过，否则 KADDR(PDE_ADDR(...)) 会得到
  非规范 Sv39 地址并触发 load access fault；
  任意一级无有效表项时跳过，不视为错误。
```

### 结果

实现后 `pgdir` 测试通过（`I am 2, print pgdir.` + `init check memory pass.`）。首版把 1GiB 叶子项当作下级页表指针，触发 `scause=5`；加入叶子判定后修复。实现位于 `pmm.c`，属跨文件支撑。

---

## P03：第一个用户进程创建与 ELF 装载

**负责人：**2411350-刘爽

**使用目的：**把 Lab4 的内核线程模型扩展为“内核线程 → 用户进程”，完成 `alloc_proc` 字段扩展、`kernel_thread` / `copy_thread` / `proc_init` / `init_main` 的进程链搭建，以及 `user_main` / `kernel_execve` / `do_execve` / `load_icode` 的用户态首次进入。

### Prompt

```text
[PROMPT]
请基于 Lab5 骨架中的 code/kern/process/proc.c（当前只保留 set_proc_name、
get_proc_name、set_links、remove_links、get_pid、forkret、hash_proc、
unhash_proc、find_proc、setup_kstack、put_kstack、setup_pgdir、put_pgdir
等公共函数，其余为 YOUR CODE 标记），实现刘爽负责的部分：
alloc_proc、kernel_thread、copy_thread、proc_init、init_main、user_main、
kernel_execve、do_execve、load_icode。注意 copy_mm 与 do_fork 属于刘国全，
不要实现，保留原始标记。要求：
1) alloc_proc 除 Lab4 的 14 个字段外，还要初始化 Lab5 新增的 exit_code、
   wait_state、cptr、yptr、optr，pgdir 取 boot_pgdir_pa。
2) kernel_thread 用 s0 存函数指针、s1 存参数，epc 指向 kernel_thread_entry，
   status 置 SPP|SPIE 并清 SIE。
3) copy_thread 把 trapframe 放在内核栈顶（kstack + KSTACKSIZE - sizeof(tf)），
   a0 置 0，context.ra = forkret，context.sp = tf，esp 非 0 时 gpr.sp 用 esp。
4) proc_init 先建 idleproc(pid 0，复用 bootstack，need_resched=1)，再
   kernel_thread(init_main) 建 initproc(pid 1)；idleproc 的 parent 为 NULL，
   不能调 set_links。
5) init_main 建 user_main 后循环 do_wait(0, NULL) 直到返回非 0，最后
   panic("init check memory pass.")。
6) kernel_execve 调 do_execve 后不能 return，要把 sp 指向 current->tf 并跳
   __trapret，由 sret 回到 U 态。
7) do_execve 顺序：释放旧 mm（set_mm_count=0 → exit_mmap → put_pgdir →
   mm_destroy）→ mm_create + setup_pgdir → load_icode →
   current->mm/pgdir(PADDR)/name 生效；失败路径要清理已建对象。
8) load_icode 校验 ELF_MAGIC 与 e_phoff/e_phnum；逐 PT_LOAD 段用
   mm_map(mm, p_va, p_memsz, vm_flags) 建 VMA，再逐页 alloc_page、清零、
   拷 filesz 部分、page_insert；随后建 USTACKTOP 向下 USTACKPAGE 页用户栈；
   最后把 tf 置为 epc=e_entry、gpr.sp=USTACKTOP、
   status = (sstatus & ~SSTATUS_SPP) | SSTATUS_SPIE。
9) 保留 Lab4/Lab5 原有注释，YOUR CODE 处标注 2411350，不改 proc.h 接口。

[RELY]
- kern/process/proc.c 骨架与 proc.h 中的 struct proc_struct、PF_EXITING、
  WT_CHILD、MAX_PROCESS/MAX_PID
- alloc_proc/kernel_thread/copy_thread 的 Lab4 语义；kernel_thread_entry
  （entry.S: move a0, s1; jalr s0; jal do_exit）；forkret/forkrets
- trapframe（36 个 8 字节槽：32 个 gpr + status/epc/badvaddr/cause）
- KSTACKSIZE、bootstack、boot_pgdir_pa、PADDR、page2kva、alloc_page、
  page_insert、free_page
- mm_create、setup_pgdir、put_pgdir、mm_destroy、exit_mmap、set_mm_count、
  mm_map、lock_mm/unlock_mm
- elf.h：elfhdr、proghdr、ELF_MAGIC、ELF_PT_LOAD、ELF_PF_X/W/R
- mmu.h：PGSIZE、PTE_U/PTE_V/PTE_R/PTE_W/PTE_X；riscv.h：SSTATUS_SPP/SPIE
- memlayout.h：USTACKTOP、USTACKPAGE、USTACKSIZE
- Makefile 的 --format=binary 与 _binary_obj___user_<name>_out_start/size

[GUARANTEE]
派生出：
- static struct proc_struct *alloc_proc(void)
- int kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags)
- static void copy_thread(struct proc_struct *, uintptr_t, struct trapframe *)
- void proc_init(void)
- static int init_main(void *arg)
- static int user_main(void *arg)
- int kernel_execve(const char *name, unsigned char *binary, size_t size)
- int do_execve(const char *name, size_t len, unsigned char *binary, size_t size)
- static int load_icode(struct mm_struct *, unsigned char *, size_t)

[SPECIFICATION]
Pre-Condition：
pmm_init 已建立 boot_pgdir_pa 与 bootstack；proc_list 与 hash_list 未初始化；
binary 是内核镜像内一段合法 ELF（由 --format=binary 嵌入）。

Post-Condition：
idleproc: pid=0、PROC_RUNNABLE、kstack=bootstack、mm=NULL、tf=NULL、parent=NULL；
initproc: pid=1、PROC_RUNNABLE、parent=idleproc、context.ra 与 context.sp 非 0；
current=idleproc 且 need_resched=1；
user_main 经 kernel_execve → do_execve → load_icode 后，
current->mm 为新 mm、current->pgdir=PADDR(mm->pgdir)、name 为程序名，
current->tf: epc=e_entry、gpr.sp=USTACKTOP、status.SPP=0、status.SPIE=1；
kernel_execve 不返回，CPU 由 __trapret + sret 进入 U 态并从 e_entry 开始执行。

Failure：
e_magic != ELF_MAGIC、e_phnum==0、p_filesz > p_memsz -> -E_INVAL_ELF；
mm_create/setup_pgdir/alloc_page/page_insert 失败 -> -E_NO_MEM 并清理已建 mm；
alloc_proc 失败 -> panic；kernel_thread 建 init_main/user_main 失败 -> panic；
user_main 中 execve 失败 -> panic("user_main execve failed")。
```

### 结果

- `proc.c` 由 314 行骨架扩到 872 行，`YOUR CODE` 标记替换为 `2411350`。
- `copy_mm` / `do_fork` 区域保持原标记未动，避免与刘国全冲突。
- `gcc -fsyntax-only`（`-D__riscv -D__riscv_xlen=64`，同 Makefile 的 include 路径）零 error 零 warning。
- 运行验证依赖王乐妍的 `RESTORE_ALL/__alltraps`、`exception_handler`、`syscall` 和刘国全的 `copy_mm/do_fork/dup_mmap`，合并后跑 `make grade`。

---

## P04：用户进程复制与地址空间复制

**负责人：**2411822-刘国全

**使用目的：**实现普通用户 `fork` 所需的地址空间复制，包括页内容复制、VMA 复制、mm 管理和 `do_fork()`。

### Prompt

```text
[PROMPT]
在 Lab5 中实现用户进程复制：
1. 在 kern/mm/pmm.c 实现 copy_range(to, from, start, end, share)；
2. 在 kern/mm/vmm.c 实现 dup_mmap(to, from)；
3. 在 kern/process/proc.c 实现 copy_mm()，并补全 do_fork()。

要求：
- 普通 fork 时复制 VMA 和用户页内容，父子进程不共享可写物理页；
- CLONE_VM 时共享 mm 并增加 mm_count；
- 内核线程 current->mm == NULL 时保持 proc->mm = NULL；
- copy_range 要保留 PTE 的 U/R/W/X 权限；
- copy_range 失败时清理已建立的子页映射；
- do_fork 负责 PCB、内核栈、copy_mm、copy_thread、PID、hash、set_links 和
  wakeup_proc，失败时按资源逆序释放；
- 不修改 proc.h 的函数签名和已有测试代码。

[RELY]
- struct mm_struct、vma_struct、proc_struct、Page、pte_t
- mm_create()、setup_pgdir()、put_pgdir()、mm_destroy()
- mm_map()、insert_vma_struct()、find_vma()
- copy_range()、page_insert()、tlb_invalidate()
- alloc_proc()、setup_kstack()、put_kstack()、copy_thread()
- get_pid()、hash_proc()、set_links()、wakeup_proc()
- PADDR()、page2kva()、alloc_page()、free_page()
- CLONE_VM、PGSIZE、PTE_U/PTE_R/PTE_W/PTE_X

[GUARANTEE]
派生：
- int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share)
- int dup_mmap(struct mm_struct *to, struct mm_struct *from)
- static int copy_mm(uint32_t clone_flags, struct proc_struct *proc)
- int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf)

[SPECIFICATION]
Pre-Condition：
  current 为用户父进程或内核线程；
  from 进程的 VMA 和页表已经建立；
  do_fork 的 tf 是父进程或模板的 Trap frame。

Post-Condition：
  普通 fork 的子进程拥有独立 VMA 和页表；
  每个用户页内容在子进程中可独立修改；
  子进程 mm->mm_count 为 1；
  do_fork 成功返回子进程 PID；
  子进程首次执行路径为 copy_thread -> forkret -> forkrets -> __trapret。

Failure：
  mm_create/setup_pgdir/alloc_page/page_insert 失败返回 -E_NO_MEM；
  copy_range 失败清理已复制映射；
  copy_mm 失败清理新 mm、页目录和 VMA；
  do_fork 失败按逆序释放内核栈和 PCB；
  不修改测试代码来规避错误。
```

### 结果

- `copy_range()`、`dup_mmap()`、`copy_mm()`、`do_fork()` 已实现并编译通过；
- 完整 fork 测试需要系统调用和 Trap 部分合并后执行；
- 计划验证 `badarg`、`badsegment`、`faultread`、`testbss`、`forktest`。

---

## P05：进程退出、等待、让出与终止

**负责人：**2411350-刘爽

**使用目的：**实现进程生命周期的后半段：僵尸态与父进程回收分离、孤儿过继给 initproc、主动让出与被动终止。

### Prompt

```text
[PROMPT]
请继续在 code/kern/process/proc.c 中实现刘爽负责的 do_wait、do_exit、
do_yield、do_kill，遵循 ucore 的“退出与回收分离”模型：
1) do_exit：禁止 idleproc/initproc 调用；释放 mm（set_mm_count=0 后
   exit_mmap/put_pgdir/mm_destroy）；置 PF_EXITING 与 exit_code；把自己所有
   孩子过继给 initproc（已是僵尸的孩子要唤醒 initproc）；父进程若睡在
   WT_CHILD 上则清标志并唤醒；最后置 PROC_ZOMBIE 并 schedule()。
2) do_wait：code_store 非空时先用 user_mem_check 校验用户可写地址；
   在 proc_list 中筛 parent==current 且 pid 匹配的孩子；找到 PROC_ZOMBIE 时
   按 unhash_proc → remove_links → put_kstack → kfree 顺序回收，退出码用
   copy_to_user 写回；只能找到活孩子则 state=PROC_SLEEPING、
   wait_state=WT_CHILD、schedule() 后重试；一个孩子都没有返回 -E_BAD_PROC。
3) do_yield：current->need_resched = 1; schedule(); return 0。
4) do_kill：find_proc 校验，置 PF_EXITING，目标在 SLEEPING 时唤醒，
   非法 pid 或已在退出中返回 -E_INVAL。
5) 关键顺序：kfree 之前必须先把 pid 和 exit_code 存到栈上，否则 use-after-free；
   copy_to_user 必须放在中断恢复之后；判断指针是否为空不能用已释放的 PCB。
6) 保留原有注释，标记 2411350，不修改 proc.h 与调度接口。

[RELY]
- struct proc_struct 的 state/exit_code/wait_state/cptr/yptr/optr/flags
- PROC_ZOMBIE、PROC_SLEEPING、PROC_RUNNABLE、PF_EXITING、WT_CHILD、E_KILLED
- unhash_proc、remove_links、put_kstack、kfree、find_proc、proc_list
- schedule()、wakeup_proc()、local_intr_save/restore
- exit_mmap、put_pgdir、mm_destroy、set_mm_count
- user_mem_check、copy_to_user、lock_mm/unlock_mm
- 测试约束：do_wait(-1, NULL) == -E_BAD_PROC，do_kill(-1) == -E_INVAL

[GUARANTEE]
派生出：
- int do_wait(int pid, int *code_store)
- int do_exit(int error_code)
- int do_yield(void)
- int do_kill(int pid)

[SPECIFICATION]
Pre-Condition：
do_exit 的 current 不是 idleproc/initproc；do_wait 的 current 可能有子进程。

Post-Condition：
do_exit：mm==NULL、pgdir==boot_pgdir_pa、flags 含 PF_EXITING、state==PROC_ZOMBIE、
         孩子 parent 全指向 initproc、父进程被唤醒、函数不返回。
do_wait：僵尸孩子从 hash_list/proc_list/内核栈/PCB 彻底释放，*code_store 得到
         退出码，成功时返回 0（失败返回负错误码）。
do_yield：need_resched==1 且 schedule() 返回 0。
do_kill：目标 flags 含 PF_EXITING，返回 0。

Failure：
do_wait 无子进程 -> -E_BAD_PROC；code_store 非法 -> -E_INVAL；
do_wait 睡醒后发现 PF_EXITING -> do_exit(-E_KILLED)；
do_kill pid 非法或目标已在退出 -> -E_INVAL；
对 idleproc/initproc 调 do_exit -> panic。
```

### 结果

- 四个函数实现完毕，`do_wait` 采用“在 `proc_list` 中按 `parent` 筛选”而非手工遍历 `cptr` 兄弟链，降低链表维护出错风险。
- `gcc -fsyntax-only` 零 error 零 warning。
- 合并后实测：`[Test Process Control] PASS`、`exit pass.`、`spin may pass.`、`forktest pass.`；其中 `do_wait` 成功时按 ucore 约定返回 0（初版返回子进程 pid，导致四个 wait 相关测试断言失败）。

## P06：U/S Trap 返回与 GDB 调试

**负责人：**2413423-王乐妍

**使用目的：**让 Trap 能从 U 态进入 S 态，并在处理完成后返回 U 态；使用双重 GDB 观察 `ecall` 和 `sret`。

### Prompt

```text
[PROMPT]
修改 Lab5 的 trapentry.S，使 SAVE_ALL/RESTORE_ALL 同时支持从 U 态和 S 态进入
Trap：U 态进入时 sscratch 保存内核栈，RESTORE_ALL 根据 sstatus.SPP 恢复正确
的栈；同时使用 guest GDB 和 host GDB 观察用户程序 syscall() 中 ecall 到
sret 的完整路径，并记录 QEMU 的 TCG 指令翻译过程。

[RELY]
- trapentry.S 的 SAVE_ALL/RESTORE_ALL/__alltraps/__trapret
- sscratch、sstatus、sepc、scause、sret
- user/libs/syscall.c、user 程序的符号表
- QEMU -s -S、host GDB、guest GDB
- QEMU target/riscv 的异常和 TCG 相关源码

[GUARANTEE]
- U/S 双向 Trap 返回实现
- GDB 调试记录、截图和关键路径说明

[SPECIFICATION]
Pre-Condition：
  用户进程已经能够通过 kernel_execve 进入 U 态；
  sscratch 的 U/S 约定正确；
  QEMU 以调试模式启动。

Post-Condition：
  U 态 ecall 进入 S 态并保存用户现场；
  内核处理期间使用内核栈；
  sret 返回 U 态并恢复用户栈和寄存器；
  GDB 记录能看到 ecall、异常处理、sret。

Failure：
  返回 U 态时不能错误恢复内核栈；
  返回 S 态时不能破坏内核现场；
  sscratch 的交换顺序不能颠倒。
```

### 结果

已用 guest GDB 完成实测：`break kern/syscall/syscall.c:97` 命中时 `scause=0x8`、`sepc` 指向用户态 `ecall`，`bt` 显示 `__alltraps -> trap -> exception_handler -> syscall`；再执行 `break *($sepc+4)`，命中用户地址 `0x8000a6`，`sstatus` 的 SPP=0，证明 `sret` 已返回 U 态。截图见 `report/images/08_gdb_ecall.png` 和 `09_gdb_sret.png`。

---

## P07：Challenge 1 普通 COW

**负责人：**2411822-刘国全

**使用目的：**选做 Copy-on-Write，在普通 fork 的独立页复制基础上优化为共享只读页，并在写时复制。

### Prompt

```text
[PROMPT]
在 Lab5 的普通 fork 路径上实现 Copy-on-Write：
父进程和子进程 fork 后共享用户物理页，页表权限设为只读；
任一进程写这些页时触发 page fault，在处理函数中为当前进程分配新页、
复制原页内容、改为可写并更新页表；
引用计数、mm_count、VMA 权限和失败清理必须保持一致。

[RELY]
- copy_range()、dup_mmap()、copy_mm()
- do_pgfault()、vma_struct、mm_struct
- page_insert()、page_remove_pte()、page_ref_inc/dec
- PTE_W、PTE_R、PTE_U、PTE_V
- current->mm、current->tf

[GUARANTEE]
- COW 版本的 copy_range / dup_mmap / 页错误处理路径
- 测试用例和状态转换说明

[SPECIFICATION]
Pre-Condition：
  父进程已有可写用户页；fork 进入 COW 路径。

Post-Condition：
  fork 后父子进程共享只读物理页；
  写入时仅出错进程获得私有副本；
  写入完成后父进程数据不被修改；
  引用计数和页表映射正确。

Failure：
  分配新页失败时保留原只读映射并返回错误；
  已复制的临时映射必须回滚；
  不能破坏非 COW 的内核线程和普通只读页。
```

### 结果

已实现 COW 标记、`copy_range(..., share=true)` 共享路径和 `do_pgfault()`；新增 `user/cowtest.c` 作为父子进程写时复制测试。合并后在系统调用与 Trap 模块支持用户态运行的前提下，`make build-cowtest && make qemu` 实测输出：

```text
cow parent initial value: 0x1234
cow child value after write: 0x5678
cow parent value after child write: 0x1234
cow pass.
```

---

## P07-b：Dirty COW 安全模拟与分析

**负责人：**2411822-刘国全

**使用目的：**在不把真实漏洞留在默认内核中的前提下，模拟 Dirty COW 的核心错误语义：共享 COW 页尚未复制就被改成可写，导致另一个进程观察到被修改的数据。

### Prompt

```text
[PROMPT]
参考 Dirty COW（CVE-2016-5195）的 COW 竞争问题，在 Lab5 的 ucore COW 实现中
做一个受控的安全模拟。先说明 Linux Dirty COW 的根因、Lab5 为什么不能原样
复现文件映射竞争，再实现一个仅在显式编译宏开启时生效的错误 do_pgfault 分支：
直接把共享 COW 页改可写而不复制。新增用户测试验证安全分支父进程值不变，
错误分支子进程写入会污染父进程共享页。必须保证默认 make grade 不受影响，
并给出状态转换、修复原则和运行方法。

[RELY]
- kern/mm/vmm.c 的 do_pgfault()
- PTE_W、PTE_COW、page_insert()、tlb_invalidate()
- user/cowtest.c、新用户测试 dirtycowtest.c
- DIRTY_COW_VULNERABLE 编译宏
- COW 引用计数和父子进程地址空间

[GUARANTEE]
- 默认构建保持安全 COW
- 显式构建可复现错误语义
- 测试能区分 0x1234 与 0x5678
- 报告包含 Dirty COW 背景、状态机和修复原则

[SPECIFICATION]
Pre-Condition：
  父进程/子进程通过 COW 共享只读页；
  只有显式定义 DIRTY_COW_VULNERABLE 时才进入错误分支。

Post-Condition：
  安全路径：分配新页、复制、替换 PTE，父进程保持 0x1234；
  错误路径：直接把共享页改成可写，父进程看到 0x5678；
  make grade 默认构建仍为 130/130。

Failure：
  不能把漏洞分支作为默认行为；
  不能在共享页 refcount > 1 时直接设置 PTE_W；
  不能只修改 PTE 而不刷新 TLB。
```

### 结果

新增 `user/dirtycowtest.c` 和受控宏分支。安全构建输出
`dirtycow parent value after child write: 0x1234`；定义
`DIRTY_COW_VULNERABLE` 后输出 `0x5678`，证明共享页被写穿。默认完成实验报告中的 COW 状态转换和 Dirty COW 根因分析。

---

## P07-c：Challenge 2 用户程序预加载

**负责人：**2411822-刘国全

**使用目的：**回答用户程序何时进入内存，以及它与常规操作系统 exec 加载方式的区别。

### Prompt

```text
[PROMPT]
结合 Lab5 Makefile 的 --format=binary、_binary_obj___user_*_out_start/size
符号和 load_icode() 实现，说明用户程序在编译、链接、QEMU 启动和 exec 各阶段
分别发生了什么；对比常规 OS 通过 VFS/页缓存/文件系统加载 ELF 的流程，并解释
课程为什么采用预嵌入内核镜像的简化方案及其代价。

[RELY]
- Makefile 中 USER_BINS、--format=binary、kernel 链接规则
- _binary_obj___user_*_out_start/_size
- do_execve()、load_icode()、ELF program header
- QEMU 加载 bin/ucore.img

[GUARANTEE]
- 明确预加载发生在编译/链接阶段
- 明确运行时 load_icode 不读文件
- 对比常规 OS 并说明原因和代价

[SPECIFICATION]
Pre-Condition：
  用户程序已编译为 obj/user/*.out；
  内核镜像尚未包含用户 ELF。

Post-Condition：
  bin/kernel 和 bin/ucore.img 包含用户程序二进制段及符号；
  QEMU 加载镜像时用户程序进入内存；
  exec 时 load_icode 从内核内存复制 ELF 到新 mm。

Failure：
  不能说 load_icode 在运行时从磁盘读取文件；
  不能把内核嵌入方式描述成完整文件系统 exec。
```

### 结果

报告 4.8 节已按编译期嵌入、QEMU 加载、运行时 `load_icode`、常规 OS
对比、设计原因和代价完整回答。

---

---

## P09：评分结果的时序稳定性修复

**负责人：**2411822-刘国全

**使用目的：**定位 `make grade` 偶发 `123/130` 的问题，在不修改评分项和测试程序的前提下修复输出与 Trap 返回的时序隐患。

### Prompt

```text
[PROMPT]
make grade 多数时候为 130/130，但偶发 123/130。失败项不固定，实际日志中
forktest 的多个子进程输出发生字符交错，例如 'I amI am child 4' 和
' child 0'，导致评分脚本找不到完整的 'I am child 0'。请结合时钟抢占、
用户态 cprintf、sys_putc、Trap 返回和 QEMU 时序定位根因并修复。不要修改
grade.sh 的评分项、测试程序和判定逻辑来规避问题。

[RELY]
- user/libs/stdio.c、user/libs/syscall.c
- kern/syscall/syscall.c、libs/unistd.h
- kern/trap/trapentry.S
- kern/process/proc.c 中 load_icode 构造的首次用户态 trapframe
- sstatus.SIE/SPIE/SPP、sscratch、sepc、sret

[GUARANTEE]
- 用户态 cprintf 的完整输出不会因时钟抢占而与其他进程逐字符交错
- 人工 trapframe 返回用户态前不会被嵌套中断破坏现场
- 保持原有系统调用、测试程序和评分判定不变

[SPECIFICATION]
Pre-Condition：
  forktest 创建 32 个并发子进程；时钟中断可以抢占用户进程；
  首次用户态返回复用内核线程中构造的 trapframe。

Post-Condition：
  每次 cprintf 的输出作为一个整体提交；
  32 条 'I am child N' 均为完整独立行；
  进入 sret 前 SIE=0，RESTORE_ALL 先设置 sscratch 再恢复 sstatus；
  make grade 稳定得到 130/130。

Failure：
  不能通过修改评分正则、删除测试输出或关闭所有抢占来掩盖问题；
  不能改变 U/S 返回时的用户栈和内核栈恢复语义。
```

### 结果

复现到了真实的 `123/130`，失败原因是用户态 `cprintf` 每个字符单独执行
`sys_putc`，时钟中断可能发生在字符之间。将用户态格式输出先放入 128 字节
缓冲，并在换行时通过 `SYS_puts` 一次性写出；`sys_puts` 在同一个陷入内核
的上下文中调用 `cputchar`，因此整行输出不会被抢占。另修复首次用户态
`trapframe` 未清除 `sstatus.SIE` 以及 `RESTORE_ALL` 写入顺序的问题。修复后
`forktest` 连续运行 20 次均输出完整的 32 行子进程信息，完整评分稳定通过。

---
