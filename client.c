#include <stddef.h>
#include <stdio.h>
#include <regex.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netdb.h>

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
            char read[4096];
            int bytes_received = recv(fd_server, read, sizeof(read), 0);
            if (bytes_received < 1) {
                puts("Connection closed.");
                break;
            }

            printf("%.*s", bytes_received, read);

            // PING :msg
            char *ping = strstr(read, "PING :");
            if (ping) {
                if (ping == read || *(ping - 1) == '\n'){
                    char *end_of_ping = strstr(ping, "\r\n");
                    if (end_of_ping) {
                        size_t ping_len = end_of_ping - ping + 2;
                        char pong[64];
                        if (ping_len < sizeof(pong)){
                            memcpy(pong, ping, ping_len);
                            pong[1] = 'O'; // PING -> PONG
                            int sent = send(fd_server, pong, ping_len, 0);
                            printf("%.*s", sent, pong);
                        }
                    }
                }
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
