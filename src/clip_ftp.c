/* No DNS or third-party data connections. Use the configured LAN IPv4
   address for both PASV sockets and check the peer on active transfers. */
#include "clip.h"

extern int cs_close(int);
extern int cs_socketcall(int, const unsigned *);
extern int cs_fcntl(int, int, int);
extern int cs_poll(void *, unsigned, int);
#define NET(op, ...) cs_socketcall(op, (unsigned[]){__VA_ARGS__})

enum phase
{
    CONNECT, GREET, USER, PASSWORD, BINARY, FOLDER, PASSIVE, DATA_CONNECT,
    PORT, STORE, ACCEPT, WRITE, COMPLETE, FROM, TO
};
static enum phase phase;
static int control = -1, data = -1, listener = -1;
static uint32_t progress;
static char line[512], command[160], filename[80];
static unsigned used, remaining, offset, multiline, serial;

static void drop(int *fd)
{
    if (*fd >= 0)
    {
        cs_close(*fd);
        *fd = -1;
    }
}

void ftp_abort(void)
{
    drop(&control);
    drop(&listener);
    drop(&data);
    memset(command, 0, sizeof(command));
}

static int tcp(void)
{
    int fd = NET(1, 2, 1, 0);
    if (fd >= 0 && cs_fcntl(fd, 4, 04000))
    {
        drop(&fd);
    }
    return fd;
}

static int connect_to(int *fd, unsigned port)
{
    uint8_t addr[16] = {2,0,port >> 8,port};
    memcpy(addr+4, job.dest.ip, 4);
    *fd = tcp();
    if (*fd < 0)
    {
        return -1;
    }
    int r = NET(3, *fd, (unsigned)addr, 16);
    return r && r != -115 ? -1 : 0;
}

static void number(char *p, unsigned n)
{
    char digits[11], *d = digits + 10;
    *d = 0;
    do
    {
        *--d = '0' + n % 10;
        n /= 10;
    } while (n);
    strcat(p, d);
}

static int connected(int fd)
{
    struct
    {
        int fd;
        short events, result;
    } p = {fd,4,0};
    int r = cs_poll(&p, 1, 0);
    if (!r || r == -4)
    {
        return 0;
    }
    unsigned len = 4, err = 1;
    if (r < 0 || !(p.result & 4) || NET(15, fd, 1, 4, (unsigned)&err, (unsigned)&len) || err)
    {
        return -1;
    }
    return 1;
}

static int transmit(int fd, const void *p, unsigned n)
{
    int r = NET(9, fd, (unsigned)p, n, 0x4000);
    if (r == -11 || r == -4)
    {
        return 0;
    }
    if (r <= 0)
    {
        return -1;
    }
    progress = now;
    return r;
}

int ftp_write(const uint8_t *p, unsigned len)
{
    /* FTP is a mic consumer even with no live listener. Return to user
       space between short sends so the analogue DMA reader can run. */
#ifdef CNM_CLIP
    unsigned limit = clip_listening() ? 5840 : 65536;
#else
    unsigned limit = job.rate ? 2920 : 5840;
#endif
    unsigned n = len > limit ? limit : len;
    int result = transmit(data, p, n);
    if (!result && !clip_pending())
    {
        /* Let the network wake the worker instead of losing a scheduler
           tick on every short burst. One bounded retry, never spin. */
        struct
        {
            int fd;
            short events, result;
        } wait = {data, 4, 0};
        if (cs_poll(&wait, 1, 10) > 0 && (wait.result & 4))
        {
            result = transmit(data, p, n);
        }
    }
    return result;
}

int ftp_start(void)
{
    ftp_abort();
    used = remaining = multiline = 0;
    progress = now;
    phase = CONNECT;
    return connect_to(&control, job.dest.port);
}

void ftp_finish(void)
{
    drop(&data);
    phase = COMPLETE;
    progress = now;
}

static int send_cmd(enum phase next, const char *verb, const char *arg, int partial)
{
    if (strlen(verb) + strlen(arg) + 8 >= sizeof(command))
    {
        return -1;
    }
    strcpy(command, verb);
    strcat(command, arg);
    strcat(command, partial ? ".part\r\n" : "\r\n");
    remaining = strlen(command);
    offset = 0;
    phase = next;
    return 0;
}

static int transfer(void)
{
    if (job.dest.passive)
    {
        return send_cmd(PASSIVE, "PASV", "", 0);
    }
    uint8_t addr[16];
    unsigned len = 16;
    listener = tcp();
    if (listener < 0 || NET(6, control, (unsigned)addr, (unsigned)&len))
    {
        return -1;
    }
    addr[2] = addr[3] = 0;
    if (NET(2, listener, (unsigned)addr, 16) || NET(4, listener, 1) ||
        NET(6, listener, (unsigned)addr, (unsigned)&len))
    {
        return -1;
    }
    char spec[32] = "";
    for (unsigned i = 0; i < 6; ++i)
    {
        if (i)
        {
            strcat(spec, ",");
        }
        number(spec, addr[i < 4 ? 4+i : i-2]);
    }
    return send_cmd(PORT, "PORT ", spec, 0);
}

