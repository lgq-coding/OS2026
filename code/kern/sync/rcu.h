#ifndef __KERN_SYNC_RCU_H__
#define __KERN_SYNC_RCU_H__

#include <defs.h>

// Challenge 2: simplified single-core RCU.
// rcu_barrier() waits for a grace period and runs callbacks queued by
// call_rcu().  The implementation is intentionally small and assumes the
// single-core ucore scheduler; readers must eventually call rcu_read_unlock().
struct rcu_head;

typedef void (*rcu_callback_t)(struct rcu_head *head);

struct rcu_head {
    struct rcu_head *next;
    rcu_callback_t func;
};

void rcu_init(void);
void rcu_read_lock(void);
void rcu_read_unlock(void);
void synchronize_rcu(void);
void call_rcu(struct rcu_head *head, rcu_callback_t func);
void rcu_barrier(void);
int rcu_readers_count(void);
void rcu_test(void);

#define rcu_dereference(p) (p)
#define rcu_assign_pointer(p, v) do { (p) = (v); } while (0)

#endif /* !__KERN_SYNC_RCU_H__ */
