CC      = gcc
CFLAGS  = -Wall -Wextra -Werror -std=c11 -Isrc -pthread
LDFLAGS = -pthread

SRCS = src/main.c src/mkfs.c src/server.c src/fs.c src/coordinator.c src/baseline.c
OBJS = $(SRCS:.c=.o)
TARGET = octofs

CLIENT_SRCS = src/client.c
CLIENT_TARGET = octofs-client

.PHONY: all clean

all: $(TARGET) $(CLIENT_TARGET)

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $^

$(CLIENT_TARGET): $(CLIENT_SRCS)
	$(CC) $(CFLAGS) -o $@ $^

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET) $(CLIENT_TARGET)
