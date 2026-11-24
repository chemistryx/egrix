CC = gcc
CFLAGS = -std=c11 -D_GNU_SOURCE -Wall -Wextra -g -fsanitize=address,undefined \
         -pthread -Iinclude
LDLIBS = -lcurl -ljson-c
HEADERS = $(wildcard include/*.h)

SCANNER_SRCS = src/procfs.c src/tcp_table.c src/inode_map.c src/proc_info.c
DAEMON_SRCS = src/policy.c src/detector.c src/responder.c src/queue.c \
              src/verdict_cache.c src/mask.c src/llm.c src/event.c \
              src/engine.c src/blocklist.c src/main.c

all: egrix-scan egrixd

egrix-scan: $(SCANNER_SRCS) src/scanner_cli.c $(HEADERS)
	$(CC) $(CFLAGS) -o $@ $(SCANNER_SRCS) src/scanner_cli.c

egrixd: $(SCANNER_SRCS) $(DAEMON_SRCS) $(HEADERS)
	$(CC) $(CFLAGS) -o $@ $(SCANNER_SRCS) $(DAEMON_SRCS) $(LDLIBS)

clean:
	rm -f egrix-scan egrixd

.PHONY: all clean
