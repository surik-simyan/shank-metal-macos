.text
.p2align 4, 0x90
.globl _run_compat32
_run_compat32:
    /*
     * uint64_t run_compat32(uint32_t eip, uint32_t esp, uint16_t cs32)
     *
     * r14 carries the 64-bit host stack pointer across 32-bit compatibility
     * execution; (%r14) holds the far pointer to jump to after swapping stacks.
     */
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    subq $24, %rsp
    movl %edi, (%rsp)
    movzwl %dx, %edx
    movl %edx, 4(%rsp)
    movl %esi, %r14d
    xchgq %r14, %rsp
    ljmp *(%r14)
    ud2
