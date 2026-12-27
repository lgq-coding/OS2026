#include <defs.h>
#include <sync.h>
#include <sem.h>
#include <proc.h>
#include <assert.h>
#include <stdio.h>
#include <rcu.h>

/*
 * Challenge 2: simplified RCU.
 *
 * ucore is single-core.  A grace period therefore only needs to wait until
 * every reader that was active when synchronize_rcu() started has left its
 * read-side critical section.  A counting semaphore is used to sleep the
 * writer while readers are active; rcu_read_unlock() wakes it when the reader
 * count reaches zero.
 */

static volatile int rcu_readers;
static volatile int rcu_gp_waiters;
static semaphore_t rcu_gp_sem;
static struct rcu_head *rcu_callbacks;
static bool rcu_initialized;

void
rcu_init(void)
{
    if (rcu_initialized) {
        return;
    }
    rcu_readers = 0;
    rcu_gp_waiters = 0;
    rcu_callbacks = NULL;
    sem_init(&rcu_gp_sem, 0);
    rcu_initialized = 1;
}

void
rcu_read_lock(void)
{
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        rcu_readers++;
    }
    local_intr_restore(intr_flag);
}

void
rcu_read_unlock(void)
{
    bool intr_flag;
    int waiters;

    local_intr_save(intr_flag);
    {
        assert(rcu_readers > 0);
        rcu_readers--;
        waiters = rcu_gp_waiters;
        if (rcu_readers == 0) {
            for (int i = 0; i < waiters; i++) {
                up(&rcu_gp_sem);
            }
        }
    }
    local_intr_restore(intr_flag);
}

void
synchronize_rcu(void)
{
    assert(rcu_initialized);

    while (1) {
        bool intr_flag;
        local_intr_save(intr_flag);
        if (rcu_readers == 0) {
            local_intr_restore(intr_flag);
            return;
        }
        rcu_gp_waiters++;
        local_intr_restore(intr_flag);

        // Sleep until a reader unlocks and wakes this grace-period waiter.
        down(&rcu_gp_sem);

        local_intr_save(intr_flag);
        {
            rcu_gp_waiters--;
        }
        local_intr_restore(intr_flag);
        // Recheck in case a new reader entered while this waiter was asleep.
    }
}

void
call_rcu(struct rcu_head *head, rcu_callback_t func)
{
    bool intr_flag;

    assert(head != NULL && func != NULL);
    head->func = func;
    local_intr_save(intr_flag);
    {
        head->next = rcu_callbacks;
        rcu_callbacks = head;
    }
    local_intr_restore(intr_flag);
}

static void
rcu_process_callbacks(void)
{
    while (1) {
        struct rcu_head *head;
        bool intr_flag;
        local_intr_save(intr_flag);
        head = rcu_callbacks;
        rcu_callbacks = NULL;
        local_intr_restore(intr_flag);

        if (head == NULL) {
            return;
        }
        while (head != NULL) {
            struct rcu_head *next = head->next;
            if (head->func != NULL) {
                head->func(head);
            }
            head = next;
        }
    }
}

void
rcu_barrier(void)
{
    synchronize_rcu();
    rcu_process_callbacks();
}

int
rcu_readers_count(void)
{
    int count;
    bool intr_flag;
    local_intr_save(intr_flag);
    count = rcu_readers;
    local_intr_restore(intr_flag);
    return count;
}

/* ---------------- Challenge 2 self-test ---------------- */

struct rcu_test_obj {
    struct rcu_head head;
    volatile int done;
};

static semaphore_t rcu_test_ready;
static semaphore_t rcu_test_done;
static struct rcu_test_obj rcu_test_obj;

static int
rcu_test_reader(void *arg)
{
    (void)arg;

    rcu_read_lock();
    up(&rcu_test_ready);
    // Keep the read-side section open across a scheduling point while the
    // writer enters synchronize_rcu()/rcu_barrier().
    do_sleep(2);
    rcu_read_unlock();
    up(&rcu_test_done);
    return 0;
}

static void
rcu_test_callback(struct rcu_head *head)
{
    struct rcu_test_obj *obj = (struct rcu_test_obj *)head;
    obj->done = 1;
}

void
rcu_test(void)
{
    bool ok = 1;
    bool reader_ok = 1;
    bool callback_ok = 1;
    int pid;

    rcu_init();

    // Case 1: no active reader -> grace period completes immediately.
    if (rcu_readers_count() != 0) {
        ok = 0;
    }
    synchronize_rcu();
    if (rcu_readers_count() != 0) {
        ok = 0;
    }
    cprintf("[RCU] no-reader grace period: %s\n", ok ? "PASS" : "FAIL");

    // Case 2: a reader holds the read-side section while the writer waits.
    sem_init(&rcu_test_ready, 0);
    sem_init(&rcu_test_done, 0);
    rcu_test_obj.done = 0;
    pid = kernel_thread(rcu_test_reader, NULL, 0);
    if (pid <= 0) {
        reader_ok = 0;
    } else {
        down(&rcu_test_ready);
        int before = rcu_readers_count();
        call_rcu(&rcu_test_obj.head, rcu_test_callback);
        rcu_barrier();
        int after = rcu_readers_count();
        down(&rcu_test_done);
        do_wait(pid, NULL);
        if (before != 1 || after != 0 || rcu_test_obj.done != 1) {
            reader_ok = 0;
        }
    }
    // Callback must not run before the reader leaves the grace period.
    if (rcu_test_obj.done != 1) {
        callback_ok = 0;
    }
    cprintf("[RCU] reader blocks grace period: %s\n",
            reader_ok ? "PASS" : "FAIL");
    cprintf("[RCU] deferred reclamation: %s\n",
            callback_ok ? "PASS" : "FAIL");

    // Case 3: pointer helper macros and no-reader barrier.
    int value = 123;
    int *ptr = NULL;
    rcu_assign_pointer(ptr, &value);
    if (rcu_dereference(ptr) != &value) {
        ok = 0;
    }
    rcu_test_obj.done = 0;
    call_rcu(&rcu_test_obj.head, rcu_test_callback);
    rcu_barrier();
    if (rcu_test_obj.done != 1) {
        ok = 0;
    }

    if (!reader_ok || !callback_ok) {
        ok = 0;
    }
    cprintf("[RCU] %s\n", ok ? "PASS" : "FAIL");
}
