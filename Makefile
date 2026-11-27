CC = gcc
CFLAGS = -std=c11 -D_GNU_SOURCE -Wall -Wextra -pthread -Isrc
LDFLAGS = -pthread
LDLIBS = -lcurl -ljson-c

# 헤더 의존성 자동 생성 (.d), 헤더 수정 시 해당 소스만 재컴파일
DEPFLAGS = -MMD -MP

# make: 최적화 빌드 (egrixd)
# make debug: 메모리 오류 검사(ASan, UBSan) 포함 빌드 (egrixd-debug)
RELEASE_FLAGS = -O2
SANITIZE = -fsanitize=address,undefined
DEBUG_FLAGS = -g $(SANITIZE)

SRCS = $(wildcard src/*.c src/*/*.c)
RELEASE_OBJS = $(SRCS:%.c=build/release/%.o)
DEBUG_OBJS = $(SRCS:%.c=build/debug/%.o)

egrixd: $(RELEASE_OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

debug: egrixd-debug

egrixd-debug: $(DEBUG_OBJS)
	$(CC) $(LDFLAGS) $(SANITIZE) -o $@ $^ $(LDLIBS)

# 소스 하나 -> build/<종류>/ 아래 같은 경로의 오브젝트 하나
build/release/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(RELEASE_FLAGS) $(DEPFLAGS) -c -o $@ $<

build/debug/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(DEBUG_FLAGS) $(DEPFLAGS) -c -o $@ $<

clean:
	rm -rf build egrixd egrixd-debug

# make ui: 대시보드 UI 빌드 (ui/dist, Node.js와 npm 필요)
ui:
	cd ui && npm ci && npm run build

-include $(RELEASE_OBJS:.o=.d) $(DEBUG_OBJS:.o=.d)

.PHONY: debug clean ui
