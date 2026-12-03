.text
.globl kernel_thread_entry
/*
 * 【框架：内核线程初始汇编入口】kernel_thread 构造的陷阱帧让 s0 保存目标函数，
 * s1 保存参数。先把 s1 移到 C ABI 的首参数 a0，再 jalr 调用 s0。函数若返回，
 * 它的返回码也在 a0，随后传给 do_exit。首个用户过渡线程成功 exec 时会经 sret
 * 从这里切换到用户入口，因此该成功路径不再返回到这段汇编。
 */
kernel_thread_entry:        # void kernel_thread(void)
	move a0, s1
	jalr s0

	jal do_exit
