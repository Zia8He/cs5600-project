CC      = gcc
CFLAGS  = -Wall -Wextra -Werror -std=c11 -Isrc -pthread
LDFLAGS = -pthread

SRCS = src/main.c src/mkfs.c src/server.c src/fs.c src/coordinator.c src/baseline.c
OBJS = $(SRCS:.c=.o)
TARGET = octofs

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $^

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)
