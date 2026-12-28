#include <proc.h>
#include <kmalloc.h>
#include <string.h>
#include <sync.h>
#include <pmm.h>
#include <error.h>
#include <sched.h>
#include <elf.h>
#include <vmm.h>
#include <trap.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <unistd.h>
#include <fs.h>
#include <vfs.h>
#include <sysfile.h>
#include <file.h>
/* ------------- process/thread mechanism design&implementation -------------
(an simplified Linux process/thread mechanism )
introduction:
  ucore implements a simple process/thread mechanism. process contains the independent memory sapce, at least one threads
for execution, the kernel data(for management), processor state (for context switch), files(in lab6), etc. ucore needs to
manage all these details efficiently. In ucore, a thread is just a special kind of process(share process's memory).
------------------------------
process state       :     meaning               -- reason
    PROC_UNINIT     :   uninitialized           -- alloc_proc
    PROC_SLEEPING   :   sleeping                -- try_free_pages, do_wait, do_sleep
    PROC_RUNNABLE   :   runnable(maybe running) -- proc_init, wakeup_proc,
    PROC_ZOMBIE     :   almost dead             -- do_exit

-----------------------------
process state changing:

  alloc_proc                                 RUNNING
      +                                   +--<----<--+
      +                                   + proc_run +
      V                                   +-->---->--+
PROC_UNINIT -- proc_init/wakeup_proc --> PROC_RUNNABLE -- try_free_pages/do_wait/do_sleep --> PROC_SLEEPING --
                                           A      +                                                           +
                                           |      +--- do_exit --> PROC_ZOMBIE                                +
                                           +                                                                  +
                                           -----------------------wakeup_proc----------------------------------
-----------------------------
process relations
parent:           proc->parent  (proc is children)
children:         proc->cptr    (proc is parent)
older sibling:    proc->optr    (proc is younger sibling)
younger sibling:  proc->yptr    (proc is older sibling)
-----------------------------
related syscall for process:
SYS_exit        : process exit,                           -->do_exit
SYS_fork        : create child process, dup mm            -->do_fork-->wakeup_proc
SYS_wait        : wait process                            -->do_wait
SYS_exec        : after fork, process execute a program   -->load a program and refresh the mm
SYS_clone       : create child thread                     -->do_fork-->wakeup_proc
SYS_yield       : process flag itself need resecheduling, -- proc->need_sched=1, then scheduler will rescheule this process
SYS_sleep       : process sleep                           -->do_sleep
SYS_kill        : kill process                            -->do_kill-->proc->flags |= PF_EXITING
                                                                 -->wakeup_proc-->do_wait-->do_exit
SYS_getpid      : get the process's pid

*/

// the process set's list
list_entry_t proc_list;

#define HASH_SHIFT 10
#define HASH_LIST_SIZE (1 << HASH_SHIFT)
#define pid_hashfn(x) (hash32(x, HASH_SHIFT))

// has list for process set based on pid
static list_entry_t hash_list[HASH_LIST_SIZE];

// idle proc
struct proc_struct *idleproc = NULL;
// init proc
struct proc_struct *initproc = NULL;
// current proc
struct proc_struct *current = NULL;

static int nr_process = 0;

void kernel_thread_entry(void);
void forkrets(struct trapframe *tf);
void switch_to(struct context *from, struct context *to);

/* 2411350: lab8 进程生命周期与 fd 版 ELF 加载内部函数 */
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc);
static void copy_thread(struct proc_struct *proc, uintptr_t esp, struct trapframe *tf);
static int load_icode(int fd, int argc, char **kargv);
static int init_main(void *arg);
static int user_main(void *arg);
int kernel_execve(const char *name, const char **argv);

/* 2411350: 前置声明：部分静态辅助函数定义在文件后半部，但 proc_init/do_wait 较早使用 */
static struct proc_struct *alloc_proc(void);
static void forkret(void);
static void set_links(struct proc_struct *proc);
static void remove_links(struct proc_struct *proc);
static void hash_proc(struct proc_struct *proc);
static void unhash_proc(struct proc_struct *proc);
static int setup_kstack(struct proc_struct *proc);
static void put_kstack(struct proc_struct *proc);
static int setup_pgdir(struct mm_struct *mm);
static void put_pgdir(struct mm_struct *mm);
static int copy_files(uint32_t clone_flags, struct proc_struct *proc);
static void put_files(struct proc_struct *proc);
static void put_kargv(int argc, char **kargv);
static int copy_kargv(struct mm_struct *mm, int argc, char **kargv, const char **argv);


// LAB4:填写你在lab4中实现的代码
/* 2411350: 空闲进程没有用户工作，仅在需要调度时进入 schedule */
void
cpu_idle(void)
{
    while (1)
    {
        if (current->need_resched)
        {
            schedule();
        }
    }
}

