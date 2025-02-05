#include "tool.h"
#include <stdint.h>

int	command_device(t_options *o, int fd)
{
	int	err;
	uint64_t packets;
	uint64_t new_packets;

	switch (o->command) {
		case 0:
			err = ioctl(fd, ONIC_IOCTL_DISABLE);
			if (err)
				perror("Failed to disable device");
			return (err);
		case 1:
			err = ioctl(fd, ONIC_IOCTL_ENABLE, &(o->write));
			if (err)
				perror("Failed to enable device");
			return (err);
		case 2:
			err = ioctl(fd, ONIC_IOCTL_ENABLE_HW);
			if (err)
				perror("Failed to enable device");
			return (err);
		case 4:
			err = ioctl(fd, ONIC_IOCTL_DISABLE_HW);
			if (err)
				perror("Failed to disable device");
			return (err);
		case 3:
			err = ioctl(fd, ONIC_IOCTL_READ_RX_PACKETS, &packets);
			sleep(o->write);
			err = ioctl(fd, ONIC_IOCTL_READ_RX_PACKETS, &new_packets);
			if (err)
				perror("Failed to read packets");
			else {
				printf("%lu\n", new_packets - packets);
			}
			return (err);
		case 5:
			err = ioctl(fd, ONIC_IOCTL_READ_TX_PACKETS, &packets);
			sleep(1);
			err = ioctl(fd, ONIC_IOCTL_READ_TX_PACKETS, &new_packets);
			if (err)
				perror("Failed to read packets");
			else {
				printf("%lu\n", new_packets - packets);
			}
			return (err);
		case 6:
			err = ioctl(fd, ONIC_IOCTL_ENABLE_SEND_COUNTER);
			if (err)
				perror("Failed to enable send counter");
			return (err);
		case 7:
			err = ioctl(fd, ONIC_IOCTL_DISABLE_SEND_COUNTER);
			if (err)
				perror("Failed to disable send counter");
			return (err);
		case 8:
			err = ioctl(fd, ONIC_IOCTL_SET_SEND_COUNTER, &(o->write));
			if (err)
				perror("Failed to set send counter");
			return (err);
		case 9:
			err = ioctl(fd, ONIC_IOCTL_SET_BATCH_SIZE, &(o->write));
			if (err)
				perror("Failed to set batch size");
			return (err);
		default:
			printf("Invalid command\n");
			return (1);
	}
	return (0);
}

int execute_command(t_options *o)
{
	int	fd;
	int	err;

	if (o->device == NULL) {
		//printf("No device specified\n");
		//return (1);
		o->device = "/dev/onic_device";
	}
	if (o->command < 0) {
		printf("No command specified\n");
		return (1);
	}

	fd = open(o->device, O_RDWR);
	if (fd < 0) {
		perror("Failed to open device");
		return (1);
	}

	err = command_device(o, fd);

	close(fd);
	return (err);
}

int	main(int argc, char **argv)
{
	t_options	o;
	int			err;

	if (arg_parse(&o, argc, argv))
		return (1);
	#if DEBUG
		dbg_options(&o);
	#endif

	if (o.target >= 0)
		err = pci_interact(&o);
	else
		err = execute_command(&o);

	return (err);
}
