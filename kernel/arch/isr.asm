bits 64
default rel
section .text

extern isr_dispatch
global isr_table

%macro STUB_NOERR 1
isr_%1:
    push 0
    push %1
    jmp isr_common
%endmacro

%macro STUB_ERR 1
isr_%1:
    push %1
    jmp isr_common
%endmacro

%assign i 0
%rep 48
  %if i == 8 || (i >= 10 && i <= 14) || i == 17 || i == 21 || i == 29 || i == 30
    STUB_ERR i
  %else
    STUB_NOERR i
  %endif
  %assign i i+1
%endrep

isr_common:
    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15
    mov rbx, rsp
    sub rsp, 512
    fxsave [rsp]
    mov rcx, rbx
    sub rsp, 32
    cld
    call isr_dispatch
    add rsp, 32
    fxrstor [rsp]
    add rsp, 512
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    pop rax
    add rsp, 16
    iretq

section .rdata
isr_table:
%assign i 0
%rep 48
    dq isr_ %+ i
  %assign i i+1
%endrep

section .text
global gdt_load
gdt_load:
    lgdt [rcx]
    mov ax, r8w
    mov ds, ax
    mov es, ax
    mov ss, ax
    xor eax, eax
    mov fs, ax
    mov gs, ax
    movzx rdx, dx
    lea rax, [rel .reload]
    push rdx
    push rax
    retfq
.reload:
    ret

global setjmp
setjmp:
    mov [rcx], rbx
    mov [rcx+8], rbp
    mov [rcx+16], rdi
    mov [rcx+24], rsi
    lea rdx, [rsp+8]
    mov [rcx+32], rdx
    mov [rcx+40], r12
    mov [rcx+48], r13
    mov [rcx+56], r14
    mov [rcx+64], r15
    mov rdx, [rsp]
    mov [rcx+72], rdx
    stmxcsr [rcx+80]
    fnstcw [rcx+84]
    movdqu [rcx+96], xmm6
    movdqu [rcx+112], xmm7
    movdqu [rcx+128], xmm8
    movdqu [rcx+144], xmm9
    movdqu [rcx+160], xmm10
    movdqu [rcx+176], xmm11
    movdqu [rcx+192], xmm12
    movdqu [rcx+208], xmm13
    movdqu [rcx+224], xmm14
    movdqu [rcx+240], xmm15
    xor eax, eax
    ret

global longjmp
longjmp:
    mov eax, edx
    test eax, eax
    jnz .nz
    inc eax
.nz:
    mov rbx, [rcx]
    mov rbp, [rcx+8]
    mov rdi, [rcx+16]
    mov rsi, [rcx+24]
    mov r12, [rcx+40]
    mov r13, [rcx+48]
    mov r14, [rcx+56]
    mov r15, [rcx+64]
    ldmxcsr [rcx+80]
    fldcw [rcx+84]
    movdqu xmm6, [rcx+96]
    movdqu xmm7, [rcx+112]
    movdqu xmm8, [rcx+128]
    movdqu xmm9, [rcx+144]
    movdqu xmm10, [rcx+160]
    movdqu xmm11, [rcx+176]
    movdqu xmm12, [rcx+192]
    movdqu xmm13, [rcx+208]
    movdqu xmm14, [rcx+224]
    movdqu xmm15, [rcx+240]
    mov rsp, [rcx+32]
    jmp qword [rcx+72]
