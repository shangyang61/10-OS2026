#include <stdio.h>
#include <ulib.h>

static volatile int value = 17;

/*
 * 【扩展验收】初始静态变量值为 17，子写入 31 后带退出码 42 离开，
 * 父收集退出码并仍读到 17，验证写入隔离。父再写 59，覆盖旧页可能仅剩一个引用时的路径。
 * 串口随后应显示 cowtest pass 和 init 的内存基线检查。默认模式也可得到同样的用户观测，
 * 分析 COW 时还要对照当前编译开关以及 copy_range/resolve_cow 的具体执行路径。
 */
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
