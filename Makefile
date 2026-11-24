CC = gcc
CFLAGS = -std=c11 -D_GNU_SOURCE -Wall -Wextra -g -pthread \
         -fsanitize=address,undefined -Isrc
LDFLAGS = -pthread -fsanitize=address,undefined
LDLIBS = -lcurl -ljson-c

# 헤더 의존성 자동 생성 (.d), 헤더 수정 시 해당 소스만 재컴파일
DEPFLAGS = -MMD -MP

BUILD = build
SRCS = $(wildcard src/*.c src/*/*.c)
OBJS = $(SRCS:%.c=$(BUILD)/%.o)

egrixd: $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

# 소스 하나 -> build/ 아래 같은 경로의 오브젝트 하나
$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(DEPFLAGS) -c -o $@ $<

clean:
	rm -rf $(BUILD) egrixd

-include $(OBJS:.o=.d)

.PHONY: clean
