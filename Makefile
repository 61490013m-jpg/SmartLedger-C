CC      := gcc
CFLAGS  := -Wall -Wextra -std=c11 -Iinclude
LDFLAGS :=
LDLIBS  := -lcurl
TARGET  := smartledger
SRCS    := src/main.c src/ledger.c src/ai_bridge.c src/ui.c src/cJSON.c src/currency.c src/wheel.c
OBJS    := $(SRCS:.c=.o)

.PHONY: all clean test

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJS) $(LDLIBS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

test: $(TARGET)
	printf '0\n' | ./$(TARGET)

clean:
	rm -f $(OBJS) $(TARGET)
