#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define ONIC_IOCTL_MAGIC 'o'
#define ONIC_IOCTL_ENABLE  _IO(ONIC_IOCTL_MAGIC, 0)
#define ONIC_IOCTL_DISABLE _IO(ONIC_IOCTL_MAGIC, 1)

int main(int argc, char* argv[]) {
	if (argc != 2) {
		printf("Usage: %s <device>\n", argv[0]);
		exit(1);
	}
	int fd = open(argv[1], O_RDWR);
	ioctl(fd, ONIC_IOCTL_ENABLE);
}
