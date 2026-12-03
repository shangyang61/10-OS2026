#include <stdio.h>
#include <ulib.h>

/*
 * 【框架用户样例：未映射地址】尝试读取地址 0。预期用户页故障后结束当前进程，
 * 内核仍可继续调度和收尾。printf 的后置输出不能替代 trap 分类与进程回收检查。
 */
int
main(void) {
    cprintf("I read %8x from 0.\n", *(unsigned int *)0);
    panic("FAIL: T.T\n");
}
