CC ?= gcc
CFLAGS ?= -O2 -std=c11 -Wall -Wextra

all: ipc_pc

ipc_pc: ipc_pc.c
	$(CC) $(CFLAGS) -o $@ $<

run: ipc_pc
	./ipc_pc --iterations 100000000

clean:
	rm -f ipc_pc

.PHONY: all run clean
