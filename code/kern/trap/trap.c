#include <defs.h>
#include <mmu.h>
#include <memlayout.h>
#include <clock.h>
#include <trap.h>
#include <riscv.h>
#include <stdio.h>
#include <assert.h>
#include <console.h>
#include <vmm.h>
#include <proc.h>
#include <kdebug.h>
#include <unistd.h>
#include <syscall.h>
#include <error.h>
#include <sched.h>
#include <sync.h>
#include <sbi.h>

#define TICK_NUM 100 // 每 100 个时钟 tick 输出一次统计信息

/* 时钟中断统计输出，仅用于观察调度运行情况 */
static void print_ticks()
{
    cprintf("%d ticks\n", TICK_NUM);
}

/* idt_init - initialize IDT to each of the entry points in kern/trap/vectors.S */
void idt_init(void)
{
    extern void __alltraps(void);
    /* Set sscratch register to 0, indicating to exception vector that we are
     * presently executing in the kernel */
    write_csr(sscratch, 0);
    /* Set the exception vector address */
    write_csr(stvec, &__alltraps);
    /* Allow kernel to access user memory */
    set_csr(sstatus, SSTATUS_SUM);
}

/* trap_in_kernel - test if trap happened in kernel */
bool trap_in_kernel(struct trapframe *tf)
{
    return (tf->status & SSTATUS_SPP) != 0;
}

void print_trapframe(struct trapframe *tf)
{
    cprintf("trapframe at %p\n", tf);
    // cprintf("trapframe at 0x%x\n", tf);
    print_regs(&tf->gpr);
    cprintf("  status   0x%08x\n", tf->status);
    cprintf("  epc      0x%08x\n", tf->epc);
    cprintf("  tval 0x%08x\n", tf->tval);
    cprintf("  cause    0x%08x\n", tf->cause);
}

void print_regs(struct pushregs *gpr)
{
    cprintf("  zero     0x%08x\n", gpr->zero);
    cprintf("  ra       0x%08x\n", gpr->ra);
    cprintf("  sp       0x%08x\n", gpr->sp);
    cprintf("  gp       0x%08x\n", gpr->gp);
    cprintf("  tp       0x%08x\n", gpr->tp);
    cprintf("  t0       0x%08x\n", gpr->t0);
    cprintf("  t1       0x%08x\n", gpr->t1);
    cprintf("  t2       0x%08x\n", gpr->t2);
    cprintf("  s0       0x%08x\n", gpr->s0);
    cprintf("  s1       0x%08x\n", gpr->s1);
    cprintf("  a0       0x%08x\n", gpr->a0);
    cprintf("  a1       0x%08x\n", gpr->a1);
    cprintf("  a2       0x%08x\n", gpr->a2);
    cprintf("  a3       0x%08x\n", gpr->a3);
    cprintf("  a4       0x%08x\n", gpr->a4);
    cprintf("  a5       0x%08x\n", gpr->a5);
    cprintf("  a6       0x%08x\n", gpr->a6);
    cprintf("  a7       0x%08x\n", gpr->a7);
    cprintf("  s2       0x%08x\n", gpr->s2);
    cprintf("  s3       0x%08x\n", gpr->s3);
    cprintf("  s4       0x%08x\n", gpr->s4);
    cprintf("  s5       0x%08x\n", gpr->s5);
    cprintf("  s6       0x%08x\n", gpr->s6);
    cprintf("  s7       0x%08x\n", gpr->s7);
    cprintf("  s8       0x%08x\n", gpr->s8);
    cprintf("  s9       0x%08x\n", gpr->s9);
    cprintf("  s10      0x%08x\n", gpr->s10);
    cprintf("  s11      0x%08x\n", gpr->s11);
    cprintf("  t3       0x%08x\n", gpr->t3);
    cprintf("  t4       0x%08x\n", gpr->t4);
    cprintf("  t5       0x%08x\n", gpr->t5);
    cprintf("  t6       0x%08x\n", gpr->t6);
}

