#ifndef __ZH_MT_BOOT_H
#define __ZH_MT_BOOT_H
enum { CHIP_SW_VER_01 = 0x0000, CHIP_SW_VER_02 = 0x0001 };
static inline int is_meta_mode(void) { return 0; }
static inline int is_advanced_meta_mode(void) { return 0; }
static inline unsigned int get_chip_sw_ver(void) { return CHIP_SW_VER_01; }
#endif
