#include <list.h>
#include <sync.h>
#include <proc.h>
#include <sched.h>
#include <assert.h>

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
        }
        else
        {
            warn("wakeup runnable process.\n");
        }
    }
    local_intr_restore(intr_flag);
}

//LAB4 function3 2413423
// schedule - 选择下一个可运行线程并在必要时完成切换
void
schedule(void) {
    bool intr_flag;
    struct proc_struct *next = idleproc;

    local_intr_save(intr_flag);
    {
        list_entry_t *head = &proc_list;
        list_entry_t *start;

        /*
         * Round-robin search starts after the current process.  If the
         * current process is the last node, start from the first node
         * instead of stopping at the list head.
         */
        if (current == idleproc) {
            start = list_next(head);
        } else {
            start = list_next(&(current->list_link));
            if (start == head) {
                start = list_next(head);
            }
        }

        list_entry_t *le = start;
        do {
            if (le == head) {
                le = list_next(head);
                if (le == start) {
                    break;
                }
                continue;
            }

            struct proc_struct *p = le2proc(le, list_link);
            /*
             * idleproc is the fallback only.  Do not let it preempt a
             * real runnable thread.
             *
             * "current" is a legitimate candidate: if it is still
             * RUNNABLE and nobody else can run, the CPU must stay on it
             * instead of switching to idle (otherwise do_yield() would
             * hand the CPU to idle even though current is runnable).
             */
            if (p != idleproc && p->state == PROC_RUNNABLE) {
                next = p;
                break;
            }
            le = list_next(le);
        } while (le != start);

        /*
         * Nobody else can run: keep running current.  Do not clear
         * need_resched here -- do_yield() relies on the flag still being
         * set after schedule() returns when the CPU was not handed over.
         */
        if (next == current) {
            local_intr_restore(intr_flag);
            return;
        }

        /* Only clear the flag when the CPU is really handed over. */
        current->need_resched = 0;
        proc_run(next);
    }
    local_intr_restore(intr_flag);
}
