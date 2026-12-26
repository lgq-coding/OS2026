#ifndef __KERN_SCHEDULE_SCHED_RR_H__
#define __KERN_SCHEDULE_SCHED_RR_H__

#include <sched.h>

extern struct sched_class default_sched_class; // RR 调度类
extern struct sched_class stride_sched_class;  // Stride 调度类

#endif /* !__KERN_SCHEDULE_SCHED_RR_H__ */

