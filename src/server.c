#define _GNU_SOURCE

#include "octofs.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int octofs_server_listen(uint16_t port)
{
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) {
      return -1;
  }

  int opt = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  addr.sin_port = htons(port);

  if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
      close(fd);
      return -1;
  }

  if (listen(fd, 16) < 0) {
      close(fd);
      return -1;
  }

  return fd;
}

int octofs_server_accept(int listen_fd)
{
    return accept(listen_fd, NULL, NULL);
}

int octofs_recv_request(int sock_fd, struct octofs_req_hdr *hdr,
                        void *payload, size_t payload_buf_size)
{
  ssize_t n = recv(sock_fd, hdr, sizeof(*hdr), MSG_WAITALL);
  if (n != (ssize_t)sizeof(*hdr)) {
      return -1;
  }

  if (hdr->payload_len > payload_buf_size) {
      return -1;
  }

  if (hdr->payload_len > 0) {
      n = recv(sock_fd, payload, hdr->payload_len, MSG_WAITALL);
      if (n != (ssize_t)hdr->payload_len) {
          return -1;
      }
  }

  return 0;
}

int octofs_send_response(int sock_fd, const struct octofs_resp_hdr *hdr,
                         const void *payload, size_t payload_len)
{
  /*
   * MSG_NOSIGNAL keeps send() from raising SIGPIPE when the peer has
   * already closed the connection; otherwise one bad client would kill
   * the whole process (SIGPIPE's default action terminates it).  Loop
   * because a single send() may write fewer bytes than requested.
   */
  const char *buf = (const char *)hdr;
  size_t remaining = sizeof(*hdr);

  while (remaining > 0) {
      ssize_t n = send(sock_fd, buf, remaining, MSG_NOSIGNAL);
      if (n < 0) {
          if (errno == EINTR)
              continue;
          return -1;
      }
      if (n == 0)
          return -1;
      buf += n;
      remaining -= (size_t)n;
  }

  if (payload_len > 0) {
      buf = (const char *)payload;
      remaining = payload_len;

      while (remaining > 0) {
          ssize_t n = send(sock_fd, buf, remaining, MSG_NOSIGNAL);
          if (n < 0) {
              if (errno == EINTR)
                  continue;
              return -1;
          }
          if (n == 0)
              return -1;
          buf += n;
          remaining -= (size_t)n;
      }
  }

  return 0;
}

int octofs_dispatch(int img_fd, const struct octofs_req_hdr *req, const void *req_payload, struct octofs_resp_hdr *resp, void *resp_payload, size_t resp_payload_size)
{
  resp->req_id = req->req_id;
  resp->status = OCTOFS_OK;
  resp->payload_len = 0;

  switch (req->op) {
        case OCTOFS_CREATE: {
        if (!req_payload || req->payload_len < sizeof(struct octofs_create_req) ||
            resp_payload_size < sizeof(struct octofs_create_resp)) {
            resp->status = OCTOFS_EINVAL;
            break;
        }
        struct octofs_create_req c;
        memcpy(&c, req_payload, sizeof(c));
        if (c.name_len == 0 || c.name_len > MAX_FILENAME ||
            c.name_len != req->payload_len - sizeof(c)) {
            resp->status = OCTOFS_EINVAL;
            break;
        }
        struct octofs_create_resp result = {0};
        const char *name = (const char *)req_payload + sizeof(c);
        resp->status = octofs_create(img_fd, &c.dir, name, c.name_len, &result.fh);
        if (resp->status == OCTOFS_OK) {
            memcpy(resp_payload, &result, sizeof(result));
            resp->payload_len = sizeof(result);
        }
        break;
    }
    case OCTOFS_LOOKUP: {
        if (!req_payload || req->payload_len < sizeof(struct octofs_lookup_req) ||
            resp_payload_size < sizeof(fhandle_t)) {
            resp->status = OCTOFS_EINVAL;
            break;
        }
        struct octofs_lookup_req check;
        memcpy(&check, req_payload, sizeof(check));
        if (check.name_len == 0 || check.name_len > MAX_FILENAME ||
            check.name_len != req->payload_len - sizeof(check)) {
            resp->status = OCTOFS_EINVAL;
            break;
        }
        const struct octofs_lookup_req *l = req_payload;
      const char *name = (const char *)l + sizeof(*l);
      fhandle_t out = {0};

      if (req->payload_len < sizeof(*l) ||
          l->name_len > MAX_FILENAME ||
          sizeof(*l) + l->name_len != req->payload_len) {
          resp->status = OCTOFS_EINVAL;
          break;
      }

      resp->status = octofs_lookup(img_fd, &l->dir, name, l->name_len, &out);
      if (resp->status == OCTOFS_OK &&
          resp_payload_size >= sizeof(out)) {
          memcpy(resp_payload, &out, sizeof(out));
          resp->payload_len = sizeof(out);
      }
      break;
    }
    case OCTOFS_READ: {
        if (!req_payload || req->payload_len != sizeof(struct octofs_read_req)) {
            resp->status = OCTOFS_EINVAL;
            break;
        }
        struct octofs_read_req check;
        memcpy(&check, req_payload, sizeof(check));
        if (check.length > resp_payload_size) {
            resp->status = OCTOFS_EINVAL;
            break;
        }
        const struct octofs_read_req *r = req_payload;
        uint32_t bytes_read = 0;

        if (req->payload_len < sizeof(*r) || r->length > resp_payload_size) {
            resp->status = OCTOFS_EINVAL;
            break;
        }

        resp->status = octofs_read(img_fd, &r->fh, r->offset,
                                   resp_payload, r->length, &bytes_read);
        resp->payload_len = bytes_read;
        break;
    }
    case OCTOFS_WRITE: {
        if (!req_payload || req->payload_len < sizeof(struct octofs_write_req) ||
            resp_payload_size < sizeof(struct octofs_write_resp)) {
            resp->status = OCTOFS_EINVAL;
            break;
        }
        struct octofs_write_req check;
        memcpy(&check, req_payload, sizeof(check));
        if (check.length > OCTOFS_MAX_PAYLOAD - sizeof(check) ||
            check.length != req->payload_len - sizeof(check)) {
            resp->status = OCTOFS_EINVAL;
            break;
        }
        const struct octofs_write_req *w = req_payload;
        const void *data = (const char *)w + sizeof(*w);
        struct octofs_write_resp out = {0};

        if (req->payload_len < sizeof(*w) ||
            sizeof(*w) + w->length != req->payload_len) {
            resp->status = OCTOFS_EINVAL;
            break;
        }

        resp->status = octofs_write(img_fd, &w->fh, w->offset, data,
                                    w->length, &out.bytes_written);
        if (resp->status == OCTOFS_OK) {
            memcpy(resp_payload, &out, sizeof(out));
            resp->payload_len = sizeof(out);
        }
        break;
    }
    case OCTOFS_STAT: {
        if (!req_payload || req->payload_len != sizeof(struct octofs_stat_req) ||
            resp_payload_size < sizeof(struct octofs_stat_resp)) {
            resp->status = OCTOFS_EINVAL;
            break;
        }
        const struct octofs_stat_req *s = req_payload;
        struct octofs_stat_resp out = {0};

        if (req->payload_len < sizeof(*s)) {
            resp->status = OCTOFS_EINVAL;
            break;
        }

        resp->status = octofs_stat(img_fd, &s->fh, &out);
        if (resp->status == OCTOFS_OK) {
            memcpy(resp_payload, &out, sizeof(out));
            resp->payload_len = sizeof(out);
        }
        break;
    }
    default:
        resp->status = OCTOFS_EINVAL;
        break;
    }

    return 0;
}
