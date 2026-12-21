; ============================================================================
; boot/interrupts.asm — ISR / IRQ Assembly Stubs
;
; Purpose : Provides the low-level entry points for all 32 CPU exception
;           handlers (ISR 0-31) and 16 hardware IRQ handlers (IRQ 0-15).
;           Each stub saves CPU state (via pusha), pushes the interrupt
;           number + error code, then calls the appropriate C dispatcher.
;           Also provides gdt_flush and idt_flush helpers.
;
; Called by: idt.c (installs stub addresses into IDT)
; Calls    : isr_handler() and irq_handler() in idt.c
; ============================================================================

[BITS 32]
[EXTERN isr_handler]
[EXTERN irq_handler]

; ---------------------------------------------------------------------------
; gdt_flush — load the new GDT and reload all segment registers
; Called from gdt.c: gdt_flush((uint32_t)&gdt_ptr);
; ---------------------------------------------------------------------------
[GLOBAL gdt_flush]
gdt_flush:
    mov eax, [esp+4]    ; get pointer to gdt_ptr struct
    lgdt [eax]          ; load GDT register

    ; Reload code segment via a far jump
    mov ax, 0x10        ; kernel data segment selector
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    jmp 0x08:.flush     ; far jump to reload CS with kernel code selector
.flush:
    ret

; ---------------------------------------------------------------------------
; idt_flush — load the IDT register
; Called from idt.c: idt_flush((uint32_t)&idt_ptr);
; ---------------------------------------------------------------------------
[GLOBAL idt_flush]
idt_flush:
    mov eax, [esp+4]
    lidt [eax]
    ret

; ---------------------------------------------------------------------------
; Macro helpers
; ---------------------------------------------------------------------------

; ISR stub WITHOUT error code (CPU does not push one — we push a dummy 0)
%macro ISR_NO_ERR 1
[GLOBAL isr%1]
isr%1:
    cli
    push byte 0         ; dummy error code
    push byte %1        ; interrupt number
    jmp isr_common_stub
%endmacro

; ISR stub WITH error code (CPU already pushed one)
%macro ISR_ERR 1
[GLOBAL isr%1]
isr%1:
    cli
    push byte %1        ; interrupt number (error code already on stack)
    jmp isr_common_stub
%endmacro

; IRQ stub — remapped to IDT vectors 32-47
%macro IRQ 2
[GLOBAL irq%1]
irq%1:
    cli
    push byte 0         ; dummy error code
    push byte %2        ; IRQ number (as interrupt vector)
    jmp irq_common_stub
%endmacro

; ---------------------------------------------------------------------------
; CPU Exception ISRs (vectors 0-31)
; ---------------------------------------------------------------------------
ISR_NO_ERR  0   ; Divide By Zero
ISR_NO_ERR  1   ; Debug
ISR_NO_ERR  2   ; Non-Maskable Interrupt
ISR_NO_ERR  3   ; Breakpoint
ISR_NO_ERR  4   ; Overflow
ISR_NO_ERR  5   ; Bound Range Exceeded
ISR_NO_ERR  6   ; Invalid Opcode
ISR_NO_ERR  7   ; Device Not Available
ISR_ERR     8   ; Double Fault (has error code)
ISR_NO_ERR  9   ; Coprocessor Segment Overrun
ISR_ERR    10   ; Invalid TSS
ISR_ERR    11   ; Segment Not Present
ISR_ERR    12   ; Stack-Segment Fault
ISR_ERR    13   ; General Protection Fault
ISR_ERR    14   ; Page Fault
ISR_NO_ERR 15   ; Reserved
ISR_NO_ERR 16   ; x87 FPU Error
ISR_ERR    17   ; Alignment Check
ISR_NO_ERR 18   ; Machine Check
ISR_NO_ERR 19   ; SIMD FP Exception
ISR_NO_ERR 20   ; Virtualisation Exception
ISR_ERR    21   ; Control Protection
ISR_NO_ERR 22   ; Reserved
ISR_NO_ERR 23   ; Reserved
ISR_NO_ERR 24   ; Reserved
ISR_NO_ERR 25   ; Reserved
ISR_NO_ERR 26   ; Reserved
ISR_NO_ERR 27   ; Reserved
ISR_NO_ERR 28   ; Reserved
ISR_NO_ERR 29   ; Reserved
ISR_ERR    30   ; Security Exception
ISR_NO_ERR 31   ; Reserved

; ---------------------------------------------------------------------------
; Hardware IRQs (vectors 32-47, IRQs 0-15)
; ---------------------------------------------------------------------------
IRQ  0, 32   ; PIT Timer
IRQ  1, 33   ; PS/2 Keyboard
IRQ  2, 34   ; Cascade (slave PIC)
IRQ  3, 35   ; COM2
IRQ  4, 36   ; COM1
IRQ  5, 37   ; LPT2
IRQ  6, 38   ; Floppy Disk
IRQ  7, 39   ; LPT1 / Spurious
IRQ  8, 40   ; RTC
IRQ  9, 41   ; Free / ACPI
IRQ 10, 42   ; Free
IRQ 11, 43   ; Free
IRQ 12, 44   ; PS/2 Mouse
IRQ 13, 45   ; FPU
IRQ 14, 46   ; Primary ATA
IRQ 15, 47   ; Secondary ATA

; System call: "int 0x80" from a program
[GLOBAL syscall_entry]
syscall_entry:
    push dword 0
    push dword 0x80
    jmp isr_common_stub

; ---------------------------------------------------------------------------
; Common stubs — save the registers, call the C dispatcher, restore, return
; Stack at this point (top to bottom):
;   [int_no, err_code]               <- pushed by our macro
;   [eip, cs, eflags]                <- pushed by CPU
;   [useresp, ss]                    <- also by CPU, if a program was running
; ---------------------------------------------------------------------------
%macro COMMON_STUB 2
%1:
    pusha                   ; push eax, ecx, edx, ebx, esp, ebp, esi, edi
    mov ax, ds
    push eax                ; save data segment

    mov ax, 0x10            ; load kernel data segment
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    cld                     ; compiled C code relies on this

    push esp                ; pass pointer to registers_t to C handler
    call %2
    add esp, 4              ; remove argument
    jmp interrupt_return
%endmacro

COMMON_STUB isr_common_stub, isr_handler
COMMON_STUB irq_common_stub, irq_handler

; Also the first thing a new task runs (see task_create in task.c)
[GLOBAL interrupt_return]
interrupt_return:
    pop eax                 ; restore data segment
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    popa
    add esp, 8              ; clean up int_no and err_code
    iret                    ; also restores the interrupt flag

; ---------------------------------------------------------------------------
; task_switch_stack(uint32_t *save_esp, uint32_t new_esp)
; Continue on another task's stack. Returns to wherever that task called
; this function. The caller saves the other registers.
; ---------------------------------------------------------------------------
[GLOBAL task_switch_stack]
task_switch_stack:
    mov eax, [esp+4]
    mov edx, [esp+8]
    push ebp
    push ebx
    push esi
    push edi
    mov [eax], esp
    mov esp, edx
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret

; ---------------------------------------------------------------------------
; tss_flush — tell the CPU which descriptor holds the task state segment
; ---------------------------------------------------------------------------
[GLOBAL tss_flush]
tss_flush:
    mov ax, 0x28
    ltr ax
    ret

section .note.GNU-stack noalloc noexec nowrite progbits
