/*
 * Copyright 2016 The Emscripten Authors.  All rights reserved.
 * Emscripten is available under two separate licenses, the MIT license and the
 * University of Illinois/NCSA Open Source License.  Both these licenses can be
 * found in the LICENSE file.
 */

#include <assert.h>
#include <emscripten.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <unistd.h>

int main() {
  EM_ASM(
    var dummy_device = FS.makedev(64, 0);
    FS.registerDevice(dummy_device, {});

    FS.createDataFile('/', 'file', 'abcdef', true, true, false);
    FS.mkdev('/device', dummy_device);
  );
  
  struct pollfd multi[5];
  multi[0].fd = open("/file", O_RDWR, 0777);
  multi[1].fd = open("/device", O_RDWR, 0777);
  multi[2].fd = 123;
  multi[3].fd = open("/file", O_RDWR, 0777);
  multi[4].fd = open("/file", O_RDWR, 0777);
  multi[0].events = POLLIN | POLLOUT | POLLNVAL | POLLERR;
  multi[1].events = POLLIN | POLLOUT | POLLNVAL | POLLERR;
  multi[2].events = POLLIN | POLLOUT | POLLNVAL | POLLERR;
  multi[3].events = 0x00;
  multi[4].events = POLLOUT | POLLNVAL | POLLERR;

  printf("ret: %d\n", poll(multi, 5, 123));
  printf("errno: %d\n", errno);
  printf("multi[0].revents: %d\n", multi[0].revents == (POLLIN | POLLOUT));
  printf("multi[1].revents: %d\n", multi[1].revents == (POLLIN | POLLOUT));
  printf("multi[2].revents: %d\n", multi[2].revents == POLLNVAL);
  printf("multi[3].revents: %d\n", multi[3].revents == 0);
  printf("multi[4].revents: %d\n", multi[4].revents == POLLOUT);

  // A read can return immediately even when the file size is zero.
  struct pollfd ready[] = {
    {open("/empty", O_CREAT | O_RDWR, 0600), POLLIN, 0},
    {open("/dev/null", O_RDONLY), POLLIN, 0},
    {open("/dev/random", O_RDONLY), POLLIN, 0},
  };
  assert(poll(ready, 3, 0) == 3);
  // Writing a byte leaves the position at EOF. The file is still readable.
  assert(write(ready[0].fd, "x", 1) == 1);
  assert(poll(ready, 1, 0) == 1);
  for (int i = 0; i < 3; i++) {
    assert(ready[i].revents == POLLIN);
    close(ready[i].fd);
  }

  return 0;
}
