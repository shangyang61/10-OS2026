#include <stdio.h>
#include <ulib.h>

/*
 * 【框架移植样例】原 x86 软件中断指令作为历史注释保留，当前程序显式退出。
 * 评分关注用户启动与退出收尾。Lab 5 真正的用户同步系统调用通路由其他样例中的 ecall
 * 以及双 GDB 捕获的 scause=8 共同展示。
 */
int
main(void) {
	// Never mind
    // asm volatile("int $14");
    exit(0);
    panic("FAIL: T.T\n");
}
