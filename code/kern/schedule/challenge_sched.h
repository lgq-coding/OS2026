#ifndef __KERN_SCHEDULE_CHALLENGE_SCHED_H__
#define __KERN_SCHEDULE_CHALLENGE_SCHED_H__

#include <sched.h>

extern struct sched_class fifo_sched_class;     // 非抢占式 FIFO
extern struct sched_class sjf_sched_class;      // 非抢占式 SJF
extern struct sched_class srtf_sched_class;     // 抢占式 SRTF
extern struct sched_class priority_sched_class; // 非抢占式优先级调度

// 运行 Challenge 1 的统一模拟负载并打印定量指标
void challenge_sched_test(void);

#endif /* !__KERN_SCHEDULE_CHALLENGE_SCHED_H__ */
