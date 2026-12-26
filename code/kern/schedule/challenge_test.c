#include <defs.h>
#include <proc.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <default_sched.h>
#include <challenge_sched.h>

#define CHALLENGE_JOBS 4 // 统一对比负载中的作业数

/* 一个测试作业的输入参数 */
struct challenge_spec {
    int pid;             // 模拟进程 PID
    int arrival;         // 到达时间
    int burst;           // 预计/总 CPU burst（tick）
    uint32_t priority;   // Stride/Priority 使用的优先级
};

/* 模拟过程中某个作业的运行状态和指标记录 */
struct challenge_job {
    struct proc_struct proc; // 供调度类操作的 mock PCB
    int arrival;              // 到达时间
    int burst;                // 总 CPU burst
    int remaining;            // 剩余 CPU burst
    int start;                // 首次开始运行的 tick
    int completion;           // 完成 tick
    int state;                // JOB_NOT_ARRIVED / QUEUED / RUNNING / DONE
};

enum {
    JOB_NOT_ARRIVED = 0,
    JOB_QUEUED,
    JOB_RUNNING,
    JOB_DONE,
};

/*
 * Arrival times are deliberately staggered so that the preemptive SRTF test
 * can demonstrate a preemption that non-preemptive SJF cannot perform.
 */
static const struct challenge_spec specs[CHALLENGE_JOBS] = {
    { 101, 0, 8, 1 },
    { 102, 1, 4, 2 },
    { 103, 2, 9, 5 },
    { 104, 3, 5, 4 },
};

static void
challenge_reset(struct challenge_job jobs[CHALLENGE_JOBS])
{
    for (int i = 0; i < CHALLENGE_JOBS; i++) {
        memset(&jobs[i], 0, sizeof(jobs[i]));
        jobs[i].arrival = specs[i].arrival;
        jobs[i].burst = specs[i].burst;
        jobs[i].remaining = specs[i].burst;
        jobs[i].start = -1;
        jobs[i].completion = -1;
        jobs[i].state = specs[i].arrival == 0 ? JOB_QUEUED : JOB_NOT_ARRIVED;

        jobs[i].proc.pid = specs[i].pid;
        jobs[i].proc.state = PROC_RUNNABLE;
        jobs[i].proc.lab6_priority = specs[i].priority;
        jobs[i].proc.sched_burst = specs[i].burst;
        jobs[i].proc.sched_remaining = specs[i].burst;
        jobs[i].proc.lab6_stride = 0;
        jobs[i].proc.time_slice = 0;
        list_init(&jobs[i].proc.run_link);
        skew_heap_init(&jobs[i].proc.lab6_run_pool);
    }
}

static int
challenge_index(struct challenge_job jobs[CHALLENGE_JOBS],
                struct proc_struct *proc)
{
    for (int i = 0; i < CHALLENGE_JOBS; i++) {
        if (&jobs[i].proc == proc) {
            return i;
        }
    }
    return -1;
}

static void
challenge_run(struct sched_class *cls, bool preemptive)
{
    struct challenge_job jobs[CHALLENGE_JOBS];
    struct run_queue rq;
    int order[CHALLENGE_JOBS]; // 各作业首次开始运行的顺序
    int order_n = 0;
    int current = -1;           // 当前运行作业下标，-1 表示需要重新选择
    int completed = 0;          // 已完成作业数
    int t = 0;                  // 当前模拟时刻（tick）

    challenge_reset(jobs);
    memset(&rq, 0, sizeof(rq));
    cls->init(&rq);

    for (int i = 0; i < CHALLENGE_JOBS; i++) {
        if (jobs[i].state == JOB_QUEUED) {
            cls->enqueue(&rq, &jobs[i].proc);
        }
    }

    while (completed < CHALLENGE_JOBS && t < 1000) {
        for (int i = 0; i < CHALLENGE_JOBS; i++) {
            if (jobs[i].state == JOB_NOT_ARRIVED && jobs[i].arrival <= t) {
                jobs[i].state = JOB_QUEUED;
                cls->enqueue(&rq, &jobs[i].proc);
            }
        }

        if (current < 0) {
            struct proc_struct *next = cls->pick_next(&rq);
            if (next == NULL) {
                t++;
                continue;
            }
            cls->dequeue(&rq, next);
            current = challenge_index(jobs, next);
            assert(current >= 0);
            jobs[current].state = JOB_RUNNING;
            jobs[current].proc.need_resched = 0;
            if (jobs[current].start < 0) {
                jobs[current].start = t;
                order[order_n++] = jobs[current].proc.pid;
            }
        }

        uint32_t before = jobs[current].proc.sched_remaining;
        cls->proc_tick(&rq, &jobs[current].proc);
        if (jobs[current].proc.sched_remaining == before && before > 0) {
            jobs[current].proc.sched_remaining--;
        }
        jobs[current].remaining = (int)jobs[current].proc.sched_remaining;
        t++;

        if (jobs[current].remaining <= 0) {
            jobs[current].completion = t;
            jobs[current].state = JOB_DONE;
            completed++;
            current = -1;
            continue;
        }

        if (preemptive && jobs[current].proc.need_resched) {
            jobs[current].proc.need_resched = 0;
            jobs[current].state = JOB_QUEUED;
            cls->enqueue(&rq, &jobs[current].proc);
            current = -1;
        }
    }

    assert(completed == CHALLENGE_JOBS);

    int total_wait = 0;
    int total_turn = 0;
    int total_resp = 0;
    int makespan = 0;
    for (int i = 0; i < CHALLENGE_JOBS; i++) {
        assert(jobs[i].state == JOB_DONE);
        int wait = jobs[i].completion - jobs[i].arrival - jobs[i].burst;
        int turn = jobs[i].completion - jobs[i].arrival;
        int resp = jobs[i].start - jobs[i].arrival;
        total_wait += wait;
        total_turn += turn;
        total_resp += resp;
        if (jobs[i].completion > makespan) {
            makespan = jobs[i].completion;
        }
    }

    int wait10 = (total_wait * 10 + CHALLENGE_JOBS / 2) / CHALLENGE_JOBS;
    int turn10 = (total_turn * 10 + CHALLENGE_JOBS / 2) / CHALLENGE_JOBS;
    int resp10 = (total_resp * 10 + CHALLENGE_JOBS / 2) / CHALLENGE_JOBS;

    cprintf("[Challenge1] %s order:", cls->name);
    for (int i = 0; i < order_n; i++) {
        cprintf(" %d", order[i]);
    }
    cprintf(" | avg_wait=%d.%d avg_turn=%d.%d avg_resp=%d.%d makespan=%d\n",
            wait10 / 10, wait10 % 10,
            turn10 / 10, turn10 % 10,
            resp10 / 10, resp10 % 10,
            makespan);
}

void
challenge_sched_test(void)
{
    cprintf("[Challenge1] workload: P101(0,8,prio1) P102(1,4,prio2) "
            "P103(2,9,prio5) P104(3,5,prio4)\n");
    challenge_run(&default_sched_class, 1);
    challenge_run(&stride_sched_class, 1);
    challenge_run(&fifo_sched_class, 0);
    challenge_run(&sjf_sched_class, 0);
    challenge_run(&srtf_sched_class, 1);
    challenge_run(&priority_sched_class, 0);
    cprintf("[Challenge1] PASS\n");
}
