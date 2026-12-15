#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>

typedef struct Player Player;
typedef struct Game Game;

struct Player {
    int fd, side;
    char name[32];
    Game *game;
    pthread_mutex_t output;
};

struct Game {
    Player *players[2];
    char board[9];
    int turn, finished;
    pthread_mutex_t lock;
};

static pthread_mutex_t lobby = PTHREAD_MUTEX_INITIALIZER;
static Player *waiting = NULL;

static void reply(Player *p, const char *fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    size_t len = (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf)-1;
    pthread_mutex_lock(&p->output);
    for (size_t i = 0; i < len;) {
        ssize_t k = send(p->fd, buf+i, len-i, 0);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) break;
        i += (size_t)k;
    }
    pthread_mutex_unlock(&p->output);
}

static void board_to(Player *p, Game *g) {
    char *b = g->board;
    reply(p, "\n %c | %c | %c\n---+---+---\n %c | %c | %c\n---+---+---\n %c | %c | %c\n",
          b[0],b[1],b[2],b[3],b[4],b[5],b[6],b[7],b[8]);
    if (!g->finished)
        reply(p, "You are %c. Turn: %c%s\n", p->side ? 'O':'X',
              g->turn ? 'O':'X', g->turn == p->side ? " (your turn)":"");
}

static int won(Game *g, char mark) {
    const int lines[8][3] = {{0,1,2},{3,4,5},{6,7,8},{0,3,6},
                            {1,4,7},{2,5,8},{0,4,8},{2,4,6}};
    for (int i=0; i<8; i++)
        if (g->board[lines[i][0]] == mark &&
            g->board[lines[i][1]] == mark &&
            g->board[lines[i][2]] == mark) return 1;
    return 0;
}

/* Caller holds lobby. Detach only a finished game or a leaving player. */
static void detach(Player *p) {
    Game *g = p->game;
    if (!g) return;
    pthread_mutex_lock(&g->lock);
    Player *other = g->players[1-p->side];
    if (!g->finished) {
        g->finished = 1;
        if (other) reply(other, "Opponent disconnected. You win by forfeit. Type JOIN to play again.\n");
    }
    g->players[p->side] = NULL;
    p->game = NULL;
    int empty = !g->players[0] && !g->players[1];
    pthread_mutex_unlock(&g->lock);
    if (empty) {
        pthread_mutex_destroy(&g->lock);
        free(g);
    }
}

static void join_game(Player *p) {
    pthread_mutex_lock(&lobby);
    if (!p->name[0]) { reply(p,"Register with NAME first.\n"); goto done; }
    if (p->game) {
        pthread_mutex_lock(&p->game->lock);
        int finished = p->game->finished;
        pthread_mutex_unlock(&p->game->lock);
        if (!finished) { reply(p,"You already have a game.\n"); goto done; }
        detach(p);
    }
    if (waiting == p) { reply(p,"Already waiting.\n"); goto done; }
    if (!waiting) {
        waiting = p;
        reply(p,"Waiting for an opponent. Type CANCEL to leave queue.\n");
        goto done;
    }
    Game *g = calloc(1,sizeof(*g));
    if (!g) { reply(p,"Cannot create game. Try again.\n"); goto done; }
    if (pthread_mutex_init(&g->lock,NULL) != 0) {
        free(g); reply(p,"Cannot create game. Try again.\n"); goto done;
    }
    Player *q = waiting;
    waiting = NULL;
    g->players[0]=q; g->players[1]=p;
    for (int i=0; i<9; i++) g->board[i]=(char)('1'+i);
    q->game=p->game=g; q->side=0; p->side=1;
    reply(q,"Matched with %s! You are X.\n",p->name);
    reply(p,"Matched with %s! You are O.\n",q->name);
    board_to(q,g); board_to(p,g);
    printf("Match started: %s vs %s\n",q->name,p->name); fflush(stdout);
done:
    pthread_mutex_unlock(&lobby);
}

