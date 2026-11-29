#include <stdint.h>
#include <stdlib.h>
#include <err.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <string.h>
#include <stdio.h>
#include <stddef.h>
#include <fcntl.h>
#include <poll.h>
#include <errno.h>
#include <ctype.h>
#include <assert.h>
#include "myftp.h"

#define MAX_TOKEN_SIZE 256
typedef enum token_type {
  TK_DELIM,
  TK_PIPE,
  TK_WORD
} token_type;

typedef enum lex_err { LX_OK = 0, LX_NOMEM, LX_TOOLONG } lex_err;

typedef struct _config {
  char* address;
  char* port;
  int   debug;   // normal debug
  int   i_debug; // interpreter debug
} config;

typedef struct _token {
  token_type type;
  char value[MAX_TOKEN_SIZE + 1];
} token;

typedef struct _lex {
  size_t cap;
  size_t n;
  token* tokens;
} lex;

[[noreturn]] void fshell_abort() {
  errx(EXIT_FAILURE, "ABORT");
}

static int connect_timeout(int socketfd, struct sockaddr* addr, socklen_t addr_len) {
  // TO-DO: More error handling?
  int status = 0;
  int flags = fcntl(socketfd, F_GETFL, 0);
  fcntl(socketfd, F_SETFL, flags | O_NONBLOCK);

  if(connect(socketfd, addr, addr_len) == -1 && errno != EINPROGRESS) {
    status = -1;
    goto done;
  }
 
  struct pollfd fd[] = { { .fd = socketfd, .events = POLLOUT } };

  int ret = poll(fd, 1, 5000);
  if(ret == -1) {
    status = -1;
    goto done;
  }

  if(ret == 0) {
    errno = ETIMEDOUT;
    status = -1;
    goto done;
  }

  int conn_err;
  socklen_t err_len = sizeof err;
  getsockopt(socketfd, SOL_SOCKET, SO_ERROR, &conn_err, &err_len);

  if(conn_err != 0) {
    errno = conn_err;  
    status = -1;
  }

done: ; 
  int err = errno;
  fcntl(socketfd, F_SETFL, flags);
  errno = err;
  return status;
}

int fshell_client_init_connection(config* cfg) {
  int socketfd =  -1;
  struct addrinfo hints, *actual;
  memset(&hints, 0, sizeof(hints));
  
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_family = AF_INET;
 
  int error = getaddrinfo(cfg->address, cfg->port, &hints, &actual);
  
  if(error != 0) {
    warnx("Resolving address failed: %s", gai_strerror(error));
    return -1;
  }
  if((socketfd = socket(actual->ai_family, actual->ai_socktype, 0)) == -1) {
    warn("Socket creation failed");
    goto done;
  }
 
  if(connect_timeout(socketfd, actual->ai_addr, actual->ai_addrlen) == -1) {
    warn("Error connecting to %s:%s", cfg->address, cfg->port);
    close(socketfd);
    socketfd = -1;
    goto done;
  }

done:
  freeaddrinfo(actual);  
  return socketfd;
}

static void eat_whitespace(char** raw) {
  while(**raw != '\0') {
    if(isspace(**raw) || **raw == '\n') (*raw)++;
    else return;
  }
}

static int isnull(char c) {
  return c == '\0';
}
static int isdelim(char c) {
  return c == '(' || c == ')';
}

static int ispipe(char c) {
  return c == '|';
}

static lex* lx_create() {
  lex* lx = malloc(sizeof(lex));

  if(lx == NULL)
    return NULL;

  lx->n = 0;
  lx->cap = 1;
  lx->tokens = malloc(sizeof(lx->tokens[0]) * lx->cap);

  if(lx->tokens == NULL) {
    free(lx);
    return NULL;
  }

  return lx;
}

// In case we need custom destructor in the future
static void lex_destroy(lex* lex) {
  free(lex);
}

