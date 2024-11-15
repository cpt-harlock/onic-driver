NO_COLOR=\e[0m
OK_COLOR=\e[32;01m
ERROR_COLOR=\e[31;01m
WARN_COLOR=\e[33;01m

SRCS=$(wildcard xdp*.c)
OBJS=$(SRCS:.c=.o)

help:
	@echo -e '$(OK_COLOR)'
	@echo -e 'Usage: $(NO_COLOR)'
	@echo -e 'make help: display this message'
	@echo -e 'make all: build the xdp test'
	@echo -e 'make install-gen: load the xdp code with generic driver'
	@echo -e 'make install: load the xdp code'

all: $(OBJS)
$(OBJS): %.o: %.c
	clang -O2 -g -Wall -target bpf -c $< -o $@
%.bpf.o: %.bpf.c
	clang -O2 -g -Wall -target bpf -c $< -o $@
install-gen:
	sudo ip link set enp1s0 xdpgeneric obj xdp_drop.o sec xdp_prog
install:
	sudo ip link set enp1s0 xdp obj xdp_drop.o sec xdp_prog

