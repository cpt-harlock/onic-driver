#ifndef TOOL_H
# define TOOL_H

# include <stdio.h>
# include <stdlib.h>
# include <string.h>
# include <fcntl.h>
# include <sys/ioctl.h>
# include <unistd.h>
# include <stdint.h>
# include <sys/mman.h>

# define DEBUG 0

# define RESOURCE "/sys/bus/pci/devices/0000:01:00.0/resource2"
# define TARGET 0x0


# define ONIC_IOCTL_MAGIC 'o'
# define ONIC_IOCTL_ENABLE  _IOW(ONIC_IOCTL_MAGIC, 0, uint64_t)
# define ONIC_IOCTL_DISABLE _IO(ONIC_IOCTL_MAGIC, 1)
# define ONIC_IOCTL_ENABLE_HW _IO(ONIC_IOCTL_MAGIC, 2)
# define ONIC_IOCTL_DISABLE_HW _IO(ONIC_IOCTL_MAGIC, 3)
# define ONIC_IOCTL_READ_RX_PACKETS _IOR(ONIC_IOCTL_MAGIC, 4, uint64_t)
# define ONIC_IOCTL_READ_TX_PACKETS _IOR(ONIC_IOCTL_MAGIC, 5, uint64_t)
# define ONIC_IOCTL_ENABLE_SEND_COUNTER _IO(ONIC_IOCTL_MAGIC, 6)
# define ONIC_IOCTL_DISABLE_SEND_COUNTER _IO(ONIC_IOCTL_MAGIC, 7)
# define ONIC_IOCTL_SET_SEND_COUNTER _IOW(ONIC_IOCTL_MAGIC, 8, uint64_t)
# define ONIC_IOCTL_SET_BATCH_SIZE _IOW(ONIC_IOCTL_MAGIC, 9, uint64_t)


typedef struct s_options
{
	char		*device;
	int			command;
	off_t		target;
	long long	write;
} t_options;


// debug.c
void	dbg_options(t_options *o);

// parse.c
int		arg_parse(t_options *o, size_t argc, char **argv);

// pcimem.c
int 	pci_interact(t_options *o);

#endif
