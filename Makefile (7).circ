CC = gcc
CFLAGS = -std=c11 -Wall -Wextra -O2 -pthread

.PHONY: all clean
all: server client

server: server.c
	$(CC) $(CFLAGS) server.c -o server

client: client.c
	$(CC) $(CFLAGS) client.c -o client

clean:
	rm -f server client
