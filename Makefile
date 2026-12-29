CC      ?= cc
CFLAGS  ?= -std=c11 -Wall -Wextra -O2
TARGET   = pacman
SRC      = src/pacman.c

all: $(TARGET)

$(TARGET): $(SRC)
	$(CC) $(CFLAGS) -o $@ $<

# 只跑数据结构自检，不进入游戏
test: $(TARGET)
	./$(TARGET) --test

run: $(TARGET)
	./$(TARGET)

clean:
	rm -f $(TARGET) *.o

.PHONY: all test run clean