/* Lock ordering: lobby first, then the game; never the reverse. */
static void game_command(Player *p, int show, int pos) {
    pthread_mutex_lock(&lobby);
    Game *g=p->game;
    if (!g) {
        reply(p,"No game. Type JOIN.\n");
        pthread_mutex_unlock(&lobby); return;
    }
    pthread_mutex_lock(&g->lock);
    pthread_mutex_unlock(&lobby);
    /* Separate games can now process moves concurrently. */
    if (show) { board_to(p,g); goto done; }
    if (g->finished) { reply(p,"Game over. Type JOIN to play again.\n"); goto done; }
    if (pos<1 || pos>9) { reply(p,"Invalid move: choose 1-9.\n"); goto done; }
    if (g->turn!=p->side) { reply(p,"Not your turn.\n"); goto done; }
    if (g->board[pos-1]=='X' || g->board[pos-1]=='O') {
        reply(p,"Square already occupied.\n"); goto done;
    }
    char mark=p->side ? 'O':'X';
    g->board[pos-1]=mark;
    int win=won(g,mark), full=1;
    for (int i=0;i<9;i++) if (g->board[i]!='X' && g->board[i]!='O') full=0;
    g->finished=win || full;
    if (!g->finished) g->turn=1-g->turn;
    for (int i=0;i<2;i++) {
        Player *q=g->players[i];
        board_to(q,g);
        if (g->finished)
            reply(q,"%s Type JOIN to play again.\n",win ? (q==p ? "You win!":"You lose!"):"Draw!");
    }
done:
    pthread_mutex_unlock(&g->lock);
}

static void *serve(void *arg) {
    Player *p=arg;
    FILE *in=fdopen(p->fd,"r");
    char line[256];
    if (!in) { close(p->fd); pthread_mutex_destroy(&p->output); free(p); return NULL; }
    reply(p,"Welcome to Tic-Tac-Toe! Register with NAME username.\n");
    while (fgets(line,sizeof(line),in)) {
        if (!strchr(line,'\n') && !feof(in)) {
            int c; while ((c=fgetc(in))!='\n' && c!=EOF) {}
            reply(p,"Command too long.\n"); continue;
        }
        line[strcspn(line,"\r\n")]=0;
        if (!strncmp(line,"NAME ",5)) {
            pthread_mutex_lock(&lobby);
            if (p->name[0]) reply(p,"Already registered.\n");
            else if (!line[5] || strlen(line+5)>=sizeof(p->name)) reply(p,"Name must be 1-31 characters.\n");
            else { strcpy(p->name,line+5); reply(p,"Registered as %s. Type JOIN.\n",p->name); }
            pthread_mutex_unlock(&lobby);
        } else if (!strcmp(line,"JOIN")) join_game(p);
        else if (!strcmp(line,"CANCEL")) {
            pthread_mutex_lock(&lobby);
            if (waiting==p) { waiting=NULL; reply(p,"Left matchmaking queue.\n"); }
            else reply(p,"Not in matchmaking queue.\n");
            pthread_mutex_unlock(&lobby);
        } else if (!strcmp(line,"BOARD")) game_command(p,1,0);
        else if (!strncmp(line,"MOVE ",5)) {
            char *end; long n=strtol(line+5,&end,10);
            game_command(p,0,(*end || n<1 || n>9) ? 0:(int)n);
        } else if (!strcmp(line,"QUIT")) { reply(p,"Goodbye!\n"); break; }
        else reply(p,"Commands: NAME username, JOIN, CANCEL, BOARD, MOVE 1-9, QUIT\n");
    }
    pthread_mutex_lock(&lobby);
    if (waiting==p) waiting=NULL;
    detach(p);
    pthread_mutex_unlock(&lobby);
    fclose(in); pthread_mutex_destroy(&p->output); free(p); return NULL;
}

int main(int argc,char **argv) {
    int port=8080;
    if (argc>1) {
        char *end; long n=strtol(argv[1],&end,10);
        if (*end || n<1 || n>65535) { fprintf(stderr,"Invalid port\n"); return 1; }
        port=(int)n;
    }
    signal(SIGPIPE,SIG_IGN);
    int s=socket(AF_INET,SOCK_STREAM,0), yes=1;
    if (s<0) { perror("socket"); return 1; }
    setsockopt(s,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof(yes));
    struct sockaddr_in addr={0};
    addr.sin_family=AF_INET; addr.sin_addr.s_addr=htonl(INADDR_ANY);
    addr.sin_port=htons((unsigned short)port);
    if (bind(s,(struct sockaddr *)&addr,sizeof(addr))<0 || listen(s,32)<0) {
        perror("bind/listen"); close(s); return 1;
    }
    printf("Tic-Tac-Toe server listening on port %d\n",port); fflush(stdout);
    for (;;) {
        int fd=accept(s,NULL,NULL);
        if (fd<0) { if (errno!=EINTR) perror("accept"); continue; }
        struct timeval timeout={3,0};
        setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout));
        Player *p=calloc(1,sizeof(*p));
        if (!p) { close(fd); continue; }
        p->fd=fd;
        if (pthread_mutex_init(&p->output,NULL)!=0) { close(fd); free(p); continue; }
        pthread_t t;
        if (pthread_create(&t,NULL,serve,p)!=0) { close(fd); pthread_mutex_destroy(&p->output); free(p); }
        else pthread_detach(t);
    }
}
