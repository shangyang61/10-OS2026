#include <stdio.h>
#include <ulib.h>

/*
 * 【框架用户样例】先验证无效 PID 与不合法的状态地址都被拒绝，再用自身栈上的 int
 * 接收有效子进程的退出码。被拒绝的调用不能抢先消费僵尸子进程的退出记录，
 * 后续的合法等待仍须成功。这对应 do_wait 的校验与回收顺序。
 */
int
main(void) {
    int pid, exit_code;
    if ((pid = fork()) == 0) {
        cprintf("fork ok.\n");
        int i;
        for (i = 0; i < 10; i ++) {
            yield();
        }
        exit(0xbeaf);
    }
    assert(pid > 0);
    assert(waitpid(-1, NULL) != 0);
    assert(waitpid(pid, (void *)0xC0000000) != 0);
    assert(waitpid(pid, &exit_code) == 0 && exit_code == 0xbeaf);
    cprintf("badarg pass.\n");
    return 0;
}
