#include <iso646.h>
#include <stdint.h>
#include <stdlib.h>
#include <err.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/wait.h>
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

typedef enum _lex_err { LX_OK = 0, LX_NOMEM, LX_TOOLONG } lex_err;
typedef enum _fs_err  { FS_OK = 0,  FS_EXIT, FS_WARN, FS_FATAL } fs_err;
typedef enum _conn_err_src { CONN_OK = 0, CONN_GAI, CONN_ERRNO } conn_err_src;
typedef enum _cmd_type { CMD_CD = 0, CMD_RCD, CMD_LS, CMD_RLS, CMD_GET, CMD_PUT, CMD_EXIT, CMD_UKN } cmd_type;

typedef struct _conn_err {
  conn_err_src src;
  int code;
} conn_err;

typedef struct _config {
  char* address;
  char* port;
  int   debug;   // normal debug
  int   i_debug; // interpreter debug
} config;

typedef struct _session {
  int control;
} session;

typedef char token[MAX_TOKEN_SIZE + 1];
typedef struct _lex {
  size_t cap;
  size_t n;
  token* tokens;
} lex;


typedef struct _cmd_obj {
  char* cmd;
  char** args;
} cmd_obj;

[[noreturn]] void fshell_abort() {
  errx(EXIT_FAILURE, "ABORT");
}

