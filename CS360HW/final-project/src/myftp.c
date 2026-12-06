#include <stdint.h>
#include <stdlib.h>
#include <err.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <arpa/inet.h>
#include <limits.h>
#include <netdb.h>
#include <unistd.h>
#include <string.h>
#include <stdio.h>
#include <stddef.h>
#include <fcntl.h>
#include <poll.h>
#include <errno.h>
#include <assert.h>
#include "myftp.h"

#define MAX_ARGS 32

typedef enum _fs_err  { FS_OK = 0,  FS_EXIT, FS_FAIL, FS_FATAL } fs_err;
typedef enum _conn_err_src { CONN_OK = 0, CONN_GAI, CONN_ERRNO } conn_err_src;
typedef enum _copy_res { COPY_OK = 0, COPY_READ_ERR, COPY_WRITE_ERR } copy_res;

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
  char* curr_cmd;
  char cwd[PATH_MAX + 1];
} session;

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

int socket_write_all(int socket, char* str, size_t n) {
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
  return 0;
}

copy_res copy_fd(int src, int dest) {

  int buf_size = 256;
  char buf[buf_size];

  while(1) {
    int bytes_read = read(src, buf, buf_size);
    
    if(bytes_read == 0)
      break;
    
    if(bytes_read == -1)
      return COPY_READ_ERR;
    
    while(1) {
      int bytes_wrote = write(dest, buf, bytes_read);

      if(bytes_wrote <= 0)
        return COPY_WRITE_ERR;
      
      bytes_read -= bytes_wrote;

      if(bytes_read == 0)
        break;
    }
  }

  return COPY_OK;
}


/* ********************* SHELL HELPER FUNCTIONS ********************* */
[[noreturn]] void fshell_abort() {
  errx(EXIT_FAILURE, "ABORT");
}

