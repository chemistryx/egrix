CC = gcc
CFLAGS = -std=c11 -D_GNU_SOURCE -Wall -Wextra -g -fsanitize=address,undefined \
         -Iinclude
HEADERS = $(wildcard include/*.h)

SCANNER_SRCS = src/procfs.c src/tcp_table.c src/inode_map.c src/proc_info.c
DAEMON_SRCS = src/policy.c src/detector.c src/responder.c src/main.c

all: egrix-scan egrixd

egrix-scan: $(SCANNER_SRCS) src/scanner_cli.c $(HEADERS)
	$(CC) $(CFLAGS) -o $@ $(SCANNER_SRCS) src/scanner_cli.c

egrixd: $(SCANNER_SRCS) $(DAEMON_SRCS) $(HEADERS)
	$(CC) $(CFLAGS) -o $@ $(SCANNER_SRCS) $(DAEMON_SRCS)

clean:
	rm -f egrix-scan egrixd

.PHONY: all clean