const char* conn_strerror(conn_err e) {
  switch(e.src) {
    case(CONN_OK): return "Ok";
    case(CONN_GAI): return gai_strerror(e.code);
    case(CONN_ERRNO): return strerror(e.code);
  }

  return "Unknown Error";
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
  socklen_t err_len = sizeof conn_err;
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

conn_err init_connection(config* cfg, int* out_fd) {
  int socketfd =  -1;
  conn_err res = {.src = CONN_OK, .code = 0};
  struct addrinfo hints, *actual;
  memset(&hints, 0, sizeof(hints));
  
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_family = AF_INET;
 
  int error = getaddrinfo(cfg->address, cfg->port, &hints, &actual);
  
  if(error != 0)
    return (conn_err) {.src = CONN_GAI, .code = error};
  
  if((socketfd = socket(actual->ai_family, actual->ai_socktype, 0)) == -1) {
    res = (conn_err) { .src = CONN_ERRNO, .code = errno };
    goto done;
  }
 
  if(connect_timeout(socketfd, actual->ai_addr, actual->ai_addrlen) == -1) {
    close(socketfd);
    res = (conn_err) { .src = CONN_ERRNO, .code = errno };
    goto done;
  }
  
  *out_fd = socketfd;
done:
  freeaddrinfo(actual);  
  return res;
}

static lex_err lx_create(lex** out) {
  lex* lx = malloc(sizeof(lex));

  if(lx == NULL)
    return LX_NOMEM;

  lx->n = 0;
  lx->cap = 1;
  lx->tokens = malloc(sizeof(lx->tokens[0]) * lx->cap);

  if(lx->tokens == NULL) {
    free(lx);
    return LX_NOMEM;
  }

  *out = lx;
  return LX_OK;
}

// In case we need custom destructor in the future
static void lx_destroy(lex* lex) {
  free(lex->tokens);
  free(lex);
}

static char* lx_strerr(lex_err err) {
  static char* errors_strings[] = {
    [LX_OK] = "Ok",
    [LX_NOMEM] = "No memory",
    [LX_TOOLONG] = "Token too long"
  };

  return errors_strings[err];
}

static void lx_print(lex* lx) {
  printf("[");
  for(size_t i = 0; i < lx->n; i++) {
    printf("%s", lx->tokens[i]);
    if(i != lx->n - 1) {
      printf(", ");
    }
  }
  printf("]\n");
}

static lex_err lx_add_token(
    lex* lx, 
    size_t n, 
    const char value[n]
  ) {
  if(n > MAX_TOKEN_SIZE)
    return LX_TOOLONG;

  if(lx->n + 1 >= lx->cap) {
    size_t new_cap = lx->cap * 2;
    char (*new)[] = realloc(lx->tokens, new_cap * sizeof(lx->tokens[0]));

    if(new == NULL)
      return LX_NOMEM;
    
    lx->tokens = new;
    lx->cap = new_cap;
  }
  
  memcpy(lx->tokens[lx->n], value, n);
  lx->tokens[lx->n][n] = '\0';
  lx->n++;
  return LX_OK;
}

static lex_err lx_process_token(lex* lx, char** raw) {
  while(**raw != '\0' && isspace(**raw)) (*raw)++;

  if(**raw == '\0') return LX_OK;

  char* start = *raw;
  while(**raw != '\0' && !isspace(**raw)) (*raw)++;

  ptrdiff_t n = *raw - start;
  lex_err res = lx_add_token(lx, n, start);
  (*raw)++;

  return res;
}

lex_err lx_tokenize(lex* lx, char* raw) {
  lex_err res;
  while(*raw != '\0') {  
    if((res = lx_process_token(lx, &raw)) != LX_OK)
      break;
  }  

  return res;
}

// Reference for function from https://git.kernel.org/pub/scm/utils/dash/dash.git/tree/src/eval.c
static fs_err fshell_exec_pipe(size_t len, cmd_obj cmds[len]) {
  // TO-DO: Error handling
  int io[2];
  int prev_out = -1; 
  pid_t* pids = NULL;
  size_t procs = 0;
  fs_err status = FS_OK;

  pids = malloc(len * sizeof(pid_t));
  
  if(pids == NULL) {
    warn("malloc");
    return FS_FATAL;
  }

  for(size_t i = 0; i < len; i++) {
    io[0] = -1, io[1] = -1;

    if(i != len - 1) {
      if(pipe(io) == -1) {
        warn("pipe");
        status = FS_WARN;
        break;
      }
    }

    pid_t pid = fork();

    if(pid == 0) {
      if(io[1] >= 0) {
        CHECK_EXIT(close, io[0]);
        CHECK_EXIT(dup2, io[1], STDOUT_FILENO);
        CHECK_EXIT(close, io[1]);
      }

      if(prev_out >= 0) {
        CHECK_EXIT(dup2, prev_out,STDIN_FILENO);
        CHECK_EXIT(close, prev_out);
      }
      
      CHECK_EXIT(execvp, cmds[i].cmd, cmds[i].args);
      /* No return */
    }

    pids[procs++] = pid;

    if(prev_out >= 0) {
      if(close(prev_out) == -1) {
        warn("close");
        status = FS_WARN;
        break;
      }
    }

    prev_out = io[0];

    if(io[1] >= 0 && close(io[1]) == -1) {
      warn("close");
      status = FS_WARN;
      break;
    }
  }


  if(close(io[0]) == -1 && errno != EBADF) warn("close");
  if(close(io[1]) == -1 && errno != EBADF) warn("close");
  if(close(prev_out) == -1 && errno != EBADF) warn("close");

  if(status != FS_OK) {
    for(size_t i = 0; i < procs; i++)
      kill(pids[i], SIGTERM);
  }

  for(size_t i = 0; i < len; i++)
    waitpid(pids[i], NULL, 0);

  free(pids);
  return FS_OK;
}

static fs_err fshell_cd(
    const config* cfg, 
    const session* ssn, 
    int argc, 
    token* argv
    ) 
{ 

  return FS_OK; 
}

static fs_err fshell_rcd(
    const config* cfg, 
    const session* ssn, 
    int argc, 
    token* argv
    ) 
{ 
  puts("RUNNING RCD\n"); 
  return FS_OK; 
}

static fs_err fshell_ls(
    const config* cfg, 
    const session* ssn, 
    int argc, 
    token* argv
    ) 
{ 
  cmd_obj cmds[] = { 
    { .cmd = "ls",   .args = (char *[]){"ls", "-l", NULL}},
    { .cmd = "more", .args = (char *[]){"-20", NULL } },
  };

  fshell_exec_pipe(1, cmds);

  return FS_OK; 
}

static fs_err fshell_rls(
    const config* cfg, 
    const session* ssn, 
    int argc, 
    token* argv
    ) 
{ 
  puts("RUNNING RLS\n"); 
  return FS_OK; 
}

static fs_err fshell_get(
    const config* cfg, 
    const session* ssn, 
    int argc, 
    token* argv
    ) 
{ 
  puts("RUNNING GET\n"); 
  return FS_OK; 
}

static fs_err fshell_put(
    const config* cfg, 
    const session* ssn, 
    int argc, 
    token* argv
    ) 
{ 
  puts("RUNNING PUT\n"); 
  return FS_OK; 
}

static fs_err fshell_exit(
    const config* cfg, 
    const session* ssn, 
    int argc, 
    token* argv
    ) 
{ 
  puts("RUNNING EXIT\n"); 
  return FS_EXIT; 
}
static cmd_type parse_cmd(char* cmd) {
  if(strcmp(cmd, "cd") == 0)   return CMD_CD;
  if(strcmp(cmd, "rcd") == 0)  return CMD_RCD;
  if(strcmp(cmd, "ls") == 0)   return CMD_LS;
  if(strcmp(cmd, "rls") == 0)  return CMD_RLS;
  if(strcmp(cmd, "get") == 0)  return CMD_GET;
  if(strcmp(cmd, "put") == 0)  return CMD_PUT;
  if(strcmp(cmd, "exit") == 0) return CMD_EXIT;
  else return CMD_UKN;
}

static fs_err fshell_execute(const config* cfg, session* ssn, char* line) {
  lex* lx;
  lex_err lx_err;
  fs_err status = FS_OK;

  if((lx_err = lx_create(&lx)) != LX_OK) {
    warnx("Error creating lexer: %s\n", lx_strerr(lx_err));
    return FS_WARN;
  }

  if((lx_err = lx_tokenize(lx, line)) != LX_OK) {
    warnx("Error tokenizing line: %s\n", lx_strerr(lx_err));
    status = FS_WARN;
    goto done;
  }

  DEBUG(cfg->i_debug, lx_print, lx);  

  // Case where there is no command
  if(lx->n == 0) goto done;  

  switch(parse_cmd(lx->tokens[0])) {
    case CMD_CD:   status = fshell_cd  (cfg, ssn, lx->n, lx->tokens); break; 
    case CMD_RCD:  status = fshell_rcd (cfg, ssn, lx->n, lx->tokens); break; 
    case CMD_LS:   status = fshell_ls  (cfg, ssn, lx->n, lx->tokens); break; 
    case CMD_RLS:  status = fshell_rls (cfg, ssn, lx->n, lx->tokens); break; 
    case CMD_GET:  status = fshell_get (cfg, ssn, lx->n, lx->tokens); break; 
    case CMD_PUT:  status = fshell_put (cfg, ssn, lx->n, lx->tokens); break; 
    case CMD_EXIT: status = fshell_exit(cfg, ssn, lx->n, lx->tokens); break; 
    case CMD_UKN:
      warnx("Unknown Command: %s", lx->tokens[0]);
      status = FS_WARN;
  }
   
done:
  lx_destroy(lx);
  return status;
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

  session ssn = (session) { .control = -1 };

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

  
  conn_err conn_res;
  if((conn_res = init_connection(&cfg, &ssn.control)).src != CONN_OK) {
    warnx("Error connecting to server: %s", conn_strerror(conn_res));
    fshell_abort();
  }

  int n;
  char* line;
  fs_err res;
  while((n = input("FSHELL>", &line)) != 0) {
    //write(control, line, strlen(line));
    res = fshell_execute(&cfg, &ssn, line);

    if(res == FS_FATAL)
      fshell_abort();

  }
  
  if(n == -1) {
    err(EXIT_FAILURE, "Error reading input");
  }


  return 0;
}
