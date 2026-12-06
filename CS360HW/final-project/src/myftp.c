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
typedef enum _fs_err  { FS_OK = 0,  FS_EXIT, FS_FAIL, FS_FATAL } fs_err;
typedef enum _conn_err_src { CONN_OK = 0, CONN_GAI, CONN_ERRNO } conn_err_src;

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

typedef struct _resp {
  char type;
  size_t content_len;
  char* contents;
} resp;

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




/* ********************* CONNECTION HELPER FUNCTIONS ********************* */
static const char* conn_strerror(conn_err e) {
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

static conn_err init_connection(char* address, char* port, int* out_fd) {
  int socketfd =  -1;
  conn_err res = {.src = CONN_OK, .code = 0};
  struct addrinfo hints, *actual;
  memset(&hints, 0, sizeof(hints));
  
  
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_family = AF_INET;
 
  int error = getaddrinfo(address, port, &hints, &actual);
  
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

/* ********************* MISC HELPER FUNCTIONS ********************* */
char* socket_read_all(int socket, char delim) {
  size_t cap = 128;
  char* buf = malloc(cap);
  if(buf == NULL)
    return NULL;
  
  size_t fr = 127;
  size_t total_bytes = 0;
  ssize_t bytes = 0;

  while(1) {
    bytes = read(socket, buf + total_bytes, fr);

    if(bytes == -1)
      goto fail;
    
    if(bytes == 0) {
      errno = ECONNRESET;
      goto fail;
    }

    total_bytes += bytes;
    fr -= bytes;

    if(buf[total_bytes - 1] == delim)
      break;
    

    if(fr == 0) {
      size_t new_cap = cap * 2;
      char* new_buf = realloc(buf, sizeof(*buf) * new_cap);
      if(new_buf == NULL) {
        free(buf);
        return NULL;
      }

      cap = new_cap;
      buf = new_buf;
      fr = cap - total_bytes;
    }
  }
  
  buf[total_bytes - 1] = '\0';

  return buf;
fail:
  free(buf);
  return NULL;
}

int socket_write_all(int socket, char* str, size_t n, char delim) {
  size_t left = n;
  ssize_t written;
  while(1) {
    // TO-DO: Use send instead of write to avoid SIGPIPE
    written = write(socket, str, left);
      
    if(written <= 0) {
      if(errno == EPIPE) errno = ECONNRESET;
      return -1;
    }
    left -= written;

    if(left == 0)
      break;
  }

  if(write(socket, &delim, 1) == -1) {
    if(errno == EPIPE) errno = ECONNRESET;
    return -1;
  }

  return 0;
}


/* ********************* LEXER FUNCTIONS ********************* */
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


/* ********************* SHELL HELPER FUNCTIONS ********************* */
[[noreturn]] void fshell_abort() {
  errx(EXIT_FAILURE, "ABORT");
}

fs_err fshell_send_server_cmd(const config* cfg, const session* ssn, char cmd, char* arg) {
  fs_err status = FS_OK;
  size_t cmd_len = 1;
  char* full_cmd = &cmd;

  if(arg != NULL) {
    cmd_len = strlen(arg) + 1;
    full_cmd = malloc(cmd_len);

    if(full_cmd == NULL) {
      warn("malloc");
      return FS_FATAL;
    }

    full_cmd[0] = cmd;
    memcpy(full_cmd + 1, arg, cmd_len - 1);
  }
  
  
  int res = socket_write_all(ssn->control, full_cmd, cmd_len, '\n');
  if(res == -1) {
    if(errno == ECONNRESET) {
      warnx("Error sending command: socket closed unexpectedly");
      status = FS_FATAL;
    } else {
      warn("Error sending command");
      status = FS_FAIL;
    }
  }

  if(arg != NULL) free(full_cmd);
  return status;
}


static fs_err fshell_exec_pipe(
    size_t len, 
    cmd_obj cmds[len], 
    int fd_in, 
    int fd_out
) {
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
        status = FS_FAIL;
        break;
      }
    }

    pid_t pid = fork();

    if(pid == 0) {
      int out = io[1] >= 0 ? io[1] : fd_out;
      int in = prev_out >= 0 ? prev_out : fd_in;

      if(out != STDOUT_FILENO) {
        CHECK_EXIT(dup2, out, STDOUT_FILENO);
        CHECK_EXIT(close, out);
      }

      if(in != STDIN_FILENO) {
        CHECK_EXIT(dup2, in, STDIN_FILENO);
        CHECK_EXIT(close, in);
      }

      if(io[1] >= 0) CHECK_EXIT(close, io[0]);
            
      CHECK_EXIT(execvp, cmds[i].cmd, cmds[i].args);
      /* No return */
    }

    pids[procs++] = pid;

    if(prev_out >= 0) {
      if(close(prev_out) == -1) {
        warn("close");
        status = FS_FAIL;
        break;
      }
    }

    prev_out = io[0];

    if(io[1] >= 0 && close(io[1]) == -1) {
      warn("close");
      status = FS_FAIL;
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

  for(size_t i = 0; i < len; i++) {
    if(waitpid(pids[i], NULL, 0) == -1) {
      warn("waitpid");
      status = FS_FAIL;
    }
  }

  free(pids);
  return FS_OK;
}

static fs_err fshell_get_resp(const config* cfg, const session* ssn, resp* resp_out) {
  fs_err status = FS_FAIL;
  char* raw = socket_read_all(ssn->control, '\n');

  if(raw == NULL) {
    if(errno == ECONNRESET) {
      warn("Error getting response: socket closed unexpectedly");
      return FS_FATAL;
    } else {
      warn("Error getting response");
      return FS_FAIL;
    }
  }

  DEBUG(cfg->debug, printf, "Read raw string: \"%s\"\n", raw);

  size_t resp_len = strlen(raw);
  if(resp_len < 1) {
    warnx("Error reading response: Response empty");
    status = FS_FAIL;
    goto fail;
  }

  char resp_type = raw[0];

  if(resp_type != 'A' && resp_type != 'E') {
    warnx("Error reading response: Unknown response type: %c", resp_type);
    status = FS_FAIL;
    goto fail;
  }
  
  memmove(raw, raw + 1, resp_len);
  
  *resp_out = (resp) {
    .type = resp_type,
    .content_len = resp_len - 1,
    .contents = raw
  };

  DEBUG(
      cfg->debug, 
      printf, 
      "Built response object: { .type = %c, .content_len = %lu, .contents = %s }\n", 
      resp_type,
      resp_len,
      raw
      );
  
  return FS_OK;

fail:
  free(raw);
  return status;
}

static fs_err fshell_create_data_line(const config* cfg, const session* ssn, int* out_fd) { 
  fs_err status = FS_OK;
  resp response = { .contents = NULL };

  DEBUG(cfg->debug, puts, "Data line: Requesting data line");
  if((status = fshell_send_server_cmd(cfg, ssn, 'D', NULL)) != FS_OK)
    return status;


  DEBUG(cfg->debug, puts, "Data line: Fetching request response");
  if((status = fshell_get_resp(cfg, ssn, &response)) != FS_OK)
    return status;
  
  DEBUG(cfg->debug, printf, "Data line: Attempting to connect to dataline at port %s\n", response.contents);
  int out;
  conn_err e;
  if((e = init_connection(cfg->address, response.contents, &out)).src != CONN_OK) {
    warnx("Error connecting to dataline: %s", conn_strerror(e));
    status = FS_FAIL;
    goto done;
  }

  *out_fd = out;

done:
  free(response.contents);
  return status;
}

/* ********************* BUILTIN SHELL FUNCTIONS ********************* */
static fs_err fshell_ls(
    const config* cfg, 
    const session* ssn, 
    int argc, 
    token* argv
    ) 
{ 
  cmd_obj cmds[] = { 
    { .cmd = "ls",   .args = (char *[]){"ls", "-l", NULL }},
    { .cmd = "more", .args = (char *[]){"-20", NULL }},
  };

  return fshell_exec_pipe(2, cmds, STDIN_FILENO, STDOUT_FILENO);
}

static fs_err fshell_rls(
    const config* cfg, 
    const session* ssn, 
    int argc, 
    token* argv
    ) 
{
  (void) argv;
  (void) argc;

  fs_err status = FS_OK;
  resp response = { .contents = NULL };
  int dl = -1;

  if((status = fshell_create_data_line(cfg, ssn, &dl)) != FS_OK)
    return status;
  
  if((status = fshell_send_server_cmd(cfg, ssn, 'L', NULL)) != FS_OK)
    goto done;

  if((status = fshell_get_resp(cfg, ssn, &response)) != FS_OK)
    goto done;

  if(response.type == 'E') {
    warnx("rls (server side): %s", response.contents);
    status = FS_FAIL;
    goto done;
  }

  cmd_obj cmd = { .cmd = "more", .args = (char*[]) { "more", "-20", NULL }};
  status = fshell_exec_pipe(1, &cmd, dl, STDOUT_FILENO);
  
done:
  close(dl);
  free(response.contents);
  return status; 
}

static fs_err fshell_cd(
    const config* cfg, 
    const session* ssn, 
    int argc, 
    token* argv
    ) 
{
  (void) ssn;
  
  if(argc < 2) {
    warnx("cd: usage: cd <path>");
    return FS_FAIL;
  }

  if(chdir(argv[1]) == -1) {
    warn("cd");
    return FS_FAIL;
  }
  return FS_OK;
} 

static fs_err fshell_rcd(
    const config* cfg, 
    const session* ssn, 
    int argc, 
    token* argv
) {
  fs_err status = FS_OK;
  resp response = { .contents = NULL };

  if(argc < 2) {
    warnx("rcd: usage: rcd <path>");
    return FS_FAIL;
  }

  if((status = fshell_send_server_cmd(cfg, ssn, 'C', argv[1])) != FS_OK)
    goto done;

  if((status = fshell_get_resp(cfg, ssn, &response)) != FS_OK)
    goto done;

  if(response.type == 'E') {
    warnx("rcd (server side): %s", response.contents);
    status = FS_FAIL;
    goto done;
  }

done:
  free(response.contents);
  return status;
}

static fs_err fshell_put(
    const config* cfg, 
    const session* ssn, 
    int argc, 
    token* argv
) {
  fs_err status = FS_OK;
  resp response = { .contents = NULL };
  int dl = -1;

  if(argc < 2) {
    warnx("put: usage: put <path>");
    return FS_OK;
  }

  if((status = fshell_create_data_line(cfg, ssn, &dl)) != FS_OK)
    return status;
  
  if((status = fshell_send_server_cmd(cfg, ssn, 'P', argv[1])) != FS_OK)
    goto done;

  if((status = fshell_get_resp(cfg, ssn, &response)) != FS_OK)
    goto done;

  if(response.type == 'E') {
    warnx("put (server side): %s", response.contents);
    status = FS_FAIL;
    goto done;
  }

  cmd_obj cmd = { .cmd = "cat", .args = (char*[]) { "cat", argv[1], NULL }};
  status = fshell_exec_pipe(1, &cmd, STDIN_FILENO, dl);

done:
  free(response.contents);
  close(dl);
  return status;
} 

static fs_err fshell_execute(const config* cfg, session* ssn, char* line) {
  lex* lx;
  lex_err lx_err;
  fs_err status = FS_OK;

  if((lx_err = lx_create(&lx)) != LX_OK) {
    warnx("Error creating lexer: %s\n", lx_strerr(lx_err));
    return FS_FAIL;
  }

  if((lx_err = lx_tokenize(lx, line)) != LX_OK) {
    warnx("Error tokenizing line: %s\n", lx_strerr(lx_err));
    status = FS_FAIL;
    goto done;
  }

  DEBUG(cfg->i_debug, lx_print, lx);  

  // Case where there is no command
  if(lx->n == 0) goto done;  

  if(strcmp(lx->tokens[0], "ls") == 0)  status = fshell_ls(cfg, ssn, lx->n, lx->tokens);
  else if(strcmp(lx->tokens[0], "rls") == 0)  status = fshell_rls(cfg, ssn, lx->n, lx->tokens);
  else if(strcmp(lx->tokens[0], "cd") == 0)  status = fshell_cd(cfg, ssn, lx->n, lx->tokens);
  else if(strcmp(lx->tokens[0], "rcd") == 0)  status = fshell_rcd(cfg, ssn, lx->n, lx->tokens);
  else if(strcmp(lx->tokens[0], "put") == 0)  status = fshell_put(cfg, ssn, lx->n, lx->tokens);
  else {
    warnx("Unknown Command: %s", lx->tokens[0]);
    status = FS_FAIL;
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
  
  if(signal(SIGPIPE, SIG_IGN) == SIG_ERR) {
    errx(EXIT_FAILURE, "signal");
  }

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
  if((conn_res = init_connection(cfg.address, cfg.port, &ssn.control)).src != CONN_OK) {
    warnx("Error connecting to server: %s", conn_strerror(conn_res));
    fshell_abort();
  }

  int n;
  char* line;
  fs_err res;
  while((n = input("FSHELL>", &line)) != 0) {
    res = fshell_execute(&cfg, &ssn, line);
    
    free(line);
    if(res == FS_FATAL)
      fshell_abort();

  }
  
  if(n == -1) {
    err(EXIT_FAILURE, "Error reading input");
  }


  return 0;
}
