#!/bin/bash
old=$(sudo ./ioctl -d /dev/onic_device -c 5 | cut -d ' ' -f 2)
sleep 1
new=$(sudo ./ioctl -d /dev/onic_device -c 5 | cut -d ' ' -f 2)
echo $((new-old))