// LAB5:填写你在lab5中实现的代码

/* 2411350: 创建内核线程；s0/s1 是 kernel_thread_entry 使用的函数与参数寄存器 */
int
kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags)
{
    struct trapframe tf;
    memset(&tf, 0, sizeof(struct trapframe));
    tf.gpr.s0 = (uintptr_t)fn;
    tf.gpr.s1 = (uintptr_t)arg;
    tf.epc = (uintptr_t)kernel_thread_entry;
    tf.status = (read_csr(sstatus) | SSTATUS_SPP | SSTATUS_SPIE) & ~SSTATUS_SIE;
    return do_fork(clone_flags, 0, &tf);
}

/* 2411822/2411350: fork 时复制地址空间；内核线程共享 current->mm（NULL） */
static int
copy_mm(uint32_t clone_flags, struct proc_struct *proc)
{
    struct mm_struct *mm, *oldmm = current->mm;

    if (oldmm == NULL)
    {
        proc->mm = NULL;
        return 0;
    }
    if (clone_flags & CLONE_VM)
    {
        mm = oldmm;
        goto good_mm;
    }

    int ret = -E_NO_MEM;
    if ((mm = mm_create()) == NULL)
    {
        goto bad_mm;
    }
    if (setup_pgdir(mm) != 0)
    {
        goto bad_pgdir_cleanup_mm;
    }

    lock_mm(oldmm);
    ret = dup_mmap(mm, oldmm);
    unlock_mm(oldmm);
    if (ret != 0)
    {
        goto bad_dup_cleanup_mmap;
    }

good_mm:
    mm_count_inc(mm);
    proc->mm = mm;
    proc->pgdir = PADDR(mm->pgdir);
    return 0;

bad_dup_cleanup_mmap:
    exit_mmap(mm);
    put_pgdir(mm);
bad_pgdir_cleanup_mm:
    mm_destroy(mm);
bad_mm:
    return ret;
}

/* 2411350: 构造子进程首次被调度时的 trapframe/context */
static void
copy_thread(struct proc_struct *proc, uintptr_t esp, struct trapframe *tf)
{
    proc->tf = (struct trapframe *)(proc->kstack + KSTACKSIZE - sizeof(struct trapframe));
    *(proc->tf) = *tf;
    proc->tf->gpr.a0 = 0;
    proc->tf->gpr.sp = (esp == 0) ? (uintptr_t)proc->tf : esp;

    proc->context.ra = (uintptr_t)forkret;
    proc->context.sp = (uintptr_t)(proc->tf);
}

/* 2411350: 初始化 idle/init 两个内核线程，并为 idle 建立文件表 */
void
proc_init(void)
{
    int i, pid;

    list_init(&proc_list);
    for (i = 0; i < HASH_LIST_SIZE; i++)
    {
        list_init(hash_list + i);
    }

    if ((idleproc = alloc_proc()) == NULL)
    {
        panic("cannot alloc idleproc.\n");
    }
    idleproc->pid = 0;
    idleproc->state = PROC_RUNNABLE;
    idleproc->kstack = (uintptr_t)bootstack;
    idleproc->need_resched = 1;
    /* dup_files 要求父文件表引用计数大于 0；idle 的文件表供 init 复制 */
    idleproc->filesp = files_create();
    files_count_inc(idleproc->filesp);
    set_proc_name(idleproc, "idle");
    nr_process++;
    list_add(&proc_list, &(idleproc->list_link));
    hash_proc(idleproc);

    current = idleproc;

    pid = kernel_thread(init_main, NULL, 0);
    if (pid <= 0)
    {
        panic("create init_main failed.\n");
    }
    initproc = find_proc(pid);
    set_proc_name(initproc, "init");
}

/* 2411350: 1 号内核线程：打开控制台描述符，创建用户引导进程并回收孤儿 */
static int
init_main(void *arg)
{
    (void)arg;
    char stdin_name[] = "stdin";
    char stdout_name[] = "stdout";

    /* 文件系统已在进入调度前初始化；file_open 直接使用内核路径，不经过用户态拷贝 */
    if (file_open(stdin_name, O_RDONLY) != 0)
    {
        cprintf("warning: open stdin as fd 0 failed.\n");
    }
    if (file_open(stdout_name, O_WRONLY) != 1)
    {
        cprintf("warning: open stdout as fd 1 failed.\n");
    }

    int pid = kernel_thread(user_main, NULL, 0);
    if (pid <= 0)
    {
        panic("create user_main failed.\n");
    }

    while (do_wait(0, NULL) == 0)
    {
        schedule();
    }
    cprintf("all user-mode processes have quit.\n");
    return 0;
}

