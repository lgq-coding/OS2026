#include <defs.h>
#include <stdio.h>
#include <string.h>
#include <sync.h>
#include <wait.h>
#include <proc.h>
#include <sem.h>
#include <monitor.h>
#include <deadlock.h>

// ucore freestanding defs.h 只 typedef 了 bool，未定义 true/false 宏
#ifndef true
#define true 1
#endif
#ifndef false
#define false 0
#endif

#define DL_MAX_SEMS     128
#define DL_MAX_WAITS    64
#define DL_MAX_MONITORS 32

struct dl_sem_record {
    semaphore_t *sem;
    struct proc_struct *owner;
    bool is_lock;
    bool active;
};

struct dl_wait_edge {
    struct proc_struct *proc;
    semaphore_t *sem;
    bool reported;
    bool active;
};

struct dl_monitor_record {
    monitor_t *monitor;
    struct proc_struct *owner;
    bool active;
};

static struct dl_sem_record dl_sems[DL_MAX_SEMS];
static struct dl_wait_edge dl_waits[DL_MAX_WAITS];
static struct dl_monitor_record dl_monitors[DL_MAX_MONITORS];

static bool dl_in_report;
static volatile int dl_stat_cycles;
static volatile int dl_stat_reentries;
static volatile int dl_stat_multi_enter;

static const char *
dl_proc_name(struct proc_struct *proc) {
    if (proc == NULL) {
        return "null";
    }
    if (proc->name[0] == '\0') {
        return "unnamed";
    }
    return proc->name;
}

static int
dl_proc_pid(struct proc_struct *proc) {
    return (proc == NULL) ? -1 : proc->pid;
}

static struct dl_sem_record *
dl_find_sem_locked(semaphore_t *sem) {
    for (int i = 0; i < DL_MAX_SEMS; i++) {
        if (dl_sems[i].active && dl_sems[i].sem == sem) {
            return &dl_sems[i];
        }
    }
    return NULL;
}

static struct dl_sem_record *
dl_alloc_sem_locked(semaphore_t *sem, bool is_lock) {
    for (int i = 0; i < DL_MAX_SEMS; i++) {
        if (!dl_sems[i].active) {
            dl_sems[i].sem = sem;
            dl_sems[i].owner = NULL;
            dl_sems[i].is_lock = is_lock;
            dl_sems[i].active = true;
            return &dl_sems[i];
        }
    }
    return NULL;
}

static struct dl_wait_edge *
dl_find_wait_locked(struct proc_struct *proc) {
    for (int i = 0; i < DL_MAX_WAITS; i++) {
        if (dl_waits[i].active && dl_waits[i].proc == proc) {
            return &dl_waits[i];
        }
    }
    return NULL;
}

static struct dl_wait_edge *
dl_add_wait_locked(struct proc_struct *proc, semaphore_t *sem) {
    struct dl_wait_edge *edge = dl_find_wait_locked(proc);
    if (edge != NULL) {
        edge->sem = sem;
        edge->reported = false;
        return edge;
    }
    for (int i = 0; i < DL_MAX_WAITS; i++) {
        if (!dl_waits[i].active) {
            dl_waits[i].proc = proc;
            dl_waits[i].sem = sem;
            dl_waits[i].reported = false;
            dl_waits[i].active = true;
            return &dl_waits[i];
        }
    }
    return NULL;
}

static void
dl_remove_wait_locked(struct proc_struct *proc, semaphore_t *sem) {
    for (int i = 0; i < DL_MAX_WAITS; i++) {
        if (!dl_waits[i].active) {
            continue;
        }
        if (proc != NULL && dl_waits[i].proc != proc) {
            continue;
        }
        if (sem != NULL && dl_waits[i].sem != sem) {
            continue;
        }
        dl_waits[i].active = false;
        dl_waits[i].proc = NULL;
        dl_waits[i].sem = NULL;
        dl_waits[i].reported = false;
    }
}

static int
dl_count_active_waits_locked(void) {
    int n = 0;
    for (int i = 0; i < DL_MAX_WAITS; i++) {
        if (dl_waits[i].active) {
            n++;
        }
    }
    return n;
}

static struct proc_struct *
dl_next_holder_locked(struct proc_struct *proc) {
    struct dl_wait_edge *edge = dl_find_wait_locked(proc);
    if (edge == NULL) {
        return NULL;
    }
    struct dl_sem_record *sr = dl_find_sem_locked(edge->sem);
    if (sr == NULL || !sr->is_lock || sr->owner == NULL) {
        return NULL;
    }
    return sr->owner;
}

