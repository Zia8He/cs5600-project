CC      = gcc
CFLAGS  = -Wall -Wextra -std=c11 -Isrc

SRCS = src/mkfs.c src/fs.c src/server.c
OBJS = $(SRCS:.c=.o)

all: $(OBJS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS)
