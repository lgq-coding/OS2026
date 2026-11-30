#include <stdio.h>
#include <ulib.h>

int
main(void)
{
    int pid;
    int value = 0x1234;
    int code = -1;

    cprintf("cow parent initial value: 0x%x\n", value);
    pid = fork();
    if (pid < 0)
    {
        panic("cow fork failed: %d", pid);
    }

    if (pid == 0)
    {
        value = 0x5678;
        cprintf("cow child value after write: 0x%x\n", value);
        exit(0);
    }

    if (waitpid(pid, &code) != 0 || code != 0)
    {
        panic("cow child wait failed, code=%d", code);
    }

    cprintf("cow parent value after child write: 0x%x\n", value);
    assert(value == 0x1234);
    cprintf("cow pass.\n");
    return 0;
}