static bool
dl_find_cycle_locked(struct proc_struct *start) {
    if (start == NULL) {
        return false;
    }
    struct proc_struct *cur = dl_next_holder_locked(start);
    int guard = 0;
    while (cur != NULL && guard <= DL_MAX_WAITS) {
        if (cur == start) {
            return true;
        }
        cur = dl_next_holder_locked(cur);
        guard++;
    }
    return false;
}

static void
dl_report_cycle_locked(struct proc_struct *start) {
    if (dl_in_report) {
        return;
    }
    dl_in_report = true;
    dl_stat_cycles++;

    cprintf("[deadlock] cycle detected: ");
    struct proc_struct *cur = start;
    int guard = 0;
    while (cur != NULL && guard <= DL_MAX_WAITS) {
        struct dl_wait_edge *edge = dl_find_wait_locked(cur);
        if (edge == NULL) {
            break;
        }
        edge->reported = true;
        struct dl_sem_record *sr = dl_find_sem_locked(edge->sem);
        cprintf("pid %d(%s) -> sem %p -> ", dl_proc_pid(cur), dl_proc_name(cur), edge->sem);
        cur = (sr != NULL && sr->is_lock) ? sr->owner : NULL;
        guard++;
        if (cur == start) {
            break;
        }
    }
    cprintf("pid %d(%s)\n", dl_proc_pid(start), dl_proc_name(start));
    dl_in_report = false;
}

static void
dl_report_reentry_locked(struct proc_struct *proc, semaphore_t *sem) {
    if (dl_in_report) {
        return;
    }
    dl_in_report = true;
    dl_stat_reentries++;
    cprintf("[deadlock] reentry detected: pid %d(%s) already owns sem %p\n",
            dl_proc_pid(proc), dl_proc_name(proc), sem);
    dl_in_report = false;
}

static void
dl_report_monitor_reentry_locked(struct proc_struct *proc, monitor_t *monitor) {
    if (dl_in_report) {
        return;
    }
    dl_in_report = true;
    dl_stat_reentries++;
    cprintf("[deadlock] reentry detected: pid %d(%s) already owns monitor %p\n",
            dl_proc_pid(proc), dl_proc_name(proc), monitor);
    dl_in_report = false;
}

static void
dl_report_multi_enter_locked(struct proc_struct *owner, struct proc_struct *proc, monitor_t *monitor) {
    if (dl_in_report) {
        return;
    }
    dl_in_report = true;
    dl_stat_multi_enter++;
    cprintf("[deadlock] multi-enter detected: monitor %p owned by pid %d(%s), pid %d(%s) entered\n",
            monitor, dl_proc_pid(owner), dl_proc_name(owner),
            dl_proc_pid(proc), dl_proc_name(proc));
    dl_in_report = false;
}

// 同步管程 mutex 信号量的持有者记录，避免 Hoare 管程通过 next 交接 mutex 时出现陈旧 owner 误报
static void
dl_set_mutex_owner_locked(monitor_t *monitor, struct proc_struct *owner) {
    semaphore_t *mutex_sem = &monitor->mutex;
    struct dl_sem_record *sr = dl_find_sem_locked(mutex_sem);
    if (sr == NULL) {
        sr = dl_alloc_sem_locked(mutex_sem, true);
    }
    if (sr != NULL) {
        sr->is_lock = true;
        sr->owner = owner;
    }
}

static void
dl_scan_cycles_locked(void) {
    for (int i = 0; i < DL_MAX_WAITS; i++) {
        if (!dl_waits[i].active || dl_waits[i].reported) {
            continue;
        }
        struct proc_struct *p = dl_waits[i].proc;
        if (dl_find_cycle_locked(p)) {
            dl_report_cycle_locked(p);
        }
    }
}

void
deadlock_init(void) {
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        memset(dl_sems, 0, sizeof(dl_sems));
        memset(dl_waits, 0, sizeof(dl_waits));
        memset(dl_monitors, 0, sizeof(dl_monitors));
        dl_in_report = false;
        dl_stat_cycles = 0;
        dl_stat_reentries = 0;
        dl_stat_multi_enter = 0;
    }
    local_intr_restore(intr_flag);
}

