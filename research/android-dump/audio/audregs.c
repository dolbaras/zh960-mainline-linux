#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <time.h>
typedef struct { uint32_t offset, value, mask; } Register_Control;
#define M 'C'
#define SET_AUDSYS_REG _IOWR(M, 0x00, Register_Control*)
#define GET_AUDSYS_REG _IOWR(M, 0x01, Register_Control*)
#define SET_ANAAFE_REG _IOWR(M, 0x02, Register_Control*)
#define GET_ANAAFE_REG _IOWR(M, 0x03, Register_Control*)
static int fd;
static uint32_t rd(unsigned long cmd, uint32_t off) { Register_Control r = { off, 0, 0 }; if (ioctl(fd, cmd, &r) < 0) return 0xdeadbeef; return r.value; }
static void dump(const char *tag) {
	printf("### %s\n", tag);
	for (uint32_t o = 0; o <= 0x5c0; o += 4) { uint32_t v = rd(GET_AUDSYS_REG, o); if (v) printf("AFE %03x %08x\n", o, v); }
	for (uint32_t o = 0; o <= 0x7fe; o += 2) { uint32_t v = rd(GET_ANAAFE_REG, o); printf("ANA %04x %04x\n", o, v); }
	for (uint32_t o = 0x4000; o <= 0x4030; o += 2) { uint32_t v = rd(GET_ANAAFE_REG, o); printf("ANA %04x %04x\n", o, v); }
	fflush(stdout);
}
int main(int argc, char **argv) {
	fd = open("/dev/eac", O_RDWR); if (fd < 0) { perror("eac"); return 1; }
	if (argc > 1 && !strcmp(argv[1], "dump")) { dump("dump"); return 0; }
	if (argc > 1 && !strcmp(argv[1], "watch")) {	/* ждать включения AFE (DAC_CON0 bit0) и снять дамп; потом ещё раз через 1 с */
		int secs = argc > 2 ? atoi(argv[2]) : 60; struct timespec t = { 0, 3000000 };
		for (int i = 0; i < secs * 300; i++) { if (rd(GET_AUDSYS_REG, 0x10) & 1) { dump("active1"); sleep(1); dump("active2"); return 0; } nanosleep(&t, 0); }
		puts("no activity"); return 2;
	}
	return 1;
}
