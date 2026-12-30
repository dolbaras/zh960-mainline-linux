#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <linux/videodev2.h>

/* v4l2grab <dev> <input> <fourcc YUYV|RGB3|BG10> <frames> <out> */
int main(int argc, char **argv)
{
	int fd = open(argv[1], O_RDWR), in = atoi(argv[2]), n = atoi(argv[4]), i;
	struct v4l2_format f = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE };
	struct v4l2_requestbuffers rb = { .count = 3, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP };
	void *map[3]; size_t len[3];
	struct timespec t0, t1;
	enum v4l2_buf_type t = V4L2_BUF_TYPE_VIDEO_CAPTURE;
	struct v4l2_buffer b;

	if (fd < 0) { perror("open"); return 1; }
	if (ioctl(fd, VIDIOC_S_INPUT, &in)) { perror("S_INPUT"); return 1; }
	if (argc > 6) f.fmt.pix.width = atoi(argv[6]);
	f.fmt.pix.pixelformat = v4l2_fourcc(argv[3][0], argv[3][1], argv[3][2], argv[3][3]);
	if (ioctl(fd, VIDIOC_S_FMT, &f)) { perror("S_FMT"); return 1; }
	printf("fmt %ux%u size %u bpl %u\n", f.fmt.pix.width, f.fmt.pix.height, f.fmt.pix.sizeimage, f.fmt.pix.bytesperline);
	if (ioctl(fd, VIDIOC_REQBUFS, &rb)) { perror("REQBUFS"); return 1; }
	for (i = 0; i < 3; i++) {
		memset(&b, 0, sizeof b); b.type = rb.type; b.memory = rb.memory; b.index = i;
		if (ioctl(fd, VIDIOC_QUERYBUF, &b)) { perror("QUERYBUF"); return 1; }
		len[i] = b.length;
		map[i] = mmap(NULL, b.length, PROT_READ, MAP_SHARED, fd, b.m.offset);
		if (map[i] == MAP_FAILED) { perror("mmap"); return 1; }
		if (ioctl(fd, VIDIOC_QBUF, &b)) { perror("QBUF"); return 1; }
	}
	clock_gettime(CLOCK_MONOTONIC, &t0);
	if (ioctl(fd, VIDIOC_STREAMON, &t)) { perror("STREAMON"); return 1; }
	for (i = 0; i < n; i++) {
		memset(&b, 0, sizeof b); b.type = rb.type; b.memory = rb.memory;
		if (ioctl(fd, VIDIOC_DQBUF, &b)) { perror("DQBUF"); return 1; }
		clock_gettime(CLOCK_MONOTONIC, &t1);
		printf("frame %d seq %u bytes %u flags 0x%x t=%.2f\n", i, b.sequence, b.bytesused, b.flags,
		       (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9);
		if (i == n - 1) {
			FILE *o = fopen(argv[5], "wb");
			fwrite(map[b.index], 1, b.bytesused, o);
			fclose(o);
		}
		if (ioctl(fd, VIDIOC_QBUF, &b)) { perror("QBUF"); return 1; }
	}
	ioctl(fd, VIDIOC_STREAMOFF, &t);
	return 0;
}
