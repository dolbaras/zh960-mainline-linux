/* Печатает параметры фреймбуфера (физ. адрес, формат). Только чтение. */
#include <stdio.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <linux/fb.h>
int main(int argc, char **argv)
{
	struct fb_fix_screeninfo f; struct fb_var_screeninfo v;
	int fd = open(argc > 1 ? argv[1] : "/dev/graphics/fb0", O_RDONLY);
	if (fd < 0) { perror("open"); return 1; }
	if (ioctl(fd, FBIOGET_FSCREENINFO, &f) || ioctl(fd, FBIOGET_VSCREENINFO, &v)) { perror("ioctl"); return 1; }
	printf("id=%s smem_start=0x%lx smem_len=0x%x line_length=%u\n", f.id, f.smem_start, f.smem_len, f.line_length);
	printf("res=%ux%u virt=%ux%u bpp=%u yoffset=%u\n", v.xres, v.yres, v.xres_virtual, v.yres_virtual, v.bits_per_pixel, v.yoffset);
	printf("red=%u/%u green=%u/%u blue=%u/%u transp=%u/%u rotate=%u\n", v.red.offset, v.red.length,
	       v.green.offset, v.green.length, v.blue.offset, v.blue.length, v.transp.offset, v.transp.length, v.rotate);
	return 0;
}
