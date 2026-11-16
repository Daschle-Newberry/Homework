#include <error.h>
#include <err.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>
#include <linux/prctl.h>
#include <sys/prctl.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netdb.h>

#define PORT_NUMBER 49999
#define DATE_BYTES 18
static inline void err_usage() {
  errx(1, "Error: usage <client/server> <address/...>");
}

static inline void run_client(const char* address) {
  int socketfd;

  struct addrinfo hints, *actual;
  memset(&hints, 0, sizeof(hints));
  
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_family = AF_INET;
  
  char port_str[6];
  snprintf(port_str, 6, "%d", PORT_NUMBER);

  int error = getaddrinfo(address, port_str, &hints, &actual);
    
  if(error != 0) {
    errno = error;
    err(1, "Error");
  }

  if((socketfd = socket(actual->ai_family, actual->ai_socktype, 0)) == -1)
    err(1, "Error");

  if(connect(socketfd, actual->ai_addr, actual->ai_addrlen))
    err(1, "Error");

  
  char c; 
  read(socketfd, &c, 1);


  freeaddrinfo(actual);

}

static void gethostnm(struct sockaddr_in host, size_t len, char name[len]) {
  int host_entry;
  
  host_entry = getnameinfo(
      (struct sockaddr*) &host, 
      sizeof(host), 
      name,
      len,
      NULL,
      0,
      NI_NUMERICHOST
      );
  
  if(host_entry != 0) {
    warnx("Error: %s", gai_strerror(host_entry));
  };
}

static inline void handle_client(int fd, struct sockaddr_in client) {
  
  time_t seconds = time(NULL);
  
  if(seconds == -1)
    err(1, "Error");

  char* fmtime = ctime(&seconds);

  if(fmtime == NULL)
    err(1, "Error");


  printf("%s\n", fmtime);
  int left = 0;

  while(left > 0) {
    int diff = write(fd, fmtime, left);

    if(diff == -1) {
      
    }
  }


  exit(0);
}

static inline void handle_connection(int fd, struct sockaddr_in client) {
  pid_t pid;
  if((pid = fork()) == -1) {
    warn("Error");
    return;
  }

  if(pid != 0)
    return;
  
  // Forward kill signal to child process
  if(prctl(PR_SET_PDEATHSIG, SIGKILL) == -1) {
    err(1, "Error");
  }

  handle_client(fd, client);
}

static inline void run_server() {
  int listenfd;
  if((listenfd = socket(AF_INET, SOCK_STREAM, 0)) == -1)
    err(1, "Error");
  
  if(setsockopt(listenfd,SOL_SOCKET, SO_REUSEADDR, &(int){1}, sizeof(int)))
    err(1, "Error");

  struct sockaddr_in serv_addr;

  memset(&serv_addr, 0, sizeof(serv_addr));
  serv_addr.sin_family = AF_INET;
  serv_addr.sin_port = htons(PORT_NUMBER);
  serv_addr.sin_addr.s_addr = htonl(INADDR_ANY);

  if(bind(listenfd, (struct sockaddr*) &serv_addr, sizeof(serv_addr)) < 0)
    err(1, "Error");

  if(listen(listenfd, 1) == -1)
    err(1, "Error");

  int client_count = 0; 
  while(1) {
    int connectfd;
    struct sockaddr_in client_addr;
    socklen_t length = sizeof(client_addr);

    connectfd = accept(listenfd, (struct sockaddr* ) &client_addr, &length);

    if(connectfd == -1) {
      warn("Error");
      continue;
    }

    client_count++;
    
    char hostname[NI_MAXHOST];
    gethostnm(client_addr, NI_MAXHOST, hostname);
    printf("%s %d\n", hostname, client_count);

    handle_connection(connectfd, client_addr);
  }
    
}

int main(int argc, char const *argv[]){
  if(argc < 2)
    err_usage();
  
  if(strcmp(argv[1], "client") == 0 && argc >= 3)
    run_client(argv[2]);
  else if(strcmp(argv[1], "server") == 0)
    run_server();
  else
    err_usage();
  
  return 0;
}
