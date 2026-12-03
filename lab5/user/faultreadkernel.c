#include <stdio.h>
#include <ulib.h>

/*
 * 【框架用户样例：地址范围隔离】该测试从用户态访问实验用户范围外的地址，
 * 预期进入不可恢复的用户异常路径并由 init 最终收回。它验证的是当前样例地址的不合法性，
 * 也提醒答辩时区分用户 VMA 边界、PTE_U 标志和地址是否已经映射。
 */
int
main(void) {
    cprintf("I read %08x from 0xfac00000!\n", *(unsigned *)0xfac00000);
    panic("FAIL: T.T\n");
}
