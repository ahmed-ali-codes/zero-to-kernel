/* ============================================================================
 * include/pci.h — Finding Devices on the PCI Bus
 * ============================================================================ */

#ifndef PCI_H
#define PCI_H

#include <stdint.h>

/* Offsets of registers that every device has */
#define PCI_ID         0x00
#define PCI_COMMAND    0x04
#define PCI_CLASS      0x08
#define PCI_BAR(n)     (0x10 + 4 * (n))
#define PCI_INTERRUPT  0x3C

#define PCI_COMMAND_IO      0x01    /* answer to port accesses */
#define PCI_COMMAND_MEMORY  0x02    /* answer to memory accesses */
#define PCI_COMMAND_MASTER  0x04    /* may access RAM by itself */

/* Find the first device of a kind. Returns its address, or 0 if there is
 * none (the device at address 0 is always a bridge). */
uint32_t pci_find(uint8_t class_code, uint8_t subclass);

uint32_t pci_read(uint32_t device, uint8_t offset);

/* Switch on abilities of a device (PCI_COMMAND_...) */
void pci_enable(uint32_t device, uint32_t abilities);

/* First port of an I/O region, or 0 if this is not one */
uint16_t pci_io_base(uint32_t device, int bar);

#endif /* PCI_H */
