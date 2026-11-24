CC = gcc
CFLAGS = -std=c11 -D_GNU_SOURCE -Wall -Wextra -g -fsanitize=address,undefined -Iinclude
SRCS = src/procfs.c src/tcp_table.c src/inode_map.c src/proc_info.c \
       src/scanner_cli.c

egrix-scan: $(SRCS) include/scanner.h include/procfs.h
	$(CC) $(CFLAGS) -o $@ $(SRCS)

clean:
	rm -f egrix-scan
