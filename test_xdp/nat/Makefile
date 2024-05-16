# SPDX-License-Identifier: (GPL-2.0 OR BSD-2-Clause)

XDP_TARGETS := nat
USER_TARGETS := nat_user

LLC ?= llc
CLANG ?= clang
CC := gcc


#include $(COMMON_DIR)/common.mk
COMMON_OBJS := $(COMMON_DIR)/common_params.o

all:
	clang -O2 -g -Wall -target bpf -c xdp_nat.c -o xdp_nat.o
