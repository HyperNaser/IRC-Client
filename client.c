#include <stddef.h>
#include <stdio.h>
#include <regex.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netdb.h>
#include "irc_parser.h"

static const char *SERVER_URL     = "irc.freenode.net";
static const char *SERVER_PORT    = "6667";

int main(int argc, char *argv[]){
    puts("Configuring remote address...");
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));

    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *server_address;

    if (getaddrinfo(SERVER_URL, SERVER_PORT, &hints, &server_address)) {
        perror("getaddrinfo failed");
        return EXIT_FAILURE;
    }

    printf("Remote address is: ");
    {
        char address_buffer[100];
        char service_buffer[100];
        getnameinfo(server_address->ai_addr, server_address->ai_addrlen,
                address_buffer, sizeof(address_buffer),
                service_buffer, sizeof(service_buffer),
                NI_NUMERICHOST);
        printf("%s %s\n", address_buffer, service_buffer);
    }

    int fd_server = socket(server_address->ai_family, server_address->ai_socktype, server_address->ai_protocol);

    if (fd_server < 0){
        perror("Socket failed");
        return EXIT_FAILURE;
    }

    char nickname[16];
    unsigned int nickname_len = 0;
    regex_t regex;
    // special = "[", "]", "\", "`", "_", "^", "{", "|", "}"
    // nickname   =  ( letter / special ) *8( letter / digit / special / "-" )
    if (regcomp(&regex, "^[][a-zA-Z\\\\`_\\^{|}][][a-zA-Z0-9\\\\`_\\^{|}-]{0,8}$", REG_EXTENDED)){
        perror("Regex failed");
        return EXIT_FAILURE;
    }

    {
        int res = 1;
        do {
            memset(nickname, 0, sizeof(nickname));
            nickname_len = 0;
            printf("Enter Nickname (length < 10): ");
            if (fgets(nickname, sizeof(nickname), stdin) != NULL){
                nickname_len = strnlen(nickname, sizeof(nickname));
                if (nickname_len > 0 && nickname[nickname_len - 1] != '\n' && !feof(stdin)) {
                    puts("Invalid Nickname; Please enter valid nickname of length < 10");
                    int c;
                    while ((c = getchar()) != '\n' && c != EOF);
                } else {
                    nickname[strcspn(nickname, "\n")] = 0;
                    res = regexec(&regex, nickname, 0, NULL, 0);
                }
            } else {
                puts("Error reading Nickname; Please try again");
            }
        } while (res);
    }

    regfree(&regex);
    printf("Accepted: %s\n", nickname);

    puts("Connecting...");
    if (connect(fd_server, server_address->ai_addr, server_address->ai_addrlen)){
        perror("Connect failed");
        return EXIT_FAILURE;
    }
    freeaddrinfo(server_address);

    puts("Connected.");

    {
        // https://datatracker.ietf.org/doc/html/rfc2812
        char nick_msg[32];
        char user_msg[64];
        // NICK Wiz
        sprintf(nick_msg, "NICK %s\r\n", nickname);
        // USER guest 0 * :Ronnie Reagan
        sprintf(user_msg, "USER %s 0 * :%s\r\n", nickname, nickname);

        send(fd_server, nick_msg, strlen(nick_msg), 0);
        send(fd_server, user_msg, strlen(user_msg), 0);
    }

    while (1) {
        fd_set reads;
        FD_ZERO(&reads);
        FD_SET(fd_server, &reads);
        FD_SET(fileno(stdin), &reads);

        struct timeval timeout;
        timeout.tv_sec  = 0;
        timeout.tv_usec = 100000;

        if (select(fd_server + 1, &reads, NULL, NULL, &timeout) < 0){
            perror("Select failed");
            return EXIT_FAILURE;
        }

        if (FD_ISSET(fd_server, &reads)) {
            static char read[4096];
            static size_t read_len = 0;

            ssize_t bytes_received = recv(fd_server, read + read_len, sizeof(read) - read_len, 0);
            if (bytes_received < 1) {
                puts("Connection closed.");
                break;
            }

            read_len += bytes_received;

            size_t processed = 0;

            while (processed < read_len) {
                char *start = read + processed;
                char *crlf = strstr(start, "\r\n");
                if (!crlf) break;

                size_t line_len = crlf - start;

                IRCMessage msg = {0};

                if (irc_parse(start, line_len, &msg)){
                    switch (msg.command){
                        case PING:
                            {
                                char pong[64];
                                size_t pong_len = snprintf(pong, sizeof(pong),"PONG :%.*s\r\n",(int)msg.params[0].len, msg.params[0].ptr);
                                if (pong_len > 0) send(fd_server, pong, pong_len, 0);
                                if (pong_len > 0) printf("%.*s", (int)pong_len, pong);
                                break;
                            }
                        case PRIVMSG:
                            {
                                printf("[%.*s] %.*s\n",
                                        (int)msg.prefix.len, msg.prefix.ptr,
                                        (int)msg.params[1].len, msg.params[1].ptr); 
                                break;
                            }
                        case JOIN:
                            {
                                printf("[%.*s] joined %.*s\n",
                                        (int)msg.prefix.len, msg.prefix.ptr,
                                        (int)msg.params[0].len, msg.params[0].ptr);
                                break;
                            }

                        case PART:
                            {
                                printf("[%.*s] left %.*s\n",
                                        (int)msg.prefix.len, msg.prefix.ptr,
                                        (int)msg.params[0].len, msg.params[0].ptr);
                                break;
                            }

                        case NUMERIC:
                            {
                                printf("Server numeric %.*s: %.*s\n",
                                        (int)msg.command_text.len, msg.command_text.ptr,
                                        (int)msg.params[1].len, msg.params[1].ptr);
                                break;
                            }

                        case OTHER:
                        default:
                            {
                                printf("Other: %.*s\n",
                                        (int)msg.command_text.len, msg.command_text.ptr);
                                break;
                            }
                    }
                }

                processed = (crlf - read) + 2;
            }

            if (processed > 0){
                memmove(read, read + processed, read_len - processed);
                read_len -= processed;
            }
        }

        if (FD_ISSET(fileno(stdin), &reads)) {
            char read[4096];
            if (fgets(read, sizeof(read), stdin) == NULL) break;
            send(fd_server, read, strlen(read), 0);
        }
    }

    return 0;
}
