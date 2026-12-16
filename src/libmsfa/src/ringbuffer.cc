/*
 * Copyright 2012 Google Inc.
 * 
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 * 
 *      http://www.apache.org/licenses/LICENSE-2.0
 * 
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <time.h>
#include <string.h>

#include "synth.h"
#include "ringbuffer.h"

RingBuffer::RingBuffer() {
  rd_ix_.store(0, std::memory_order_relaxed);
  wr_ix_.store(0, std::memory_order_relaxed);
}

int RingBuffer::BytesAvailable() {
  // Producer side: our writes must be visible before the audio thread sees
  // the updated write index.
  unsigned int wr_ix = wr_ix_.load(std::memory_order_release);
  unsigned int rd_ix = rd_ix_.load(std::memory_order_acquire);
  return (wr_ix - rd_ix) & (kBufSize - 1);
}

int RingBuffer::WriteBytesAvailable() {
  unsigned int wr_ix = wr_ix_.load(std::memory_order_acquire);
  unsigned int rd_ix = rd_ix_.load(std::memory_order_relaxed);
  return (rd_ix - wr_ix - 1) & (kBufSize - 1);
}

int RingBuffer::Read(int size, uint8_t *bytes) {
  // Consumer side (audio thread).
  unsigned int rd_ix = rd_ix_.load(std::memory_order_relaxed);
  unsigned int wr_ix = wr_ix_.load(std::memory_order_acquire);
  unsigned int available = (wr_ix - rd_ix) & (kBufSize - 1);
  if ((unsigned int)size > available) {
    size = available;  // defensive; callers normally pre-check
  }
  unsigned int fragment_size = min((unsigned int)size, kBufSize - rd_ix);
  memcpy(bytes, buf_ + rd_ix, fragment_size);
  if ((unsigned int)size > fragment_size) {
    memcpy(bytes + fragment_size, buf_, size - fragment_size);
  }
  rd_ix_.store((rd_ix + size) & (kBufSize - 1), std::memory_order_release);
  return size;
}

bool RingBuffer::TryWrite(const uint8_t *bytes, int size) {
  if (size <= 0 || size > (int)kBufSize - 1) {
    return false;
  }
  unsigned int wr_ix = wr_ix_.load(std::memory_order_relaxed);
  unsigned int rd_ix = rd_ix_.load(std::memory_order_acquire);
  unsigned int space_available = (rd_ix - wr_ix - 1) & (kBufSize - 1);
  if ((unsigned int)size > space_available) {
    return false;
  }
  unsigned int fragment_size = min((unsigned int)size, kBufSize - wr_ix);
  memcpy(buf_ + wr_ix, bytes, fragment_size);
  if ((unsigned int)size > fragment_size) {
    memcpy(buf_, bytes + fragment_size, size - fragment_size);
  }
  wr_ix_.store((wr_ix + size) & (kBufSize - 1), std::memory_order_release);
  return true;
}

void RingBuffer::Write(const uint8_t *bytes, int size) {
  unsigned int remaining = (unsigned int)size;
  while (remaining > 0) {
    if (TryWrite(bytes + (size - remaining), remaining)) {
      remaining = 0;
    } else {
      // Never sleep on the UI thread in the new engine path; this legacy
      // entry point yields briefly and retries.
      struct timespec sleepTime;
      sleepTime.tv_sec = 0;
      sleepTime.tv_nsec = 1000000;
      nanosleep(&sleepTime, NULL);
    }
  }
}