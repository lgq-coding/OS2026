#include <list.h>
#include <sync.h>
#include <proc.h>
#include <sched.h>
#include <stdio.h>
#include <assert.h>
#include <default_sched.h>
#include <challenge_sched.h>

// 系统睡眠/定时器队列：用于管理需要延时唤醒的进程
static list_entry_t timer_list;

// 当前选中的调度类，指向 RR、Stride 或 Challenge 调度器
static struct sched_class *sched_class;

// 指向下面唯一的全局运行队列 __rq
static struct run_queue *rq;

// 统一切入调度类的入队函数；idleproc 是兜底进程，不进入普通队列
static inline void
sched_class_enqueue(struct proc_struct *proc)
{
    if (proc != idleproc)
    {
        sched_class->enqueue(rq, proc);
    }
}

// 统一切入调度类的出队函数；调用者必须保证 proc 已在 rq 中
static inline void
sched_class_dequeue(struct proc_struct *proc)
{
    sched_class->dequeue(rq, proc);
}

// 通过当前调度类选择下一个可运行进程，函数本身不负责出队
static inline struct proc_struct *
sched_class_pick_next(void)
{
    return sched_class->pick_next(rq);
}

// 时钟 tick 的统一入口：idleproc 只设置 need_resched，普通进程交给调度类处理
void sched_class_proc_tick(struct proc_struct *proc)
{
    if (proc != idleproc)
    {
        sched_class->proc_tick(rq, proc);
    }
    else
    {
        proc->need_resched = 1;
    }
}

// 本实验只有一个 CPU，因此使用一个全局运行队列
static struct run_queue __rq;

void sched_init(void)
{
    list_init(&timer_list);

    // 默认提交版本使用 Stride；Challenge 构建时通过宏选择其他调度类
#if defined(LAB6_CHALLENGE_FIFO)
    sched_class = &fifo_sched_class;
#elif defined(LAB6_CHALLENGE_SJF)
    sched_class = &sjf_sched_class;
#elif defined(LAB6_CHALLENGE_SRTF)
    sched_class = &srtf_sched_class;
#elif defined(LAB6_CHALLENGE_PRIORITY)
    sched_class = &priority_sched_class;
#else
    sched_class = &stride_sched_class;
#endif

    rq = &__rq;
    rq->max_time_slice = MAX_TIME_SLICE;
    sched_class->init(rq);

    cprintf("sched class: %s\n", sched_class->name);

#ifdef LAB6_CHALLENGE_TEST
    challenge_sched_test();
#endif
}

void wakeup_proc(struct proc_struct *proc)
{
    assert(proc->state != PROC_ZOMBIE);
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        if (proc->state != PROC_RUNNABLE)
        {
            proc->state = PROC_RUNNABLE;
            proc->wait_state = 0;
            // 只有状态真正发生变化时才入队；current 正在运行，不需要重复入队
            if (proc != current)
            {
                sched_class_enqueue(proc);
            }
        }
        else
        {
            warn("wakeup runnable process.\n");
        }
    }
    local_intr_restore(intr_flag);
}

//lab4 2411822 补充 schedule 实现
// schedule - select the next runnable process through the current scheduling class.
void
schedule(void)
{
    bool intr_flag;                 // 保存调度前的 SIE，恢复时使用
    struct proc_struct *next = NULL; // 下一运行进程；空队列时回退 idleproc

    local_intr_save(intr_flag);
    {
        current->need_resched = 0;

        // A runnable current process must re-enter the run queue before the
        // scheduling class chooses the next process.  This also handles
        // do_yield() and timer-driven preemption.
        if (current->state == PROC_RUNNABLE)
        {
            sched_class_enqueue(current);
        }

        next = sched_class_pick_next();
        if (next != NULL)
        {
            sched_class_dequeue(next);
        }
        else
        {
            // The idle process is not kept in the normal run queue.
            next = idleproc;
        }

        if (next != current)
        {
            proc_run(next);
        }
    }
    local_intr_restore(intr_flag);
}
