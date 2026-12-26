#include <defs.h>
#include <list.h>
#include <proc.h>
#include <assert.h>
#include <default_sched.h>

//lab6 function2 2411822

/* RR 初始化：准备 FIFO 链表、进程计数和时间片上限 */
static void
RR_init(struct run_queue *rq)
{
    list_init(&rq->run_list);
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
    rq->lab6_run_pool = NULL;
}

/* RR 入队：进程必须尚未在队列中；无效时间片重置为上限，并插到队尾 */
static void
RR_enqueue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == NULL);

    if (proc->time_slice <= 0 || proc->time_slice > rq->max_time_slice)
    {
        proc->time_slice = rq->max_time_slice;
    }

    proc->rq = rq;                                  // 记录进程所属队列
    list_add_before(&rq->run_list, &proc->run_link); // 插入链表头之前，即队尾
    rq->proc_num++;                                 // 队列节点数量保持一致
}

/* RR 出队：删除链表节点并同步 PCB 反向指针和队列计数 */
static void
RR_dequeue(struct run_queue *rq, struct proc_struct *proc)
{
    assert(proc->rq == rq);

    list_del_init(&proc->run_link);
    proc->rq = NULL;
    rq->proc_num--;
}

/* RR 选择队首进程；只负责选择，真正出队由 schedule() 统一完成 */
static struct proc_struct *
RR_pick_next(struct run_queue *rq)
{
    if (list_empty(&rq->run_list))
    {
        return NULL;
    }
    return le2proc(list_next(&rq->run_list), run_link);
}

/* RR 时钟处理：消耗一个时间片，耗尽时请求重新调度 */
static void
RR_proc_tick(struct run_queue *rq, struct proc_struct *proc)
{
    if (proc->time_slice > 0)
    {
        proc->time_slice--;
    }
    if (proc->time_slice == 0)
    {
        proc->need_resched = 1;
    }
}

struct sched_class default_sched_class = {
    .name = "RR_scheduler",
    .init = RR_init,
    .enqueue = RR_enqueue,
    .dequeue = RR_dequeue,
    .pick_next = RR_pick_next,
    .proc_tick = RR_proc_tick,
};
