/* ============================================================================
 * kernel/mouse.c — PS/2 Mouse Driver with IntelliMouse Extensions
 *
 * Purpose : Handles PS/2 mouse input on IRQ12 and passes movements, clicks
 *           and the scroll wheel on to the desktop. The wheel has to be
 *           activated by a magic init sequence.
 * ============================================================================ */

#include "../include/mouse.h"
#include "../include/pic.h"
#include "../include/idt.h"
#include "../include/desktop.h"
#include "../include/timer.h"

static void mouse_wait(uint8_t type) {
    int timeout = 100000;
    if (type == 0) {
        while (timeout--) {
            if ((inb(0x64) & 1) == 1) return; /* Data available */
        }
    } else {
        while (timeout--) {
            if ((inb(0x64) & 2) == 0) return; /* Ready to write */
        }
    }
}

static void mouse_write(uint8_t data) {
    mouse_wait(1);
    outb(0x64, 0xD4); /* Tell controller to send command to mouse */
    mouse_wait(1);
    outb(0x60, data);
}

static uint8_t mouse_read(void) {
    mouse_wait(0);
    return inb(0x60);
}

static void mouse_write_ack(uint8_t data) {
    mouse_write(data);
    mouse_read(); /* Read ACK 0xFA */
}

/* Bits in the first byte of a packet */
#define PACKET_LEFT_BUTTON  0x01
#define PACKET_ALWAYS_SET   0x08
#define PACKET_X_NEGATIVE   0x10
#define PACKET_Y_NEGATIVE   0x20
#define PACKET_OVERFLOW     0xC0
#define PACKET_TICKS        10

static uint8_t mouse_cycle = 0;
static uint8_t mouse_packet[4];
static uint8_t mouse_packet_size = 3; /* Defaults to 3 unless IntelliMouse is verified */

static void mouse_irq_handler(registers_t *regs) {
    (void)regs;
    
    /* Ensure there's data from the mouse */
    uint8_t status = inb(0x64);
    if (!(status & 0x20)) return; 
    
    uint8_t data = inb(0x60);

    /* The bytes of a packet follow each other quickly. After a pause, this is
     * the first one of a new packet, even if we lost some of the last one. */
    static uint32_t last_byte = 0;
    uint32_t now = timer_get_ticks();
    if (now - last_byte > PACKET_TICKS) mouse_cycle = 0;
    last_byte = now;

    /* Sync check */
    if (mouse_cycle == 0 && !(data & PACKET_ALWAYS_SET)) return;

    mouse_packet[mouse_cycle++] = data;
    if (mouse_cycle < mouse_packet_size) return;
    mouse_cycle = 0;

    uint8_t flags = mouse_packet[0];
    int dx = mouse_packet[1] - ((flags & PACKET_X_NEGATIVE) ? 256 : 0);
    int dy = mouse_packet[2] - ((flags & PACKET_Y_NEGATIVE) ? 256 : 0);
    if (flags & PACKET_OVERFLOW) dx = dy = 0;
    /* The mouse counts upwards, the screen downwards */
    desktop_mouse(dx, -dy, mouse_packet_size == 4 ? (int8_t)mouse_packet[3] : 0,
                  flags & PACKET_LEFT_BUTTON);
}

void mouse_install(void) {
    /* 1. Enable auxiliary mouse device */
    mouse_wait(1);
    outb(0x64, 0xA8);
    
    /* 2. Modify Compaq Status byte */
    mouse_wait(1);
    outb(0x64, 0x20);
    mouse_wait(0);
    uint8_t status = inb(0x60);
    status |= 2;       /* Enable IRQ12 */
    status &= ~0x20;   /* Clear Disable Mouse Clock bit */
    mouse_wait(1);
    outb(0x64, 0x60);
    mouse_wait(1);
    outb(0x60, status);
    
    /* 3. Set to default */
    mouse_write_ack(0xF6);
    
    /* 4. Enable IntelliMouse Extensions (Scroll Wheel) */
    mouse_write_ack(0xF3);
    mouse_write_ack(200);
    mouse_write_ack(0xF3);
    mouse_write_ack(100);
    mouse_write_ack(0xF3);
    mouse_write_ack(80);
    
    /* Check Device ID to see if IntelliMouse mode was accepted */
    mouse_write_ack(0xF2);
    uint8_t mouse_id = mouse_read();
    if (mouse_id == 3) {
        mouse_packet_size = 4;
    } else {
        mouse_packet_size = 3;
    }
    
    /* 5. Enable data reporting */
    mouse_write_ack(0xF4);
    
    /* 6. Register IRQ12 handler (Vector 44) */
    idt_set_handler(44, mouse_irq_handler);
    pic_unmask_irq(12); /* Unmask IRQ12 on the slave PIC */
    pic_unmask_irq(2);  /* Unmask IRQ2 on the master PIC (cascade line) */
}
