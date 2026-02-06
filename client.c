#include <stddef.h>
#include <unistd.h>
#include <stdio.h>
#include <regex.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netdb.h>
#include "irc_parser.h"

#define CLR_RESET   "\x1b[0m"

#define CLR_RED     "\x1b[31m"
#define CLR_GREEN   "\x1b[32m"
#define CLR_YELLOW  "\x1b[33m"
#define CLR_BLUE    "\x1b[34m"
#define CLR_MAGENTA "\x1b[35m"
#define CLR_CYAN    "\x1b[36m"
#define CLR_GRAY    "\x1b[90m"

static const char *SERVER_URL     = "irc.freenode.net";
static const char *SERVER_PORT    = "6667";

typedef struct ChannelsNode{
    char *name;
    size_t len;
    struct ChannelsNode *next;
}ChannelsNode;

void debug_print_all(IRCMessage *msg){
    for (int i = 0; i < msg->param_count; i++) {
        printf("(ARGUMENT %d) %.*s\n",i + 1, (int)msg->params[i].len, msg->params[i].ptr);
    }
}

int add_channel(ChannelsNode **head, const char *channel, const size_t len){
    if (!head || !channel) return 0;

    ChannelsNode *new_node = malloc(sizeof(ChannelsNode));
    if (!new_node) return 0;

    new_node->name = strndup(channel, len);
    new_node->len = len;

    if (!new_node->name) { free(new_node); return 0;}
    new_node->next = (*head);

    (*head) = new_node;
    return 1;
}

int remove_channel(ChannelsNode **head, const char *channel, const size_t len){
    if (!(*head)) return 0;

    if (len == (*head)->len && strncasecmp((*head)->name, channel, len) == 0) {
        ChannelsNode *temp = (*head);
        (*head) = (*head)->next;
        if (temp->name) free(temp->name);
        free(temp);
    } else {
        ChannelsNode *cur = (*head);

        while (cur->next && len == cur->next->len && strncasecmp(cur->next->name, channel, len)) {
            cur = cur->next;
        }

        if (cur->next) {
            ChannelsNode *temp = cur->next;
            cur->next = cur->next->next;
            if (temp->name) free(temp->name);
            free(temp);
        } else return 0;
    }

    return 1;
}

