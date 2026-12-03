#include <defs.h>
#include <unistd.h>
#include <syscall.h>

/*
 * 【补写：用户库实现本实验的 ABI】将系统调用号显式绑定 a0，最多四个实参显式绑定
 * a1–a4。内核入口的 ABI 槽可读取到 a5；目前这些包装最多需要四个实参。
 * a0 的 +r 约束表示汇编前后均参与数据流，memory 告知编译器系统调用可能访问内存。
 * 定长参数避免了从未传入的可变参数中读取值。ecall 后直接以约定的 a0 返回值交给 C。
 */
static inline int syscall(uint64_t number, uint64_t first, uint64_t second,
                          uint64_t third, uint64_t fourth)
{
    register uint64_t a0 asm("a0") = number;
    register uint64_t a1 asm("a1") = first;
    register uint64_t a2 asm("a2") = second;
    register uint64_t a3 asm("a3") = third;
    register uint64_t a4 asm("a4") = fourth;
    asm volatile ("ecall" : "+r"(a0) : "r"(a1), "r"(a2), "r"(a3), "r"(a4) : "memory");
    return (int)a0;
}

int
sys_exit(int64_t error_code) {
    return syscall(SYS_exit, error_code, 0, 0, 0);
}

int
sys_fork(void) {
    return syscall(SYS_fork, 0, 0, 0, 0);
}

/*
 * pid 是整数，store 是用户态指针。转换成 uintptr_t 后传递原始地址位模式，
 * 不会把指针指向的退出码内容拷进寄存器。内核验证该地址后，才在回收前写入退出码。
 */
int
sys_wait(int64_t pid, int *store) {
    return syscall(SYS_wait, pid, (uintptr_t)store, 0, 0);
}

/*
 * 四个实参依次是名称指针、名称字节数、ELF 数据地址、ELF 字节数。
 * 成功时新 ELF 已替换旧进程映像，会在新入口继续；失败按一般系统调用路径恢复旧
 * EPC 与 a0 错误码。该 ABI 面向内存中的 ELF 数据，便于实验观察映像替换。
 */
int
sys_exec(const char *name, size_t len, const void *binary, size_t size) {
    return syscall(SYS_exec, (uintptr_t)name, len, (uintptr_t)binary, size);
}

int
sys_yield(void) {
    return syscall(SYS_yield, 0, 0, 0, 0);
}

int
sys_kill(int64_t pid) {
    return syscall(SYS_kill, pid, 0, 0, 0);
}

int
sys_getpid(void) {
    return syscall(SYS_getpid, 0, 0, 0, 0);
}

int
sys_putc(int64_t c) {
    return syscall(SYS_putc, c, 0, 0, 0);
}

int
sys_pgdir(void) {
    return syscall(SYS_pgdir, 0, 0, 0, 0);
}
