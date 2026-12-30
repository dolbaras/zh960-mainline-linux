#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/i2c-dev.h>
/* i2cw <bus> <addr> <reg> <val> ... (пары reg val) */
int main(int c, char **v)
{
	char p[32]; int fd, i;
	snprintf(p, sizeof p, "/dev/i2c-%s", v[1]);
	fd = open(p, O_RDWR);
	if (fd < 0 || ioctl(fd, I2C_SLAVE_FORCE, strtoul(v[2], 0, 0))) { perror("i2c"); return 1; }
	for (i = 3; i + 1 < c; i += 2) {
		unsigned char b[2] = { strtoul(v[i], 0, 0), strtoul(v[i + 1], 0, 0) };
		if (write(fd, b, 2) != 2) { perror("write"); return 1; }
	}
	return 0;
}
