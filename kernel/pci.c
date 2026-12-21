/* ============================================================================
 * kernel/pci.c — PCI Bus
 *
 * Purpose : Finds devices and reads their settings. Every device has a small
 *           table of registers, reached through two ports: one takes the
 *           address, the other one moves the data.
 * ============================================================================ */

#include "../include/pci.h"
#include "../include/pic.h"

#define ADDRESS_PORT  0xCF8
#define DATA_PORT     0xCFC
#define ENABLE        0x80000000u

#define BUSES         256
#define DEVICES       32
#define FUNCTIONS     8
#define NO_DEVICE     0xFFFFFFFFu
#define BAR_IS_IO     0x01

uint32_t pci_read(uint32_t device, uint8_t offset) {
    outl(ADDRESS_PORT, ENABLE | device | (offset & 0xFC));
    return inl(DATA_PORT);
}

uint32_t pci_find(uint8_t class_code, uint8_t subclass) {
    for (uint32_t bus = 0; bus < BUSES; bus++) {
        for (uint32_t slot = 0; slot < DEVICES; slot++) {
            for (uint32_t function = 0; function < FUNCTIONS; function++) {
                uint32_t device = bus << 16 | slot << 11 | function << 8;
                if (pci_read(device, PCI_ID) == NO_DEVICE) {
                    if (function == 0) break;      /* nothing in this slot */
                    continue;
                }
                uint32_t kind = pci_read(device, PCI_CLASS) >> 16;
                if (kind == ((uint32_t)class_code << 8 | subclass)) return device;
            }
        }
    }
    return 0;
}

void pci_enable(uint32_t device, uint32_t abilities) {
    /* The upper half is the status; writing zeros there changes nothing */
    uint32_t command = (pci_read(device, PCI_COMMAND) & 0xFFFF) | abilities;
    outl(ADDRESS_PORT, ENABLE | device | PCI_COMMAND);
    outl(DATA_PORT, command);
}

uint16_t pci_io_base(uint32_t device, int bar) {
    uint32_t value = pci_read(device, (uint8_t)PCI_BAR(bar));
    return value & BAR_IS_IO ? (uint16_t)(value & 0xFFFC) : 0;
}
