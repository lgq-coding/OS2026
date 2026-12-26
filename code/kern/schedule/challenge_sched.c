#include <defs.h>
#include <list.h>
#include <proc.h>
#include <assert.h>
#include <skew_heap.h>
#include <challenge_sched.h>

/*
 * Challenge 1: additional basic scheduling policies.
 *
 * The normal Lab6 path still selects stride_sched_class in sched_init().
 * These classes can be selected by Challenge 1 build macros or tested
 * directly by challenge_sched_test().
 */

/*
 * 为 Challenge 调度类规范化进程字段：
 * - sched_burst：测试给出的预计总 CPU burst；
 * - sched_remaining：当前剩余 burst，用于 SRTF；
 * - time_slice：只有抢占式类才需要维护时间片。
 */
static void
challenge_prepare_proc(struct run_queue *rq, struct proc_struct *proc,
                       bool preemptive)
{
    if (proc->sched_burst == 0) {
        proc->sched_burst = 1;
    }
    if (proc->sched_remaining == 0) {
        proc->sched_remaining = proc->sched_burst;
    }
    if (preemptive &&
        (proc->time_slice <= 0 || proc->time_slice > rq->max_time_slice)) {
        proc->time_slice = rq->max_time_slice;
    }
}

/* ---------------- FIFO / FCFS ---------------- */

static void
fifo_init(struct run_queue *rq)
{
    list_init(&rq->run_list);
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
    rq->lab6_run_pool = NULL;
}

static void
fifo_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == NULL);
    challenge_prepare_proc(rq, proc, 0);
    proc->rq = rq;                                  // 记录进程所属的 FIFO 队列
    list_add_before(&rq->run_list, &proc->run_link); // 插入队尾
    rq->proc_num++;
}

static void
fifo_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == rq);
    list_del_init(&proc->run_link);
    proc->rq = NULL;
    rq->proc_num--;
}

static struct proc_struct *
fifo_pick_next(struct run_queue *rq)
{
    if (list_empty(&rq->run_list)) {
        return NULL;
    }
    return le2proc(list_next(&rq->run_list), run_link);
}

static void
fifo_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    (void)rq;
    if (proc->sched_remaining > 0) {
        proc->sched_remaining--;
    }
    /* Non-preemptive FIFO: the running process keeps the CPU until yield/exit. */
}

struct sched_class fifo_sched_class = {
    .name = "FIFO_scheduler",
    .init = fifo_init,
    .enqueue = fifo_enqueue,
    .dequeue = fifo_dequeue,
    .pick_next = fifo_pick_next,
    .proc_tick = fifo_proc_tick,
};

/* ---------------- SJF (non-preemptive) ---------------- */

/* SJF 比较器：sched_burst 较小的进程作为斜堆根（返回 -1 时 a 优先） */
static int
sjf_comp(void *a, void *b)
{
    struct proc_struct *p = le2proc((skew_heap_entry_t *)a, lab6_run_pool);
    struct proc_struct *q = le2proc((skew_heap_entry_t *)b, lab6_run_pool);

    if (p->sched_burst < q->sched_burst) {
        return -1;
    }
    if (p->sched_burst > q->sched_burst) {
        return 1;
    }
    if (p->pid < q->pid) {
        return -1;
    }
    if (p->pid > q->pid) {
        return 1;
    }
    return 0;
}

static void
sjf_init(struct run_queue *rq)
{
    list_init(&rq->run_list);
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
    rq->lab6_run_pool = NULL;
}

static void
sjf_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == NULL);
    challenge_prepare_proc(rq, proc, 0);
    proc->rq = rq; // 记录进程所属的 SJF 队列
    // 按预计 sched_burst 排序，堆根为最短作业
    rq->lab6_run_pool = skew_heap_insert(rq->lab6_run_pool,
                                         &proc->lab6_run_pool, sjf_comp);
    rq->proc_num++;
}

static void
sjf_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == rq);
    rq->lab6_run_pool = skew_heap_remove(rq->lab6_run_pool,
                                         &proc->lab6_run_pool, sjf_comp);
    proc->rq = NULL;
    rq->proc_num--;
}

static struct proc_struct *
sjf_pick_next(struct run_queue *rq)
{
    if (rq->lab6_run_pool == NULL) {
        return NULL;
    }
    return le2proc(rq->lab6_run_pool, lab6_run_pool);
}

static void
sjf_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    (void)rq;
    if (proc->sched_remaining > 0) {
        proc->sched_remaining--;
    }
    /* Non-preemptive SJF: compare initial bursts when enqueueing. */
}

struct sched_class sjf_sched_class = {
    .name = "SJF_scheduler",
    .init = sjf_init,
    .enqueue = sjf_enqueue,
    .dequeue = sjf_dequeue,
    .pick_next = sjf_pick_next,
    .proc_tick = sjf_proc_tick,
};

