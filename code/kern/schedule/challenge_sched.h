#ifndef __KERN_SCHEDULE_CHALLENGE_SCHED_H__
#define __KERN_SCHEDULE_CHALLENGE_SCHED_H__

#include <sched.h>

extern struct sched_class fifo_sched_class;
extern struct sched_class sjf_sched_class;
extern struct sched_class srtf_sched_class;
extern struct sched_class priority_sched_class;

void challenge_sched_test(void);

#endif /* !__KERN_SCHEDULE_CHALLENGE_SCHED_H__ */