/* 2411350: 用户引导进程：TEST 由 Makefile 注入，否则启动 shell */
static int
user_main(void *arg)
{
    (void)arg;
#ifdef TEST
#define LAB8_XSTR(x) LAB8_STR(x)
#define LAB8_STR(x) #x
    const char *prog = LAB8_XSTR(TEST);
#else
    const char *prog = "sh";
#endif
    kernel_execve(prog, NULL);
    panic("user_main execve failed.\n");
    return 0;
}

/* 2411350: do_execve 成功后 current->tf 已是用户现场，直接经 __trapret 返回 U 态 */
int
kernel_execve(const char *name, const char **argv)
{
    int argc = 0;
    if (argv != NULL)
    {
        while (argv[argc] != NULL)
        {
            argc++;
        }
    }

    int ret = do_execve(name, argc, argv);
    if (ret != 0)
    {
        return ret;
    }

    uintptr_t tf_va = (uintptr_t)current->tf;
    asm volatile("mv sp, %0\n\t"
                 "j __trapret\n" ::"r"(tf_va));
    return 0;
}

// LAB6:填写你在lab6中实现的代码

/* 2411350: 回收僵尸子进程；成功回收返回 0，仍有活孩子则在 WT_CHILD 上睡眠 */
int
do_wait(int pid, int *code_store)
{
    struct mm_struct *mm = current->mm;

    if (code_store != NULL)
    {
        if (mm == NULL)
        {
            return -E_INVAL;
        }
        if (!user_mem_check(mm, (uintptr_t)code_store, sizeof(int), 1))
        {
            return -E_INVAL;
        }
    }

repeat:
    {
        bool intr_flag;
        struct proc_struct *alive = NULL, *zombie = NULL;
        int exit_code = 0;

        local_intr_save(intr_flag);
        list_entry_t *le = &proc_list;
        while ((le = list_next(le)) != &proc_list)
        {
            struct proc_struct *p = le2proc(le, list_link);
            if (p->parent != current)
            {
                continue;
            }
            if (pid != 0 && p->pid != pid)
            {
                continue;
            }
            if (p->state == PROC_ZOMBIE)
            {
                zombie = p;
                break;
            }
            if (alive == NULL)
            {
                alive = p;
            }
        }

        if (zombie != NULL)
        {
            exit_code = zombie->exit_code;
            unhash_proc(zombie);
            remove_links(zombie);
            put_files(zombie);
            put_kstack(zombie);
            kfree(zombie);
        }
        local_intr_restore(intr_flag);

        if (zombie != NULL)
        {
            if (code_store != NULL)
            {
                copy_to_user(mm, code_store, &exit_code, sizeof(int));
            }
            return 0;
        }
        if (alive == NULL)
        {
            return -E_BAD_PROC;
        }

        current->state = PROC_SLEEPING;
        current->wait_state = WT_CHILD;
        schedule();
        if (current->flags & PF_EXITING)
        {
            do_exit(-E_KILLED);
        }
        goto repeat;
    }
}

/* 2411350: 释放用户地址空间、托孤、唤醒父进程并进入 ZOMBIE */
int
do_exit(int error_code)
{
    if (current == idleproc)
    {
        panic("idleproc exit.\n");
    }
    if (current == initproc)
    {
        panic("initproc exit.\n");
    }

    struct mm_struct *mm = current->mm;
    if (mm != NULL)
    {
        current->mm = NULL;
        current->pgdir = boot_pgdir_pa;
        lsatp(boot_pgdir_pa);
        asm volatile("sfence.vma");
        set_mm_count(mm, 0);
        exit_mmap(mm);
        put_pgdir(mm);
        mm_destroy(mm);
    }

    current->flags |= PF_EXITING;
    current->exit_code = error_code;

    bool intr_flag;
    local_intr_save(intr_flag);
    {
        struct proc_struct *p;
        while ((p = current->cptr) != NULL)
        {
            current->cptr = p->optr;
            p->parent = initproc;
            p->yptr = NULL;
            p->optr = initproc->cptr;
            if (initproc->cptr != NULL)
            {
                initproc->cptr->yptr = p;
            }
            initproc->cptr = p;
            if (p->state == PROC_ZOMBIE)
            {
                wakeup_proc(initproc);
            }
        }

        struct proc_struct *parent = current->parent;
        if (parent != NULL && parent->state == PROC_SLEEPING &&
            (parent->wait_state & WT_CHILD))
        {
            parent->wait_state &= ~WT_CHILD;
            wakeup_proc(parent);
        }
        current->state = PROC_ZOMBIE;
    }
    local_intr_restore(intr_flag);

    schedule();
    panic("do_exit will not return!!\n");
    return 0;
}

