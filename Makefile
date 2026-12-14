CC      ?= gcc
CFLAGS  := -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O2 -Isrc -Ithird_party/monocypher
LDFLAGS := -pthread
# Hooks de teste (injeção de falhas, verificação de locks): só nos alvos de teste.
TEST_DEFS := -DNOTCHLOG_TEST_HOOKS

BUILD_DIR := build
TARGET    := notchlog
TEST_BIN  := notchlog_tests

SRCS      := $(wildcard src/*.c)
LIB_SRCS  := $(filter-out src/main.c, $(SRCS))
VENDOR    := $(wildcard third_party/monocypher/*.c)
TEST_SRCS := $(wildcard tests/*.c)

OBJS      := $(patsubst %.c,$(BUILD_DIR)/%.o,$(SRCS) $(VENDOR))

.PHONY: all test test-asan test-tsan clean

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) $^ -o $@ $(LDFLAGS)

$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

test:
	@mkdir -p tmp
	$(CC) $(CFLAGS) $(TEST_DEFS) -g -O1 $(LIB_SRCS) $(VENDOR) $(TEST_SRCS) -o $(TEST_BIN) $(LDFLAGS)
	./$(TEST_BIN)

test-asan:
	@mkdir -p tmp
	$(CC) $(CFLAGS) $(TEST_DEFS) -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer $(LIB_SRCS) $(VENDOR) $(TEST_SRCS) -o $(TEST_BIN) $(LDFLAGS)
	./$(TEST_BIN)

test-tsan:
	@mkdir -p tmp
	$(CC) $(CFLAGS) $(TEST_DEFS) -g -O1 -fsanitize=thread -fno-omit-frame-pointer $(LIB_SRCS) $(VENDOR) $(TEST_SRCS) -o $(TEST_BIN) $(LDFLAGS)
	# O TSan do gcc 13 aborta com "unexpected memory mapping" quando o kernel usa ASLR de
	# alta entropia; setarch -R desliga o ASLR só para esta execução dos testes.
	setarch $$(uname -m) -R ./$(TEST_BIN)

clean:
	rm -rf $(BUILD_DIR) $(TARGET) $(TEST_BIN)
