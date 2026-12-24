#include <unistd.h>
#include <proc.h>
#include <syscall.h>
#include <trap.h>
#include <stdio.h>
#include <pmm.h>
#include <vmm.h>
#include <error.h>
#include <assert.h>
#include <clock.h>

//lab5 function1 2411350 迁移：系统调用分发与 sys_* 实现
//lab6 function1-3 2411350 补充：SYS_lab6_set_priority 接入系统调用表
//lab7 function-sleep 2411350 补充：SYS_sleep 接入系统调用表

static int sys_exit(uint64_t arg[]);
static int sys_fork(uint64_t arg[]);
static int sys_wait(uint64_t arg[]);
static int sys_exec(uint64_t arg[]);
static int sys_yield(uint64_t arg[]);
static int sys_kill(uint64_t arg[]);
static int sys_getpid(uint64_t arg[]);
static int sys_putc(uint64_t arg[]);
static int sys_pgdir(uint64_t arg[]);

static int sys_gettime(uint64_t arg[]) {
    return (int)ticks * 10;
}

static int sys_lab6_set_priority(uint64_t arg[]) {
    uint64_t priority = (uint64_t)arg[0];
    lab6_set_priority(priority);
    return 0;
}


static int sys_sleep(uint64_t arg[]) {
    unsigned int time = (unsigned int)arg[0];
    return do_sleep(time);
}

static int (*syscalls[])(uint64_t arg[]) = {
    [SYS_exit]              sys_exit,
    [SYS_fork]              sys_fork,
    [SYS_wait]              sys_wait,
    [SYS_exec]              sys_exec,
    [SYS_yield]             sys_yield,
    [SYS_kill]              sys_kill,
    [SYS_getpid]            sys_getpid,
    [SYS_putc]              sys_putc,
    [SYS_pgdir]             sys_pgdir,
    [SYS_gettime]           sys_gettime,
    [SYS_lab6_set_priority] sys_lab6_set_priority,
    [SYS_sleep]             sys_sleep,
};

#define NUM_SYSCALLS        ((sizeof(syscalls)) / (sizeof(syscalls[0])))

// sys_exit - 退出当前进程，do_exit 不会返回
static int
sys_exit(uint64_t arg[]) {
    do_exit((int)arg[0]);
    panic("sys_exit: do_exit returned");
}

// sys_fork - 以当前进程的 trapframe 为模板创建子进程
static int
sys_fork(uint64_t arg[]) {
    return do_fork(0, current->tf->gpr.sp, current->tf);
}

// sys_wait - 等待指定/任意子进程，退出码写回用户地址
static int
sys_wait(uint64_t arg[]) {
    return do_wait((int)arg[0], (int *)arg[1]);
}

// sys_exec - 用户态传入的程序名与二进制必须先做用户地址合法性检查
static int
sys_exec(uint64_t arg[]) {
    const char *name = (const char *)arg[0];
    size_t len = (size_t)arg[1];
    unsigned char *binary = (unsigned char *)arg[2];
    size_t size = (size_t)arg[3];
    struct mm_struct *mm = current->mm;
    if (mm == NULL ||
            !user_mem_check(mm, (uintptr_t)name, len, 0) ||
            !user_mem_check(mm, (uintptr_t)binary, size, 0)) {
        return -E_INVAL;
    }
    return do_execve(name, len, binary, size);
}

static int
sys_yield(uint64_t arg[]) {
    return do_yield();
}

static int
sys_kill(uint64_t arg[]) {
    return do_kill((int)arg[0]);
}

static int
sys_getpid(uint64_t arg[]) {
    return current->pid;
}

static int
sys_putc(uint64_t arg[]) {
    cputchar((int)arg[0]);
    return 0;
}

static int
sys_pgdir(uint64_t arg[]) {
    print_pgdir();
    return 0;
}

// syscall - 从 current->tf 取系统调用号与参数，分发后把返回值写回 a0
void
syscall(void) {
    struct trapframe *tf = current->tf;
    uint64_t num = tf->gpr.a0;
    if (num < NUM_SYSCALLS && syscalls[num] != NULL) {
        uint64_t arg[5];
        arg[0] = tf->gpr.a1;
        arg[1] = tf->gpr.a2;
        arg[2] = tf->gpr.a3;
        arg[3] = tf->gpr.a4;
        arg[4] = tf->gpr.a5;
        tf->gpr.a0 = syscalls[num](arg);
    }
    else {
        tf->gpr.a0 = -E_INVAL;
    }
}
