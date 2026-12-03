#include <stdio.h>
#include <ulib.h>

/*
 * 【框架用户样例】子进程进入自旋，父进程主动让出给子进程。
 * 父仍能再次执行，依赖时间中断触发抢占；随后 kill 设置退出意图，waitpid 回收目标。
 * 排查卡死时可依次看定时事件、need_resched、PF_EXITING 和 PROC_ZOMBIE。
 */
int
main(void) {
    int pid, ret;
    cprintf("I am the parent. Forking the child...\n");
    if ((pid = fork()) == 0) {
        cprintf("I am the child. spinning ...\n");
        while (1);
    }
    cprintf("I am the parent. Running the child...\n");

    yield();
    yield();
    yield();

    cprintf("I am the parent.  Killing the child...\n");

    assert((ret = kill(pid)) == 0);
    cprintf("kill returns %d\n", ret);

    assert((ret = waitpid(pid, NULL)) == 0);
    cprintf("wait returns %d\n", ret);

    cprintf("spin may pass.\n");
    return 0;
}
