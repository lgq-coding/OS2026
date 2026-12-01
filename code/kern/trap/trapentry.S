#include <riscv.h>

    .altmacro
    .align 2
    .macro SAVE_ALL
    LOCAL _restore_kernel_sp
    LOCAL _save_context

    # If coming from userspace, preserve the user stack pointer and load
    # the kernel stack pointer. If we came from the kernel, sscratch
    # will contain 0, and we should continue on the current stack.
    csrrw sp, sscratch, sp
    bnez sp, _save_context

_restore_kernel_sp:
    csrr sp, sscratch
_save_context:
    addi sp, sp, -36 * REGBYTES
    # save x registers
    STORE x0, 0*REGBYTES(sp)
    STORE x1, 1*REGBYTES(sp)
    STORE x3, 3*REGBYTES(sp)
    STORE x4, 4*REGBYTES(sp)
    STORE x5, 5*REGBYTES(sp)
    STORE x6, 6*REGBYTES(sp)
    STORE x7, 7*REGBYTES(sp)
    STORE x8, 8*REGBYTES(sp)
    STORE x9, 9*REGBYTES(sp)
    STORE x10, 10*REGBYTES(sp)
    STORE x11, 11*REGBYTES(sp)
    STORE x12, 12*REGBYTES(sp)
    STORE x13, 13*REGBYTES(sp)
    STORE x14, 14*REGBYTES(sp)
    STORE x15, 15*REGBYTES(sp)
    STORE x16, 16*REGBYTES(sp)
    STORE x17, 17*REGBYTES(sp)
    STORE x18, 18*REGBYTES(sp)
    STORE x19, 19*REGBYTES(sp)
    STORE x20, 20*REGBYTES(sp)
    STORE x21, 21*REGBYTES(sp)
    STORE x22, 22*REGBYTES(sp)
    STORE x23, 23*REGBYTES(sp)
    STORE x24, 24*REGBYTES(sp)
    STORE x25, 25*REGBYTES(sp)
    STORE x26, 26*REGBYTES(sp)
    STORE x27, 27*REGBYTES(sp)
    STORE x28, 28*REGBYTES(sp)
    STORE x29, 29*REGBYTES(sp)
    STORE x30, 30*REGBYTES(sp)
    STORE x31, 31*REGBYTES(sp)

    # get sr, epc, tval, cause
    # Set sscratch register to 0, so that if a recursive exception
    # occurs, the exception vector knows it came from the kernel
    csrrw s0, sscratch, x0
    csrr s1, sstatus
    csrr s2, sepc
    csrr s3, 0x143
    csrr s4, scause

    STORE s0, 2*REGBYTES(sp)
    STORE s1, 32*REGBYTES(sp)
    STORE s2, 33*REGBYTES(sp)
    STORE s3, 34*REGBYTES(sp)
    STORE s4, 35*REGBYTES(sp)
    .endm

    # restore all general registers except x2 (sp): sp still points to the
    # trapframe base here and is restored last by each return path
    .macro RESTORE_GPRS
    LOAD x1, 1*REGBYTES(sp)
    LOAD x3, 3*REGBYTES(sp)
    LOAD x4, 4*REGBYTES(sp)
    LOAD x5, 5*REGBYTES(sp)
    LOAD x6, 6*REGBYTES(sp)
    LOAD x7, 7*REGBYTES(sp)
    LOAD x8, 8*REGBYTES(sp)
    LOAD x9, 9*REGBYTES(sp)
    LOAD x10, 10*REGBYTES(sp)
    LOAD x11, 11*REGBYTES(sp)
    LOAD x12, 12*REGBYTES(sp)
    LOAD x13, 13*REGBYTES(sp)
    LOAD x14, 14*REGBYTES(sp)
    LOAD x15, 15*REGBYTES(sp)
    LOAD x16, 16*REGBYTES(sp)
    LOAD x17, 17*REGBYTES(sp)
    LOAD x18, 18*REGBYTES(sp)
    LOAD x19, 19*REGBYTES(sp)
    LOAD x20, 20*REGBYTES(sp)
    LOAD x21, 21*REGBYTES(sp)
    LOAD x22, 22*REGBYTES(sp)
    LOAD x23, 23*REGBYTES(sp)
    LOAD x24, 24*REGBYTES(sp)
    LOAD x25, 25*REGBYTES(sp)
    LOAD x26, 26*REGBYTES(sp)
    LOAD x27, 27*REGBYTES(sp)
    LOAD x28, 28*REGBYTES(sp)
    LOAD x29, 29*REGBYTES(sp)
    LOAD x30, 30*REGBYTES(sp)
    LOAD x31, 31*REGBYTES(sp)
    .endm

    .macro RESTORE_ALL
    LOCAL _restore_to_s
    LOCAL _restore_done

    #lab3 function1 2411822
    #lab5 2413423: U/S 双向返回。SAVE_ALL 进入陷阱后 sscratch 已被清 0，
    # 返回目标由"帧内保存的 sstatus"（slot 32）的 SPP 位决定，不重读
    # sstatus CSR —— 重读必须借用寄存器，而此时 x2=sp 是唯一候选，
    # 借用会毁掉栈指针（旧实现 csrr x2, sstatus 的 bug 根源）：
    #   回 S 态（SPP=1）：sscratch 保持 0（SAVE_ALL 已清零，本段不写它），
    #     sp 取帧内保存的进入陷阱前的内核栈顶；
    #   回 U 态（SPP=0）：先在本陷阱帧上方算出内核栈顶写回 sscratch，
    #     供下次用户态陷入时 SAVE_ALL 的 csrrw 交换使用，再用负偏移
    #     从帧内取回用户 sp。
    # Restore the special CSRs before overwriting the general registers.
    LOAD s1, 32*REGBYTES(sp)
    csrw sstatus, s1
    LOAD s2, 33*REGBYTES(sp)
    csrw sepc, s2
    LOAD s3, 34*REGBYTES(sp)
    csrw sbadaddr, s3
    LOAD s4, 35*REGBYTES(sp)
    csrw scause, s4

    # lab5 2413423: 此刻 s1 保存的帧内 sstatus 已提交给 CSR，s1 是通用
    # 寄存器恢复段开始前唯一空闲的寄存器，立即据此分支（帧内 sstatus
    # 的 SIE 恒为 0，csrw 之后中断保持关闭，尾段不会被嵌套陷阱打断）。
    andi s1, s1, SSTATUS_SPP
    bnez s1, _restore_to_s

    # ---- 回 U 态：先算内核栈顶，再装用户 sp ----
    RESTORE_GPRS
    addi sp, sp, 36*REGBYTES     # sp = 帧顶 = 内核栈顶
    csrw sscratch, sp            # sscratch = 下次 trap 用的内核栈
    LOAD sp, -34*REGBYTES(sp)    # sp = 用户 sp（slot2 现位于 sp-272）
    j _restore_done
_restore_to_s:
    # ---- 回 S 态：sscratch 保持 0 ----
    RESTORE_GPRS
    LOAD sp, 2*REGBYTES(sp)      # sp = 进入陷阱前的内核栈顶（slot2 保存值）
_restore_done:

    .endm

    .globl __alltraps
__alltraps:
    SAVE_ALL

    #lab3 function1 2411822
    # Pass the current Trap frame as trap(struct trapframe *tf).
    mv a0, sp
    jal trap
    j __trapret

    .globl __trapret
__trapret:
    RESTORE_ALL
    # return from supervisor call
    sret
 
    .globl forkrets
forkrets:
    # set stack to this new process's trapframe
    move sp, a0
    j __trapret
