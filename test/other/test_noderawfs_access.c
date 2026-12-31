/*
 * Copyright 2026 The Emscripten Authors.  All rights reserved.
 * Emscripten is available under two separate licenses, the MIT license and the
 * University of Illinois/NCSA Open Source License.  Both these licenses can be
 * found in the LICENSE file.
 */

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

void create(const char* path, mode_t mode) {
  int fd = open(path, O_CREAT | O_WRONLY, 0600);
  assert(fd >= 0);
  close(fd);
  assert(chmod(path, mode) == 0);
}

void check(const char* path, int amode, int expected_errno) {
  errno = 0;
  int rc = access(path, amode);
  printf("access(%s, %d) -> %d (errno %d)\n", path, amode, rc, errno);
  assert(rc == (expected_errno ? -1 : 0));
  assert(errno == expected_errno);
}

int main() {
  create("plain", 0600);
  create("others_only", 0066);

  // Symlinks are followed.
  assert(symlink("plain", "link") == 0);
  assert(symlink("missing", "broken") == 0);
  check("link", F_OK, 0);
  check("link", R_OK | W_OK, 0);
  check("link", X_OK, EACCES);
  check("broken", F_OK, ENOENT);

  // Permissions granted to somebody else do not apply to the owner.  Skip this
  // as root, where the result depends on the JS engine: node allows the access,
  // but deno denies it.
  check("others_only", F_OK, 0);
  if (getuid() != 0) {
    check("others_only", R_OK, EACCES);
    check("others_only", W_OK, EACCES);
  }

  printf("done\n");
  return 0;
}
