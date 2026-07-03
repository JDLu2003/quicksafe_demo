#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

enum {
  BUFFER_SIZE = 256,
  MAX_PAYLOAD = 512,
  LOG_BUF_SIZE = 128,
};

struct Request {
  char buffer[BUFFER_SIZE];
  void (*process)(char *);
};

static void handle_request(char *data) {
  printf("[server] processing: %.32s\n", data);
  fflush(stdout);
}

static void log_message(const char *data, size_t len) {
  char local_buf[LOG_BUF_SIZE]; /* QS_TARGET_STACK_BUFFER */
  memcpy(local_buf, data, len);
  printf("[server] message: %.32s\n", local_buf);
  fflush(stdout);
}

static int write_server_info(const char *run_dir, const char *host,
                             unsigned short port) {
  char path[512];
  snprintf(path, sizeof(path), "%s/server.info", run_dir);
  FILE *out = fopen(path, "w");
  if (!out) {
    perror("fopen server.info");
    return -1;
  }
  fprintf(out, "HOST=%s\n", host);
  fprintf(out, "PORT=%hu\n", port);
  fprintf(out, "PID=%d\n", getpid());
  fclose(out);
  return 0;
}

static int create_listen_socket(const char *host, unsigned short requested_port,
                                unsigned short *actual_port) {
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) {
    perror("socket");
    return -1;
  }

  int one = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(requested_port);
  if (inet_pton(AF_INET, host, &addr.sin_addr) != 1) {
    fprintf(stderr, "[server] invalid host: %s\n", host);
    close(fd);
    return -1;
  }

  if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
    perror("bind");
    close(fd);
    return -1;
  }

  if (listen(fd, 1) != 0) {
    perror("listen");
    close(fd);
    return -1;
  }

  socklen_t len = sizeof(addr);
  if (getsockname(fd, (struct sockaddr *)&addr, &len) != 0) {
    perror("getsockname");
    close(fd);
    return -1;
  }
  *actual_port = ntohs(addr.sin_port);
  return fd;
}

int main(int argc, char **argv) {
  if (argc != 4) {
    fprintf(stderr, "usage: %s <host> <port> <run-dir>\n", argv[0]);
    return 2;
  }

  signal(SIGPIPE, SIG_IGN);

  const char *host = argv[1];
  unsigned long requested = strtoul(argv[2], NULL, 10);
  const char *run_dir = argv[3];
  mkdir(run_dir, 0700);

  unsigned short port = 0;
  int listen_fd = create_listen_socket(host, (unsigned short)requested, &port);
  if (listen_fd < 0) {
    return 1;
  }

  if (write_server_info(run_dir, host, port) != 0) {
    close(listen_fd);
    return 1;
  }

  printf("[server] listening on %s:%hu pid=%d\n", host, port, getpid());
  fflush(stdout);

  int client_fd = accept(listen_fd, NULL, NULL);
  if (client_fd < 0) {
    perror("accept");
    close(listen_fd);
    return 1;
  }

  struct Request *req = malloc(sizeof(*req)); /* QS_TARGET_HEAP_ALLOC */
  if (!req) {
    fprintf(stderr, "[server] malloc failed\n");
    close(client_fd);
    close(listen_fd);
    return 1;
  }
  req->process = handle_request;

  char payload[MAX_PAYLOAD];
  ssize_t got = recv(client_fd, payload, sizeof(payload), 0);
  if (got < 0) {
    perror("recv");
    free(req);
    close(client_fd);
    close(listen_fd);
    return 1;
  }

  if (got >= 6 && memcmp(payload, "STACK:", 6) == 0) {
    log_message(payload + 6, (size_t)got - 6);
  } else {
    memcpy(req->buffer, payload, (size_t)got);
    req->process(req->buffer);
  }

  free(req);
  close(client_fd);
  close(listen_fd);
  return 0;
}
