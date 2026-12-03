#ifndef __KERN_SYNC_SYNC_H__
#define __KERN_SYNC_SYNC_H__

#include <defs.h>
#include <intr.h>
#include <sched.h>
#include <riscv.h>
#include <assert.h>

/*
 * 【框架：单核临界区】保存当前 SIE 并在必要时关闭本地中断；恢复时仅在原先开启的
 * 情况下重新开启。这样内层函数不会破坏外层临界区。例如 do_fork 在发布进程时，
 * 调用 wakeup_proc 内部还会保存一次中断状态。它是单 hart 的局部约束，不能阻止其他
 * 处理器并发访问同一链表。
 */
static inline bool __intr_save(void)
{
    if (read_csr(sstatus) & SSTATUS_SIE)
    {
        intr_disable();
        return 1;
    }
    return 0;
}

static inline void __intr_restore(bool flag)
{
    if (flag)
    {
        intr_enable();
    }
}

#define local_intr_save(x) \
    do                     \
    {                      \
        x = __intr_save(); \
    } while (0)
#define local_intr_restore(x) __intr_restore(x);

/*
 * 这里定义实验用轻量锁。mm_lock 保护 dup_mmap 的地址空间操作；volatile 只限制
 * 部分编译器优化，完整多核同步还须使用原子操作和内存序。答辩时可以区分 PCB 状态
 * 操作所在的局部关中断区间和 mm 所管理的数据范围。
 */
typedef volatile bool lock_t;

static inline void
lock_init(lock_t *lock)
{
    *lock = 0;
}

static inline bool
try_lock(lock_t *lock)
{
    return !test_and_set_bit(0, lock);
}

static inline void
lock(lock_t *lock)
{
    while (!try_lock(lock))
    {
        schedule();
    }
}

static inline void
unlock(lock_t *lock)
{
    if (!test_and_clear_bit(0, lock))
    {
        panic("Unlock failed.\n");
    }
}

#endif /* !__KERN_SYNC_SYNC_H__ */
