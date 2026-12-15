/*
 * Security: no injection through /cowsay or /moovme.
 *
 * One client sends an arbitrary message to one server. There are no threads:
 * this property concerns parsing rather than interleavings.
 *
 *   default       cowchat as written; expected to FAIL on two assertions:
 *                 - recv() returning -1 leads to a write to line[-1]
 *                 - a message starting with '-' reaches cowsay as an option
 *   -DHARDENED    with `continue` after a failed recv(), and "--" passed
 *                 before the message; expected to PASS
 *
 * The buffer is scaled down from 4096 bytes, and the payload to four.
 */
#include <assert.h>

enum { PREFIX = 8, PAYLOAD = 4, LINE_SIZE = PREFIX + PAYLOAD + 1 };
enum { REGISTERED_PORT = 8080 };

extern int nondet_int(void);
extern char nondet_char(void);

/* recv() into line[0 .. LINE_SIZE-2]. Returns -1, 0, or the length read. */
static int model_recv(char *line, const char *command)
{
    int i;
    int length = nondet_int();

    if (length < 0)
        return -1;
    if (length == 0)
        return 0;
    if (length > PAYLOAD)
        length = PAYLOAD;
    for (i = 0; i < PREFIX; i++)
        line[i] = command[i];
    for (i = 0; i < PAYLOAD; i++)
        if (i < length)
            line[PREFIX + i] = nondet_char();
    return PREFIX + length;
}

/* Returns 1 if a message was received and terminated, 0 if the client left. */
static int receive_line(char *line, const char *command)
{
    int r = model_recv(line, command);
#ifdef HARDENED
    if (r <= 0)
        return 0;
#endif
    assert(r >= 0 && r < LINE_SIZE);    /* line[r] = '\0' is in bounds */
    if (r <= 0)
        return 0;
    line[r] = '\0';
    return 1;
}

static void cowsay_command(void)
{
    char line[LINE_SIZE];
    int length = 0;
    int options_ended = 0;

    if (!receive_line(line, "/cowsay "))
        return;

    while (length < LINE_SIZE && line[length] != '\0')
        ++length;
    assert(length < LINE_SIZE);         /* the string is terminated */
    assert(length >= PREFIX);           /* so line[length - 1] is in bounds */
    if (line[length - 1] == '\n')
        line[length - 1] = '\0';

    /* execlp() starts no shell and passes the message as a single argument, so
       characters such as ; | $ ` are inert. cowsay still parses its options. */
#ifdef HARDENED
    options_ended = 1;                  /* execlp("cowsay", "cowsay", "--", */
#endif
    assert(options_ended || line[PREFIX] != '-');
}

static void moovme_command(void)
{
    int requested = nondet_int();       /* atoi() of arbitrary text */
    unsigned short table_port = nondet_int() ? REGISTERED_PORT : 0;

    /* find_table_entry() */
    if (requested > 0 && table_port == requested) {
        /* The socket path is built from the registry's port, never from client
           text, so it can only name a registered server. */
        assert(table_port == REGISTERED_PORT);
        assert(table_port != 0);        /* never matches a free entry */
    }
}

int main(void)
{
    if (nondet_int())
        cowsay_command();
    else
        moovme_command();
    return 0;
}
