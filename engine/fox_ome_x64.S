/* FoxVC On-Machine Execution (OME) x86_64 Assembly Trampoline
 * System V AMD64 ABI:
 *   rdi = const void* code
 *   rsi = FoxOmeCtx* ctx
 *         [rsi + 0]  = double* regs
 *         [rsi + 8]  = double* vars
 *         [rsi + 16] = const double* num_consts
 * Returns: double in xmm0
 */
.intel_syntax noprefix
.text
.globl fox_ome_exec_x64
.type fox_ome_exec_x64, @function
fox_ome_exec_x64:
    push rbx
    push r12
    push r13
    push r14
    push r15

    mov rbx, [rsi + 0]     /* rbx = regs */
    mov r12, [rsi + 8]     /* r12 = vars */
    mov r13, [rsi + 16]    /* r13 = num_consts */
    mov r14, rsi           /* r14 = ctx */
    xorpd xmm0, xmm0

    sub rsp, 8             /* maintain 16-byte stack alignment across call rdi */
    call rdi               /* execute W^X OME machine code */
    add rsp, 8

    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    ret
.size fox_ome_exec_x64, .-fox_ome_exec_x64

.section .note.GNU-stack,"",@progbits
