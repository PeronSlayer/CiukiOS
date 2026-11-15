/* SPDX-License-Identifier: MIT -- synthetic MS-CFB/MS-OLEPS documents. */
#ifndef CIUKI_TEST_OFFICE_FIXTURES_H
#define CIUKI_TEST_OFFICE_FIXTURES_H
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
static void office_put16(unsigned char *p, unsigned v) {
  p[0] = (unsigned char)v;
  p[1] = (unsigned char)(v >> 8);
}
static void office_put32(unsigned char *p, uint32_t v) {
  office_put16(p, v);
  office_put16(p + 2, v >> 16);
}
static unsigned char *office_fixture(int mini, size_t *bytes) {
  *bytes = (mini ? 5u : 11u) * 512;
  unsigned char *data = calloc(1, *bytes);
  assert(data);
  const unsigned char magic[] = {0xd0, 0xcf, 0x11, 0xe0,
                                 0xa1, 0xb1, 0x1a, 0xe1};
  memcpy(data, magic, 8);
  office_put16(data + 26, 3);
  office_put16(data + 28, 0xfffe);
  office_put16(data + 30, 9);
  office_put16(data + 32, 6);
  office_put32(data + 44, 1);
  office_put32(data + 48, 1);
  office_put32(data + 56, 4096);
  office_put32(data + 60, mini ? 2 : 0xfffffffe);
  office_put32(data + 64, mini ? 1 : 0);
  office_put32(data + 68, 0xfffffffe);
  for (unsigned i = 0; i < 109; i++)
    office_put32(data + 76 + i * 4, i ? UINT32_MAX : 0);
  unsigned char *fat = data + 512;
  memset(fat, 255, 512);
  office_put32(fat, 0xfffffffd);
  office_put32(fat + 4, 0xfffffffe);
  if (mini) {
    office_put32(fat + 8, 0xfffffffe);
    office_put32(fat + 12, 0xfffffffe);
  } else
    for (unsigned i = 2; i < 10; i++)
      office_put32(fat + 4 * i, i == 9 ? 0xfffffffe : i + 1);
  unsigned char *root = data + 1024, *entry = root + 128;
  root[66] = 5;
  office_put32(root + 68, UINT32_MAX);
  office_put32(root + 72, UINT32_MAX);
  office_put32(root + 76, 1);
  office_put32(root + 116, mini ? 3 : 0xfffffffe);
  office_put32(root + 120, mini ? 128 : 0);
  const char name[] = "\005SummaryInformation";
  for (unsigned i = 0; i < sizeof(name); i++)
    office_put16(entry + 2 * i, (unsigned char)name[i]);
  office_put16(entry + 64, sizeof(name) * 2);
  entry[66] = 2;
  office_put32(entry + 68, UINT32_MAX);
  office_put32(entry + 72, UINT32_MAX);
  office_put32(entry + 76, UINT32_MAX);
  office_put32(entry + 116, mini ? 0 : 2);
  office_put32(entry + 120, mini ? 128 : 4096);
  unsigned char *stream = data + (mini ? 2048 : 1536);
  office_put16(stream, 0xfffe);
  office_put32(stream + 24, 1);
  const unsigned char format[] = {0xe0, 0x85, 0x9f, 0xf2, 0xf9, 0x4f,
                                  0x68, 0x10, 0xab, 0x91, 8,    0,
                                  0x2b, 0x27, 0xb3, 0xd9};
  memcpy(stream + 28, format, 16);
  office_put32(stream + 44, 48);
  unsigned char *p = stream + 48;
  office_put32(p, 80);
  office_put32(p + 4, 3);
  office_put32(p + 8, 1);
  office_put32(p + 12, 32);
  office_put32(p + 16, 3);
  office_put32(p + 20, 40);
  office_put32(p + 24, 4);
  office_put32(p + 28, 60);
  office_put32(p + 32, 2);
  office_put16(p + 36, 1252);
  office_put32(p + 40, 30);
  office_put32(p + 44, 9);
  memcpy(p + 48, "Retro OS", 9);
  office_put32(p + 60, 30);
  office_put32(p + 64, 5);
  memcpy(p + 68, "T\xe9st", 5);
  if (mini) {
    unsigned char *mf = data + 1536;
    memset(mf, 255, 512);
    office_put32(mf, 1);
    office_put32(mf + 4, 0xfffffffe);
  }
  return data;
}
#endif
