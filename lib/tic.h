// ********************************************
// Teleinfo (TIC) frame reader, Linky "standard" mode (9600 bauds, 7E1)
//
// Frame  : STX (0x02) <group> <group> ... ETX (0x03)
// Group  : LF (0x0A) label TAB [timestamp TAB] value TAB checksum CR (0x0D)
// Checksum : sum of all chars from the label to the last TAB included,
//            truncated to 6 bits, + 0x20
//
// Plain C, no Arduino dependency : this file can be compiled and tested on a PC.
// ********************************************
#ifndef BICOQUE_TIC_H
#define BICOQUE_TIC_H

#include <string.h>

#define TIC_FRAME_MAX 2048   // max size of a frame, without STX / ETX
#define TIC_LABEL_MAX 16
#define TIC_VALUE_MAX 128

#define TIC_STX 0x02
#define TIC_ETX 0x03
#define TIC_LF  0x0A
#define TIC_CR  0x0D
#define TIC_TAB 0x09

struct TicReceiver
{
  char buf[TIC_FRAME_MAX + 1];
  int  len;
  bool inFrame;
};

typedef void (*TicStoreFn)(const char *label, const char *value);

// Give one received char to the receiver.
// Return 1 : a complete frame is available in buf / len (without STX / ETX)
//        0 : nothing to do yet
//       -1 : frame dropped (too long, or a new frame started before the end of the previous one)
static int ticFeed(TicReceiver *rx, char c)
{
  if (c == TIC_STX)
  {
    int fnret   = (rx->inFrame && rx->len > 0) ? -1 : 0;
    rx->len     = 0;
    rx->inFrame = true;
    return fnret;
  }

  if (!rx->inFrame) { return 0; }

  if (c == TIC_ETX)
  {
    rx->inFrame      = false;
    rx->buf[rx->len] = 0;
    return 1;
  }

  if (rx->len >= TIC_FRAME_MAX)
  {
    rx->inFrame = false;
    rx->len     = 0;
    return -1;
  }

  rx->buf[rx->len++] = c;
  return 0;
}

// group : chars between LF and CR, both excluded
static bool ticGroupValid(const char *group, int len)
{
  // shortest group : 1 char label, TAB, TAB, checksum
  if (len < 4) { return false; }
  if (group[len - 2] != TIC_TAB) { return false; }

  unsigned int sum = 0;
  for (int i = 0; i < len - 1; i++)
  {
    sum += (unsigned char) group[i];
  }

  return (char)((sum & 0x3F) + 0x20) == group[len - 1];
}

// Return the number of groups if the frame is only made of complete groups with a good
// checksum, 0 otherwise. Nothing is allowed between two groups : a frame with lost or
// damaged chars (uart overflow) is rejected.
static int ticFrameValid(const char *frame, int len)
{
  int groups = 0;
  int i      = 0;

  while (i < len)
  {
    if (frame[i] != TIC_LF) { return 0; }

    int start = i + 1;
    int stop  = start;
    while (stop < len && frame[stop] != TIC_CR) { stop++; }

    // no CR : group is not complete
    if (stop >= len) { return 0; }
    if (!ticGroupValid(frame + start, stop - start)) { return 0; }

    groups++;
    i = stop + 1;
  }

  return groups;
}

// Call store(label, value) for each group of a frame already checked with ticFrameValid().
// value is everything between the first and the last TAB : for a group with a timestamp,
// it is "timestamp TAB value".
static void ticFrameDecode(const char *frame, int len, TicStoreFn store)
{
  char label[TIC_LABEL_MAX + 1];
  char value[TIC_VALUE_MAX + 1];
  int  i = 0;

  while (i < len)
  {
    if (frame[i] != TIC_LF) { i++; continue; }

    int start = i + 1;
    int stop  = start;
    while (stop < len && frame[stop] != TIC_CR) { stop++; }
    if (stop >= len) { return; }

    int firstTab = start;
    while (firstTab < stop && frame[firstTab] != TIC_TAB) { firstTab++; }
    int lastTab = stop - 2;

    if (firstTab < lastTab)
    {
      int labelLen = firstTab - start;
      int valueLen = lastTab - firstTab - 1;
      if (labelLen > TIC_LABEL_MAX) { labelLen = TIC_LABEL_MAX; }
      if (valueLen > TIC_VALUE_MAX) { valueLen = TIC_VALUE_MAX; }

      memcpy(label, frame + start, labelLen);
      label[labelLen] = 0;
      memcpy(value, frame + firstTab + 1, valueLen);
      value[valueLen] = 0;

      store(label, value);
    }

    i = stop + 1;
  }
}

#endif
