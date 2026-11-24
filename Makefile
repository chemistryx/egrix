CC = gcc
CFLAGS = -std=c11 -D_GNU_SOURCE -Wall -Wextra -g -fsanitize=address,undefined \
         -pthread -Isrc
LDLIBS = -lcurl -ljson-c
HEADERS = $(wildcard src/*/*.h)
SRCS = $(wildcard src/*.c src/*/*.c)

egrixd: $(SRCS) $(HEADERS)
	$(CC) $(CFLAGS) -o $@ $(SRCS) $(LDLIBS)

clean:
	rm -f egrixd

.PHONY: clean
