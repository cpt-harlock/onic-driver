#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define ONIC_IOCTL_MAGIC 'o'
#define ONIC_IOCTL_ENABLE  _IO(ONIC_IOCTL_MAGIC, 0)
#define ONIC_IOCTL_DISABLE _IO(ONIC_IOCTL_MAGIC, 1)

int main(int argc, char* argv[]) {
	if (argc != 3) {
		printf("Usage: %s <device> <command>\n", argv[0]);
		exit(1);
	}
	int fd = open(argv[1], O_RDWR);
	if (fd < 0) {
		perror("open");
		exit(1);
	}
	int command = atoi(argv[2]);
	switch (command) {
		case 0:
			ioctl(fd, ONIC_IOCTL_DISABLE);
			break;
		case 1:
			ioctl(fd, ONIC_IOCTL_ENABLE);
			break;
		default:
			printf("Invalid command\n");
			exit(1);
	}
	return 0;
}
