#include <assert.h>
#include <stdlib.h>

#include "../include/udx.h"

// a packet that got lost before udx_stream_change_remote() has to be sent again to both remotes

enum { SENDER, PREVIOUS, NEXT }; // also the stream ids

uv_loop_t loop;
udx_t udx;
udx_socket_t sockets[3];
struct sockaddr_in addrs[3];
udx_stream_t stream;

char data[1000];
int received[3];

static void
on_stream_close (udx_stream_t *stream, int status) {
  (void) stream;
  assert(status == 0);
  for (int i = 0; i < 3; i++) udx_socket_close(&sockets[i]);
}

// never acks anything
static void
on_recv (udx_socket_t *socket, ssize_t read_len, const uv_buf_t *buf, const struct sockaddr *from) {
  (void) from;
  uint8_t *header = (uint8_t *) buf->base;
  if (!(header[2] & UDX_HEADER_DATA)) return;

  int id = socket - sockets;
  uint8_t padding = header[3];
  assert(header[4] == id);
  assert(read_len == (ssize_t) (UDX_HEADER_SIZE + padding + sizeof(data)));

  if (++received[id] == 1 && id == PREVIOUS) {
    assert(padding > 0); // an mtu probe, and so is the first resend to this remote
    int e = udx_stream_change_remote(&stream, &sockets[SENDER], NEXT, (struct sockaddr *) &addrs[NEXT], NULL);
    assert(e == 0);
  }

  if (received[PREVIOUS] >= 3 && received[NEXT] >= 2) udx_stream_destroy(&stream);
}

int
main () {
  int e = uv_loop_init(&loop);
  assert(e == 0);
  e = udx_init(&loop, &udx, NULL);
  assert(e == 0);

  for (int i = 0; i < 3; i++) {
    e = udx_socket_init(&udx, &sockets[i], NULL);
    assert(e == 0);
    uv_ip4_addr("127.0.0.1", 18131 + i, &addrs[i]);
    e = udx_socket_bind(&sockets[i], (struct sockaddr *) &addrs[i], 0);
    assert(e == 0);
    e = udx_socket_recv_start(&sockets[i], on_recv);
    assert(e == 0);
  }

  e = udx_stream_init(&udx, &stream, SENDER, on_stream_close, NULL);
  assert(e == 0);
  e = udx_stream_connect(&stream, &sockets[SENDER], PREVIOUS, (struct sockaddr *) &addrs[PREVIOUS]);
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
