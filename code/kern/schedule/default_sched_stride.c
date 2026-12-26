#include <defs.h>
#include <list.h>
#include <proc.h>
#include <assert.h>
#include <default_sched.h>
#include <stdio.h>

//lab6 function3 2413423

#define BIG_STRIDE 0x7FFFFFFF // stride 步长基数；2^31 以内便于用有符号差值处理回绕

/*
 * stride 比较函数：返回 -1 表示 a 应作为堆根（lab6_stride 最小/最落后）。
 * stride 是 uint32_t，直接相减即可处理回绕：当两个 stride 距离不超过
 * BIG_STRIDE 时，int32_t 的差值符号与真实领先/落后关系一致（溢出后
 * 领先/落后关系反转，排序仍然正确）。
 */
static int
proc_stride_comp_f(void *a, void *b) {
    struct proc_struct *p = le2proc((skew_heap_entry_t *)a, lab6_run_pool);
    struct proc_struct *q = le2proc((skew_heap_entry_t *)b, lab6_run_pool);
    int32_t c = (int32_t)(p->lab6_stride - q->lab6_stride);
    if (c > 0) {
        return 1;
    }
    else if (c == 0) {
        return 0;
    }
    return -1;
}

/* 初始化 Stride 运行队列：堆根为空，进程计数清零 */
static void
stride_init(struct run_queue *rq) {
    rq->lab6_run_pool = NULL;
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
}

/*
 * 加入斜堆并记录所属队列，计数增 1；
 * 时间片缺失（<=0）或超出上限时补齐为 max_time_slice，尚有剩余则保留。
 */
static void
stride_enqueue(struct run_queue *rq, struct proc_struct *proc) {
    rq->lab6_run_pool = skew_heap_insert(rq->lab6_run_pool, &(proc->lab6_run_pool), proc_stride_comp_f);
    proc->rq = rq; // 记录进程属于当前 Stride 运行队列
    if (proc->time_slice <= 0 || proc->time_slice > rq->max_time_slice) {
        proc->time_slice = rq->max_time_slice;
    }
    rq->proc_num ++;
}

static void
stride_dequeue(struct run_queue *rq, struct proc_struct *proc) {
    rq->lab6_run_pool = skew_heap_remove(rq->lab6_run_pool, &(proc->lab6_run_pool), proc_stride_comp_f);
    proc->rq = NULL; // 出队后清除 PCB 中的所属队列指针
    rq->proc_num --;
}

/*
 * Case 1：空队列返回 NULL。
 * Case 2：取堆根（stride 最小）进程，按优先级推进其 stride
 *（步长 = BIG_STRIDE / 优先级，优先级 0 按 1 处理防止除零），
 * 进程不出队，出队由框架随后完成。
 */
static struct proc_struct *
stride_pick_next(struct run_queue *rq) {
    struct proc_struct *proc = NULL;
    if (rq->lab6_run_pool == NULL) {
        return NULL;
    }
    proc = le2proc(rq->lab6_run_pool, lab6_run_pool);
    // 优先级越大，pass 越小，进程越容易保持较小 stride；0 按 1 防止除零
    uint32_t priority = (proc->lab6_priority == 0) ? 1 : proc->lab6_priority;
    proc->lab6_stride += BIG_STRIDE / priority;
    return proc;
}

/* 消耗一个时间片；耗尽时置 need_resched 请求重新调度 */
static void
stride_proc_tick(struct run_queue *rq, struct proc_struct *proc) {
    if (proc->time_slice > 0) {
        proc->time_slice --;
    }
    if (proc->time_slice == 0) {
        proc->need_resched = 1;
    }
}

struct sched_class stride_sched_class = {
    .name = "stride_scheduler",
    .init = stride_init,
    .enqueue = stride_enqueue,
    .dequeue = stride_dequeue,
    .pick_next = stride_pick_next,
    .proc_tick = stride_proc_tick,
};