fs_err fshell_send_server_cmd(const config* cfg, session* ssn, char cmd, char* arg) {
  int res;
  DEBUG(cfg->debug,"Writing to server: \"%c%s\\n", cmd, arg == NULL ? "" : arg);
  if((res = socket_write_all(ssn->control, &cmd, 1) == -1)) goto fail;
  if(arg && (res = socket_write_all(ssn->control, arg, strlen(arg)) == -1)) goto fail;
  if((res = socket_write_all(ssn->control, "\n", 1) == -1)) goto fail;

  return FS_OK;
fail:
  if(errno == ECONNRESET) {
    warnx("%s: sending command to server: socket closed unexpectedly", ssn->curr_cmd);
    return FS_EXIT;
  }

  warn("%s: sending command to server", ssn->curr_cmd);
  return FS_FAIL;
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

static fs_err fshell_get_resp(const config* cfg, session* ssn, resp* resp_out) {
  fs_err status = FS_FAIL;
  char* raw = socket_read_all(ssn->control, '\n');

  if(raw == NULL) {
    if(errno == ECONNRESET) {
      warn("%s: getting server response: socket closed unexpectedly", ssn->curr_cmd);
      return FS_FATAL;
    } else {
      warn("%s: getting server response", ssn->curr_cmd);
      return FS_FAIL;
    }
  }

  DEBUG(cfg->debug, "Read raw string: \"%s\"", raw);

  size_t resp_len = strlen(raw);
  if(resp_len < 1) {
    warnx("%s: getting server response: response empty", ssn->curr_cmd);
    status = FS_FAIL;
    goto fail;
  }

  char resp_type = raw[0];

  if(resp_type != 'A' && resp_type != 'E') {
    warnx("%s: getting server response: unknown response type '%c'", ssn->curr_cmd, resp_type);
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
      "Built response object: { .type = %c, .content_len = %lu, .contents = %s }", 
      resp_type,
      resp_len,
      raw
      );
  
  return FS_OK;

fail:
  free(raw);
  return status;
}

static fs_err fshell_create_data_line(const config* cfg, session* ssn, int* out_fd) { 
  fs_err status = FS_OK;
  resp response = { .contents = NULL };

  DEBUG(cfg->debug, "Data line: Requesting data line");
  if((status = fshell_send_server_cmd(cfg, ssn, 'D', NULL)) != FS_OK)
    return status;


  DEBUG(cfg->debug, "Data line: Fetching request response");
  if((status = fshell_get_resp(cfg, ssn, &response)) != FS_OK)
    return status;
  
  DEBUG(cfg->debug, "Data line: Attempting to connect to dataline at port %s", response.contents);
  int out;
  conn_err e;
  if((e = init_connection(cfg->address, response.contents, &out)).src != CONN_OK) {
    warnx("%s: connecting to dataline: %s", ssn->curr_cmd, conn_strerror(e));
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
    session* ssn, 
    int argc, 
    char** argv
    ) 
{ 
  (void) cfg;
  (void) ssn;
  (void) argc;
  (void) argv;

  cmd_obj cmds[] = { 
    { .cmd = "ls",   .args = (char *[]){"ls", "-l", NULL }},
    { .cmd = "more", .args = (char *[]){"-20", NULL }},
  };

  return fshell_exec_pipe(2, cmds, STDIN_FILENO, STDOUT_FILENO);
}

static fs_err fshell_rls(
    const config* cfg, 
    session* ssn, 
    int argc, 
    char** argv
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
    warnx("%s: (server side): %s", ssn->curr_cmd, response.contents);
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
    session* ssn, 
    int argc, 
    char** argv
    ) 
{
  (void) cfg;
  
  if(argc < 2) {
    warnx("%s: usage: cd <path>", ssn->curr_cmd);
    return FS_FAIL;
  }

  if(chdir(argv[1]) == -1) {
    warn("cd");
    return FS_FAIL;
  }

  char* res = getcwd(ssn->cwd, sizeof(ssn->cwd));
  if(res == NULL)
    warn("%s: cwd", ssn->curr_cmd);

  return FS_OK;
} 

static fs_err fshell_rcd(
    const config* cfg, 
    session* ssn, 
    int argc, 
    char** argv
) {
  fs_err status = FS_OK;
  resp response = { .contents = NULL };

  if(argc < 2) {
    warnx("%s: usage: rcd <path>", ssn->curr_cmd);
    return FS_FAIL;
  }

  if((status = fshell_send_server_cmd(cfg, ssn, 'C', argv[1])) != FS_OK)
    goto done;

  if((status = fshell_get_resp(cfg, ssn, &response)) != FS_OK)
    goto done;

  if(response.type == 'E') {
    warnx("%s (server side): %s",ssn->curr_cmd, response.contents);
    status = FS_FAIL;
    goto done;
  }

done:
  free(response.contents);
  return status;
}

static fs_err fshell_put(
    const config* cfg, 
    session* ssn, 
    int argc, 
    char** argv
) {
  fs_err status = FS_OK;
  resp response = { .contents = NULL };
  int dl = -1;
  int src = -1;

  if(argc < 2) {
    warnx("%s: usage: put <path>", ssn->curr_cmd);
    return FS_FAIL;
  }
  
  src = open(argv[1], O_RDONLY);
  if(src == -1) {
    warn("%s", ssn->curr_cmd);
    return FS_FAIL;
  }

  if((status = fshell_create_data_line(cfg, ssn, &dl)) != FS_OK)
    return status;
  
  if((status = fshell_send_server_cmd(cfg, ssn, 'P', argv[1])) != FS_OK)
    goto done;

  if((status = fshell_get_resp(cfg, ssn, &response)) != FS_OK)
    goto done;

  if(response.type == 'E') {
    warnx("%s (server side): %s", ssn->curr_cmd, response.contents);
    status = FS_FAIL;
    goto done;
  }
  
  copy_res res = copy_fd(src, dl);
  if(res != COPY_OK) {
    if(res == COPY_WRITE_ERR && errno == EPIPE) 
      warnx("%s: socket closed unexpectedly", ssn->curr_cmd);
    else
      warn("%s", ssn->curr_cmd);
    status = FS_FAIL;
  }

done:
  free(response.contents);
  close(dl);
  close(src);
  return status;
} 

static fs_err fshell_get(
    const config* cfg, 
    session* ssn, 
    int argc, 
    char** argv
) {
  fs_err status = FS_OK;
  resp response = { .contents = NULL };
  int dl = -1;
  int dest = -1;

  if(argc < 2) {
    warnx("%s: usage: put <path>", ssn->curr_cmd);
    return FS_FAIL;
  }
  

  if((status = fshell_create_data_line(cfg, ssn, &dl)) != FS_OK)
    return status;
  
  if((status = fshell_send_server_cmd(cfg, ssn, 'G', argv[1])) != FS_OK)
    goto done;

  if((status = fshell_get_resp(cfg, ssn, &response)) != FS_OK)
    goto done;

  if(response.type == 'E') {
    warnx("%s (server side): %s",ssn->curr_cmd, response.contents);
    status = FS_FAIL;
    goto done;
  }
  
  dest = open(argv[1], O_CREAT | O_EXCL | O_WRONLY, 0644);
  if(dest == -1) {
    warn("%s", ssn->curr_cmd);
    goto done;
  }

  copy_res res = copy_fd(dl, dest);
  if(res != COPY_OK) {
    if(res == COPY_WRITE_ERR && errno == EPIPE) 
      warnx("%s: socket closed unexpectedly", ssn->curr_cmd);
    else
      warn("%s", ssn->curr_cmd);
    status = FS_FAIL;
  }

done:
  free(response.contents);
  close(dl);
  close(dest);
  return status;
} 

static fs_err fshell_exit(
    const config* cfg, 
    session* ssn, 
    int argc, 
    char** argv
) {
  (void) argc;
  (void) argv;

  resp response = { .contents = NULL };

  if(fshell_send_server_cmd(cfg, ssn, 'Q', NULL) != FS_OK)
    goto done;

  if(fshell_get_resp(cfg, ssn, &response) != FS_OK)
    goto done;

  if(response.type == 'E') {
    warnx("%s (server side): %s", ssn->curr_cmd, response.contents);
    goto done;
  }

done:
  free(response.contents);
  return FS_EXIT;
}

static fs_err fshell_execute(const config* cfg, session* ssn, char* line) {
  char* argv[MAX_ARGS];
  int argc = 0;
  for(char* token = strtok(line, " \n"); token != NULL; token = strtok(NULL, "\n")) {
    DEBUG(cfg->i_debug, "Token: %s", token);
    if(argc >= MAX_ARGS) {
      warnx("error parsing command: too many arguments (max = %d)", MAX_ARGS);
      return FS_FAIL;
    }
    argv[argc++] = token;
  }

  if(argc == 0)
    return FS_OK;
  // Case where there is no command
  
  ssn->curr_cmd = argv[0];

  if(strcmp(argv[0], "ls") == 0)        return fshell_ls(cfg, ssn, argc, argv);
  else if(strcmp(argv[0], "rls") == 0)  return fshell_rls(cfg, ssn, argc, argv);
  else if(strcmp(argv[0], "cd") == 0)   return fshell_cd(cfg, ssn, argc, argv);
  else if(strcmp(argv[0], "rcd") == 0)  return fshell_rcd(cfg, ssn, argc, argv);
  else if(strcmp(argv[0], "put") == 0)  return fshell_put(cfg, ssn, argc, argv);
  else if(strcmp(argv[0], "get") == 0)  return fshell_get(cfg, ssn, argc, argv);
  else if(strcmp(argv[0], "exit") == 0) return fshell_exit(cfg, ssn, argc, argv);
  
  ssn->curr_cmd = "?!";
  warnx("Unknown Command: %s", argv[0]);
  return FS_FAIL;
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
  config cfg = (config) {
    .address = argv[1],
    .port    = STRINGIFY(PORT_NUMBER),
    .debug   = 0,
    .i_debug = 0
  };

  session ssn = (session) { .control = -1 };
  if(getcwd(ssn.cwd, sizeof(ssn.cwd)) == NULL) {
    warn("getcwd");
    ssn.cwd[0] = '?';
  }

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
        errx(EXIT_FAILURE, "usage: %s <hostname/ip> [-i] [-d] [-p port]", argv[0]);
    }
  }

  if(argc - optind == 0)
    errx(EXIT_FAILURE, "usage: %s <hostname/ip> [-i] [-d] [-p port]", argv[0]);
  
  if(signal(SIGPIPE, SIG_IGN) == SIG_ERR) {
    errx(EXIT_FAILURE, "signal");
  }
  conn_err conn_res;
  if((conn_res = init_connection(cfg.address, cfg.port, &ssn.control)).src != CONN_OK) {
    warnx("Error connecting to server: %s", conn_strerror(conn_res));
    fshell_abort();
  }

  char* suffix = "FSHELL>";
  char prompt[PATH_MAX + strlen(suffix) + 1];
  snprintf(prompt, sizeof(prompt), "%s\n%s", ssn.cwd, suffix);

  int n;
  char* line;
  fs_err res;
  while((n = input(prompt, &line)) != 0) {
    res = fshell_execute(&cfg, &ssn, line);
    snprintf(prompt, sizeof(prompt), "%s\n%s", ssn.cwd, suffix);
    putchar('\n');

    free(line);
    if(res == FS_FATAL)
      fshell_abort();
    if(res == FS_EXIT)
      break;
  }
  
  if(n == -1) {
    err(EXIT_FAILURE, "Error reading input");
  }


  return 0;
}
