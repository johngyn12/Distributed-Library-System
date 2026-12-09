CC = cc
CFLAGS = -std=c11 -Wall -Wextra -Wpedantic -O2
all: server client
server: server.c common.h
	$(CC) $(CFLAGS) server.c -o server -pthread -lsqlite3
client: client.c common.h
	$(CC) $(CFLAGS) client.c -o client
clean:
	rm -f server client
.PHONY: all clean