static int passive(void)
{
    char *p = strchr(line, '(');
    if (!p)
    {
        return -1;
    }
    unsigned port = 0;
    for (int i = 0; i < 6; ++i)
    {
        ++p;
        unsigned v = 0;
        if (*p < '0' || *p > '9')
        {
            return -1;
        }
        while (*p >= '0' && *p <= '9')
        {
            v = v*10 + *p++ - '0';
            if (v > 255)
            {
                return -1;
            }
        }
        if (*p != (i == 5 ? ')' : ','))
        {
            return -1;
        }
        if (i >= 4)
        {
            port = port*256 + v;
        }
    }
    phase = DATA_CONNECT;
    return port < 1024 ? -1 : connect_to(&data, port);
}

static int reply(void)
{
    for (unsigned i = 0; i < 96; ++i)
    {
        char b;
        int r = NET(10, control, (unsigned)&b, 1, 0);
        if (r == -11 || r == -4)
        {
            return 0;
        }
        if (r != 1 || !b || used >= sizeof(line)-1)
        {
            return -1;
        }
        if (b != '\n')
        {
            line[used++] = b;
            continue;
        }
        line[used] = 0;
        unsigned n = used;
        used = 0;
        int code = n < 4 ? 0 : (line[0]-'0')*100 + (line[1]-'0')*10 + line[2]-'0';
        if (multiline && (code != (int)multiline || line[3] != ' '))
        {
            continue;
        }
        if (code < 100 || code > 599)
        {
            return -1;
        }
        if (line[3] == '-')
        {
            multiline = code;
            continue;
        }
        multiline = 0;
        progress = now;
        return code;
    }
    return 0;
}

int ftp_step(void)
{
    if (now - progress > 4500)
    {
        return -1;
    }
    if (phase == WRITE)
    {
        return 1;
    }
    if (remaining)
    {
        int n = transmit(control, command + offset, remaining);
        if (n < 0)
        {
            return -1;
        }
        remaining -= n;
        offset += n;
        if (remaining)
        {
            return 0;
        }
    }
    uint8_t addr[16];
    unsigned len = 16;
    if (phase == ACCEPT)
    {
        int fd = NET(5, listener, (unsigned)addr, (unsigned)&len);
        if (fd == -11 || fd == -4)
        {
            return 0;
        }
        data = fd;
        if (fd < 0 || len != 16 || memcmp(addr+4, job.dest.ip, 4) || cs_fcntl(fd, 4, 04000))
        {
            return -1;
        }
        drop(&listener);
        phase = WRITE;
        return 1;
    }
    if (phase == CONNECT || phase == DATA_CONNECT)
    {
        int r = connected(phase == CONNECT ? control : data);
        if (r != 1)
        {
            return r;
        }
        if (phase == DATA_CONNECT)
        {
            return send_cmd(STORE, "STOR ", filename, 1);
        }
        phase = GREET;
    }
    int code = reply();
    if (code <= 0)
    {
        return code;
    }
    switch (phase)
    {
        case GREET:
        {
            if (code != 220 || NET(6, control, (unsigned)addr, (unsigned)&len))
            {
                return -1;
            }
            uint32_t tv[2];
            if (cs_gettimeofday(tv, 0))
            {
                return -1;
            }
            strcpy(filename, "CS-");
            for (unsigned i = 4; i < 8; ++i)
            {
                number(filename, addr[i]);
                strcat(filename, "-");
            }
            number(filename, tv[0]);
            strcat(filename, "-");
            number(filename, tv[1]);
            strcat(filename, "-");
            number(filename, ++serial);
            strcat(filename, ".mkv");
            return send_cmd(USER, "USER ", job.dest.user, 0);
        }
        case USER:
            if (code == 331)
            {
                return send_cmd(PASSWORD, "PASS ", job.dest.pass, 0);
            }
            /* fall through */
        case PASSWORD:
            return code == 230 ? send_cmd(BINARY, "TYPE I", "", 0) : -1;
        case BINARY:
            if (code != 200)
            {
                return -1;
            }
            return job.dest.dir[0] ? send_cmd(FOLDER, "CWD ", job.dest.dir, 0) : transfer();
        case FOLDER:
            return code == 250 ? transfer() : -1;
        case PORT:
            return code == 200 ? send_cmd(STORE, "STOR ", filename, 1) : -1;
        case PASSIVE:
            return code == 227 ? passive() : -1;
        case STORE:
            if (code != 150 && code != 125)
            {
                return -1;
            }
            phase = job.dest.passive ? WRITE : ACCEPT;
            return 0;
        case COMPLETE:
            return code == 226 || code == 250 ? send_cmd(FROM, "RNFR ", filename, 1) : -1;
        case FROM:
            return code == 350 ? send_cmd(TO, "RNTO ", filename, 0) : -1;
        case TO:
            ftp_abort();
            return code == 250 ? 2 : -1;
        default:
            return -1;
    }
}

int ftp_problem(void)
{
    switch (phase)
    {
        case CONNECT:
        case GREET:
            return FTP_CONNECT;
        case USER:
        case PASSWORD:
            return FTP_AUTH;
        case FOLDER:
            return FTP_FOLDER;
        case PASSIVE:
        case PORT:
        case DATA_CONNECT:
        case ACCEPT:
            return FTP_DATA;
        case STORE:
            return FTP_STORE;
        case FROM:
        case TO:
            return FTP_RENAME;
        default:
            return FTP_ERROR;
    }
}