int
do_yield(void)
{
    current->need_resched = 1;
    schedule();
    return 0;
}

int
do_kill(int pid)
{
    struct proc_struct *proc = find_proc(pid);
    if (proc != NULL)
    {
        if (!(proc->flags & PF_EXITING))
        {
            proc->flags |= PF_EXITING;
            if (proc->state == PROC_SLEEPING)
            {
                wakeup_proc(proc);
            }
            return 0;
        }
    }
    return -E_INVAL;
}

//lab8 function1-1 2411350 update alloc_proc
/* 2411350: 初始化 PCB 全部字段；lab8 新增文件表指针，必须先置空，
 * 文件表由后续 copy_files/files_create 按进程关系建立。 */
static struct proc_struct *
alloc_proc(void)
{
    struct proc_struct *proc = kmalloc(sizeof(struct proc_struct));
    if (proc == NULL)
    {
        return NULL;
    }

    proc->state = PROC_UNINIT;
    proc->pid = -1;
    proc->runs = 0;
    proc->kstack = 0;
    proc->need_resched = 0;
    proc->parent = NULL;
    proc->mm = NULL;
    memset(&proc->context, 0, sizeof(struct context));
    proc->tf = NULL;
    proc->pgdir = boot_pgdir_pa;
    proc->flags = 0;
    memset(proc->name, 0, PROC_NAME_LEN + 1);
    list_init(&proc->list_link);
    list_init(&proc->hash_link);

    proc->exit_code = 0;
    proc->wait_state = 0;
    proc->cptr = proc->optr = proc->yptr = NULL;

    proc->rq = NULL;
    list_init(&proc->run_link);
    proc->time_slice = 0;
    skew_heap_init(&proc->lab6_run_pool);
    proc->lab6_stride = 0;
    proc->lab6_priority = 1;

    proc->filesp = NULL;
    return proc;
}


// set_proc_name - set the name of proc
char *
set_proc_name(struct proc_struct *proc, const char *name)
{
    memset(proc->name, 0, sizeof(proc->name));
    return memcpy(proc->name, name, PROC_NAME_LEN);
}

// get_proc_name - get the name of proc
char *
get_proc_name(struct proc_struct *proc)
{
    static char name[PROC_NAME_LEN + 1];
    memset(name, 0, sizeof(name));
    return memcpy(name, proc->name, PROC_NAME_LEN);
}

// set_links - set the relation links of process
static void
set_links(struct proc_struct *proc)
{
    list_add(&proc_list, &(proc->list_link));
    proc->yptr = NULL;
    if ((proc->optr = proc->parent->cptr) != NULL)
    {
        proc->optr->yptr = proc;
    }
    proc->parent->cptr = proc;
    nr_process++;
}

// remove_links - clean the relation links of process
static void
remove_links(struct proc_struct *proc)
{
    list_del(&(proc->list_link));
    if (proc->optr != NULL)
    {
        proc->optr->yptr = proc->yptr;
    }
    if (proc->yptr != NULL)
    {
        proc->yptr->optr = proc->optr;
    }
    else
    {
        proc->parent->cptr = proc->optr;
    }
    nr_process--;
}

// get_pid - alloc a unique pid for process
static int
get_pid(void)
{
    static_assert(MAX_PID > MAX_PROCESS);
    struct proc_struct *proc;
    list_entry_t *list = &proc_list, *le;
    static int next_safe = MAX_PID, last_pid = MAX_PID;
    if (++last_pid >= MAX_PID)
    {
        last_pid = 1;
        goto inside;
    }
    if (last_pid >= next_safe)
    {
    inside:
        next_safe = MAX_PID;
    repeat:
        le = list;
        while ((le = list_next(le)) != list)
        {
            proc = le2proc(le, list_link);
            if (proc->pid == last_pid)
            {
                if (++last_pid >= next_safe)
                {
                    if (last_pid >= MAX_PID)
                    {
                        last_pid = 1;
                    }
                    next_safe = MAX_PID;
                    goto repeat;
                }
            }
            else if (proc->pid > last_pid && next_safe > proc->pid)
            {
                next_safe = proc->pid;
            }
        }
    }
    return last_pid;
}

//lab8 function1-2 2411350 update proc_run
/* 2411350: 切到 next 的页表后再做上下文切换；sfence 保证新 satp 生效 */
void
proc_run(struct proc_struct *proc)
{
    if (proc == current)
    {
        return;
    }

    bool intr_flag;
    struct proc_struct *prev = current, *next = proc;
    local_intr_save(intr_flag);
    {
        current = next;
        lsatp(next->pgdir);
        asm volatile("sfence.vma");
        switch_to(&prev->context, &next->context);
    }
    local_intr_restore(intr_flag);
}


