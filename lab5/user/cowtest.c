#include <stdio.h>
#include <ulib.h>

static volatile int value = 17;

int main(void)
{
    int pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        assert(value == 17);
        value = 31;
        assert(value == 31);
        exit(42);
    }

    int status = 0;
    assert(waitpid(pid, &status) == 0 && status == 42);
    assert(value == 17);
    value = 59;
    assert(value == 59);
    cprintf("cowtest pass.\n");
    return 0;
}
