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

#ifndef SYNTH_RINGBUFFER_H_
#define SYNTH_RINGBUFFER_H_

#include <atomic>
#include <stdint.h>

/*
 * Single-producer / single-consumer byte ring.
 *
 * The write index is only touched by the producer thread (UI/FFI) and the
 * read index only by the audio thread. Both use atomics with acquire/release
 * ordering so committed bytes are visible before the index update.
 */
class RingBuffer {
 public:
  RingBuffer();

  // Returns number of bytes available for reading.
  int BytesAvailable();

  // Returns number of bytes that can be written without blocking.
  int WriteBytesAvailable();

  // Reads bytes. It is the caller's responsibility to make sure that
  // size <= a previous value of BytesAvailable().
  int Read(int size, uint8_t *bytes);

  // Admits a whole message only if the buffer has room for it; never
  // blocks. Returns true when the message was fully queued, false (with
  // the buffer untouched) otherwise.
  bool TryWrite(const uint8_t *bytes, int size);

  // Writes bytes into the buffer. If the buffer is full, the method will
  // block until space is available. Prefer TryWrite on the UI thread.
  void Write(const uint8_t *bytes, int size);
 private:
  static const unsigned int kBufSize = 65536;
  uint8_t buf_[kBufSize];
  std::atomic<unsigned int> rd_ix_;
  std::atomic<unsigned int> wr_ix_;
};

#endif  // SYNTH_RINGBUFFER_H_