// forkret -- the first kernel entry point of a new thread/process
// NOTE: the addr of forkret is setted in copy_thread function
//       after switch_to, the current proc will execute here.
static void
forkret(void)
{
    forkrets(current->tf);
}

// hash_proc - add proc into proc hash_list
static void
hash_proc(struct proc_struct *proc)
{
    list_add(hash_list + pid_hashfn(proc->pid), &(proc->hash_link));
}

// unhash_proc - delete proc from proc hash_list
static void
unhash_proc(struct proc_struct *proc)
{
    list_del(&(proc->hash_link));
}

// find_proc - find proc frome proc hash_list according to pid
struct proc_struct *
find_proc(int pid)
{
    if (0 < pid && pid < MAX_PID)
    {
        list_entry_t *list = hash_list + pid_hashfn(pid), *le = list;
        while ((le = list_next(le)) != list)
        {
            struct proc_struct *proc = le2proc(le, hash_link);
            if (proc->pid == pid)
            {
                return proc;
            }
        }
    }
    return NULL;
}


// setup_kstack - alloc pages with size KSTACKPAGE as process kernel stack
static int
setup_kstack(struct proc_struct *proc)
{
    struct Page *page = alloc_pages(KSTACKPAGE);
    if (page != NULL)
    {
        proc->kstack = (uintptr_t)page2kva(page);
        return 0;
    }
    return -E_NO_MEM;
}

// put_kstack - free the memory space of process kernel stack
static void
put_kstack(struct proc_struct *proc)
{
    free_pages(kva2page((void *)(proc->kstack)), KSTACKPAGE);
}

// setup_pgdir - alloc one page as PDT
static int
setup_pgdir(struct mm_struct *mm)
{
    struct Page *page;
    if ((page = alloc_page()) == NULL)
    {
        return -E_NO_MEM;
    }
    pde_t *pgdir = page2kva(page);
    memcpy(pgdir, boot_pgdir_va, PGSIZE);

    mm->pgdir = pgdir;
    return 0;
}

// put_pgdir - free the memory space of PDT
static void
put_pgdir(struct mm_struct *mm)
{
    free_page(kva2page(mm->pgdir));
}

// copy_files&put_files function used by do_fork in LAB8
// copy the files_struct from current to proc
static int
copy_files(uint32_t clone_flags, struct proc_struct *proc)
{
    struct files_struct *filesp, *old_filesp = current->filesp;
    assert(old_filesp != NULL);

    if (clone_flags & CLONE_FS)
    {
        filesp = old_filesp;
        goto good_files_struct;
    }

    int ret = -E_NO_MEM;
    if ((filesp = files_create()) == NULL)
    {
        goto bad_files_struct;
    }

    if ((ret = dup_files(filesp, old_filesp)) != 0)
    {
        goto bad_dup_cleanup_fs;
    }

good_files_struct:
    files_count_inc(filesp);
    proc->filesp = filesp;
    return 0;

bad_dup_cleanup_fs:
    files_destroy(filesp);
bad_files_struct:
    return ret;
}

// decrease the ref_count of files, and if ref_count==0, then destroy files_struct
static void
put_files(struct proc_struct *proc)
{
    struct files_struct *filesp = proc->filesp;
    if (filesp != NULL)
    {
        if (files_count_dec(filesp) == 0)
        {
            files_destroy(filesp);
        }
    }
}

//lab8 function1-3 2411350 update do_fork
/* 2411350: fork/clone：kstack -> mm -> files -> thread context，
 * 任一步失败都按相反顺序回收，避免页表、文件引用和内核栈泄漏。 */
int
do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf)
{
    int ret = -E_NO_FREE_PROC;
    struct proc_struct *proc = NULL;

    if (nr_process >= MAX_PROCESS)
    {
        goto fork_out;
    }

    ret = -E_NO_MEM;
    if ((proc = alloc_proc()) == NULL)
    {
        goto fork_out;
    }
    proc->parent = current;

    if ((ret = setup_kstack(proc)) != 0)
    {
        goto bad_fork_cleanup_proc;
    }
    if ((ret = copy_mm(clone_flags, proc)) != 0)
    {
        goto bad_fork_cleanup_kstack;
    }
    if ((ret = copy_files(clone_flags, proc)) != 0)
    {
        goto bad_fork_cleanup_mm;
    }

    copy_thread(proc, stack, tf);

    bool intr_flag;
    local_intr_save(intr_flag);
    {
        proc->pid = get_pid();
        hash_proc(proc);
        set_links(proc);
    }
    local_intr_restore(intr_flag);

    wakeup_proc(proc);
    return proc->pid;

bad_fork_cleanup_mm:
    if (proc->mm != NULL)
    {
        if (clone_flags & CLONE_VM)
        {
            mm_count_dec(proc->mm);
        }
        else
        {
            set_mm_count(proc->mm, 0);
            exit_mmap(proc->mm);
            put_pgdir(proc->mm);
            mm_destroy(proc->mm);
        }
        proc->mm = NULL;
    }
bad_fork_cleanup_kstack:
    put_kstack(proc);
bad_fork_cleanup_proc:
    kfree(proc);
fork_out:
    return ret;
}

