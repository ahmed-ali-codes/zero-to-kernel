; user/crt0.asm — first code of every program: call main(argc, argv), then exit
; The kernel starts us with argc and argv on the stack (kernel/program.c).
[BITS 32]
extern main
extern exit
global _start

section .text
_start:
    call main
    push eax
    call exit

section .note.GNU-stack noalloc noexec nowrite progbits
