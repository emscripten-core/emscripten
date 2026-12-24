// Copyright 2014 The Emscripten Authors.  All rights reserved.
// Emscripten is available under two separate licenses, the MIT license and the
// University of Illinois/NCSA Open Source License.  Both these licenses can be
// found in the LICENSE file.

#include <stdlib.h>
#include <stdbool.h>
#include <stdio.h>
#include <assert.h>
#include <emscripten.h>

double prevTime = -1.0;
int frame = 0;

// Counts the animation frames that the browser produces, independent of the main
// loop. Browsers do not pace requestAnimationFrame() evenly, e.g. Firefox may run
// two animation frames back to back, so while the main loop is driven by
// requestAnimationFrame(), measure it in animation frames rather than in time.
int browserFrame = 0;
int prevBrowserFrame = 0;

void count_browser_frame(void* arg) {
  browserFrame++;
  // Stop after the last frame that is measured in animation frames, since a
  // pending callback would keep the runtime alive after exit().
  if (frame < 90) emscripten_async_call(count_browser_frame, 0, -1);
}

void final(void* arg) {
  assert(frame == 110);
  printf("Test passed.\n");
  exit(0);
}

void looper() {
  frame++;
  double curTime = emscripten_get_now();
  double timeSincePrevious = (prevTime >= 0) ? (curTime - prevTime) : (1000.0/60.0);
  int browserFramesSincePrevious = browserFrame - prevBrowserFrame;
  prevBrowserFrame = browserFrame;
  printf("frame: %d. dt: %g, browser frames: %d\n", frame, timeSincePrevious, browserFramesSincePrevious);
  // Frames 11-90 are driven by requestAnimationFrame(), the others by setTimeout().
  bool usesRaf = frame > 10 && frame <= 90;
  if (usesRaf ? browserFramesSincePrevious < 1 : timeSincePrevious <= 1.0) {
    static int timesTooSoon = 0;
    timesTooSoon++;
    if (timesTooSoon >= 10) {
      printf("Abort: main loop tick was called too quickly after the previous frame, too many times!\n");
      emscripten_cancel_main_loop();
      emscripten_force_exit(1);
    }
  }
  prevTime = curTime;
  if ((frame == 25 || frame == 45 || frame == 65) && browserFramesSincePrevious < 4) {
    static int timesTooSoon = 0;
    timesTooSoon++;
    if (timesTooSoon >= 2) {
      printf("Abort: With swap interval of 4, the main loop should run at most once every four animation frames, but seems like swap control is not working!\n");
      emscripten_cancel_main_loop();
      emscripten_force_exit(2);
    }
  }
  if (frame > 0 && frame < 90 && frame % 10 == 0) {
    emscripten_cancel_main_loop();
    emscripten_set_main_loop(looper, 0, 0);
    int ret;
    int mode,value;
    if (frame % 20 == 0) {
      ret = emscripten_set_main_loop_timing(EM_TIMING_RAF, 4);
      emscripten_get_main_loop_timing(&mode, &value);
      assert(mode == EM_TIMING_RAF && value == 4);
    } else {
      ret = emscripten_set_main_loop_timing(EM_TIMING_RAF, 0);
      emscripten_get_main_loop_timing(&mode, &value);
      assert(mode == EM_TIMING_RAF && value == 0);
    }
    assert(ret == 0);
  } else if (frame == 90) {
    emscripten_cancel_main_loop();
    emscripten_set_main_loop(looper, 110, 1);
  } else if (frame == 100) {
    emscripten_pause_main_loop();
    emscripten_cancel_main_loop();
    emscripten_set_main_loop(looper, 110, 1);
  } else if (frame == 110) {
    emscripten_cancel_main_loop();
    emscripten_async_call(final, (void*)0, 100);
  }
}

int main() {
  emscripten_async_call(count_browser_frame, 0, -1);
  emscripten_set_main_loop(looper, 60, 1);
  return 99;
}