// load_icode_read is used by load_icode in LAB8
static int
load_icode_read(int fd, void *buf, size_t len, off_t offset)
{
    int ret;
    if ((ret = sysfile_seek(fd, offset, LSEEK_SET)) != 0)
    {
        return ret;
    }
    if ((ret = sysfile_read(fd, buf, len)) != len)
    {
        return (ret < 0) ? ret : -1;
    }
    return 0;
}

//lab8 function3 2411350 update load_icode
/* 2411350: 从已打开的 ELF 文件描述符加载程序，并在用户栈上构造 argc/argv。
 *
 * 注意：本实验 sysfile_read() 最终通过 copy_to_user() 写用户地址，因此段内容
 * 直接读到已经建立映射的用户虚拟页；ELF/program header 先读到专用 scratch 页，
 * 再复制到内核局部变量。load_icode_read() 内部会完成 seek+read。
 */
#define LAB8_SCRATCH_VA 0x300000UL

static int
load_icode(int fd, int argc, char **kargv)
{
    int ret = -E_INVAL;
    struct mm_struct *mm = mm_create();
    if (mm == NULL)
    {
        return -E_NO_MEM;
    }
    if (setup_pgdir(mm) != 0)
    {
        mm_destroy(mm);
        return -E_NO_MEM;
    }

    current->mm = mm;
    current->pgdir = PADDR(mm->pgdir);
    lsatp(current->pgdir);
    asm volatile("sfence.vma");

    if (mm_map(mm, LAB8_SCRATCH_VA, PGSIZE, VM_READ | VM_WRITE, NULL) != 0)
    {
        goto bad_load;
    }
    struct Page *scratch_page = alloc_page();
    if (scratch_page == NULL)
    {
        ret = -E_NO_MEM;
        goto bad_load;
    }
    if (page_insert(mm->pgdir, scratch_page, LAB8_SCRATCH_VA,
                    PTE_U | PTE_V | PTE_R | PTE_W) != 0)
    {
        free_page(scratch_page);
        ret = -E_NO_MEM;
        goto bad_load;
    }

    struct elfhdr elf;
    if ((ret = load_icode_read(fd, (void *)LAB8_SCRATCH_VA,
                               sizeof(elf), 0)) != 0)
    {
        goto bad_load;
    }
    if (!copy_from_user(mm, &elf, (void *)LAB8_SCRATCH_VA, sizeof(elf), 0))
    {
        goto bad_load;
    }
    if (elf.e_magic != ELF_MAGIC || elf.e_phoff == 0 || elf.e_phnum == 0)
    {
        ret = -E_INVAL_ELF;
        goto bad_load;
    }

    for (int i = 0; i < elf.e_phnum; i++)
    {
        struct proghdr ph;
        off_t ph_off = (off_t)(elf.e_phoff + (uint64_t)i * elf.e_phentsize);
        if ((ret = load_icode_read(fd, (void *)LAB8_SCRATCH_VA,
                                   sizeof(ph), ph_off)) != 0)
        {
            goto bad_load;
        }
        if (!copy_from_user(mm, &ph, (void *)LAB8_SCRATCH_VA, sizeof(ph), 0))
        {
            goto bad_load;
        }
        if (ph.p_type != ELF_PT_LOAD)
        {
            continue;
        }
        if (ph.p_filesz > ph.p_memsz)
        {
            ret = -E_INVAL_ELF;
            goto bad_load;
        }

        uint32_t vm_flags = 0;
        uint32_t perm = PTE_U | PTE_V;
        if (ph.p_flags & ELF_PF_X)
        {
            vm_flags |= VM_EXEC;
            perm |= PTE_X;
        }
        if (ph.p_flags & ELF_PF_W)
        {
            vm_flags |= VM_WRITE;
            perm |= PTE_W;
        }
        if (ph.p_flags & ELF_PF_R)
        {
            vm_flags |= VM_READ;
            perm |= PTE_R;
        }

        if ((ret = mm_map(mm, ph.p_va, ph.p_memsz, vm_flags, NULL)) != 0)
        {
            goto bad_load;
        }

        uintptr_t seg_va = ROUNDDOWN(ph.p_va, PGSIZE);
        uintptr_t seg_end = ph.p_va + ph.p_memsz;
        uintptr_t file_end = ph.p_va + ph.p_filesz;
        for (uintptr_t va = seg_va; va < seg_end; va += PGSIZE)
        {
            struct Page *page = alloc_page();
            if (page == NULL)
            {
                ret = -E_NO_MEM;
                goto bad_load;
            }
            memset(page2kva(page), 0, PGSIZE);
            if ((ret = page_insert(mm->pgdir, page, va, perm)) != 0)
            {
                free_page(page);
                goto bad_load;
            }

            uintptr_t copy_start = (va > ph.p_va) ? va : ph.p_va;
            uintptr_t copy_end = (va + PGSIZE < file_end) ? va + PGSIZE : file_end;
            if (copy_start < copy_end)
            {
                size_t len = (size_t)(copy_end - copy_start);
                off_t file_off = (off_t)(ph.p_offset +
                                         (copy_start - ph.p_va));
                /* 目标是已映射且权限匹配的用户虚拟地址 */
                if ((ret = load_icode_read(fd, (void *)copy_start,
                                           len, file_off)) != 0)
                {
                    goto bad_load;
                }
            }
        }
    }

    /* 用户栈：映射 USTACKSIZE，并在高地址放置字符串、低地址放置 argv 指针表 */
    if ((ret = mm_map(mm, USTACKTOP - USTACKSIZE, USTACKSIZE,
                      VM_READ | VM_WRITE, NULL)) != 0)
    {
        goto bad_load;
    }
    for (uintptr_t va = USTACKTOP - USTACKSIZE; va < USTACKTOP; va += PGSIZE)
    {
        struct Page *page = alloc_page();
        if (page == NULL)
        {
            ret = -E_NO_MEM;
            goto bad_load;
        }
        memset(page2kva(page), 0, PGSIZE);
        if ((ret = page_insert(mm->pgdir, page, va,
                               PTE_U | PTE_V | PTE_R | PTE_W)) != 0)
        {
            free_page(page);
            goto bad_load;
        }
    }

    struct trapframe *tf = current->tf;
    memset(tf, 0, sizeof(*tf));
    tf->epc = elf.e_entry;
    tf->gpr.sp = USTACKTOP;
    tf->status = (read_csr(sstatus) &
                  ~(SSTATUS_SPP | SSTATUS_SIE)) | SSTATUS_SPIE;

    if (argc > 0 && kargv != NULL)
    {
        size_t total = 0;
        size_t len[EXEC_MAX_ARG_NUM];
        uintptr_t str_addr[EXEC_MAX_ARG_NUM];

        for (int i = 0; i < argc; i++)
        {
            len[i] = strnlen(kargv[i], EXEC_MAX_ARG_LEN + 1) + 1;
            total += len[i];
        }

        uintptr_t str_p = USTACKTOP - total;
        for (int i = 0; i < argc; i++)
        {
            str_addr[i] = str_p;
            if (!copy_to_user(mm, (void *)str_p, kargv[i], len[i]))
            {
                ret = -E_INVAL;
                goto bad_load;
            }
            str_p += len[i];
        }

        size_t ptr_bytes = (size_t)(argc + 1) * sizeof(uintptr_t);
        uintptr_t argv = ROUNDDOWN(str_p, 16);
        if (argv < ptr_bytes)
        {
            ret = -E_INVAL;
            goto bad_load;
        }
        argv = ROUNDDOWN(argv - ptr_bytes, 16);

        for (int i = 0; i < argc; i++)
        {
            uintptr_t addr = str_addr[i];
            if (!copy_to_user(mm, (void *)(argv + (size_t)i * sizeof(uintptr_t)),
                              &addr, sizeof(addr)))
            {
                ret = -E_INVAL;
                goto bad_load;
            }
        }
        uintptr_t nullp = 0;
        copy_to_user(mm, (void *)(argv + (size_t)argc * sizeof(uintptr_t)),
                     &nullp, sizeof(nullp));

        tf->gpr.a0 = (uintptr_t)argc;
        tf->gpr.a1 = argv;
        tf->gpr.sp = argv;
    }

    return 0;

bad_load:
    current->mm = NULL;
    current->pgdir = boot_pgdir_pa;
    lsatp(boot_pgdir_pa);
    asm volatile("sfence.vma");
    set_mm_count(mm, 0);
    exit_mmap(mm);
    put_pgdir(mm);
    mm_destroy(mm);
    return ret;
}

