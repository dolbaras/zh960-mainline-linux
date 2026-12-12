#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <stdint.h>
/* rdmem ADDR COUNT : печатает COUNT 32-битных слов физической памяти с ADDR */
int main(int argc, char **argv) {
	unsigned long a = strtoul(argv[1], 0, 0); int n = argc > 2 ? atoi(argv[2]) : 1;
	int fd = open("/dev/mem", O_RDONLY | O_SYNC);
	if (fd < 0) { perror("open /dev/mem"); return 1; }
	unsigned long pg = a & ~4095UL, off = a - pg;
	volatile uint32_t *p = mmap(0, ((off + n * 4 + 4095) & ~4095UL), PROT_READ, MAP_SHARED, fd, pg);
	if (p == MAP_FAILED) { perror("mmap"); return 1; }
	for (int i = 0; i < n; i++) printf("%08lx: %08x\n", a + 4 * i, p[off / 4 + i]);
	return 0;
}
