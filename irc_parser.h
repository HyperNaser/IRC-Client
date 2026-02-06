#ifndef IRC_PARSER_H
#define IRC_PARSER_H

#include <stddef.h>

#define IRC_MAX_PARAMS 15

typedef struct {
    const char *ptr;
    size_t len;
} Span;

typedef enum {
    PING,
    PRIVMSG,
    JOIN,
    PART,
    NICK,
    QUIT,
    NUMERIC,
    OTHER
} IRCCommand;

typedef struct {
    Span prefix;
    Span command_text;
    IRCCommand command;

    Span params[IRC_MAX_PARAMS];
    int param_count;
} IRCMessage;

int irc_parse(const char *buf, size_t len, IRCMessage *msg);

#endif
