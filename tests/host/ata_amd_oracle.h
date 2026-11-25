#ifndef CIUKI_ATA_AMD_ORACLE_H
#define CIUKI_ATA_AMD_ORACLE_H
void ata_amd_oracle(unsigned speed, unsigned pio, const unsigned char id[512],
                    unsigned clock, unsigned result[8]);
#endif