/* 2411350: exec：复制用户参数 -> 打开 ELF -> 释放旧地址空间 -> fd 加载 */
int
do_execve(const char *name, int argc, const char **argv)
{
    char local_name[PROC_NAME_LEN + 1];
    struct mm_struct *oldmm = current->mm;
    char **kargv = NULL;
    int fd = -1;
    int ret;

    if (argc < 0 || argc > EXEC_MAX_ARG_NUM)
    {
        return -E_INVAL;
    }

    memset(local_name, 0, sizeof(local_name));
    if (oldmm != NULL)
    {
        if (!copy_string(oldmm, local_name, name, sizeof(local_name)))
        {
            return -E_INVAL;
        }
        if (argc > 0)
        {
            kargv = kmalloc((size_t)argc * sizeof(char *));
            if (kargv == NULL)
            {
                return -E_NO_MEM;
            }
            lock_mm(oldmm);
            ret = copy_kargv(oldmm, argc, kargv, argv);
            unlock_mm(oldmm);
            if (ret != 0)
            {
                kfree(kargv);
                return ret;
            }
        }
    }
    else
    {
        size_t n = strnlen(name, sizeof(local_name) - 1);
        memcpy(local_name, name, n);
    }

    fd = file_open(local_name, O_RDONLY);
    if (fd < 0)
    {
        ret = fd;
        goto exec_out;
    }

    if (oldmm != NULL)
    {
        current->mm = NULL;
        current->pgdir = boot_pgdir_pa;
        lsatp(boot_pgdir_pa);
        asm volatile("sfence.vma");
        set_mm_count(oldmm, 0);
        exit_mmap(oldmm);
        put_pgdir(oldmm);
        mm_destroy(oldmm);
    }

    ret = load_icode(fd, argc, kargv);
    if (ret == 0)
    {
        set_proc_name(current, local_name);
    }

exec_out:
    if (fd >= 0)
    {
        sysfile_close(fd);
    }
    if (kargv != NULL)
    {
        put_kargv(argc, kargv);
        kfree(kargv);
    }
    return ret;
}

