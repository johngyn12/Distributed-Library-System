#define _POSIX_C_SOURCE 200809L

#include "common.h"
#include <netdb.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>

static int connect_to_server(const char *host, const char *port)
{
    struct addrinfo hints = {0};
    struct addrinfo *addresses;
    struct addrinfo *address;
    int socket_fd = -1;

    hints.ai_socktype = SOCK_STREAM;
    hints.ai_family = AF_UNSPEC;

    int result = getaddrinfo(host, port, &hints, &addresses);
    if (result != 0) {
        fprintf(stderr, "Address lookup failed: %s\n", gai_strerror(result));
        return -1;
    }

    for (address = addresses; address != NULL; address = address->ai_next) {
        socket_fd = socket(address->ai_family,
                           address->ai_socktype,
                           address->ai_protocol);
        if (socket_fd < 0) {
            continue;
        }

        if (connect(socket_fd, address->ai_addr, address->ai_addrlen) == 0) {
            break;
        }

        close(socket_fd);
        socket_fd = -1;
    }

    freeaddrinfo(addresses);
    if (socket_fd < 0) {
        fprintf(stderr, "Could not connect to any server address\n");
    }
    return socket_fd;
}

static int build_request(char *input, char *request, size_t capacity)
{
    char *argument = strchr(input, ' ');
    if (argument != NULL) {
        *argument = '\0';
        argument++;
    }

    if (strcmp(input, "SEARCH") == 0 || strcmp(input, "LOANS") == 0) {
        snprintf(request, capacity, "%s\t%s\n",
                 input, argument != NULL ? argument : "");
        return 1;
    }

    if ((strcmp(input, "BORROW") == 0 || strcmp(input, "RETURN") == 0)
        && argument != NULL) {
        char *book_id = strchr(argument, ' ');
        if (book_id == NULL) {
            puts("Expected user and book ID");
            return 0;
        }

        *book_id = '\0';
        book_id++;
        snprintf(request, capacity, "%s\t%s\t%s\n", input, argument, book_id);
        return 1;
    }

    puts("Unknown command or missing arguments");
    return 0;
}

static int display_response(int socket_fd)
{
    char response[2048];

    for (;;) {
        int result = read_line(socket_fd, response, sizeof response);
        if (result != 1) {
            puts("Connection closed or invalid response");
            return 0;
        }
        if (strcmp(response, ".") == 0) {
            return 1;
        }
        puts(response);
    }
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "Usage: %s host port\n", argv[0]);
        return 1;
    }

    signal(SIGPIPE, SIG_IGN);

    int socket_fd = connect_to_server(argv[1], argv[2]);
    if (socket_fd < 0) {
        return 1;
    }

    puts("Commands: SEARCH <keyword> | BORROW <user> <id> | "
         "RETURN <user> <id> | LOANS <user> | QUIT");

    char input[512];
    char request[2048];

    for (;;) {
        printf("> ");
        fflush(stdout);

        if (fgets(input, sizeof input, stdin) == NULL) {
            break;
        }

        if (strchr(input, '\n') == NULL) {
            int character;
            while ((character = getchar()) != '\n' && character != EOF) {
            }
            puts("Input too long");
            continue;
        }

        input[strcspn(input, "\r\n")] = '\0';
        if (strcmp(input, "QUIT") == 0) {
            break;
        }

        if (!build_request(input, request, sizeof request)) {
            continue;
        }

        if (send_all(socket_fd, request, strlen(request)) != 0) {
            puts("Send failed");
            close(socket_fd);
            return 1;
        }

        if (!display_response(socket_fd)) {
            close(socket_fd);
            return 1;
        }
    }

    close(socket_fd);
    return 0;
}
