#ifndef __KERN_SYNC_DEADLOCK_H__
#define __KERN_SYNC_DEADLOCK_H__

#include <defs.h>
#include <sem.h>

// 不在这里包含 monitor.h：框架 monitor.h 原保护宏拼写与 ifndef 不一致，重复包含会重定义。
// 用 struct monitor 前置声明即可，调用方传入 monitor_t * 完全兼容（monitor_t 即 struct monitor）。
struct proc_struct;
struct monitor;

// Initialize deadlock detector state.
void deadlock_init(void);

// Observe semaphore initialization (used to distinguish exclusive locks).
void deadlock_on_sem_init(semaphore_t *sem, int value);

// Observe semaphore down/up attempts.
void deadlock_on_sem_down(struct proc_struct *proc, semaphore_t *sem);
void deadlock_on_sem_up(struct proc_struct *proc, semaphore_t *sem);

// Observe monitor/critical-section enter/exit and ownership handoff back.
void deadlock_on_monitor_enter(struct proc_struct *proc, struct monitor *monitor);
void deadlock_on_monitor_exit(struct proc_struct *proc, struct monitor *monitor);
void deadlock_on_monitor_reenter(struct proc_struct *proc, struct monitor *monitor);

// Scan the current wait-for graph and report any cycles found.
void deadlock_check_and_report(void);

// Self-test entry, run once during normal boot after injected lab tests.
void deadlock_test(void);

#endif /* !__KERN_SYNC_DEADLOCK_H__ */