/* ---------------- SRTF (preemptive SJF) ---------------- */

/* SRTF 比较器：sched_remaining 较小的进程作为斜堆根 */
static int
srtf_comp(void *a, void *b)
{
    struct proc_struct *p = le2proc((skew_heap_entry_t *)a, lab6_run_pool);
    struct proc_struct *q = le2proc((skew_heap_entry_t *)b, lab6_run_pool);

    if (p->sched_remaining < q->sched_remaining) {
        return -1;
    }
    if (p->sched_remaining > q->sched_remaining) {
        return 1;
    }
    if (p->pid < q->pid) {
        return -1;
    }
    if (p->pid > q->pid) {
        return 1;
    }
    return 0;
}

static void
srtf_init(struct run_queue *rq)
{
    list_init(&rq->run_list);
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
    rq->lab6_run_pool = NULL;
}

static void
srtf_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == NULL);
    challenge_prepare_proc(rq, proc, 1);
    proc->rq = rq;
    rq->lab6_run_pool = skew_heap_insert(rq->lab6_run_pool,
                                         &proc->lab6_run_pool, srtf_comp);
    rq->proc_num++;
}

static void
srtf_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == rq);
    rq->lab6_run_pool = skew_heap_remove(rq->lab6_run_pool,
                                         &proc->lab6_run_pool, srtf_comp);
    proc->rq = NULL;
    rq->proc_num--;
}

static struct proc_struct *
srtf_pick_next(struct run_queue *rq)
{
    if (rq->lab6_run_pool == NULL) {
        return NULL;
    }
    return le2proc(rq->lab6_run_pool, lab6_run_pool);
}

static void
srtf_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    if (proc->sched_remaining > 0) {
        proc->sched_remaining--;
    }
    if (proc->time_slice > 0) {
        proc->time_slice--;
    }

    // 当前进程时间片耗尽，或队列中存在剩余时间更短的作业时请求抢占
    bool need = (proc->time_slice == 0);
    if (rq->lab6_run_pool != NULL) {
        struct proc_struct *shortest =
            le2proc(rq->lab6_run_pool, lab6_run_pool);
        if (shortest->sched_remaining < proc->sched_remaining) {
            need = 1;
        }
    }
    if (need) {
        proc->need_resched = 1;
    }
}

struct sched_class srtf_sched_class = {
    .name = "SRTF_scheduler",
    .init = srtf_init,
    .enqueue = srtf_enqueue,
    .dequeue = srtf_dequeue,
    .pick_next = srtf_pick_next,
    .proc_tick = srtf_proc_tick,
};

/* ---------------- Priority (non-preemptive) ---------------- */

/* Priority 比较器：lab6_priority 较大者作为斜堆根 */
static int
priority_comp(void *a, void *b)
{
    struct proc_struct *p = le2proc((skew_heap_entry_t *)a, lab6_run_pool);
    struct proc_struct *q = le2proc((skew_heap_entry_t *)b, lab6_run_pool);

    if (p->lab6_priority > q->lab6_priority) {
        return -1;
    }
    if (p->lab6_priority < q->lab6_priority) {
        return 1;
    }
    if (p->pid < q->pid) {
        return -1;
    }
    if (p->pid > q->pid) {
        return 1;
    }
    return 0;
}

static void
priority_init(struct run_queue *rq)
{
    list_init(&rq->run_list);
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
    rq->lab6_run_pool = NULL;
}

static void
priority_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == NULL);
    challenge_prepare_proc(rq, proc, 0);
    if (proc->lab6_priority == 0) {
        proc->lab6_priority = 1;
    }
    proc->rq = rq; // 记录进程所属的 Priority 队列
    rq->lab6_run_pool = skew_heap_insert(rq->lab6_run_pool,
                                         &proc->lab6_run_pool, priority_comp);
    rq->proc_num++;
}

static void
priority_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == rq);
    rq->lab6_run_pool = skew_heap_remove(rq->lab6_run_pool,
                                         &proc->lab6_run_pool, priority_comp);
    proc->rq = NULL;
    rq->proc_num--;
}

static struct proc_struct *
priority_pick_next(struct run_queue *rq)
{
    if (rq->lab6_run_pool == NULL) {
        return NULL;
    }
    return le2proc(rq->lab6_run_pool, lab6_run_pool);
}

static void
priority_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    (void)rq;
    if (proc->sched_remaining > 0) {
        proc->sched_remaining--;
    }
    /* Non-preemptive priority: higher priority waits until current yields/exits. */
}

struct sched_class priority_sched_class = {
    .name = "Priority_scheduler",
    .init = priority_init,
    .enqueue = priority_enqueue,
    .dequeue = priority_dequeue,
    .pick_next = priority_pick_next,
    .proc_tick = priority_proc_tick,
};
