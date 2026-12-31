#ifndef CALL_WS_H
#define CALL_WS_H
#include <stdint.h>
#include <stddef.h>

/* 0 = page, 1 = WebSocket, 2 = same-camera login POST (MIC_VIEWER only). */
int call_upgrade(char *buf, const char *host, char accept[29]);
int call_decode(uint8_t *input, unsigned available, uint8_t **body, unsigned *length, unsigned *opcode);
unsigned call_encode(uint8_t *out, unsigned opcode, const uint8_t *msg, unsigned n);
#endif
