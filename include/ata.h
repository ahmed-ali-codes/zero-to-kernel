/* ============================================================================
 * include/ata.h — IDE/ATA Hard Disk Interface
 * ============================================================================ */

#ifndef ATA_H
#define ATA_H

#include <stdint.h>

#define SECTOR_SIZE  512

/* Look for a hard disk on the two IDE channels. Returns 0 if one was found. */
int ata_init(void);

/* Size of the disk in sectors (0 if there is no disk) */
uint32_t ata_sectors(void);

/* Read or write whole sectors. Returns 0 on success, -1 on error. */
int ata_read(uint32_t lba, uint32_t count, void *buf);
int ata_write(uint32_t lba, uint32_t count, const void *buf);

/* Make sure everything written so far is on the disk */
int ata_flush(void);

#endif /* ATA_H */
