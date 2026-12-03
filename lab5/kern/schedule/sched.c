#include <list.h>
#include <sync.h>
#include <proc.h>
#include <sched.h>
#include <assert.h>

/*
 * 【框架：唤醒改变资格】关本地中断后把可唤醒任务置成 RUNNABLE 并清 wait_state。
 * 该动作只更新状态，不保证下一条指令就运行目标。ZOMBIE 已结束，禁止唤醒；
 * 若目标原本已经 RUNNABLE，框架输出诊断。fork、exit 唤醒父进程、kill 唤醒等待者
 * 都使用同一接口，避免三处分别修改状态和等待原因。
 */
void wakeup_proc(struct proc_struct *proc)
{
    assert(proc->state != PROC_ZOMBIE);
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        if (proc->state != PROC_RUNNABLE)
        {
            proc->state = PROC_RUNNABLE;
            proc->wait_state = 0;
        }
        else
        {
            warn("wakeup runnable process.\n");
        }
    }
    local_intr_restore(intr_flag);
}

//lab4 请补充你在lab4中的代码
//LAB4 function3 2411804 2411738 2412592
/*
 * 【复用 Lab 4：顺序扫描】清除当前任务的重调度请求，从其节点之后向前扫描全局
 * 环形链；idle 不在普通进程链中，因此从哨兵起步。跳过哨兵及非 RUNNABLE 项，
 * 优先选第一个合适任务。环扫可能重新选中仍可运行的当前任务；无合适任务选 idle。
 * runs 统计被选中的次数。扫描与进程切换在关本地中断区间，避免状态与链表更新交错。
 */
void
schedule(void)
{
    bool intr_flag;
    local_intr_save(intr_flag);
    current->need_resched = 0;

    list_entry_t *start = current == idleproc ? &proc_list : &current->list_link;
    list_entry_t *entry = start;
    struct proc_struct *next = idleproc;

    do
    {
        entry = list_next(entry);
        if (entry == &proc_list)
            continue;
        struct proc_struct *candidate = le2proc(entry, list_link);
        if (candidate->state == PROC_RUNNABLE)
        {
            next = candidate;
            break;
        }
    } while (entry != start);next->runs++;
    proc_run(next);
    local_intr_restore(intr_flag);
}
