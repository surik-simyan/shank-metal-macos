.text
.p2align 4, 0x90
.globl _lp32_import_gateway
_lp32_import_gateway:
    /* Swap back to the 64-bit host stack in r14 (rsp becomes 32-bit guest ESP). */
    xchgq %r14, %rsp

    /* Preserve i386 callee-saved registers across host C++ dispatch. */
    pushq %rbx
    pushq %rbp
    pushq %rsi
    pushq %rdi

    /* Drop guest execution lock while running host thunk code. */
    callq _lp32_guest_execution_leave

    /* lp32_dispatch_import(uint32_t import_id, uint32_t guest_esp_at_ret, uint32_t ret_eip) */
    movl (%r14), %edi
    leal 4(%r14), %esi
    movl 4(%r14), %edx
    callq _lp32_dispatch_import

    /* Save EDX:EAX return value across post-dispatch adjustments. */
    subq $16, %rsp
    movq %rax, (%rsp)

    movq %r14, %rdi
    callq _lp32_adjust_sret_stack
    movq %rax, %r14

    /* Reacquire guest execution lock and restore ds/es BEFORE loading x87 ST(0). */
    callq _lp32_guest_execution_enter
    callq _lp32_apply_thread_return_state

    movq (%rsp), %rax
    addq $16, %rsp
    movq %rax, %rdx
    shrq $32, %rdx

    popq %rdi
    popq %rsi
    popq %rbp
    popq %rbx

    movl _lp32_landing32(%rip), %ecx
    movl %ecx, (%rsp)
    movzwl _lp32_cs32(%rip), %ecx
    movl %ecx, 4(%rsp)
    leal 4(%r14), %r14d
    xchgq %r14, %rsp
    ljmp *(%r14)
