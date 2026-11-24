CC     = gcc
CFLAGS = -std=c11 -D_GNU_SOURCE -Wall -Wextra -g -fsanitize=address,undefined -Iinclude
SRCS   = src/scanner.c src/scanner_cli.c

egrix-scan: $(SRCS) include/scanner.h
	$(CC) $(CFLAGS) -o $@ $(SRCS)

clean:
	rm -f egrix-scan
