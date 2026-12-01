#include <unistd.h>
#include <proc.h>
#include <syscall.h>
#include <trap.h>
#include <stdio.h>
#include <pmm.h>
#include <vmm.h>
#include <error.h>
#include <assert.h>


//lab5 function1 2413423
static int sys_exit(uint64_t arg[]);
static int sys_fork(uint64_t arg[]);
static int sys_wait(uint64_t arg[]);
static int sys_exec(uint64_t arg[]);
static int sys_yield(uint64_t arg[]);
static int sys_kill(uint64_t arg[]);
static int sys_getpid(uint64_t arg[]);
static int sys_putc(uint64_t arg[]);
static int sys_puts(uint64_t arg[]);
static int sys_pgdir(uint64_t arg[]);

static int (*syscalls[])(uint64_t arg[]) = {
    [SYS_exit]              sys_exit,
    [SYS_fork]              sys_fork,
    [SYS_wait]              sys_wait,
    [SYS_exec]              sys_exec,
    [SYS_yield]             sys_yield,
    [SYS_kill]              sys_kill,
    [SYS_getpid]            sys_getpid,
    [SYS_putc]              sys_putc,
    [SYS_puts]              sys_puts,
    [SYS_pgdir]             sys_pgdir,
};

#define NUM_SYSCALLS        ((sizeof(syscalls)) / (sizeof(syscalls[0])))

static int
sys_exit(uint64_t arg[]) {
    do_exit((int)arg[0]);
    panic("sys_exit: do_exit returned");
}

static int
sys_fork(uint64_t arg[]) {
    return do_fork(0, current->tf->gpr.sp, current->tf);
}

static int
sys_wait(uint64_t arg[]) {
    return do_wait((int)arg[0], (int *)arg[1]);
}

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

/* Write a complete user string while kernel interrupts are disabled.  User
 * printf buffers one line and uses this syscall so timer preemption cannot
 * interleave characters from different processes. */
static int
sys_puts(uint64_t arg[]) {
    const char *buf = (const char *)arg[0];
    size_t len = (size_t)arg[1];
    struct mm_struct *mm = current->mm;

    if (mm == NULL || !user_mem_check(mm, (uintptr_t)buf, len, 0)) {
        return -E_INVAL;
    }
    for (size_t i = 0; i < len; i++) {
        cputchar(buf[i]);
    }
    return (int)len;
}

static int
sys_pgdir(uint64_t arg[]) {
    print_pgdir();
    return 0;
}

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