void print_channels(const ChannelsNode *head){
    puts("You are in the current channels: ");
    while (head) {
        printf("%s, ", head->name);
        head = head->next;
    }
    putchar('\n');
}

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
                    nickname[--nickname_len] = 0;
                    res = regexec(&regex, nickname, 0, NULL, 0);
                }
            } else {
                puts("Error reading Nickname; Please try again");
            }
        } while (res);
    }

    printf("Accepted: %s\n", nickname);

    puts("Connecting...");
    if (connect(fd_server, server_address->ai_addr, server_address->ai_addrlen)){
        perror("Connect failed");
        return EXIT_FAILURE;
    }
    freeaddrinfo(server_address);

    puts("Connected.");

    // https://datatracker.ietf.org/doc/html/rfc2812

    // NICK Wiz
    dprintf(fd_server, "NICK %s\r\n", nickname);
    // USER guest 0 * :Ronnie Reagan
    dprintf(fd_server, "USER %s 0 * :%s\r\n", nickname, nickname);

    ChannelsNode *channels = NULL;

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
                                break;
                            }
                        case PRIVMSG:
                            {
                                printf(CLR_GREEN "[%.*s]" CLR_RESET " %.*s\n",
                                        (int)msg.prefix.len, msg.prefix.ptr,
                                        (int)msg.params[1].len, msg.params[1].ptr); 
                                debug_print_all(&msg);
                                break;
                            }
                        case JOIN:
                            {
                                printf(CLR_GREEN "[%.*s]" CLR_RESET " joined %.*s\n",
                                        (int)msg.prefix.len, msg.prefix.ptr,
                                        (int)msg.params[0].len, msg.params[0].ptr);
                                const char *bang = memchr(msg.prefix.ptr, '!', msg.prefix.len);
                                size_t prefix_len = bang ? (size_t)(bang - msg.prefix.ptr) : msg.prefix.len;
                                if (prefix_len == nickname_len && strncasecmp(msg.prefix.ptr, nickname, nickname_len) == 0){
                                    if (!add_channel(&channels, msg.params[0].ptr, msg.params[0].len)) {
                                        printf("Failed to add %.*s", (int)msg.params[0].len, msg.params[0].ptr);
                                    }
                                } else {
                                    printf("prefix_len = %d\nnickname_len = %d\n", (int)prefix_len, nickname_len);
                                    printf(CLR_RED "[%.*s] and [%.*s] are not the same\n" CLR_RESET,
                                            nickname_len, msg.prefix.ptr,
                                            nickname_len, nickname);
                                }
                                debug_print_all(&msg);
                                break;
                            }
                        case PART:
                            {
                                printf(CLR_GREEN "[%.*s]" CLR_RESET " left %.*s\n",
                                        (int)msg.prefix.len, msg.prefix.ptr,
                                        (int)msg.params[0].len, msg.params[0].ptr);
                                const char *bang = memchr(msg.prefix.ptr, '!', msg.prefix.len);
                                size_t prefix_len = bang ? (size_t)(bang - msg.prefix.ptr) : msg.prefix.len;
                                if (prefix_len == nickname_len && strncasecmp(msg.prefix.ptr, nickname, nickname_len) == 0){
                                    if (!remove_channel(&channels, msg.params[0].ptr, msg.params[0].len)){
                                        printf("Failed to remove %.*s", (int)msg.params[0].len, msg.params[0].ptr);
                                    }
                                } else {
                                    printf("prefix_len = %d\nnickname_len = %d\n", (int)prefix_len, nickname_len);
                                    printf(CLR_RED "[%.*s] and [%.*s] are not the same\n" CLR_RESET,
                                            nickname_len, msg.prefix.ptr,
                                            nickname_len, nickname);
                                }
                                debug_print_all(&msg);
                                break;
                            }
                        case NICK:
                            {
                                const char *bang = memchr(msg.prefix.ptr, '!', msg.prefix.len);
                                size_t prefix_len = bang ? (size_t)(bang - msg.prefix.ptr) : msg.prefix.len;
                                printf(CLR_GREEN "[%.*s]" CLR_RESET " is now known as " CLR_GREEN "[%.*s]\n" CLR_RESET,
                                        (int)prefix_len, msg.prefix.ptr,
                                        (int)msg.params[0].len, msg.params[0].ptr);
                            }
                        case QUIT:
                            {
                                const char *bang = memchr(msg.prefix.ptr, '!', msg.prefix.len);
                                size_t prefix_len = bang ? (size_t)(bang - msg.prefix.ptr) : msg.prefix.len;
                                printf(CLR_GREEN "[%.*s]" CLR_RESET " has left IRC: " CLR_MAGENTA "%.*s\n" CLR_RESET,
                                        (int)prefix_len, msg.prefix.ptr,
                                        (int)msg.params[0].len, msg.params[0].ptr);
                            }
                        case NUMERIC: // at one point I'm going to go through the codes and have better per-code formatting
                        case OTHER:
                        default:
                            {
                                printf("%.*s:\n",
                                        (int)msg.command_text.len, msg.command_text.ptr);
                                debug_print_all(&msg);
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
            char input[4096];
            if (fgets(input, sizeof(input), stdin) == NULL) break;

            input[strcspn(input, "\n")] = 0;

            if (input[0] == '/'){
                char *cmd = strtok(&input[1], " \r\n\t");
                char *arg = strtok(NULL, "\r\n\t");

                if (strcasecmp(cmd, "join") == 0 && arg){
                    dprintf(fd_server, "JOIN %s\r\n", arg);
                } else if (strcasecmp(cmd, "part") == 0) {
                    const char *target = NULL;

                    if (arg) {
                        target = arg;
                    } else if (channels) {
                        target = channels->name;
                    } else {
                        puts("Not in any channels.");
                        continue;
                    }

                    dprintf(fd_server, "PART %s\r\n", target);
                } else if (strcasecmp(cmd, "list") == 0) {
                    print_channels(channels);
                } else if (strcasecmp(cmd, "nick") == 0 && arg) {
                    int res = regexec(&regex, arg, 0, NULL, 0);
                    if (!res) {
                        dprintf(fd_server, "NICK %s\r\n", arg);
                        nickname_len = strlen(arg);
                        memset(nickname, 0, sizeof(nickname));
                        strcpy(nickname, arg);
                    }
                } else if (strcasecmp(cmd, "quit") == 0) {
                    const char *reason = arg ? arg : "Leaving";
                    dprintf(fd_server, "QUIT :%s\r\n", reason);
                    close(fd_server);
                    return EXIT_SUCCESS;
                } else {
                    printf("Uknown command: %s\n", cmd);
                }
            } else {
                // PRIVMSG channel :message
                if (channels){
                    dprintf(fd_server, "PRIVMSG %s :%s\r\n", channels->name, input);
                } else {
                    puts("You're not in any channels, please join one");
                }
            }
        }
    }

    return 0;
}