void
deadlock_on_sem_init(semaphore_t *sem, int value) {
    if (sem == NULL) {
        return;
    }
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        struct dl_sem_record *sr = dl_find_sem_locked(sem);
        if (sr == NULL) {
            sr = dl_alloc_sem_locked(sem, value == 1);
        }
        if (sr != NULL) {
            sr->owner = NULL;
            sr->is_lock = (value == 1);
        }
        dl_remove_wait_locked(NULL, sem);
    }
    local_intr_restore(intr_flag);
}

void
deadlock_on_sem_down(struct proc_struct *proc, semaphore_t *sem) {
    if (proc == NULL || sem == NULL || dl_in_report) {
        return;
    }
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        if (dl_in_report) {
            local_intr_restore(intr_flag);
            return;
        }
        struct dl_sem_record *sr = dl_find_sem_locked(sem);
        if (sr == NULL && sem->value > 0) {
            sr = dl_alloc_sem_locked(sem, sem->value == 1);
        }

        if (sem->value > 0) {
            // The down will succeed immediately; record the new holder.
            dl_remove_wait_locked(proc, NULL);
            if (sr != NULL && sr->is_lock) {
                sr->owner = proc;
            }
        }
        else {
            // The down will block: record proc -> sem and check for cycles.
            struct dl_wait_edge *edge = dl_add_wait_locked(proc, sem);
            if (sr != NULL && sr->is_lock && sr->owner == proc) {
                if (edge != NULL) {
                    edge->reported = true;
                }
                dl_report_reentry_locked(proc, sem);
            }
            else {
                dl_scan_cycles_locked();
            }
        }
    }
    local_intr_restore(intr_flag);
}

void
deadlock_on_sem_up(struct proc_struct *proc, semaphore_t *sem) {
    (void)proc;
    if (sem == NULL || dl_in_report) {
        return;
    }
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        if (!dl_in_report) {
            wait_t *wait = wait_queue_first(&(sem->wait_queue));
            struct dl_sem_record *sr = dl_find_sem_locked(sem);
            if (wait != NULL) {
                struct proc_struct *waiter = wait->proc;
                dl_remove_wait_locked(waiter, sem);
                if (sr != NULL && sr->is_lock) {
                    sr->owner = waiter;
                }
            }
            else {
                if (sr != NULL && sr->is_lock) {
                    sr->owner = NULL;
                }
                dl_remove_wait_locked(NULL, sem);
            }
            dl_scan_cycles_locked();
        }
    }
    local_intr_restore(intr_flag);
}

static struct dl_monitor_record *
dl_find_monitor_locked(monitor_t *monitor) {
    for (int i = 0; i < DL_MAX_MONITORS; i++) {
        if (dl_monitors[i].active && dl_monitors[i].monitor == monitor) {
            return &dl_monitors[i];
        }
    }
    return NULL;
}

static struct dl_monitor_record *
dl_alloc_monitor_locked(monitor_t *monitor) {
    for (int i = 0; i < DL_MAX_MONITORS; i++) {
        if (!dl_monitors[i].active) {
            dl_monitors[i].monitor = monitor;
            dl_monitors[i].owner = NULL;
            dl_monitors[i].active = true;
            return &dl_monitors[i];
        }
    }
    return NULL;
}

void
deadlock_on_monitor_enter(struct proc_struct *proc, monitor_t *monitor) {
    if (proc == NULL || monitor == NULL || dl_in_report) {
        return;
    }
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        if (!dl_in_report) {
            struct dl_monitor_record *mr = dl_find_monitor_locked(monitor);
            if (mr == NULL) {
                mr = dl_alloc_monitor_locked(monitor);
            }
            if (mr != NULL) {
                if (mr->owner == proc) {
                    dl_report_monitor_reentry_locked(proc, monitor);
                }
                else if (mr->owner != NULL) {
                    dl_report_multi_enter_locked(mr->owner, proc, monitor);
                }
                else {
                    mr->owner = proc;
                    dl_set_mutex_owner_locked(monitor, proc);
                }
            }
        }
    }
    local_intr_restore(intr_flag);
}

