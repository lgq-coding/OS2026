#include <ulib.h>
#include <stdio.h>
#include <syscall.h>

static volatile uint32_t shared_value = 0x1234;

int
main(void) {
    int pid = fork();

    if (pid == 0) {
        shared_value = 0x5678;
        exit(0);
    }

    assert(pid > 0);
    int code = 0;
    assert(waitpid(pid, &code) == 0);

    cprintf("dirtycow parent value after child write: 0x%x\n", shared_value);
    if (shared_value == 0x1234) {
        cprintf("dirtycow safe: parent keeps a private COW page.\n");
        return 0;
    }

    cprintf("dirtycow vulnerable: child changed the shared page.\n");
    return 1;
}
