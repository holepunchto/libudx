#include <assert.h>
#include <stdlib.h>

#include "../include/udx.h"

// a packet that got lost before udx_stream_change_remote() has to be sent again to both remotes

uv_loop_t loop;
udx_t udx;
udx_socket_t sender;
udx_socket_t previous;
udx_socket_t next;
struct sockaddr_in next_addr;
udx_stream_t stream;

char data[1000];
int to_previous = 0;
int to_next = 0;

static void
on_stream_close (udx_stream_t *stream, int status) {
  (void) stream;
  assert(status == 0);
  udx_socket_close(&sender);
  udx_socket_close(&previous);
  udx_socket_close(&next);
}

// never acks anything
static void
on_recv (udx_socket_t *socket, ssize_t read_len, const uv_buf_t *buf, const struct sockaddr *from) {
  (void) from;
  uint8_t *header = (uint8_t *) buf->base;
  if (!(header[2] & UDX_HEADER_DATA)) return;

  uint8_t padding = header[3];
  assert(header[4] == (socket == &previous ? 2 : 3));
  assert(read_len == (ssize_t) (UDX_HEADER_SIZE + padding + sizeof(data)));

  if (socket == &next) {
    to_next++;
  } else if (++to_previous == 1) {
    assert(padding > 0); // an mtu probe, and so is the first resend to this remote
    int e = udx_stream_change_remote(&stream, &sender, 3, (struct sockaddr *) &next_addr, NULL);
    assert(e == 0);
  }

  if (to_previous >= 3 && to_next >= 2) udx_stream_destroy(&stream);
}

static void
socket_open (udx_socket_t *socket, int port, struct sockaddr_in *addr) {
  int e = udx_socket_init(&udx, socket, NULL);
  assert(e == 0);
  uv_ip4_addr("127.0.0.1", port, addr);
  e = udx_socket_bind(socket, (struct sockaddr *) addr, 0);
  assert(e == 0);
  e = udx_socket_recv_start(socket, on_recv);
  assert(e == 0);
}

int
main () {
  struct sockaddr_in sender_addr;
  struct sockaddr_in previous_addr;

  int e = uv_loop_init(&loop);
  assert(e == 0);
  e = udx_init(&loop, &udx, NULL);
  assert(e == 0);

  socket_open(&sender, 18131, &sender_addr);
  socket_open(&previous, 18132, &previous_addr);
  socket_open(&next, 18133, &next_addr);

  e = udx_stream_init(&udx, &stream, 1, on_stream_close, NULL);
  assert(e == 0);
  e = udx_stream_connect(&stream, &sender, 2, (struct sockaddr *) &previous_addr);
  assert(e == 0);

  stream.rto = 20;

  // as after the first ack
  stream.tlp_permitted = true;
  stream.mtu_probe_wanted = true;

  udx_stream_write_t *req = malloc(udx_stream_write_sizeof(1));
  uv_buf_t buf = uv_buf_init(data, sizeof(data));
  e = udx_stream_write(req, &stream, &buf, 1, NULL);
  assert(e != 0);

  e = uv_run(&loop, UV_RUN_DEFAULT);
  assert(e == 0);
  e = uv_loop_close(&loop);
  assert(e == 0);

  free(req);
  return 0;
}
