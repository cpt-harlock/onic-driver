#include <linux/ioctl.h>
#include <linux/netdevice.h>

#define ONIC_IOCTL_MAGIC 'o'
#define ONIC_IOCTL_ENABLE  _IOW(ONIC_IOCTL_MAGIC, 0, uint64_t)
#define ONIC_IOCTL_DISABLE _IO(ONIC_IOCTL_MAGIC, 1)
#define ONIC_IOCTL_ENABLE_HW  _IO(ONIC_IOCTL_MAGIC, 2)
#define ONIC_IOCTL_DISABLE_HW  _IO(ONIC_IOCTL_MAGIC, 3)
#define ONIC_IOCTL_READ_RX_PACKETS _IOR(ONIC_IOCTL_MAGIC, 4, uint64_t)
#define ONIC_IOCTL_READ_TX_PACKETS _IOR(ONIC_IOCTL_MAGIC, 5, uint64_t)
#define ONIC_IOCTL_ENABLE_SEND_COUNTER _IO(ONIC_IOCTL_MAGIC, 6)
#define ONIC_IOCTL_DISABLE_SEND_COUNTER _IO(ONIC_IOCTL_MAGIC, 7)
#define ONIC_IOCTL_SET_SEND_COUNTER _IOW(ONIC_IOCTL_MAGIC, 8, uint64_t)
#define ONIC_IOCTL_SET_BATCH_SIZE _IOW(ONIC_IOCTL_MAGIC, 9, uint64_t)

int onic_ioctl_enable(struct net_device *netdev);

ssize_t onic_fs_read(struct file *, char __user *, size_t, loff_t *);
ssize_t onic_fs_write(struct file *, const char __user *, size_t, loff_t *);
int onic_fs_open(struct inode *, struct file *);
long onic_fs_ioctl(struct file *, unsigned int, unsigned long);
int onic_fs_release(struct inode *, struct file *);
int onic_create_chrdev(struct onic_device_data*);
int onic_remove_chrdev(struct onic_device_data*);