static void lx_print(lex* lx) {
  printf("[");
  for(size_t i = 0; i < lx->n; i++) {
    token tk = lx->tokens[i];
    printf("%s", tk.value);
    if(i != lx->n - 1) {
      printf(", ");
    }
  }
  printf("]\n[");
  for(size_t i = 0; i < lx->n; i++) {
    token tk = lx->tokens[i];
    size_t n = strlen(tk.value);

    char token_c;
    switch(tk.type) {
      case(TK_DELIM): token_c = 'D'; break;
      case(TK_PIPE):  token_c = 'P'; break;
      case(TK_WORD):  token_c = 'W'; break;
    }
    
    printf("%-*c", (int) n, token_c);

    if(i != lx->n - 1) {
      printf(", ");
    }
  }
  printf("]\n");
} 
static lex_err lx_add_token(
    lex* lx, 
    token_type type, 
    size_t n, 
    const char value[n],
    size_t at
  ) {
  if(n > MAX_TOKEN_SIZE)
    return LX_TOOLONG;

  assert(at <= lx->n);

  if(lx->n + 1 >= lx->cap) {
    size_t new_cap = lx->cap * 2;
    token* new = realloc(lx->tokens, new_cap * sizeof(lx->tokens[0]));

    if(new == NULL)
      return LX_NOMEM;
    
    lx->tokens = new;
    lx->cap = new_cap;
  }
  
  // Shift everything after the insert position down by one space
  memmove(&(lx->tokens[at + 1]), &(lx->tokens[at]), (lx->n - at) * sizeof(lx->tokens[0]));
  
  lx->tokens[at].type = type;

  memcpy(lx->tokens[at].value, value, n);
  lx->tokens[at].value[n] = '\0';
  
  lx->n++;
  return LX_OK;
}

static lex_err lx_process_token(lex* lx, char** raw) {
  // Tokens:
  // [(, )]    -> TK_DELIM
  // [|]       -> TK_PIPE
  // [a-zA-z]* -> TK_WORD

  eat_whitespace(raw); 
  if(**raw == '\0') return LX_OK;

  char* start = *raw;
  token_type type;
  
  if(isdelim(**raw)) {
    type = TK_DELIM;
    (*raw)++;
  } 
  else if(ispipe(**raw)) {
    type = TK_PIPE;
    (*raw)++;
  } else {
    type = TK_WORD;
    char c = **raw;
    while(!isnull(c) && !isspace(c) && !isdelim(c) && !ispipe(c))
      c = *(++(*raw));
  }
  
  ptrdiff_t n = *raw - start;
  lex_err res = lx_add_token(lx, type, n, start, lx->n);
  
  return res;
}

lex* lx_tokenize(char* raw) {
  lex* lx = lx_create();
  if(lx == NULL) {
    warnx("Error while tokenizing");
    return NULL;
  }
  
  lex_err res;
  while(*raw != '\0') {  
    if((res = lx_process_token(lx, &raw)) != LX_OK)
      break;
  }  
  
  // TO-DO: Replace with proper error to string
  if(res != LX_OK) {
    char* err_str;
    
    if(res == LX_NOMEM) err_str = "No memory";
    else err_str = "One or more tokens too long";
    
    warnx("Error while tokenizing: %s", err_str);
    free(lx);
    return NULL;
  }

  return lx;
}

static void fshell_execute(config* cfg, char* line) {
  lex* lex = lx_tokenize(line);
  if(lex == NULL) return;

  DEBUG(cfg->i_debug, lx_print, lex);
  

  lex_destroy(lex);
}

static int input(char* prompt, char** out) {
  printf("%s", prompt);

  size_t n;
  if(getline(out, &n, stdin) == -1) {
    if(feof(stdin)) return 0;
    else return -1;
  }
 
  // Downcast to int here to allow for -1 on error
  return n;
}


int main(int argc, char** argv) {
  if(argc < 2)
    errx(EXIT_FAILURE, "Error usage: ip or hostname required");
  
  config cfg = (config) {
    .address = argv[1],
    .port    = STRINGIFY(PORT_NUMBER),
    .debug   = 0,
    .i_debug = 0
  };

  int opt;
  while((opt = getopt(argc, argv, "idp:v")) != -1) {
    switch(opt) {
      case 'd': 
        cfg.debug = 1;
        break;
      case 'i':
        cfg.i_debug = 1;
        break;
      case 'p':
        cfg.port = optarg;
        break;
      default:
        errx(EXIT_FAILURE, "Error usage: %s [-i] [-d] [-p port]", argv[0]);
    }
  }

  
  int control = fshell_client_init_connection(&cfg);

  if(control == -1)
    fshell_abort();

  int n;
  char* line;
  while((n = input("FSHELL>", &line)) != 0) {
    write(control, line, strlen(line));
    fshell_execute(&cfg, line);
  }
  
  if(n == -1) {
    err(EXIT_FAILURE, "Error reading input");
  }


  return 0;
}
