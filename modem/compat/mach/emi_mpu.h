/* ZH960: EMI MPU не настраиваем (защита памяти от модема — отдельная задача) */
#ifndef __ZH_EMI_MPU_H
#define __ZH_EMI_MPU_H
#define NO_PROTECTION	0
#define NO_PRETECTION	0
#define SEC_RW		1
#define SEC_RW_NSEC_R	2
#define SEC_RW_NSEC_W	3
#define SEC_R_NSEC_R	4
#define FORBIDDEN	5
#define SET_ACCESS_PERMISSON(d3, d2, d1, d0)	0
static inline int emi_mpu_set_region_protection(unsigned int s, unsigned int e, int r, unsigned int p) { return 0; }
#endif