void
deadlock_on_monitor_exit(struct proc_struct *proc, monitor_t *monitor) {
    if (proc == NULL || monitor == NULL || dl_in_report) {
        return;
    }
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        if (!dl_in_report) {
            struct dl_monitor_record *mr = dl_find_monitor_locked(monitor);
            if (mr != NULL && mr->owner == proc) {
                mr->owner = NULL;
                dl_set_mutex_owner_locked(monitor, NULL);
            }
            // 未经过管程 enter hook 的外部调用者（如直接 cond_wait）退出时不记异常，避免误报
        }
    }
    local_intr_restore(intr_flag);
}

void
deadlock_on_monitor_reenter(struct proc_struct *proc, monitor_t *monitor) {
    if (proc == NULL || monitor == NULL || dl_in_report) {
        return;
    }
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        if (!dl_in_report) {
            struct dl_monitor_record *mr = dl_find_monitor_locked(monitor);
            if (mr == NULL) {
                mr = dl_alloc_monitor_locked(monitor);
            }
            if (mr != NULL) {
                // cond_wait 唤醒或 cond_signal 从 next 返回时，按管程语义当前进程重新独占管程
                mr->owner = proc;
                dl_set_mutex_owner_locked(monitor, proc);
            }
        }
    }
    local_intr_restore(intr_flag);
}

void
deadlock_check_and_report(void) {
    if (dl_in_report) {
        return;
    }
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        if (!dl_in_report) {
            dl_scan_cycles_locked();
        }
    }
    local_intr_restore(intr_flag);
}

/* ------------------------------------------------------------------------- */
/* Challenge 1 self-test                                                     */
/* ------------------------------------------------------------------------- */

static semaphore_t dl_test_a, dl_test_b;
static semaphore_t dl_test_started[2];
static semaphore_t dl_test_go;
static semaphore_t dl_test_done;
static semaphore_t dl_test_reentry_lock;
static semaphore_t dl_test_reentry_done;
static monitor_t dl_test_monitor;
static semaphore_t dl_multi_in_section;
static semaphore_t dl_multi_release;
static semaphore_t dl_multi_holder_done;

static int
dl_deadlock_thread(void *arg) {
    int id = (int)(uintptr_t)arg;
    if (id == 0) {
        down(&dl_test_a);
        up(&dl_test_started[0]);
        down(&dl_test_go);
        down(&dl_test_b);
        up(&dl_test_done);
        up(&dl_test_b);
    }
    else {
        down(&dl_test_b);
        up(&dl_test_started[1]);
        down(&dl_test_go);
        down(&dl_test_a);
        up(&dl_test_done);
        up(&dl_test_a);
    }
    return 0;
}

// 真实线程在同一非递归互斥信号量上连续执行两次 down：第二次会在阻塞前被 hook 识别为重入
static int
dl_reentry_thread(void *arg) {
    (void)arg;
    down(&dl_test_reentry_lock);
    down(&dl_test_reentry_lock);          // 第二次 down 会睡眠，等待主线程救援
    up(&dl_test_reentry_lock);            // 救援返回后释放锁，恢复 value=1
    up(&dl_test_reentry_done);
    return 0;
}

// 真实持有管程的线程：进入管程后在另一个非锁信号量上等待主线程放行
static int
dl_holder_thread(void *arg) {
    (void)arg;
    down(&dl_test_monitor.mutex);
    deadlock_on_monitor_enter(current, &dl_test_monitor);
    up(&dl_multi_in_section);

    down(&dl_multi_release);              // 停留在持有管程临界区状态

    deadlock_on_monitor_exit(current, &dl_test_monitor);
    if (dl_test_monitor.next_count > 0) {
        up(&dl_test_monitor.next);
    } else {
        up(&dl_test_monitor.mutex);
    }
    up(&dl_multi_holder_done);
    return 0;
}

// 闯入线程：不执行 down(mutex)，直接以临界区进入接口进入已有持有者的管程
static int
dl_intruder_thread(void *arg) {
    (void)arg;
    deadlock_on_monitor_enter(current, &dl_test_monitor);
    return 0;
}

