#include <assert.h>
#include <stdbool.h>
#include <string.h>

// leave more gaps than an ack has room for. each ack must still report the packets that
// arrived last, or the remote sends them again

#include "../include/udx.h"
#include "../src/endian.h"
#include "../src/internal.h"

#define NGAPS (UDX_MAX_SACKS * 2)
#define NSEQS (NGAPS * 2 + 1)
#define START (UINT32_MAX - NGAPS) // the sequence numbers wrap halfway

uv_loop_t loop;
udx_t udx;

udx_socket_t sock;
udx_stream_t stream;

struct sockaddr_in addr;

uint32_t seqs[NSEQS]; // in the order they are sent
int nsent;

static void
send_next () {
  struct {
    uint8_t magic, version, type, data_offset;
    uint32_t remote_id, rwnd, seq, ack;
    uint8_t data;
  } pkt = {UDX_MAGIC_BYTE, UDX_VERSION, UDX_HEADER_DATA, 0, udx__swap_uint32_if_be(1), 0, udx__swap_uint32_if_be(START + seqs[nsent++]), 0, 0};

  uv_buf_t buf = uv_buf_init((char *) &pkt, UDX_HEADER_SIZE + 1);
  int e = uv_udp_try_send(&sock.uv_udp, &buf, 1, (struct sockaddr *) &addr);
  assert(e == UDX_HEADER_SIZE + 1);
}

void
on_recv (udx_socket_t *socket, ssize_t read_len, const uv_buf_t *buf, const struct sockaddr *from) {
  uint32_t *ack = (uint32_t *) buf->base + 4; // followed by the start and end of each range
  int nsacks = (read_len - UDX_HEADER_SIZE) / 8;

  bool reported[NSEQS] = {false};
  uint32_t end = udx__swap_uint32_if_be(*ack++) - START;
  memset(reported, true, end);

  for (int i = 0; i < nsacks; i++) {
    uint32_t start = udx__swap_uint32_if_be(*ack++) - START;
    assert(end < start); // in sequence order
    end = udx__swap_uint32_if_be(*ack++) - START;
    memset(reported + start, true, end - start);
  }

  for (int i = nsent - 1; i >= 0 && i >= nsent - UDX_MAX_SACKS; i--) {
    assert(reported[seqs[i]]);
  }

  if (nsent < NSEQS) {
    send_next();
  } else {
    uv_stop(&loop);
  }
}

int
main () {
  int e;

  int n = 0;
  for (int i = 0; i < NGAPS; i++) {
    seqs[n++] = (i * 37 % NGAPS) * 2 + 1; // every other packet, in mixed order
  }
  seqs[n++] = 1; // a duplicate
  for (int i = 1; i <= NGAPS; i++) {
    seqs[n++] = (i * 37 % NGAPS) * 2; // the gaps, the first one last
  }

  uv_loop_init(&loop);

  e = udx_init(&loop, &udx, NULL);
  assert(e == 0);

  e = udx_socket_init(&udx, &sock, NULL);
  assert(e == 0);

  uv_ip4_addr("127.0.0.1", 18191, &addr);
  e = udx_socket_bind(&sock, (struct sockaddr *) &addr, 0);
  assert(e == 0);

  e = udx_socket_recv_start(&sock, on_recv); // no stream has id 2, so the acks land here
  assert(e == 0);

  e = udx_stream_init(&udx, &stream, 1, NULL, NULL);
  assert(e == 0);

  e = udx_stream_set_ack(&stream, START);
  assert(e == 0);

  e = udx_stream_connect(&stream, &sock, 2, (struct sockaddr *) &addr);
  assert(e == 0);

  send_next();
  uv_run(&loop, UV_RUN_DEFAULT);

  return 0;
}