extern struct mm_struct *check_mm_struct;

//lab3 function2 2411350
//lab6 function1-2 2411350 update interrupt_handler
/* ---------------------------------------------------------------
 * Liu Shuang (2411350): interrupt_handler()
 * Only interrupts are handled here.
 * --------------------------------------------------------------- */

/* interrupt_handler - dispatch every supervisor interrupt by tf->cause.
 *
 * RISC-V scause: bit63 == 1 means an interrupt (asynchronous), the low
 * bits hold the interrupt code.  The test harness calls us directly
 * with a synthetic tf (e.g. cause = 15), so we always mask off bit63
 * instead of relying on it being set. */
void
interrupt_handler(struct trapframe *tf) {
    // 去掉 scause 的最高位中断标志，得到低位的异常/中断编号
    uintptr_t cause_code = tf->cause & (((uintptr_t)1 << 63) - 1);

    switch (cause_code) {
    case IRQ_S_TIMER: {
        /* 1) one supervisor timer tick */
        ticks++;

        /* 2) print a statistics line every TICK_NUM ticks */
        if (ticks % TICK_NUM == 0) {
            print_ticks();
        }

        /* 3) re-arm the next timer event, otherwise only one interrupt
         *    ever arrives */
        clock_set_next_event();

        /* 4) let the active scheduling class consume this tick.  The
         * selected class updates time_slice and sets need_resched when a
         * new scheduling decision is required. */
        if (current != NULL) {
            sched_class_proc_tick(current);
        }

        break;
    }

    case IRQ_S_SOFT:
        cprintf("Supervisor software interrupt\n");
        break;

    default:
        cprintf("Unknown interrupt: cause %d\n", (int)cause_code);
        print_trapframe(tf);
        break;
    }
}

//lab5 function1 2411822
void
exception_handler(struct trapframe *tf)
{
    switch (tf->cause)
    {
    case CAUSE_USER_ECALL:
        tf->epc += 4;
        syscall();
        break;

    case CAUSE_FETCH_PAGE_FAULT:
    case CAUSE_LOAD_PAGE_FAULT:
    case CAUSE_STORE_PAGE_FAULT:
        /*
         * Store faults may be COW faults and must go through do_pgfault().
         * Load/fetch faults in this experiment are invalid user accesses:
         * terminate the user process instead of returning to the same
         * faulting instruction forever.  A valid demand-paging VMA is not
         * present in Lab5, so do_pgfault() returns -E_INVAL for these cases.
         */
        if (current != NULL && current->mm != NULL &&
            do_pgfault(current->mm, tf->cause, tf->tval) == 0)
        {
            break;
        }
        if (current != NULL && !trap_in_kernel(tf))
        {
            current->flags |= PF_EXITING;
            do_exit(-E_KILLED);
        }
        print_trapframe(tf);
        break;

    default:
        print_trapframe(tf);
        break;
    }
}

static inline void trap_dispatch(struct trapframe *tf)
{
    if ((intptr_t)tf->cause < 0)
    {
        // interrupts
        interrupt_handler(tf);
    }
    else
    {
        // exceptions
        exception_handler(tf);
    }
}

/* *
 * trap - handles or dispatches an exception/interrupt. if and when trap() returns,
 * the code in kern/trap/trapentry.S restores the old CPU state saved in the
 * trapframe and then uses the iret instruction to return from the exception.
 * */
void trap(struct trapframe *tf)
{
    // dispatch based on what type of trap occurred
    //    cputs("some trap");
    if (current == NULL)
    {
        trap_dispatch(tf);
    }
    else
    {
        struct trapframe *otf = current->tf;
        current->tf = tf;

        bool in_kernel = trap_in_kernel(tf);

        trap_dispatch(tf);

        current->tf = otf;
        if (!in_kernel)
        {
            if (current->flags & PF_EXITING)
            {
                do_exit(-E_KILLED);
            }
            if (current->need_resched)
            {
                schedule();
            }
        }
    }
}