void
deadlock_test(void) {
    bool normal_ok = (dl_stat_cycles == 0 && dl_stat_reentries == 0 &&
                      dl_stat_multi_enter == 0);

    if (normal_ok) {
        cprintf("[Challenge1] normal case: PASS\n");
    }
    else {
        cprintf("[Challenge1] normal case: FAIL (cycles=%d reentry=%d multi=%d)\n",
                dl_stat_cycles, dl_stat_reentries, dl_stat_multi_enter);
    }

    // Case 2: two threads acquire one semaphore each, then wait for the other.
    int cycles_before = dl_stat_cycles;
    sem_init(&dl_test_a, 1);
    sem_init(&dl_test_b, 1);
    sem_init(&dl_test_started[0], 0);
    sem_init(&dl_test_started[1], 0);
    sem_init(&dl_test_go, 0);
    sem_init(&dl_test_done, 0);

    int p1 = kernel_thread(dl_deadlock_thread, (void *)(uintptr_t)0, 0);
    int p2 = kernel_thread(dl_deadlock_thread, (void *)(uintptr_t)1, 0);
    if (p1 > 0 && p2 > 0) {
        down(&dl_test_started[0]);
        down(&dl_test_started[1]);
        up(&dl_test_go);
        up(&dl_test_go);

        for (int i = 0; i < 200; i++) {
            bool intr_flag;
            int waiting;
            local_intr_save(intr_flag);
            waiting = dl_count_active_waits_locked();
            local_intr_restore(intr_flag);
            if (waiting >= 2) {
                break;
            }
            do_sleep(2);
        }
        deadlock_check_and_report();

        // Rescue the two blocked threads so the self-test can finish.
        up(&dl_test_a);
        up(&dl_test_b);
        down(&dl_test_done);
        down(&dl_test_done);
        do_wait(p1, NULL);
        do_wait(p2, NULL);
    }
    bool deadlock_detected = (dl_stat_cycles > cycles_before);
    if (deadlock_detected) {
        cprintf("[Challenge1] deadlock case: DETECTED\n");
    }
    else {
        cprintf("[Challenge1] deadlock case: MISS\n");
    }

    // Case 3a: a real thread performs a real second down() on a semaphore it already owns.
    int reentries_before = dl_stat_reentries;
    sem_init(&dl_test_reentry_lock, 1);
    sem_init(&dl_test_reentry_done, 0);
    int rpid = kernel_thread(dl_reentry_thread, NULL, 0);
    if (rpid > 0) {
        for (int i = 0; i < 100 && dl_stat_reentries == reentries_before; i++) {
            do_sleep(1);
        }
        // 唤醒二次 down 卡住的测试线程，让它正常释放并退出
        up(&dl_test_reentry_lock);
        down(&dl_test_reentry_done);
        do_wait(rpid, NULL);
    }
    bool sem_reentry = (dl_stat_reentries > reentries_before);

    // Case 3b: 在真实初始化管程上，同一当前进程重复进入管程（触发真实接线的 enter hook 重入分支）
    monitor_init(&dl_test_monitor, 1);
    int mr_reentries_before = dl_stat_reentries;
    deadlock_on_monitor_enter(current, &dl_test_monitor);
    deadlock_on_monitor_enter(current, &dl_test_monitor);
    deadlock_on_monitor_exit(current, &dl_test_monitor);
    bool monitor_reentry = (dl_stat_reentries > mr_reentries_before);

    if (sem_reentry && monitor_reentry) {
        cprintf("[Challenge1] reentry case: DETECTED\n");
    }
    else {
        cprintf("[Challenge1] reentry case: MISS\n");
    }

    // Case 4: 真实线程持有管程临界区期间，另一个真实线程以未持锁闯入方式调用 enter hook。
    int multi_before = dl_stat_multi_enter;
    sem_init(&dl_multi_in_section, 0);
    sem_init(&dl_multi_release, 0);
    sem_init(&dl_multi_holder_done, 0);
    int hpid = kernel_thread(dl_holder_thread, NULL, 0);
    if (hpid > 0) {
        down(&dl_multi_in_section);
        int ipid = kernel_thread(dl_intruder_thread, NULL, 0);
        if (ipid > 0) {
            do_wait(ipid, NULL);
        }
        up(&dl_multi_release);
        down(&dl_multi_holder_done);
        do_wait(hpid, NULL);
    }
    bool multi_detected = (dl_stat_multi_enter > multi_before);
    if (multi_detected) {
        cprintf("[Challenge1] multi-enter case: DETECTED\n");
    }
    else {
        cprintf("[Challenge1] multi-enter case: MISS\n");
    }
    monitor_free(&dl_test_monitor, 1);

    if (normal_ok && deadlock_detected && sem_reentry && monitor_reentry && multi_detected) {
        cprintf("[Challenge1] PASS\n");
    }
    else {
        cprintf("[Challenge1] FAIL\n");
    }
}