// this function isn't very correct in LAB8
static void
put_kargv(int argc, char **kargv)
{
    while (argc > 0)
    {
        kfree(kargv[--argc]);
    }
}

static int
copy_kargv(struct mm_struct *mm, int argc, char **kargv, const char **argv)
{
    int i, ret = -E_INVAL;
    if (!user_mem_check(mm, (uintptr_t)argv, sizeof(const char *) * argc, 0))
    {
        return ret;
    }
    for (i = 0; i < argc; i++)
    {
        char *buffer;
        if ((buffer = kmalloc(EXEC_MAX_ARG_LEN + 1)) == NULL)
        {
            goto failed_nomem;
        }
        if (!copy_string(mm, buffer, argv[i], EXEC_MAX_ARG_LEN + 1))
        {
            kfree(buffer);
            goto failed_cleanup;
        }
        kargv[i] = buffer;
    }
    return 0;

failed_nomem:
    ret = -E_NO_MEM;
failed_cleanup:
    put_kargv(i, kargv);
    return ret;
}



#define __KERNEL_EXECVE(name, path, ...) ({              \
    const char *argv[] = {path, ##__VA_ARGS__, NULL};    \
    cprintf("kernel_execve: pid = %d, name = \"%s\".\n", \
            current->pid, name);                         \
    kernel_execve(name, argv);                           \
})

#define KERNEL_EXECVE(x, ...) __KERNEL_EXECVE(#x, #x, ##__VA_ARGS__)

#define KERNEL_EXECVE2(x, ...) KERNEL_EXECVE(x, ##__VA_ARGS__)

#define __KERNEL_EXECVE3(x, s, ...) KERNEL_EXECVE(x, #s, ##__VA_ARGS__)

#define KERNEL_EXECVE3(x, s, ...) __KERNEL_EXECVE3(x, s, ##__VA_ARGS__)


// FOR LAB6, set the process's priority (bigger value will get more CPU time)
void lab6_set_priority(uint32_t priority)
{
    cprintf("set priority to %d\n", priority);
    if (priority == 0)
        current->lab6_priority = 1;
    else
        current->lab6_priority = priority;
}
// do_sleep - set current process state to sleep and add timer with "time"
//          - then call scheduler. if process run again, delete timer first.
int do_sleep(unsigned int time)
{
    if (time == 0)
    {
        return 0;
    }
    bool intr_flag;
    local_intr_save(intr_flag);
    timer_t __timer, *timer = timer_init(&__timer, current, time);
    current->state = PROC_SLEEPING;
    current->wait_state = WT_TIMER;
    add_timer(timer);
    local_intr_restore(intr_flag);

    schedule();

    del_timer(timer);
    return 0;
}
